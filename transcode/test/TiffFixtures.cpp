#include "TiffFixtures.h"

#include <algorithm>

namespace pixel_test {

namespace {

void put16(Bytes& out, bool be, std::uint16_t v) {
  if (be) {
    out.push_back(static_cast<std::uint8_t>(v >> 8));
    out.push_back(static_cast<std::uint8_t>(v & 0xFF));
  } else {
    out.push_back(static_cast<std::uint8_t>(v & 0xFF));
    out.push_back(static_cast<std::uint8_t>(v >> 8));
  }
}

void put32(Bytes& out, bool be, std::uint32_t v) {
  if (be) {
    put16(out, true, static_cast<std::uint16_t>(v >> 16));
    put16(out, true, static_cast<std::uint16_t>(v & 0xFFFF));
  } else {
    put16(out, false, static_cast<std::uint16_t>(v & 0xFFFF));
    put16(out, false, static_cast<std::uint16_t>(v >> 16));
  }
}

} // namespace

std::array<std::uint8_t, 4> inlineShort(bool bigEndian, std::uint16_t v) {
  Bytes b;
  put16(b, bigEndian, v);
  return {b[0], b[1], 0, 0};
}

std::array<std::uint8_t, 4> inlineLong(bool bigEndian, std::uint32_t v) {
  Bytes b;
  put32(b, bigEndian, v);
  return {b[0], b[1], b[2], b[3]};
}

IfdEntry orientationEntry(bool bigEndian, std::uint16_t value) {
  return IfdEntry{0x0112, 3, 1, inlineShort(bigEndian, value)};
}

IfdEntry otherEntry(bool bigEndian, std::uint16_t tag, std::uint16_t type, std::uint32_t count, std::uint32_t value) {
  return IfdEntry{tag, type, count, inlineLong(bigEndian, value)};
}

Bytes buildTiff(const TiffSpec& spec) {
  const bool be = spec.bigEndian;
  Bytes out;
  if (be) {
    out = {'M', 'M', 0, 0x2A};
  } else {
    out = {'I', 'I', 0x2A, 0};
  }
  put32(out, be, spec.ifdOffset);
  if (out.size() < spec.ifdOffset) {
    out.resize(spec.ifdOffset, 0);
  }
  const auto count = spec.declaredCount >= 0 ? static_cast<std::uint16_t>(spec.declaredCount)
                                             : static_cast<std::uint16_t>(spec.entries.size());
  put16(out, be, count);
  for (const IfdEntry& e : spec.entries) {
    put16(out, be, e.tag);
    put16(out, be, e.type);
    put32(out, be, e.count);
    out.insert(out.end(), e.raw.begin(), e.raw.end());
  }
  if (spec.writeNextIfd) {
    put32(out, be, spec.nextIfd);
  }
  if (out.size() < spec.padTo) {
    out.resize(spec.padTo, 0);
  }
  return out;
}

Bytes appendIfd(Bytes first, const TiffSpec& second) {
  const Bytes built = buildTiff(second);
  first.resize(second.ifdOffset, 0);
  first.insert(first.end(), built.begin() + second.ifdOffset, built.end());
  return first;
}

Bytes simpleTiff(bool bigEndian, std::uint16_t orientation) {
  TiffSpec spec;
  spec.bigEndian = bigEndian;
  spec.entries = {orientationEntry(bigEndian, orientation)};
  return buildTiff(spec);
}

Bytes withExifPrefix(const Bytes& tiff) {
  Bytes out = {'E', 'x', 'i', 'f', 0, 0};
  out.insert(out.end(), tiff.begin(), tiff.end());
  return out;
}

} // namespace pixel_test
