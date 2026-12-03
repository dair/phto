#pragma once

#include <cstdint>
#include <vector>

#include "Extent.h"

namespace transcode {

/// What a header-only probe of a HEIC reports (no pixel decode).
struct HeicProbe {
  /// A thumbnail item; `size` is its size after its own transformations (what libheif decodes).
  struct Thumbnail {
    uint32_t index{0}; ///< position in libheif's thumbnail ID list
    Extent size;

    bool operator==(const Thumbnail&) const noexcept = default;
  };

  Extent size;                       ///< primary image size AFTER irot/imir/clap (libheif applies them)
  bool hasAlpha{false};              ///< primary has an alpha channel (decoded as RGBA)
  std::vector<Thumbnail> thumbnails; ///< in file order
  std::vector<uint8_t> icc;          ///< primary's raw ICC profile (colr prof/rICC); empty when none
  bool wideGamutUntagged{false};     ///< primary has no ICC and an nclx with P3 or BT.2020 primaries
};

} // namespace transcode
