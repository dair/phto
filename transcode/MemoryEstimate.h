#pragma once

#include <cstddef>

#include "types/Extent.h"
#include "types/PixelFormat.h"

namespace transcode {

/// Saturating arithmetic for estimates: overflow yields SIZE_MAX so the caller's budget check rejects it.
size_t satMul(size_t a, size_t b) noexcept;
size_t satAdd(size_t a, size_t b) noexcept;

/// Fixed allowance for codec library structures and allocator slack, per job.
constexpr size_t CODEC_OVERHEAD_BYTES = size_t{2} * 1024 * 1024;

/// Bytes the Resampler holds for `src` -> `dst` (box accumulators and rows, the Lanczos row ring, the output image).
size_t resamplerBytes(Extent src, Extent dst, PixelFormat format) noexcept;

/// Everything a job holds after resampling: the orientation copy and the encode buffer (bounded by the raw size).
size_t finishBytes(Extent dst, PixelFormat format) noexcept;

} // namespace transcode
