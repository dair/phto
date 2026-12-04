#include "DerivativeCache.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unordered_set>
#include <vector>

#include "CodecException.h"
#include "Mime.h"

namespace transcode {

namespace fs = std::filesystem;

namespace {

constexpr mode_t FILE_MODE = 0640;
constexpr mode_t DIR_MODE = 0750;
constexpr int TMP_ATTEMPTS = 4;

struct CachedFile {
  fs::path path;
  uint64_t size{0};
  fs::file_time_type mtime;
};

/// Saturating atomic subtraction: the running totals are advisory and are recomputed by every walk.
void subSaturating(std::atomic<uint64_t>& counter, uint64_t value) noexcept {
  uint64_t cur = counter.load(std::memory_order_relaxed);
  while (!counter.compare_exchange_weak(cur, cur > value ? cur - value : 0, std::memory_order_relaxed)) {}
}

std::string hex64(uint64_t v) {
  static constexpr char DIGITS[] = "0123456789abcdef";
  std::string s(16, '0');
  for (int i = 15; i >= 0; --i, v >>= 4) {
    s[static_cast<size_t>(i)] = DIGITS[v & 0xF];
  }
  return s;
}

/// Removes whatever is at `p` (file, symlink, fifo, directory tree). True when nothing is left there.
bool removeEntry(const fs::path& p) noexcept {
  if (::unlink(p.c_str()) == 0 || errno == ENOENT) {
    return true;
  }
  if (errno == EISDIR || errno == EPERM) {
    std::error_code ec;
    fs::remove_all(p, ec);
    struct stat st;
    return ::lstat(p.c_str(), &st) != 0 && errno == ENOENT;
  }
  return false;
}

/// `^r[0-9]+$`, excluding the current revision.
bool isRevisionName(const std::string& name) noexcept {
  return name.size() > 1 && name[0] == 'r' && name != DerivativeCache::PIPELINE_REVISION &&
         std::all_of(name.begin() + 1, name.end(), [](char c) { return c >= '0' && c <= '9'; });
}

void mkdirIfMissing(const fs::path& p) noexcept {
  (void)::mkdir(p.c_str(), DIR_MODE); // EEXIST and real failures surface at the following open/rename
}

} // namespace

struct DerivativeCache::Impl {
  explicit Impl(Options o)
    : options(std::move(o)) {}

  Options options;
  fs::path root; ///< <dir>/r1
  fs::path tmp;  ///< <dir>/tmp
  std::string nonce;
  std::atomic<uint64_t> counter{0};

  std::atomic<uint64_t> bytes{0};
  std::atomic<uint64_t> files{0};
  std::atomic<uint64_t> evictions{0};
  std::atomic<uint64_t> writeFailures{0};

  std::mutex mutex; ///< guards the flags below
  std::condition_variable cv;
  bool stopping{false};
  bool scanned{false};
  bool startupDone{false};
  bool evictRequested{false};
  bool threadDone{false};
  int evicting{0};
  std::mutex evictMutex;  ///< one walk at a time
  std::mutex commitMutex; ///< publish commits, purges and eviction unlinks: the totals follow the directory exactly
  /// Journal of a tree walk in progress (guarded by commitMutex). A walk sees each file at some moment while publishes,
  /// purges and unlinks keep changing the tree, so every path they touch is recorded here and its current state
  /// replaces whatever the walk saw when the walk ends (reconcile). True from construction: the startup scan.
  bool journaling{true};
  std::unordered_set<std::string> touched;
  std::vector<fs::path> staleTmp; ///< tmp/ entries present at startup, deleted by the thread
  std::thread thread;

  std::chrono::system_clock::time_point now() const {
    return options.now ? options.now() : std::chrono::system_clock::now();
  }

  bool isStopping() {
    std::lock_guard lock{mutex};
    return stopping;
  }

  std::vector<CachedFile> walk() {
    std::vector<CachedFile> out;
    std::error_code ec;
    fs::recursive_directory_iterator it{root, fs::directory_options::skip_permission_denied, ec};
    for (; !ec && it != fs::recursive_directory_iterator{}; it.increment(ec)) {
      if (isStopping()) {
        break;
      }
      std::error_code e;
      const auto st = it->symlink_status(e);
      if (e || st.type() != fs::file_type::regular) {
        continue;
      }
      const auto size = it->file_size(e);
      const auto mtime = it->last_write_time(e);
      if (!e) {
        out.push_back({it->path(), size, mtime});
      }
    }
    return out;
  }

