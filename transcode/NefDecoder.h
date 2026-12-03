#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>

#include "Resampler.h"
#include "SinkFactory.h"
#include "types/DecodeLimits.h"
#include "types/DecodeResult.h"
#include "types/Extent.h"
#include "types/NefProbe.h"
#include "types/NefSelection.h"
#include "types/Orientation.h"
#include "types/Preset.h"

namespace transcode {

/// NEF decoder (plan 0023 §4.1, §4.4, §4.5); the only translation unit that includes LibRaw. Same two phases as the
/// HEIC decoder. Library errors throw CodecException (OpenFailed, Corrupt, Unsupported, OutOfMemory, TooLarge).

/// LibRaw sizes.flip as EXIF orientation: 0 -> Normal, 3 -> Rotate180, 5 -> Rotate270Cw (8), 6 -> Rotate90Cw (6);
/// every other value (1, 2, 4, 7, negative, out of range) -> Normal. Pure.
Orientation orientationFromFlip(int flip) noexcept;

/// open_file + adjust_sizes_info_only; no unpack. Lists every thumbs_list entry (all formats); rawSize is the size of
/// the full LibRaw output with the flip applied; orientation is sizes.flip as EXIF (0 -> 1, 3 -> 3, 5 -> 8, 6 -> 6).
NefProbe probeNef(const std::filesystem::path& path);

/// Pure. `targetLongEdge` is the long edge of the output size computed from probe.rawSize (for Full: the raw long
/// edge).
///  - Preview: candidates are JPEG previews whose aspect ratio (long/short, so independent of the flip) is within 1 %
///    of rawSize's; long edge >= targetLongEdge for Thumb/Preview, >= 90 % of rawSize in both dimensions for Full.
///    The SMALLEST qualifying one (first on ties) -> {Preview, index, DCT scale for the target}.
///  - None qualifies, Thumb/Preview: HalfSize when floor(rawLong / 2) >= targetLongEdge (LibRaw rounds the half size
///  down), else Full.
///  - None qualifies, Full: Full.
NefSelection selectNefSource(const NefProbe& probe, Preset preset, uint32_t targetLongEdge) noexcept;

/// Peak bytes of decode + resample + encode for `selection` -> `target` (calibrated in plan 0023 step 5: preview =
/// compressed bytes + baseline JPEG decode of the preview; HalfSize 2 + 2 + 0.75 B per raw pixel; Full 14 B per raw
/// pixel; plus the Resampler stages and encode buffers). SIZE_MAX for a Preview index outside probe.previews.
size_t estimateNefMemory(const NefProbe& probe, NefSelection selection, Extent target);

/// Decodes `selection` and pushes the rows into the Resampler returned by `sinkFactory` (called with the real decoded
/// size and layout, Rgb or Gray).
///  - Preview: unpack_thumb_ex, then the JPEG decoder from memory at selection.scaleNum; result.orientation is the
///    file's flip (the pixels are NOT rotated); the preview's ICC, if any, is passed through.
///  - HalfSize / Full: use_camera_wb, sRGB output, 8 bit, sRGB gamma, user_flip = -1 (LibRaw applies the flip:
///    orientation Normal), half_size per kind, dcraw_make_mem_image. No ICC (sRGB).
/// `limits.maxPixels` is a SOURCE cap: checked on every path (Preview included) against the full raw size before any
/// unpacking; `limits.maxMemoryBytes` becomes rawparams.max_raw_memory_mb (rounded up, min 1). `cancel` is polled
/// before each expensive call and from LibRaw's progress callback; per-row cancellation is the sink's own check.
/// Cancelled is a result status (size {0, 0} if the sink was never created). Throws InvalidArgument for a Preview index
/// that does not exist or is not JPEG.
DecodeResult decodeNef(
  const std::filesystem::path& path,
  NefSelection selection,
  const DecodeLimits& limits,
  const Resampler::CancelCheck& cancel,
  const SinkFactory& sinkFactory
);

} // namespace transcode
