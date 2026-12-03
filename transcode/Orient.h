#pragma once

#include "Image.h"
#include "types/Orientation.h"

namespace transcode {

/// Applies the EXIF orientation transform; values 5-8 swap width and height. Takes the image by value:
/// Normal returns it untouched (move it in to avoid a copy), the others build a new image. An empty image
/// is returned as is.
Image applyOrientation(Image img, Orientation o);

/// True for 5-8 (transforms that swap width and height).
constexpr bool swapsAxes(Orientation o) noexcept {
  return static_cast<uint8_t>(o) >= 5;
}

} // namespace transcode
