#include <algorithm>
#include <cstring>

#include "RawPng.h"

namespace rawcodec {

namespace {

void putBe32(std::uint8_t* p, std::uint32_t v) {
  p[0] = static_cast<std::uint8_t>(v >> 24);
  p[1] = static_cast<std::uint8_t>(v >> 16);
  p[2] = static_cast<std::uint8_t>(v >> 8);
  p[3] = static_cast<std::uint8_t>(v);
}

std::uint8_t scaleLow(std::uint16_t v, int bitDepth) {
  if (bitDepth == 16) {
    return scale16(v);
  }
  if (bitDepth == 8) {
    return static_cast<std::uint8_t>(v);
  }
  return static_cast<std::uint8_t>(v * 255 / ((1 << bitDepth) - 1));
}

} // namespace

int PngSpec::samplesPerPixel() const {
  switch (colorType) {
    case PNG_RGB:
      return 3;
    case PNG_GRAY_ALPHA:
      return 2;
    case PNG_RGBA:
      return 4;
    default:
      return 1;
  }
}

std::uint8_t scale16(std::uint16_t v) {
  return static_cast<std::uint8_t>((static_cast<unsigned>(v) * 255u + 32895u) >> 16);
}

PngSpec makePngSpec(int colorType, int bitDepth, int w, int h, bool adam7, bool withTrns) {
  PngSpec s;
  s.w = w;
  s.h = h;
  s.colorType = colorType;
  s.bitDepth = bitDepth;
  s.adam7 = adam7;
  const unsigned maxSample = (1u << bitDepth) - 1u;
  std::size_t paletteSize = 0;
  if (colorType == PNG_PALETTE) {
    paletteSize = std::min<std::size_t>(256, maxSample + 1u);
    for (std::size_t i = 0; i < paletteSize; ++i) {
      s.palette.push_back(
        {static_cast<std::uint8_t>(i * 37 + 11),
         static_cast<std::uint8_t>(255 - i * 29),
         static_cast<std::uint8_t>(i * 13 + 200)}
      );
    }
    if (withTrns) {
      const std::uint8_t pattern[] = {0, 128, 255, 40};
      for (std::size_t i = 0; i < std::min<std::size_t>(paletteSize - 1, 6); ++i) {
        s.trnsAlpha.push_back(pattern[i % 4]);
      }
    }
  }
  std::uint32_t seed = 12345u + static_cast<std::uint32_t>(colorType * 100 + bitDepth);
  const std::size_t n = static_cast<std::size_t>(w) * h * s.samplesPerPixel();
  for (std::size_t i = 0; i < n; ++i) {
    seed = seed * 1664525u + 1013904223u;
    const unsigned r = (seed >> 8) & 0xFFFFu;
    unsigned v = colorType == PNG_PALETTE ? r % static_cast<unsigned>(paletteSize) : r & maxSample;
    s.samples.push_back(static_cast<std::uint16_t>(v));
  }
  const unsigned top = colorType == PNG_PALETTE ? static_cast<unsigned>(paletteSize) - 1u : maxSample;
  if (!s.samples.empty()) {
    s.samples[0] = 0;
  }
  if (s.samples.size() > 1 && s.samplesPerPixel() == 1) {
    s.samples[1] = static_cast<std::uint16_t>(top);
  }
  if (s.samplesPerPixel() == 3 && s.samples.size() >= 6) {
    s.samples[3] = static_cast<std::uint16_t>(top); // second pixel differs from the first (all zero) in every channel
    s.samples[4] = static_cast<std::uint16_t>(top);
    s.samples[5] = static_cast<std::uint16_t>(top);
  }
  if (s.samplesPerPixel() == 3 && s.samples.size() >= 3) {
    s.samples[0] = s.samples[1] = s.samples[2] = 0;
  }
  if ((colorType == PNG_GRAY || colorType == PNG_RGB) && withTrns) {
    s.colorKey = true;
    for (int c = 0; c < s.samplesPerPixel(); ++c) {
      s.key[static_cast<std::size_t>(c)] = s.samples[static_cast<std::size_t>(c)]; // first pixel
    }
  }
  return s;
}

Img expectedPng(const PngSpec& s) {
  const bool trns = s.colorType == PNG_PALETTE ? !s.trnsAlpha.empty() : s.colorKey;
  Img img;
  img.w = s.w;
  img.h = s.h;
  switch (s.colorType) {
    case PNG_GRAY:
      img.ch = s.colorKey ? 4 : 1;
      break;
    case PNG_RGB:
      img.ch = s.colorKey ? 4 : 3;
      break;
    case PNG_PALETTE:
      img.ch = trns ? 4 : 3;
      break;
    default:
      img.ch = 4;
      break;
  }
  img.px.assign(static_cast<std::size_t>(s.w) * s.h * img.ch, 0);
  const int spp = s.samplesPerPixel();
  for (int i = 0; i < s.w * s.h; ++i) {
    const std::uint16_t* v = &s.samples[static_cast<std::size_t>(i) * spp];
    std::uint8_t* o = &img.px[static_cast<std::size_t>(i) * img.ch];
    switch (s.colorType) {
      case PNG_GRAY:
        o[0] = scaleLow(v[0], s.bitDepth);
        if (s.colorKey) {
          o[1] = o[2] = o[0];
          o[3] = v[0] == s.key[0] ? 0 : 255;
        }
        break;
      case PNG_GRAY_ALPHA:
        o[0] = o[1] = o[2] = scaleLow(v[0], s.bitDepth);
        o[3] = scaleLow(v[1], s.bitDepth);
        break;
      case PNG_RGB:
      case PNG_RGBA:
        for (int c = 0; c < spp; ++c) {
          o[c] = scaleLow(v[c], s.bitDepth);
        }
        if (s.colorType == PNG_RGB && s.colorKey) {
          o[3] = (v[0] == s.key[0] && v[1] == s.key[1] && v[2] == s.key[2]) ? 0 : 255;
        }
        break;
      default: {
        const auto& e = s.palette[v[0]];
        o[0] = e[0];
        o[1] = e[1];
        o[2] = e[2];
        if (trns) {
          o[3] = v[0] < s.trnsAlpha.size() ? s.trnsAlpha[v[0]] : 255;
        }
        break;
      }
    }
  }
  return img;
}

Bytes makeIccProfile(std::size_t size, bool gray) {
  Bytes p(size, 0);
  putBe32(&p[0], static_cast<std::uint32_t>(size));
  putBe32(&p[8], 0x02100000u);
  std::memcpy(&p[12], "mntr", 4);
  std::memcpy(&p[16], gray ? "GRAY" : "RGB ", 4);
  std::memcpy(&p[20], "XYZ ", 4);
  std::memcpy(&p[36], "acsp", 4);
  putBe32(&p[68], 0x0000F6D6u);
  putBe32(&p[72], 0x00010000u);
  putBe32(&p[76], 0x0000D32Du);
  // One 'desc' tag with non-trivial data: libpng's read side rejects a profile with an empty tag table ("too short").
  putBe32(&p[128], 1);
  std::memcpy(&p[132], "desc", 4);
  putBe32(&p[136], 144);
  putBe32(&p[140], static_cast<std::uint32_t>(size - 144));
  for (std::size_t i = 144; i < size; ++i) {
    p[i] = static_cast<std::uint8_t>(i * 7 + 1);
  }
  return p;
}

} // namespace rawcodec
