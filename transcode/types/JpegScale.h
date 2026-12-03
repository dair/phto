#pragma once

#include <cstdint>

#include "Extent.h"

namespace transcode {

/// libjpeg DCT scaling choice: decode at scaleNum/8 of the source size.
struct JpegScale {
  uint8_t num{8};
  Extent size; ///< scaled source size, ceil(dim * num / 8) per axis
};

} // namespace transcode
