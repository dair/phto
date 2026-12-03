#include "Geometry.h"

#include <algorithm>

namespace transcode {

Extent targetSize(uint32_t w, uint32_t h, uint32_t longEdge) noexcept {
  if (w == 0 || h == 0 || longEdge == 0) {
    return {};
  }
  const uint32_t longSide = std::max(w, h);
  if (longSide <= longEdge) {
    return {w, h};
  }
  const uint64_t num = uint64_t{std::min(w, h)} * longEdge;
  uint64_t q = num / longSide;
  if (2 * (num % longSide) >= longSide) { // remainder < 2^32, so no overflow; tie rounds up
    ++q;
  }
  const auto shortSide = static_cast<uint32_t>(std::max<uint64_t>(q, 1));
  return w >= h ? Extent{longEdge, shortSide} : Extent{shortSide, longEdge};
}

uint32_t boxFactor(uint32_t srcW, uint32_t srcH, uint32_t dstW, uint32_t dstH) noexcept {
  if (srcW == 0 || srcH == 0 || dstW == 0 || dstH == 0) {
    return 1;
  }
  const uint64_t k = std::min(srcW / (2 * uint64_t{dstW}), srcH / (2 * uint64_t{dstH}));
  return static_cast<uint32_t>(std::max<uint64_t>(k, 1));
}

bool aspectWithinOnePercent(Extent a, Extent b) noexcept {
  if (a.width == 0 || a.height == 0 || b.width == 0 || b.height == 0) {
    return false;
  }
  const uint64_t lhs = uint64_t{a.width} * b.height; // a.w/a.h vs b.w/b.h, cross-multiplied
  const uint64_t rhs = uint64_t{b.width} * a.height;
  const uint64_t diff = lhs > rhs ? lhs - rhs : rhs - lhs;
  return diff <= rhs / 100; // diff * 100 <= rhs for integers, without overflow
}

} // namespace transcode
