#pragma once

#include <cstdint>

#include "NefSourceKind.h"

namespace transcode {

/// Result of selectNefSource: what decodeNef decodes.
struct NefSelection {
  NefSourceKind kind{NefSourceKind::Full};
  uint32_t index{0};   ///< Preview: position in NefProbe::previews (== LibRaw's thumbs_list index); else 0
  uint8_t scaleNum{8}; ///< Preview: JPEG DCT scale numerator over 8 for the target; else 8

  bool operator==(const NefSelection&) const noexcept = default;
};

} // namespace transcode
