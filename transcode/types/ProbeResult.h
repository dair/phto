#pragma once

#include <cstdint>
#include <vector>

#include "Extent.h"
#include "Orientation.h"
#include "PixelFormat.h"

namespace transcode {

/// What a header-only probe of a JPEG or PNG reports.
struct ProbeResult {
  uint32_t width{0};
  uint32_t height{0};
  PixelFormat format{PixelFormat::Rgb}; ///< layout the decoder delivers (Gray, Rgb or Rgba)
  bool progressive{false};              ///< JPEG: progressive; PNG: Adam7 interlaced
  bool cmyk{false};                     ///< JPEG: CMYK/YCCK source (delivered as Rgb, ICC dropped)
  Orientation orientation{Orientation::Normal};
  std::vector<uint8_t> icc; ///< raw ICC profile; empty when none

  Extent size() const noexcept {
    return {width, height};
  }
};

} // namespace transcode
