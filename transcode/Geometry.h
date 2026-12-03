#pragma once

#include <cstdint>

#include "types/Extent.h"

namespace transcode {

/// Output size for a preset long edge (plan 0023 §3, §4.2). Never upscales: when max(w, h) <= longEdge the
/// result is {w, h}. Otherwise the long side becomes exactly longEdge and the short side
/// max(1, round(short * longEdge / long)), ties rounding half up. Any zero argument yields {0, 0}.
Extent targetSize(uint32_t w, uint32_t h, uint32_t longEdge) noexcept;

/// Uniform integer box factor of the Resampler's first stage:
/// max(1, floor(min(srcW / (2 * dstW), srcH / (2 * dstH)))). Any zero argument yields 1.
uint32_t boxFactor(uint32_t srcW, uint32_t srcH, uint32_t dstW, uint32_t dstH) noexcept;

} // namespace transcode
