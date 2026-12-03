#include "CodecFixtures.h"

#include <malloc.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace codec_test {

namespace {

constexpr std::array<std::array<std::uint8_t, 3>, 4> QUAD_RGB = {
  {{200, 40, 40}, {40, 200, 40}, {40, 40, 200}, {220, 220, 60}}
};
constexpr std::array<std::uint8_t, 4> QUAD_GRAY = {40, 100, 160, 220};

} // namespace

std::array<std::uint8_t, 4> quadrantColour(int quadrant, int ch) {
  if (ch == 1) {
    return {QUAD_GRAY[quadrant], 0, 0, 0};
  }
  const auto& c = QUAD_RGB[quadrant];
  return {c[0], c[1], c[2], 255};
}

Img quadrants(int w, int h, int ch) {
  Img img;
  img.w = w;
  img.h = h;
  img.ch = ch;
  img.px.assign(static_cast<std::size_t>(w) * h * ch, 255);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const int q = (y >= h / 2 ? 2 : 0) + (x >= w / 2 ? 1 : 0);
      const auto c = quadrantColour(q, ch);
      for (int k = 0; k < ch && k < 3; ++k) {
        img.at(x, y, k) = c[static_cast<std::size_t>(ch == 1 ? 0 : k)];
      }
    }
  }
  return img;
}

void quadrantCentre(int w, int h, int quadrant, int& x, int& y) {
  x = (quadrant % 2 == 0) ? w / 4 : w * 3 / 4;
  y = (quadrant / 2 == 0) ? h / 4 : h * 3 / 4;
}

Bytes flatJpeg(int w, int h, const rawcodec::JpegOpts& opts) {
  const std::size_t ch = opts.space == rawcodec::JpegSpace::Gray ? 1 : (opts.space == rawcodec::JpegSpace::Rgb ? 3 : 4);
  return rawcodec::writeJpeg(
    w, h, [ch, w](int, std::uint8_t* row) { std::memset(row, 128, static_cast<std::size_t>(w) * ch); }, opts
  );
}

Bytes readFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    throw std::runtime_error("cannot read " + path);
  }
  return Bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

Bytes committedJpeg() {
  return readFile(TRANSCODE_TEST_JPEG);
}

Bytes committedPng() {
  return readFile(TRANSCODE_TEST_PNG);
}

double meanAbsDiff(const Img& a, const Img& b) {
  if (a.w != b.w || a.h != b.h || a.ch != b.ch || a.px.empty()) {
    return 1e9;
  }
  double sum = 0;
  for (std::size_t i = 0; i < a.px.size(); ++i) {
    sum += std::abs(static_cast<int>(a.px[i]) - static_cast<int>(b.px[i]));
  }
  return sum / static_cast<double>(a.px.size());
}

std::array<double, 3> blockMean(const Img& img, int cx, int cy, int r) {
  std::array<double, 3> sum{0, 0, 0};
  int n = 0;
  const int colour = img.ch == 4 ? 3 : img.ch;
  for (int y = std::max(0, cy - r); y <= std::min(img.h - 1, cy + r); ++y) {
    for (int x = std::max(0, cx - r); x <= std::min(img.w - 1, cx + r); ++x) {
      for (int c = 0; c < colour; ++c) {
        sum[static_cast<std::size_t>(c)] += img.at(x, y, c);
      }
      ++n;
    }
  }
  for (double& s : sum) {
    s /= std::max(1, n);
  }
  return sum;
}

rawcodec::PngSpec pngSpecFromImg(const Img& img, bool adam7) {
  rawcodec::PngSpec s;
  s.w = img.w;
  s.h = img.h;
  s.colorType = img.ch == 1 ? rawcodec::PNG_GRAY : (img.ch == 3 ? rawcodec::PNG_RGB : rawcodec::PNG_RGBA);
  s.bitDepth = 8;
  s.adam7 = adam7;
  s.samples.assign(img.px.begin(), img.px.end());
  return s;
}

std::size_t openFdCount() {
  std::size_t n = 0;
  for (const auto& e : std::filesystem::directory_iterator("/proc/self/fd")) {
    (void)e;
    ++n;
  }
  return n;
}

std::size_t heapInUse() {
  const struct mallinfo2 mi = mallinfo2();
  return mi.uordblks + mi.hblkhd;
}

std::size_t jpegSosOffset(const Bytes& jpeg) {
  std::size_t p = 2;
  while (p + 4 <= jpeg.size()) {
    if (jpeg[p] != 0xFF) {
      break;
    }
    if (jpeg[p + 1] == 0xDA) {
      return p;
    }
    p += 2 + ((static_cast<std::size_t>(jpeg[p + 2]) << 8) | jpeg[p + 3]);
  }
  return jpeg.size();
}

Bytes truncated(const Bytes& data, std::size_t n) {
  return Bytes(data.begin(), data.begin() + static_cast<std::ptrdiff_t>(std::min(n, data.size())));
}

} // namespace codec_test
