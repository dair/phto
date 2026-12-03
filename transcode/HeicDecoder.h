#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>

#include "Resampler.h"
#include "SinkFactory.h"
#include "types/DecodeLimits.h"
#include "types/DecodeResult.h"
#include "types/Extent.h"
#include "types/HeicProbe.h"
#include "types/HeicSelection.h"

namespace transcode {

/// HEIC decoder (plan 0023 §4.1, §4.4, §4.5); the only translation unit that includes libheif. Two phases: probeHeic
/// + selectHeicSource decide WHAT to decode without touching pixels, decodeHeic decodes it. Library errors throw
/// CodecException (OpenFailed, Corrupt, Unsupported, OutOfMemory, TooLarge for a security limit).

/// Reads the container and the item headers only: primary size after transformations, alpha, the thumbnail items
/// (index, size after their own transformations) and the primary's colour profile. No pixel decode.
HeicProbe probeHeic(const std::filesystem::path& path);

/// Pure. The SMALLEST thumbnail whose long edge is >= `targetLongEdge` and whose aspect ratio (width/height) is within
/// 1 % of the primary's; the first of equally small ones. Primary when none qualifies. `targetLongEdge` is the long
/// edge of the output size computed from probe.size (for `full` that is the primary's own long edge).
HeicSelection selectHeicSource(const HeicProbe& probe, uint32_t targetLongEdge) noexcept;

/// Size of the image `selection` decodes to, per the probe; {0, 0} for a Thumbnail index outside probe.thumbnails.
Extent heicSourceSize(const HeicProbe& probe, HeicSelection selection) noexcept;

/// Peak bytes of decode + resample + encode for `selection` -> `target` (calibrated in plan 0023 step 5: 9 B per
/// decoded pixel, 11 with alpha, plus the Resampler stages and the encode buffers). SIZE_MAX for an invalid selection.
size_t estimateHeicMemory(const HeicProbe& probe, HeicSelection selection, Extent target);

/// Decodes `selection` as interleaved 8-bit RGB, or RGBA when the decoded item has alpha. libheif applies irot/imir/
/// clap (result.orientation is always Normal; EXIF inside the file is ignored), uses one decoding thread, STRICT
/// decoding (a damaged file, or any decoding warning, throws Corrupt) and converts HDR to 8 bit. `limits` become
/// libheif security limits. Calls `sinkFactory` with the real decoded size and layout and pushes the rows (honouring
/// libheif's stride) into the returned Resampler. ICC: the decoded item's profile, a thumbnail without one uses the
/// primary's; with no ICC, an nclx with P3 or BT.2020 primaries sets wideGamutUntagged. `cancel` is polled before the
/// (uninterruptible) libheif decode; per-row cancellation is the sink's own check. Cancelled is a result status (size
/// is {0, 0} when the decode never ran). Throws InvalidArgument for a Thumbnail index that does not exist in the file.
DecodeResult decodeHeic(
  const std::filesystem::path& path,
  HeicSelection selection,
  const DecodeLimits& limits,
  const Resampler::CancelCheck& cancel,
  const SinkFactory& sinkFactory
);

} // namespace transcode
