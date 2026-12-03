#pragma once

#include <cstdint>
#include <vector>

#include "DecodePath.h"
#include "OutputFormat.h"
#include "RenditionStatus.h"

namespace transcode {

/// What runRendition produced. Only `status` is meaningful when it is Cancelled (no bytes).
struct RenditionResult {
  RenditionStatus status{RenditionStatus::Ok};
  std::vector<uint8_t> bytes; ///< encoded derivative: upright, no EXIF, ICC passed through when kept
  OutputFormat format{OutputFormat::Jpeg};
  uint32_t width{0}; ///< output size (after orientation)
  uint32_t height{0};
  DecodePath decodePath{DecodePath::JpegScaled}; ///< the path that actually produced the pixels (fallback included)
  bool iccDropped{false};                        ///< the encoder rejected the source's ICC profile
  bool wideGamutUntagged{false};                 ///< HEIC wide-gamut source without a profile (rendered as sRGB)
  bool fellBack{false}; ///< a corrupt HEIC thumbnail / NEF preview was replaced by the full decode
};

} // namespace transcode
