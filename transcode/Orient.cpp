#include "Orient.h"

#include <cstddef>
#include <cstring>

namespace transcode {

namespace {

/// Copies every source pixel to dst + base + x * sx + y * sy (byte offsets).
template<size_t CH>
void scatter(const Image& src, Image& dst, ptrdiff_t base, ptrdiff_t sx, ptrdiff_t sy) {
  for (uint32_t y = 0; y < src.height(); ++y) {
    const uint8_t* s = src.row(y);
    uint8_t* d = dst.data() + (base + static_cast<ptrdiff_t>(y) * sy);
    for (uint32_t x = 0; x < src.width(); ++x, s += CH, d += sx) {
      std::memcpy(d, s, CH);
    }
  }
}

template<size_t CH>
void transform(const Image& src, Image& dst, Orientation o) {
  const auto ch = static_cast<ptrdiff_t>(CH);
  const auto ds = static_cast<ptrdiff_t>(dst.stride());
  const ptrdiff_t lastX = static_cast<ptrdiff_t>(src.width() - 1);
  const ptrdiff_t lastY = static_cast<ptrdiff_t>(src.height() - 1);
  switch (o) {
    case Orientation::Normal:
      scatter<CH>(src, dst, 0, ch, ds);
      break;
    case Orientation::MirrorH:
      scatter<CH>(src, dst, lastX * ch, -ch, ds);
      break;
    case Orientation::Rotate180:
      scatter<CH>(src, dst, lastX * ch + lastY * ds, -ch, -ds);
      break;
    case Orientation::MirrorV:
      scatter<CH>(src, dst, lastY * ds, ch, -ds);
      break;
    case Orientation::Transpose:
      scatter<CH>(src, dst, 0, ds, ch);
      break;
    case Orientation::Rotate90Cw:
      scatter<CH>(src, dst, lastY * ch, ds, -ch);
      break;
    case Orientation::Transverse:
      scatter<CH>(src, dst, lastY * ch + lastX * ds, -ds, -ch);
      break;
    case Orientation::Rotate270Cw:
      scatter<CH>(src, dst, lastX * ds, -ds, ch);
      break;
  }
}

} // namespace

Image applyOrientation(Image img, Orientation o) {
  const auto v = static_cast<uint8_t>(o);
  if (img.empty() || v < 2 || v > 8) {
    return img;
  }
  const bool swap = swapsAxes(o);
  Image dst(swap ? img.height() : img.width(), swap ? img.width() : img.height(), img.format());
  switch (img.channels()) {
    case 1:
      transform<1>(img, dst, o);
      break;
    case 3:
      transform<3>(img, dst, o);
      break;
    default:
      transform<4>(img, dst, o);
      break;
  }
  return dst;
}

} // namespace transcode
