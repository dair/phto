#pragma once

// Construction helpers shared by the DerivativeCache tests (plan 0023 step 6).

#include <transcode/CodecException.h>
#include <transcode/DerivativeCache.h>

#include <chrono>
#include <memory>

#include "SvcUtil.h"

namespace svc_test {

using transcode::DerivativeCache;
using transcode::OutputFormat;
using transcode::Preset;

/// Options with a huge sweep interval (the periodic walk never fires unless a test asks for it).
inline DerivativeCache::Options cacheOptions(
  const fs::path& root, std::uint64_t maxBytes = std::uint64_t{1} << 30, FakeClock* clock = nullptr
) {
  DerivativeCache::Options o;
  o.dir = root / "cache";
  o.maxBytes = maxBytes;
  o.sweepInterval = std::chrono::hours{24};
  if (clock != nullptr) {
    o.now = clock->fn();
  }
  return o;
}

/// A started cache that has finished its startup work.
inline std::unique_ptr<DerivativeCache> openCache(DerivativeCache::Options o) {
  auto cache = std::make_unique<DerivativeCache>(std::move(o));
  if (!cache->waitIdle(std::chrono::steady_clock::now() + std::chrono::seconds{10})) {
    throw std::runtime_error("cache did not become idle");
  }
  return cache;
}

inline fs::path cacheRoot(const fs::path& root) {
  return root / "cache";
}

inline fs::path derivPath(const fs::path& root, const std::string& id, const char* preset, const char* ext) {
  return cacheRoot(root) / "r1" / id.substr(0, 2) / (id + "." + preset + "." + ext);
}

inline std::span<const std::uint8_t> view(const Bytes& b) {
  return {b.data(), b.size()};
}

} // namespace svc_test
