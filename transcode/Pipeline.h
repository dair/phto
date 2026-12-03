#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>

#include "Resampler.h"
#include "types/Extent.h"
#include "types/HeicSelection.h"
#include "types/NefProbe.h"
#include "types/NefSelection.h"
#include "types/NefSourceKind.h"
#include "types/OutputFormat.h"
#include "types/PipelineLimits.h"
#include "types/Preset.h"
#include "types/RenditionPlan.h"
#include "types/RenditionResult.h"
#include "types/SourceFormat.h"

namespace transcode {

/// Long edge of a preset's output: thumb 512, preview 2048, full = the decoded long edge (`decoded`).
uint32_t presetLongEdge(Preset preset, Extent decoded) noexcept;

/// Pure. The HEIC selection after a Corrupt thumbnail: always the primary image.
HeicSelection heicFallbackSelection() noexcept;

/// Pure. The NEF selection after a Corrupt embedded preview: selectNefSource over `probe` without its previews, i.e.
/// HalfSize when floor(rawLong / 2) >= targetLongEdge for Thumb/Preview, else Full (always Full for the Full preset).
/// `targetLongEdge` is the long edge of the output size computed from probe.rawSize.
NefSelection nefFallbackSelection(const NefProbe& probe, Preset preset, uint32_t targetLongEdge) noexcept;

/// Library limits for a decode whose estimate is `estimateBytes`: maxPixels = limits.maxSourcePixels and
/// maxMemoryBytes = estimate x 1.25 + 8 MiB (the safety margin, see DEPLOYMENT.md), capped at limits.maxMemoryBytes.
size_t decodeMemoryLimit(size_t estimateBytes, const PipelineLimits& limits) noexcept;

/// Phase 1: probes the headers of `path` (format `source`), selects the cheapest decode path for `preset`, and
/// estimates its memory. Nothing pixel-sized is allocated. Throws CodecException: TooLarge when width x height of the
/// source (64-bit; JPEG/PNG header, HEIC primary after transforms, NEF visible raw size) exceeds
/// limits.maxSourcePixels or the estimate exceeds limits.maxMemoryBytes; InvalidArgument for a `source` that is not
/// JPEG/PNG/HEIC/NEF; OpenFailed/Corrupt/Unsupported from the probes.
/// `forceNef` (measurement/test seam) replaces the NEF selection by HalfSize or Full; ignored for other sources.
RenditionPlan planRendition(
  const std::filesystem::path& path,
  SourceFormat source,
  Preset preset,
  OutputFormat output,
  const PipelineLimits& limits = {},
  std::optional<NefSourceKind> forceNef = std::nullopt
);

/// Phase 2: decode -> resize -> orient -> encode. Cancellation (the check fires in a decoder, the resampler or before
/// the encode) returns status Cancelled without bytes. A Corrupt HEIC thumbnail or NEF preview is retried once on the
/// fallback path (fellBack), whose estimate must fit limits.maxMemoryBytes (else TooLarge). Every other failure throws
/// CodecException (OutOfMemory for allocation failures, InvalidArgument for pixel-buffer argument errors).
RenditionResult runRendition(const RenditionPlan& plan, const Resampler::CancelCheck& cancel = {});

} // namespace transcode
