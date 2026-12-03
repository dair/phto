#pragma once

#include <cstdint>

namespace transcode {

/// Which decode path produced a DecodeResult (plan 0023 §4.1); the metric label and test seam of the pipeline.
enum class DecodePath : uint8_t {
  JpegScaled,    ///< JPEG decoded with DCT scaling (scale 8/8 included)
  Png,           ///< PNG row decode
  HeicThumbnail, ///< libheif thumbnail item
  HeicPrimary,   ///< libheif primary image
  NefPreview,    ///< embedded JPEG preview of a NEF
  NefHalfSize,   ///< LibRaw half_size (binning, no demosaic)
  NefFull,       ///< LibRaw full demosaic
};

} // namespace transcode
