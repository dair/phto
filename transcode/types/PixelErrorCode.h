#pragma once

namespace transcode {

/// Reasons a pixel primitive rejects its arguments (see PixelException).
enum class PixelErrorCode {
  InvalidDimensions, ///< zero width/height, or width x height x channels overflows size_t
  InvalidFormat,     ///< PixelFormat value that is not Gray/Rgb/Rgba
  AllocationFailed,  ///< the pixel buffer could not be allocated
};

} // namespace transcode
