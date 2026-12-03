#pragma once

#include <cstdint>

namespace transcode {

/// Storage format of a LibRaw thumbnail-list entry. Only Jpeg previews are ever decoded.
enum class NefPreviewFormat : uint8_t {
  Jpeg,
  Bitmap, ///< any non-JPEG thumbnail (Kodak/PPM/layer...): ignored by the selection
};

} // namespace transcode