  void beginWalk() {
    std::lock_guard commit{commitMutex};
    journaling = true;
    touched.clear();
  }

  /// Ends the journal and sets the totals from `found` (the walk's possibly stale view), except for the paths touched
  /// since beginWalk(), which are read afresh under the lock. After this the totals are exact.
  uint64_t reconcile(const std::vector<CachedFile>& found) {
    if (options.walked) {
      options.walked(); // test seam: publishes/purges can run between the walk and the reconcile
    }
    std::lock_guard commit{commitMutex};
    uint64_t total = 0;
    uint64_t count = 0;
    for (const auto& f : found) {
      if (!touched.contains(f.path.string())) {
        total += f.size;
        ++count;
      }
    }
    for (const auto& path : touched) {
      struct stat st;
      if (::lstat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode)) {
        total += static_cast<uint64_t>(st.st_size);
        ++count;
      }
    }
    bytes.store(total, std::memory_order_relaxed);
    files.store(count, std::memory_order_relaxed);
    journaling = false;
    touched.clear();
    return total;
  }

  void startupWork() {
    for (const auto& p : staleTmp) {
      (void)removeEntry(p);
    }
    if (options.beforeWalk) {
      options.beforeWalk(); // test seam: the journal is armed, nothing has been read yet
    }
    reconcile(walk());
    {
      std::lock_guard lock{mutex};
      scanned = true;
    }
    cv.notify_all();
    // Old revision trees only: real directories named ^r[0-9]+$ other than the current one. Anything else in
    // cache_dir (readme, restore/, rx, a file or symlink named r2) belongs to the operator and is never touched.
    std::vector<fs::path> oldRevisions;
    std::error_code ec;
    for (fs::directory_iterator it{options.dir, ec}; !ec && it != fs::directory_iterator{}; it.increment(ec)) {
      std::error_code e;
      if (isRevisionName(it->path().filename().string()) && it->symlink_status(e).type() == fs::file_type::directory &&
          !e) {
        oldRevisions.push_back(it->path());
      }
    }
    for (const auto& p : oldRevisions) {
      if (isStopping()) {
        return;
      }
      std::error_code e;
      fs::remove_all(p, e);
    }
  }

  void evictWalk() {
    std::lock_guard walkLock{evictMutex};
    beginWalk();
    if (options.beforeWalk) {
      options.beforeWalk();
    }
    auto found = walk();
    uint64_t total = reconcile(found);
    if (total <= options.maxBytes) {
      return;
    }
    const uint64_t target = options.maxBytes - options.maxBytes / 10;
    std::sort(found.begin(), found.end(), [](const CachedFile& a, const CachedFile& b) {
      return a.mtime != b.mtime ? a.mtime < b.mtime : a.path < b.path;
    });
    for (const auto& f : found) {
      if (total <= target || isStopping()) {
        break;
      }
      // Under the commit lock the size removed is the file's current one (a publish may have replaced it since
      // the walk), so the totals stay exact.
      std::lock_guard commit{commitMutex};
      struct stat st;
      if (::lstat(f.path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
        continue; // already gone (purged, or replaced by a non-file): the totals were adjusted by whoever did it
      }
      if (::unlink(f.path.c_str()) != 0) {
        continue;
      }
      evictions.fetch_add(1, std::memory_order_relaxed);
      const auto size = static_cast<uint64_t>(st.st_size);
      total -= std::min(total, size);
      subSaturating(bytes, size);
      subSaturating(files, 1);
    }
  }

  void run() {
    startupWork();
    {
      std::unique_lock lock{mutex};
      startupDone = true;
      evictRequested = evictRequested || bytes.load(std::memory_order_relaxed) > options.maxBytes;
      cv.notify_all();
      while (!stopping) {
        cv.wait_for(lock, options.sweepInterval, [&] { return stopping || evictRequested; });
        if (stopping) {
          break;
        }
        ++evicting;
        evictRequested = false; // a publish during the walk can request the next one
        lock.unlock();
        evictWalk();
        lock.lock();
        --evicting;
        cv.notify_all();
      }
      threadDone = true;
    }
    cv.notify_all();
  }

  fs::path pathFor(std::string_view id, Preset preset, OutputFormat format) const {
    if (!DerivativeCache::validId(id)) {
      throw CodecException(CodecErrorCode::InvalidArgument, "derivative id must be 64 lowercase hex characters");
    }
    std::string name{id};
    name += '.';
    name += DerivativeCache::presetName(preset);
    name += '.';
    name += fileExtension(format);
    return root / id.substr(0, 2) / name;
  }

  void requestEviction() {
    {
      std::lock_guard lock{mutex};
      if (!scanned || evictRequested) {
        return;
      }
      evictRequested = true;
    }
    cv.notify_all();
  }

  /// Opens a fresh `tmp/<nonce>-<n>`; returns fd (>= 0) and fills `path`, or -1.
  int openTmp(fs::path& path) {
    for (int attempt = 0; attempt < TMP_ATTEMPTS; ++attempt) {
      path = tmp / (nonce + "-" + std::to_string(counter.fetch_add(1, std::memory_order_relaxed)));
      const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, FILE_MODE);
      if (fd >= 0) {
        return fd;
      }
      if (errno == ENOENT) {
        mkdirIfMissing(options.dir);
        mkdirIfMissing(tmp);
      } else if (errno != EEXIST) {
        return -1;
      }
    }
    return -1;
  }

