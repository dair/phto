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

/// Longer side of `e`.
constexpr uint32_t longEdge(Extent e) noexcept {
  return e.width > e.height ? e.width : e.height;
}

/// True when width/height of `a` is within 1 % of width/height of `b` (relative to `b`), by exact integer arithmetic.
/// False when any dimension is zero. Used by the HEIC thumbnail and NEF preview selection.
bool aspectWithinOnePercent(Extent a, Extent b) noexcept;

} // namespace transcode
