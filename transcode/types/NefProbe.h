#pragma once

#include <cstdint>
#include <vector>

#include "Extent.h"
#include "NefPreviewFormat.h"
#include "Orientation.h"

namespace transcode {

/// What a header-only probe of a NEF reports (LibRaw open_file + adjust_sizes_info_only; no unpack).
struct NefProbe {
  /// An entry of LibRaw's thumbs_list. `size` is the stored size as LibRaw lists it ({0, 0} when unknown), i.e. NOT
  /// rotated by the file's flip.
  struct Preview {
    uint32_t index{0}; ///< position in thumbs_list (the argument of unpack_thumb_ex)
    NefPreviewFormat format{NefPreviewFormat::Jpeg};
    Extent size;
    uint32_t bytes{0}; ///< stored length

    bool operator==(const Preview&) const noexcept = default;
  };

  Extent rawSize;                               ///< size of the LibRaw output at full size, flip applied
  Orientation orientation{Orientation::Normal}; ///< sizes.flip as EXIF: 0 -> 1, 3 -> 3, 5 -> 8, 6 -> 6
  std::vector<Preview> previews;                ///< in thumbs_list order
};

} // namespace transcode