  bool writeAll(int fd, std::span<const uint8_t> data) {
    size_t done = 0;
    while (done < data.size()) {
      const ssize_t n = options.write ? options.write(fd, data.data() + done, data.size() - done)
                                      : ::write(fd, data.data() + done, data.size() - done);
      if (n < 0 && errno == EINTR) {
        continue;
      }
      if (n <= 0) {
        return false;
      }
      done += static_cast<size_t>(n);
    }
    return true;
  }

  /// Writes and syncs a temporary file, then commits it. The commit (look at the destination, replace a foreign
  /// entry, rename, adjust the totals) is serialised so concurrent publishers of one key cannot both subtract
  /// the same replaced size.
  bool publishFile(const fs::path& dst, std::span<const uint8_t> data) {
    mkdirIfMissing(root);
    mkdirIfMissing(dst.parent_path());
    fs::path tmpPath;
    const int fd = openTmp(tmpPath);
    if (fd < 0) {
      return false;
    }
    bool ok = writeAll(fd, data) && (options.sync ? options.sync(fd) : ::fdatasync(fd)) == 0;
    ok = (::close(fd) == 0) && ok;
    if (ok) {
      std::lock_guard commit{commitMutex};
      if (journaling) {
        touched.insert(dst.string());
      }
      bool replaced = false;
      uint64_t replacedBytes = 0;
      struct stat st;
      if (::lstat(dst.c_str(), &st) == 0) {
        if (S_ISREG(st.st_mode)) {
          replaced = true;
          replacedBytes = static_cast<uint64_t>(st.st_size);
        } else {
          ok = removeEntry(dst); // a symlink/directory/fifo is replaced; failure to remove = failure to publish
        }
      }
      ok = ok && (options.rename ? options.rename(tmpPath.c_str(), dst.c_str())
                                 : ::rename(tmpPath.c_str(), dst.c_str())) == 0;
      if (ok) {
        if (replaced) {
          subSaturating(bytes, replacedBytes);
        } else {
          files.fetch_add(1, std::memory_order_relaxed);
        }
        bytes.fetch_add(data.size(), std::memory_order_relaxed);
      }
    }
    if (!ok) {
      (void)::unlink(tmpPath.c_str());
    }
    return ok;
  }
};

DerivativeCache::DerivativeCache(Options options)
  : m_impl(std::make_unique<Impl>(std::move(options))) {
  Impl& s = *m_impl;
  s.root = s.options.dir / PIPELINE_REVISION;
  s.tmp = s.options.dir / "tmp";
  std::error_code ec;
  fs::create_directories(s.root, ec);
  if (!ec) {
    fs::create_directories(s.tmp, ec);
  }
  if (ec) {
    throw std::runtime_error("derivative cache: cannot create " + s.options.dir.string() + ": " + ec.message());
  }
  std::random_device rd;
  s.nonce = hex64((static_cast<uint64_t>(rd()) << 32) | rd());
  // Snapshot the leftovers now; files created from here on carry this process's nonce and are never touched.
  for (fs::directory_iterator it{s.tmp, ec}; !ec && it != fs::directory_iterator{}; it.increment(ec)) {
    s.staleTmp.push_back(it->path());
  }
  s.thread = std::thread{[&s] { s.run(); }};
}

DerivativeCache::~DerivativeCache() {
  if (m_impl) {
    {
      std::lock_guard lock{m_impl->mutex};
      m_impl->stopping = true;
    }
    m_impl->cv.notify_all();
    if (m_impl->thread.joinable()) {
      m_impl->thread.join();
    }
  }
}

