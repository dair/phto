#pragma once

#include <cstdint>

namespace transcode {

/// EXIF orientation (tag 0x0112); the numeric value is the EXIF value. Describes how the stored pixels
/// must be transformed to display upright. 5-8 swap width and height.
enum class Orientation : uint8_t {
  Normal = 1,      ///< 1: as stored
  MirrorH = 2,     ///< 2: flip left-right
  Rotate180 = 3,   ///< 3
  MirrorV = 4,     ///< 4: flip top-bottom
  Transpose = 5,   ///< 5: mirror along the main diagonal
  Rotate90Cw = 6,  ///< 6: rotate 90 deg clockwise
  Transverse = 7,  ///< 7: mirror along the anti-diagonal
  Rotate270Cw = 8, ///< 8: rotate 90 deg counter-clockwise
};

} // namespace transcode
