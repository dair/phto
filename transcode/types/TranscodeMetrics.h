#pragma once

#include <array>
#include <cstdint>

#include "RequestResult.h"

namespace transcode {

/// Snapshot of the TranscodeService counters and gauges (plan 0023 §10); the server maps it to /stats and Prometheus.
struct TranscodeMetrics {
  /// phto_rendition_requests_total{size,result}: indexed [Preset][RequestResult]. The service counts hit, miss, busy,
  /// too_large and failed itself; original, not_modified and unsupported are decided by the route and added through
  /// TranscodeService::note().
  std::array<std::array<uint64_t, REQUEST_RESULT_COUNT>, 3> requests{};

  uint64_t jobsRun{0};           ///< renditions actually run (plan + run started under a ticket), eager included
  uint64_t untaggedWideGamut{0}; ///< phto_transcode_untagged_wide_gamut_total
  uint64_t evictions{0};         ///< phto_derivative_evictions_total
  uint64_t writeFailures{0};     ///< phto_derivative_write_failures_total
  uint64_t eagerQueued{0};       ///< eager thumbnails accepted into the queue
  uint64_t eagerDropped{0};      ///< eager thumbnails dropped (queue full or shutting down)
  uint64_t running{0};           ///< phto_transcode_running
  uint64_t waiting{0};           ///< phto_transcode_waiting
  uint64_t reservedBytes{0};     ///< phto_transcode_reserved_bytes
  uint64_t cacheBytes{0};        ///< phto_derivative_cache_bytes
  uint64_t cacheFiles{0};        ///< phto_derivative_cache_files
  uint64_t negativeEntries{0};   ///< live negative-cache entries (diagnostic)
};

} // namespace transcode
