#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "types/Orientation.h"

namespace transcode {

/// Only the first EXIF_MAX_BYTES of the input are ever looked at.
constexpr size_t EXIF_MAX_BYTES = 64 * 1024;

/// Reads the orientation (tag 0x0112) from IFD0 of a raw TIFF stream ("II*\0" / "MM\0*"), which is what a PNG
/// `eXIf` chunk holds. IFD0 only (the next-IFD link is never followed); every offset is bounds-checked; the whole
/// IFD0 entry table must lie inside the data. The tag must be a SHORT with count 1 and a value in 1..8.
/// Anything malformed, absent or out of range yields Orientation::Normal. Pure, never throws, never allocates.
Orientation parseExifOrientation(std::span<const uint8_t> tiff) noexcept;

/// Same for a JPEG APP1 payload (the bytes after the segment length): must start with "Exif\0\0", which is
/// stripped; otherwise Orientation::Normal.
Orientation parseJpegExifOrientation(std::span<const uint8_t> app1) noexcept;

} // namespace transcode
