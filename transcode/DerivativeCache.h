#pragma once

#include <sys/types.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <thread>

#include "types/CacheStats.h"
#include "types/NowFn.h"
#include "types/OutputFormat.h"
#include "types/Preset.h"

namespace transcode {

/// Filesystem derivative cache (plan 0023 §7): `<dir>/r1/<id[0:2]>/<id>.<preset>.<jpg|png>` plus `<dir>/tmp/`.
/// No index: paths are computed, recency is the file mtime (refreshed on a hit only when older than 24 h).
///
/// Integrity policy (v1): cache files are TRUSTED on read and never re-validated. A truncated or corrupt file that
/// is a regular file (disk fault, a foreign process writing into the directory) is served as it is until evicted or
/// purged; only publication is atomic (tmp + fdatasync + rename). Residual risk is documented for API/ops notes.
/// Only a regular file is a hit; a symlink, directory or fifo at a derivative path is a miss and is removed when
/// the next publish replaces it.
///
/// A background thread (one) does the startup work (empty `tmp/`, delete old revision trees, scan the byte total;
/// only real directories named `^r[0-9]+$` other than the current revision are deleted, nothing else in `dir`) and then
/// the eviction: when the total exceeds `maxBytes` and every `sweepInterval` it walks the tree, sorts by mtime and
/// deletes the oldest regular files down to 90 % of `maxBytes`. Eviction is deferred until the scan finished.
/// Thread-safe.
class DerivativeCache {
public:
  /// Pipeline revision directory name, also the ETag revision suffix (`"<id>.<preset>.<fmt>.r1"`).
  static constexpr std::string_view PIPELINE_REVISION = "r1";
  static constexpr std::chrono::hours TOUCH_AFTER{24};

  using WriteFn = std::function<ssize_t(int fd, const void* data, size_t size)>;
  using SyncFn = std::function<int(int fd)>;
  using RenameFn = std::function<int(const char* from, const char* to)>;

  struct Options {
    std::filesystem::path dir{};              ///< `cache_dir`; created if missing (with `r1/` and `tmp/`)
    uint64_t maxBytes{uint64_t{20480} << 20}; ///< `cache_max_mb` in bytes
    NowFn now{};                              ///< clock for the 24 h refresh decision; empty = system clock
    std::chrono::milliseconds sweepInterval{std::chrono::minutes{10}}; ///< the periodic eviction walk
    /// Fault-injection seams for tests; empty = write(2) / fdatasync(2) / rename(2). Return values as the syscalls.
    WriteFn write{};
    SyncFn sync{};
    RenameFn rename{};
    /// Test seam: called on the background thread after every tree walk (the startup scan and each eviction walk),
    /// before the totals are reconciled. Publishes, purges and unlinks that happen while it blocks are accounted
    /// exactly.
    std::function<void()> walked{};
    /// Test seam: called on the background thread at the start of every tree walk (the startup scan and each eviction
    /// walk), after the journal is armed and before the first directory entry is read. Publishes and purges made while
    /// it blocks are journaled and the walk then sees their results.
    std::function<void()> beforeWalk{};
  };

  /// Creates the directories and starts the background thread. Throws std::runtime_error if the directories cannot
  /// be created.
  explicit DerivativeCache(Options options);
  DerivativeCache(const DerivativeCache&) = delete;
  DerivativeCache& operator=(const DerivativeCache&) = delete;
  ~DerivativeCache();

  /// An id is exactly 64 lowercase hex characters; anything else never reaches a path.
  static bool validId(std::string_view id) noexcept;

  /// Preset name used in file names: "thumb" | "preview" | "full".
  static std::string_view presetName(Preset preset) noexcept;

  /// The cache path of a derivative. Throws CodecException(InvalidArgument) for an invalid id.
  std::filesystem::path pathFor(std::string_view id, Preset preset, OutputFormat format) const;

  /// lstat: a hit only for a regular file, whose mtime is refreshed (utimensat to now()) when older than 24 h.
  /// Throws CodecException(InvalidArgument) for an invalid id.
  std::optional<std::filesystem::path> lookup(std::string_view id, Preset preset, OutputFormat format);

  /// Atomic publication: tmp file (O_CREAT|O_EXCL, 0640) -> write -> fdatasync -> rename. No directory fsync.
  /// A non-regular entry at the destination is removed first (failure to remove = failure to publish). Returns
  /// true when the file is in place; false on any failure, with the temporary file removed and `writeFailures`
  /// incremented. Throws CodecException(InvalidArgument) for an invalid id.
  bool publish(std::string_view id, Preset preset, OutputFormat format, std::span<const uint8_t> bytes);

  /// Unlinks the (up to six) known paths of `id`, whatever their type. Idempotent; no directory scan.
  void purge(std::string_view id);

  CacheStats stats() const;

  /// Waits for the startup scan (eviction is deferred until it ends), then walks the tree, recomputes the totals
  /// and, if over `maxBytes`, deletes the oldest files down to 90 %. The synchronous form of what the thread does.
  void evict();

  /// Waits until the startup work is done and no eviction is pending or running. False on timeout.
  bool waitIdle(std::chrono::steady_clock::time_point deadline);

  /// Stops the background thread. True when it finished by `deadline` (then it is joined); false otherwise (the
  /// destructor still joins). Idempotent.
  bool stop(std::chrono::steady_clock::time_point deadline);

private:
  struct Impl;
  std::unique_ptr<Impl> m_impl;
};

} // namespace transcode
