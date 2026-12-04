#pragma once

#include <cstddef>

namespace transcode {

/// Fixed `result` label set of `phto_rendition_requests_total` (plan 0023 §10).
enum class RequestResult {
  Original,
  Hit,
  Miss, ///< the request generated, or waited on a generation (successfully)
  NotModified,
  Busy,
  TooLarge,
  Failed,
  Unsupported,
};

inline constexpr size_t REQUEST_RESULT_COUNT = 8;

} // namespace transcode
