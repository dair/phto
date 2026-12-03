#include "PipelineFixtures.h"

#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <stdexcept>

#include "TiffFixtures.h"

namespace pipe_test {

namespace fs = std::filesystem;

TempDir::TempDir() {
  std::string tmpl = (fs::temp_directory_path() / "pipe_test_XXXXXX").string();
  if (mkdtemp(tmpl.data()) == nullptr) {
    throw std::runtime_error("mkdtemp failed");
  }
  m_dir = tmpl;
}

TempDir::~TempDir() {
  std::error_code ec;
  fs::remove_all(m_dir, ec);
}

std::string TempDir::write(const std::string& name, const Bytes& bytes) const {
  const std::string path = m_dir + "/" + name;
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  if (!out) {
    throw std::runtime_error("cannot write " + path);
  }
  return path;
}

const std::string& TempDir::dir() const {
  return m_dir;
}

Bytes jpegQuadrants(int w, int h, int ch, int orientation, bool progressive) {
  rawcodec::JpegOpts o;
  o.quality = 95;
  o.progressive = progressive;
  o.space = ch == 1 ? rawcodec::JpegSpace::Gray : rawcodec::JpegSpace::Rgb;
  if (orientation != 1) {
    o.markers.push_back(rawcodec::exifMarker(pixel_test::simpleTiff(false, static_cast<std::uint16_t>(orientation))));
  }
  return rawcodec::writeJpeg(codec_test::quadrants(w, h, ch), o);
}

Bytes jpegCmykQuadrants(int w, int h) {
  const Img rgb = codec_test::quadrants(w, h, 3);
  Img cmyk;
  cmyk.w = w;
  cmyk.h = h;
  cmyk.ch = 4;
  cmyk.px.resize(static_cast<std::size_t>(w) * h * 4);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      for (int c = 0; c < 3; ++c) {
        cmyk.at(x, y, c) = rgb.at(x, y, c); // Adobe stores 255 - ink: RGB-like values mean "no black"
      }
      cmyk.at(x, y, 3) = 255;
    }
  }
  rawcodec::JpegOpts o;
  o.quality = 95;
  o.space = rawcodec::JpegSpace::Cmyk;
  o.adobeMarker = true;
  return rawcodec::writeJpeg(cmyk, o);
}

Bytes pngQuadrants(int w, int h, int ch, int orientation, bool adam7) {
  rawcodec::PngSpec s = codec_test::pngSpecFromImg(codec_test::quadrants(w, h, ch), adam7);
  if (orientation != 1) {
    s.exifTiff = pixel_test::simpleTiff(false, static_cast<std::uint16_t>(orientation));
  }
  return rawcodec::writePng(s);
}

Bytes png16Quadrants(int w, int h) {
  const Img q = codec_test::quadrants(w, h, 3);
  rawcodec::PngSpec s;
  s.w = w;
  s.h = h;
  s.colorType = rawcodec::PNG_RGB;
  s.bitDepth = 16;
  s.samples.reserve(q.px.size());
  for (const std::uint8_t v : q.px) {
    s.samples.push_back(static_cast<std::uint16_t>(v * 257));
  }
  return rawcodec::writePng(s);
}

Bytes pngGrayAlphaQuadrants(int w, int h) {
  const Img q = codec_test::quadrants(w, h, 1);
  rawcodec::PngSpec s;
  s.w = w;
  s.h = h;
  s.colorType = rawcodec::PNG_GRAY_ALPHA;
  s.bitDepth = 8;
  for (const std::uint8_t v : q.px) {
    s.samples.push_back(v);
    s.samples.push_back(255);
  }
  return rawcodec::writePng(s);
}

Bytes heicQuadrants(int w, int h, const std::vector<std::pair<int, int>>& thumbs, int orientation) {
  heic_test::HeicSpec s;
  s.w = w;
  s.h = h;
  s.thumbs = thumbs;
  s.orientation = orientation;
  return heic_test::buildHeic(s);
}

Bytes patchJpegDims(Bytes jpeg, int w, int h) {
  std::size_t pos = 2; // after SOI
  while (pos + 4 <= jpeg.size() && jpeg[pos] == 0xFF) {
    const int marker = jpeg[pos + 1];
    const std::size_t len = (static_cast<std::size_t>(jpeg[pos + 2]) << 8) | jpeg[pos + 3];
    if (marker == 0xC0 || marker == 0xC1 || marker == 0xC2) {
      jpeg[pos + 5] = static_cast<std::uint8_t>(h >> 8);
      jpeg[pos + 6] = static_cast<std::uint8_t>(h);
      jpeg[pos + 7] = static_cast<std::uint8_t>(w >> 8);
      jpeg[pos + 8] = static_cast<std::uint8_t>(w);
      return jpeg;
    }
    pos += 2 + len;
  }
  throw std::runtime_error("no SOF marker");
}

std::pair<long, long> refTarget(long w, long h, long edge) {
  if (edge == 0 || std::max(w, h) <= edge) {
    return {w, h};
  }
  const auto scaled = [edge](long shortSide, long longSide) {
    return std::max(1L, (shortSide * edge * 2 + longSide) / (2 * longSide));
  };
  return w >= h ? std::pair{edge, scaled(h, w)} : std::pair{scaled(w, h), edge};
}

std::pair<long, long> orientedSize(long w, long h, int orientation) {
  return orientation >= 5 ? std::pair{h, w} : std::pair{w, h};
}

Bytes rgbIcc(std::size_t size) {
  return rawcodec::makeIccProfile(size, false);
}

Bytes grayIcc(std::size_t size) {
  return rawcodec::makeIccProfile(size, true);
}

Img decodeOutput(const Bytes& bytes, Fmt fmt) {
  return fmt == Fmt::Jpeg ? rawcodec::decodeJpegRaw(bytes, 8) : rawcodec::decodePngRaw(bytes);
}

std::array<double, 3> quadrantMean(const Img& img, int quadrant, int radius) {
  int x = 0;
  int y = 0;
  codec_test::quadrantCentre(img.w, img.h, quadrant, x, y);
  return codec_test::blockMean(img, x, y, radius);
}

int patternChannels(int srcChannels) {
  return srcChannels == 1 ? 1 : 3;
}

} // namespace pipe_test
