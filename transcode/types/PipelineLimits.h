#pragma once

#include <cstddef>
#include <cstdint>

namespace transcode {

/// Admission bounds of one rendition (plan 0023 §8.1). Exceeding either at planning time is CodecException(TooLarge).
struct PipelineLimits {
  uint64_t maxSourcePixels{100'000'000};             ///< `max_source_megapixels`: source width x height
  size_t maxMemoryBytes{size_t{1024} * 1024 * 1024}; ///< `max_memory_mb`: the whole budget; one job's estimate must fit
};

} // namespace transcode
