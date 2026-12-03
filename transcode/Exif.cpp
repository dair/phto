#include "Exif.h"

#include <algorithm>
#include <array>

namespace transcode {

namespace {

constexpr size_t HEADER_SIZE = 8;
constexpr size_t ENTRY_SIZE = 12;
constexpr uint16_t TAG_ORIENTATION = 0x0112;
constexpr uint16_t TYPE_SHORT = 3;
constexpr std::array<uint8_t, 6> EXIF_PREFIX{'E', 'x', 'i', 'f', 0, 0};

struct Reader {
  const uint8_t* p;
  bool little;

  uint16_t u16(size_t off) const noexcept {
    return little ? static_cast<uint16_t>(p[off] | p[off + 1] << 8) : static_cast<uint16_t>(p[off] << 8 | p[off + 1]);
  }

  uint32_t u32(size_t off) const noexcept {
    return little ? uint32_t{u16(off)} | uint32_t{u16(off + 2)} << 16 : uint32_t{u16(off)} << 16 | u16(off + 2);
  }
};

} // namespace

Orientation parseExifOrientation(std::span<const uint8_t> tiff) noexcept {
  const size_t size = std::min(tiff.size(), EXIF_MAX_BYTES);
  if (size < HEADER_SIZE) {
    return Orientation::Normal;
  }
  const uint8_t* d = tiff.data();
  const bool little = d[0] == 'I' && d[1] == 'I';
  if (!little && !(d[0] == 'M' && d[1] == 'M')) {
    return Orientation::Normal;
  }
  const Reader r{d, little};
  if (r.u16(2) != 42) {
    return Orientation::Normal;
  }
  const size_t ifd = r.u32(4);
  if (ifd < HEADER_SIZE || ifd > size - 2) {
    return Orientation::Normal;
  }
  const size_t count = r.u16(ifd);
  const size_t first = ifd + 2;
  if (count == 0 || count > (size - first) / ENTRY_SIZE) {
    return Orientation::Normal;
  }
  for (size_t i = 0; i < count; ++i) {
    const size_t e = first + i * ENTRY_SIZE;
    if (r.u16(e) != TAG_ORIENTATION) {
      continue;
    }
    if (r.u16(e + 2) != TYPE_SHORT || r.u32(e + 4) != 1) {
      return Orientation::Normal;
    }
    const uint16_t v = r.u16(e + 8);
    return v >= 1 && v <= 8 ? static_cast<Orientation>(v) : Orientation::Normal;
  }
  return Orientation::Normal;
}

Orientation parseJpegExifOrientation(std::span<const uint8_t> app1) noexcept {
  if (app1.size() < EXIF_PREFIX.size() || !std::equal(EXIF_PREFIX.begin(), EXIF_PREFIX.end(), app1.begin())) {
    return Orientation::Normal;
  }
  return parseExifOrientation(app1.subspan(EXIF_PREFIX.size()));
}

} // namespace transcode
