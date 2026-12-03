#pragma once

#include <cstdint>

namespace transcode {

/// Caller-supplied bounds for the HEIC/NEF decoders (filled from the job reservation by the pipeline).
/// A library refusal because of either limit throws CodecException(TooLarge). 0 means "no limit of this kind".
struct DecodeLimits {
  uint64_t maxPixels{0};      ///< libheif max_image_size_pixels; also checked against the NEF raw output size
  uint64_t maxMemoryBytes{0}; ///< libheif max_total_memory; LibRaw rawparams.max_raw_memory_mb (rounded up)
};

} // namespace transcode
