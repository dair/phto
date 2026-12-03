#pragma once

#include <cstddef>
#include <filesystem>
#include <span>

#include "Image.h"
#include "Resampler.h"
#include "types/DecodeResult.h"
#include "types/EncodeResult.h"
#include "types/Extent.h"
#include "types/JpegScale.h"
#include "types/Preset.h"
#include "types/ProbeResult.h"

namespace transcode {

/// JPEG codec (plan 0023 §3, §4.1, §4.3-§4.5); the only translation unit that includes libjpeg. Every function
/// throws CodecException on library errors; libjpeg's data-integrity warnings (e.g. a truncated file) are errors,
/// as in the ingest validator.

/// Reads the header only: size, layout (Gray, or Rgb for colour and CMYK), progressive flag, orientation from
/// the first APP1 "Exif\0\0" segment, and the ICC profile (dropped for CMYK/YCCK). Allocates no pixel buffers.
ProbeResult probeJpeg(const std::filesystem::path& path);

/// Same for JPEG bytes in memory (jpeg_mem_src, no copy: `bytes` must outlive the call). Used for NEF previews.
ProbeResult probeJpeg(std::span<const uint8_t> bytes);

/// The smallest scale_num/8 (1..8) whose scaled size, ceil(dim * num / 8), is >= `dst` in BOTH dimensions;
/// 8 when none is (dst larger than src). Pure; decodeJpeg verifies the size against jpeg_calc_output_dimensions.
JpegScale chooseJpegScale(Extent src, Extent dst) noexcept;

/// Peak bytes of a decode + resample + encode job for `probe` -> `target` (initial §8.1 figures, calibrated in
/// plan step 5): scaled streaming rows, the box/Lanczos stages, the progressive coefficient buffer
/// (2 B per source pixel and component), the output image and the encode buffer. Saturates at SIZE_MAX.
size_t estimateJpegMemory(const ProbeResult& probe, Extent target);

/// Decodes `path` at scale `scaleNum`/8 and pushes the rows into `sink`, which the caller built for the scaled
/// size (chooseJpegScale) and probe.format. Gray stays gray; CMYK/YCCK become Rgb (Adobe-inverted samples
/// handled). Cancellation is polled per row and, through a libjpeg progress hook, while a progressive file is
/// read; the result then has status Cancelled (not an exception). Stops after the first non-Ok pushRow; the caller
/// calls sink.finish()/release(). Throws InvalidArgument when `sink` does not match the library's output size/layout.
DecodeResult decodeJpeg(const std::filesystem::path& path, uint8_t scaleNum, Resampler& sink);

/// Same for JPEG bytes in memory; `bytes` must outlive the call. Shares every code path with the file variant.
DecodeResult decodeJpeg(std::span<const uint8_t> bytes, uint8_t scaleNum, Resampler& sink);

/// Encodes `img` (Gray, Rgb or Rgba; RGBA is composited on white) as JFIF with 4:2:0 subsampling:
/// Thumb q80 baseline optimized, Preview q85 progressive, Full q90 baseline. Only APP0 and, when `icc` is not
/// empty, ICC APP2 chunks are written. A profile too large for APP2 chunks is dropped (iccDropped).
EncodeResult encodeJpeg(const Image& img, Preset preset, std::span<const uint8_t> icc);

} // namespace transcode
