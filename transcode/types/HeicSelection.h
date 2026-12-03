#pragma once

#include <cstdint>

#include "HeicSourceKind.h"

namespace transcode {

/// Result of selectHeicSource: what decodeHeic decodes.
struct HeicSelection {
  HeicSourceKind kind{HeicSourceKind::Primary};
  uint32_t index{0}; ///< Thumbnail: position in HeicProbe::thumbnails (== libheif's thumbnail list); 0 for Primary

  bool operator==(const HeicSelection&) const noexcept = default;
};

} // namespace transcode
