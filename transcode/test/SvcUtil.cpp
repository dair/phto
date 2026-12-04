#include "SvcUtil.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <thread>

namespace svc_test {

bool runningAsRoot() {
  return geteuid() == 0;
}

ScopedDir::ScopedDir() {
  std::string tmpl = (fs::temp_directory_path() / "svc_test_XXXXXX").string();
  if (mkdtemp(tmpl.data()) == nullptr) {
    throw std::runtime_error("mkdtemp failed");
  }
  m_path = tmpl;
}

ScopedDir::~ScopedDir() {
  std::error_code ec;
  fs::permissions(m_path, fs::perms::owner_all, fs::perm_options::add, ec);
  for (fs::recursive_directory_iterator it(m_path, fs::directory_options::skip_permission_denied, ec), end;
       !ec && it != end;
       it.increment(ec)) {
    std::error_code e2;
    if (it->is_directory(e2) && !it->is_symlink(e2)) {
      fs::permissions(it->path(), fs::perms::owner_all, fs::perm_options::add, e2);
    }
  }
  fs::remove_all(m_path, ec);
}

namespace {

std::int64_t toNs(SysTime t) {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(t.time_since_epoch()).count();
}

} // namespace

FakeClock::FakeClock(SysTime start)
  : m_ns(toNs(start)) {}

SysTime FakeClock::now() const {
  return SysTime{std::chrono::duration_cast<SysTime::duration>(std::chrono::nanoseconds{m_ns.load()})};
}

void FakeClock::set(SysTime t) {
  m_ns.store(toNs(t));
}

void FakeClock::advance(std::chrono::seconds s) {
  m_ns.fetch_add(std::chrono::duration_cast<std::chrono::nanoseconds>(s).count());
}

std::function<SysTime()> FakeClock::fn() {
  return [this] {
    return now();
  };
}

std::string makeId(unsigned n) {
  char unit[9];
  std::snprintf(unit, sizeof unit, "%08x", n * 2654435761u + 0x1234abcdu);
  std::string id;
  for (int i = 0; i < 8; ++i) {
    id += unit;
  }
  return id;
}

Bytes patternBytes(std::size_t n, unsigned seed) {
  Bytes b(n);
  unsigned x = seed * 2246822519u + 12345u;
  for (auto& v : b) {
    x = x * 1664525u + 1013904223u;
    v = static_cast<std::uint8_t>(x >> 24);
  }
  return b;
}

void writeFile(const fs::path& p, const Bytes& bytes) {
  fs::create_directories(p.parent_path());
  std::ofstream out(p, std::ios::binary);
  out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  if (!out) {
    throw std::runtime_error("cannot write " + p.string());
  }
}

Bytes readFile(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  if (!in) {
    throw std::runtime_error("cannot read " + p.string());
  }
  return Bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void setMtime(const fs::path& p, SysTime t) {
  const auto ns = toNs(t);
  timespec ts[2];
  ts[0].tv_sec = ns / 1'000'000'000;
  ts[0].tv_nsec = ns % 1'000'000'000;
  ts[1] = ts[0];
  if (utimensat(AT_FDCWD, p.c_str(), ts, AT_SYMLINK_NOFOLLOW) != 0) {
    throw std::runtime_error("utimensat failed for " + p.string());
  }
}

SysTime mtimeOf(const fs::path& p) {
  struct stat st{};
  if (stat(p.c_str(), &st) != 0) {
    throw std::runtime_error("stat failed for " + p.string());
  }
  const auto ns = std::chrono::seconds{st.st_mtim.tv_sec} + std::chrono::nanoseconds{st.st_mtim.tv_nsec};
  return SysTime{std::chrono::duration_cast<SysTime::duration>(ns)};
}

unsigned modeOf(const fs::path& p) {
  struct stat st{};
  if (stat(p.c_str(), &st) != 0) {
    throw std::runtime_error("stat failed for " + p.string());
  }
  return st.st_mode & 07777;
}

std::uintmax_t sizeOf(const fs::path& p) {
  struct stat st{};
  if (stat(p.c_str(), &st) != 0) {
    throw std::runtime_error("stat failed for " + p.string());
  }
  return static_cast<std::uintmax_t>(st.st_size);
}

std::vector<fs::path> regularFiles(const fs::path& dir) {
  std::vector<fs::path> out;
  std::error_code ec;
  if (!fs::is_directory(dir, ec)) {
    return out;
  }
  for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code e2;
    if (it->is_regular_file(e2) && !it->is_symlink(e2)) {
      out.push_back(it->path());
    }
  }
  std::sort(out.begin(), out.end());
  return out;
}

std::size_t entryCount(const fs::path& dir) {
  std::error_code ec;
  std::size_t n = 0;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    ++n;
  }
  return n;
}

bool existsNoFollow(const fs::path& p) {
  struct stat st{};
  return lstat(p.c_str(), &st) == 0;
}

std::uintmax_t totalBytes(const fs::path& dir) {
  std::uintmax_t sum = 0;
  for (const auto& f : regularFiles(dir)) {
    // A background eviction may remove a listed file before it is measured; count what is still there.
    std::error_code ec;
    const auto size = fs::file_size(f, ec);
    if (!ec) {
      sum += size;
    }
  }
  return sum;
}

bool waitUntil(const std::function<bool()>& pred, int timeoutMs) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds{timeoutMs};
  while (!pred()) {
    if (std::chrono::steady_clock::now() >= end) {
      return pred();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds{2});
  }
  return true;
}

} // namespace svc_test
