#pragma once

// Shared helpers of the plan 0023 step 6 tests (DerivativeCache, Admission, NegativeCache, TranscodeService): a
// permission-safe temp directory, an injectable wall clock, file inspection through POSIX calls (independent of the
// library under test) and a polling wait. Nothing here includes a <transcode/...> header except for the NowFn type.

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace svc_test {

namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;
using SysTime = std::chrono::system_clock::time_point;

/// True when permission faults cannot be injected (root ignores mode bits).
bool runningAsRoot();

/// Unique temp directory; the destructor restores permissions below it before removing it recursively.
class ScopedDir {
public:
  ScopedDir();
  ~ScopedDir();
  ScopedDir(const ScopedDir&) = delete;
  ScopedDir& operator=(const ScopedDir&) = delete;

  const fs::path& path() const {
    return m_path;
  }

private:
  fs::path m_path;
};

/// Settable wall clock (thread-safe), usable as transcode::NowFn.
class FakeClock {
public:
  explicit FakeClock(SysTime start = std::chrono::system_clock::now());
  SysTime now() const;
  void set(SysTime t);
  void advance(std::chrono::seconds s);
  std::function<SysTime()> fn();

private:
  std::atomic<std::int64_t> m_ns;
};

/// A valid 64-character lowercase hex id derived from `n` (distinct n give distinct ids, spread over shards).
std::string makeId(unsigned n);

/// `n` deterministic bytes; different seeds give different content.
Bytes patternBytes(std::size_t n, unsigned seed = 0);

void writeFile(const fs::path& p, const Bytes& bytes);
Bytes readFile(const fs::path& p);
void setMtime(const fs::path& p, SysTime t);
SysTime mtimeOf(const fs::path& p);
unsigned modeOf(const fs::path& p);
std::uintmax_t sizeOf(const fs::path& p);

/// Every regular file below `dir` (empty when `dir` does not exist), sorted.
std::vector<fs::path> regularFiles(const fs::path& dir);
/// Number of directory entries directly in `dir` (0 when missing).
std::size_t entryCount(const fs::path& dir);
/// True for any directory entry, including a dangling symlink.
bool existsNoFollow(const fs::path& p);
/// Total size of regular files below `dir`.
std::uintmax_t totalBytes(const fs::path& dir);

/// Polls `pred` every 2 ms until it holds or `timeoutMs` passes.
bool waitUntil(const std::function<bool()>& pred, int timeoutMs = 3000);

} // namespace svc_test