bool DerivativeCache::validId(std::string_view id) noexcept {
  return id.size() == 64 &&
         std::all_of(id.begin(), id.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

std::string_view DerivativeCache::presetName(Preset preset) noexcept {
  switch (preset) {
    case Preset::Thumb:
      return "thumb";
    case Preset::Preview:
      return "preview";
    case Preset::Full:
      break;
  }
  return "full";
}

fs::path DerivativeCache::pathFor(std::string_view id, Preset preset, OutputFormat format) const {
  return m_impl->pathFor(id, preset, format);
}

std::optional<fs::path> DerivativeCache::lookup(std::string_view id, Preset preset, OutputFormat format) {
  fs::path p = m_impl->pathFor(id, preset, format);
  struct stat st;
  if (::lstat(p.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
    return std::nullopt;
  }
  const auto mtime =
    std::chrono::system_clock::time_point{std::chrono::duration_cast<std::chrono::system_clock::duration>(
      std::chrono::seconds{st.st_mtim.tv_sec} + std::chrono::nanoseconds{st.st_mtim.tv_nsec}
    )};
  const auto now = m_impl->now();
  if (now - mtime > TOUCH_AFTER) {
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch());
    const timespec times[2] = {
      {0, UTIME_OMIT},
      {static_cast<time_t>(ns.count() / 1'000'000'000), static_cast<long>(ns.count() % 1'000'000'000)},
    };
    (void)::utimensat(AT_FDCWD, p.c_str(), times, AT_SYMLINK_NOFOLLOW);
  }
  return p;
}

bool DerivativeCache::publish(std::string_view id, Preset preset, OutputFormat format, std::span<const uint8_t> bytes) {
  Impl& s = *m_impl;
  const fs::path dst = s.pathFor(id, preset, format);
  if (!s.publishFile(dst, bytes)) {
    s.writeFailures.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  if (s.bytes.load(std::memory_order_relaxed) > s.options.maxBytes) {
    s.requestEviction();
  }
  return true;
}

void DerivativeCache::purge(std::string_view id) {
  if (!validId(id)) {
    return;
  }
  Impl& s = *m_impl;
  for (const Preset p : {Preset::Thumb, Preset::Preview, Preset::Full}) {
    for (const OutputFormat f : {OutputFormat::Jpeg, OutputFormat::Png}) {
      const fs::path path = s.pathFor(id, p, f);
      std::lock_guard commit{s.commitMutex};
      if (s.journaling) {
        s.touched.insert(path.string());
      }
      struct stat st;
      if (::lstat(path.c_str(), &st) != 0) {
        continue;
      }
      const bool regular = S_ISREG(st.st_mode);
      if (removeEntry(path) && regular) {
        subSaturating(s.bytes, static_cast<uint64_t>(st.st_size));
        subSaturating(s.files, 1);
      }
    }
  }
}

CacheStats DerivativeCache::stats() const {
  Impl& s = *m_impl;
  std::lock_guard lock{s.mutex};
  return {
    s.bytes.load(std::memory_order_relaxed),
    s.files.load(std::memory_order_relaxed),
    s.evictions.load(std::memory_order_relaxed),
    s.writeFailures.load(std::memory_order_relaxed),
    s.scanned,
  };
}

void DerivativeCache::evict() {
  Impl& s = *m_impl;
  {
    std::unique_lock lock{s.mutex};
    s.cv.wait(lock, [&] { return s.scanned || s.stopping; });
    if (s.stopping) {
      return;
    }
    ++s.evicting;
  }
  s.evictWalk();
  {
    std::lock_guard lock{s.mutex};
    --s.evicting;
  }
  s.cv.notify_all();
}

bool DerivativeCache::waitIdle(std::chrono::steady_clock::time_point deadline) {
  Impl& s = *m_impl;
  std::unique_lock lock{s.mutex};
  return s.cv.wait_until(lock, deadline, [&] {
    return s.stopping || (s.startupDone && !s.evictRequested && s.evicting == 0);
  });
}

bool DerivativeCache::stop(std::chrono::steady_clock::time_point deadline) {
  Impl& s = *m_impl;
  {
    std::unique_lock lock{s.mutex};
    s.stopping = true;
    s.cv.notify_all();
    if (!s.cv.wait_until(lock, deadline, [&] { return s.threadDone; })) {
      return false;
    }
  }
  if (s.thread.joinable() && s.thread.get_id() != std::this_thread::get_id()) {
    s.thread.join();
  }
  return true;
}

} // namespace transcode
