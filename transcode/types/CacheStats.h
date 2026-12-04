#pragma once

#include <cstdint>

namespace transcode {

/// Counters and gauges of the DerivativeCache.
struct CacheStats {
  uint64_t bytes{0};         ///< running total of cached file sizes
  uint64_t files{0};         ///< running count of cached files
  uint64_t evictions{0};     ///< files deleted by eviction
  uint64_t writeFailures{0}; ///< publishes that failed (the encoded bytes were served from memory)
  bool scanned{false};       ///< the startup scan has finished (eviction is deferred until then)
};

} // namespace transcode
