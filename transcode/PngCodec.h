#pragma once

#include <cstddef>
#include <filesystem>
#include <span>

#include "Image.h"
#include "Resampler.h"
#include "types/DecodeResult.h"
#include "types/EncodeResult.h"
#include "types/Extent.h"
#include "types/ProbeResult.h"

namespace transcode {

/// PNG codec (plan 0023 §3, §4.1, §4.3-§4.5); the only translation unit that includes libpng. Every function
/// throws CodecException on library errors.

/// Reads up to the first IDAT: size, delivered layout, Adam7 flag (`progressive`), orientation from an `eXIf`
/// chunk before the image data, and the `iCCP` profile (empty when absent or rejected by libpng).
/// Layout: gray -> Gray; gray+alpha, any colour type with tRNS -> Rgba; palette/RGB -> Rgb; RGBA -> Rgba.
/// Allocates no pixel buffers.
ProbeResult probePng(const std::filesystem::path& path);

/// Peak bytes of a decode + resample + encode job for `probe` -> `target`: one source row, the box/Lanczos
/// stages, the output image, and for Adam7 the whole decoded image (4 B per source pixel at most).
/// Saturates at SIZE_MAX.
size_t estimatePngMemory(const ProbeResult& probe, Extent target);

/// Decodes `path` row by row into `sink`, which the caller built for the source size and probe.format (16-bit is
/// scaled to 8 with rounding, palette and sub-byte gray expanded, tRNS and gray+alpha become RGBA with gray
/// replicated). Adam7 files are first decoded into a whole-image buffer. The orientation also considers an `eXIf`
/// chunk after the image data. Cancellation is polled per row, also on every row of every Adam7 pass (status Cancelled,
/// not an exception). Stops after the first non-Ok pushRow; the caller calls sink.finish()/release(). Throws
/// InvalidArgument when `sink` does not match.
DecodeResult decodePng(const std::filesystem::path& path, Resampler& sink);

/// Encodes `img` as an 8-bit, non-interlaced PNG, zlib level 6, keeping the channel layout. The only chunks are
/// IHDR, IDAT, IEND and, when `icc` is not empty, iCCP. A profile libpng rejects is dropped (iccDropped).
EncodeResult encodePng(const Image& img, std::span<const uint8_t> icc);

} // namespace transcode
