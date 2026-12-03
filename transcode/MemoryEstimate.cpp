#include "MemoryEstimate.h"

#include <algorithm>
#include <limits>

#include "Geometry.h"

namespace transcode {

namespace {

constexpr size_t MAX_SIZE = std::numeric_limits<size_t>::max();
/// Lanczos-3 windows span about 6 box rows per unit of ratio, and the ratio stays below ~2 after the box stage.
constexpr size_t RING_ROWS = 16;

} // namespace

size_t satMul(size_t a, size_t b) noexcept {
  return (a != 0 && b > MAX_SIZE / a) ? MAX_SIZE : a * b;
}

size_t satAdd(size_t a, size_t b) noexcept {
  return b > MAX_SIZE - a ? MAX_SIZE : a + b;
}

size_t resamplerBytes(Extent src, Extent dst, PixelFormat format) noexcept {
  const size_t ch = channelCount(format);
  const size_t k = boxFactor(src.width, src.height, dst.width, dst.height);
  const size_t boxW = (size_t{src.width} + k - 1) / k;
  const size_t out = satMul(satMul(dst.width, dst.height), ch);
  // box sums (8 B) + float box row (4 B) per box column and channel; ring of float rows + one float output row
  const size_t box = satMul(satMul(boxW, ch), 12);
  const size_t ring = satMul(satMul(dst.width, ch), 4 * (RING_ROWS + 1));
  return satAdd(satAdd(out, box), ring);
}

size_t finishBytes(Extent dst, PixelFormat format) noexcept {
  return satMul(satMul(satMul(dst.width, dst.height), channelCount(format)), 2);
}

} // namespace transcode
