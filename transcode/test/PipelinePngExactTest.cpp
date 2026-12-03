// Plan 0023 §3, §4.1, §4.3, decision 4: PNG keeps its channel layout, 16-bit and palette sources become 8-bit, and
// RGBA is composited on white for JPEG output while PNG output keeps the alpha channel. A source below the preset edge
// is not resampled, so PNG -> PNG at that size is pixel-exact against the independently computed 8-bit expectation.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <cmath>
#include <cstdlib>

#include "PipelineChecks.h"
#include "PixelFixtures.h"

using namespace pipe_test;

namespace {

constexpr Pst PRESETS[] = {Pst::Thumb, Pst::Preview, Pst::Full};

struct Variant {
  int colorType;
  int bitDepth;
  bool trns;
  bool adam7;
};

std::string describeVariant(const Variant& v) {
  return "colour type " + std::to_string(v.colorType) + " depth " + std::to_string(v.bitDepth) +
         (v.trns ? " +tRNS" : "") + (v.adam7 ? " Adam7" : "");
}

// Four-quadrant RGBA with hidden colour under full transparency.
Img alphaQuadrants(int w, int h) {
  Img img;
  img.w = w;
  img.h = h;
  img.ch = 4;
  img.px.resize(static_cast<std::size_t>(w) * h * 4);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const int q = (y >= h / 2 ? 2 : 0) + (x >= w / 2 ? 1 : 0);
      const std::uint8_t px[4][4] = {{255, 0, 0, 0}, {0, 255, 0, 0}, {0, 0, 200, 128}, {40, 200, 40, 255}};
      for (int c = 0; c < 4; ++c) {
        img.at(x, y, c) = px[q][c];
      }
    }
  }
  return img;
}

} // namespace

class PipelinePngExactTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(PipelinePngExactTest);
  CPPUNIT_TEST(testEveryPngColourTypeAndDepthIsExactAtSourceSize);
  CPPUNIT_TEST(testSmallPngIsNotResampledForAnyPreset);
  CPPUNIT_TEST(testRgbaCompositesOnWhiteForJpeg);
  CPPUNIT_TEST(testRgbaKeepsAlphaForPng);
  CPPUNIT_TEST(testPaletteWithTransparencyKeepsAlphaForPng);
  CPPUNIT_TEST_SUITE_END();

  TempDir m_dir;

public:
  void testEveryPngColourTypeAndDepthIsExactAtSourceSize() {
    std::vector<Variant> variants;
    for (const int d : {1, 2, 4, 8, 16}) {
      variants.push_back({rawcodec::PNG_GRAY, d, false, false});
      variants.push_back({rawcodec::PNG_GRAY, d, true, false});
    }
    for (const int d : {1, 2, 4, 8}) {
      variants.push_back({rawcodec::PNG_PALETTE, d, false, false});
      variants.push_back({rawcodec::PNG_PALETTE, d, true, false});
    }
    for (const int d : {8, 16}) {
      variants.push_back({rawcodec::PNG_RGB, d, false, false});
      variants.push_back({rawcodec::PNG_RGB, d, true, false});
      variants.push_back({rawcodec::PNG_GRAY_ALPHA, d, false, false});
      variants.push_back({rawcodec::PNG_RGBA, d, false, false});
      variants.push_back({rawcodec::PNG_RGBA, d, false, true});
    }
    variants.push_back({rawcodec::PNG_RGB, 8, false, true});
    variants.push_back({rawcodec::PNG_PALETTE, 4, true, true});
    int n = 0;
    for (const Variant& v : variants) {
      const rawcodec::PngSpec spec = rawcodec::makePngSpec(v.colorType, v.bitDepth, 37, 29, v.adam7, v.trns);
      const Img expected = rawcodec::expectedPng(spec);
      const std::string path = m_dir.write("v" + std::to_string(n++) + ".png", rawcodec::writePng(spec));
      const RunOut r = render(path, Src::Png, Pst::Full, Fmt::Png);
      const std::string what = describeVariant(v);
      CPPUNIT_ASSERT_MESSAGE(what + ": " + describe(r), r.ok());
      CPPUNIT_ASSERT_EQUAL_MESSAGE(what + ": width", static_cast<long>(expected.w), r.w);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(what + ": height", static_cast<long>(expected.h), r.h);
      rawcodec::PngInfo info;
      CPPUNIT_ASSERT_MESSAGE(what + ": readable", rawcodec::inspectPng(r.bytes, info));
      CPPUNIT_ASSERT_EQUAL_MESSAGE(what + ": bit depth", 8, info.bitDepth);
      const Img got = rawcodec::decodePngRaw(r.bytes);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(what + ": channel layout", expected.ch, got.ch);
      CPPUNIT_ASSERT_MESSAGE(what + ": pixels " + pixel_test::describeDiff(expected, got), expected == got);
      const RunOut asJpeg = render(path, Src::Png, Pst::Full, Fmt::Jpeg);
      CPPUNIT_ASSERT_MESSAGE(what + " -> jpeg: " + describe(asJpeg), asJpeg.ok() && asJpeg.w == expected.w);
    }
  }

  void testSmallPngIsNotResampledForAnyPreset() {
    const Img img = codec_test::quadrants(301, 203, 4);
    const std::string path = m_dir.write("small.png", rawcodec::writePng(codec_test::pngSpecFromImg(img)));
    for (const Pst preset : PRESETS) {
      const RunOut r = render(path, Src::Png, preset, Fmt::Png);
      CPPUNIT_ASSERT_MESSAGE(describe(r), r.ok());
      CPPUNIT_ASSERT_MESSAGE(std::string(pstName(preset)) + ": lossless copy", rawcodec::decodePngRaw(r.bytes) == img);
    }
  }

  void testRgbaCompositesOnWhiteForJpeg() {
    const std::string path =
      m_dir.write("alpha.png", rawcodec::writePng(codec_test::pngSpecFromImg(alphaQuadrants(1000, 700))));
    for (const Pst preset : PRESETS) {
      const RunOut r = render(path, Src::Png, preset, Fmt::Jpeg);
      CPPUNIT_ASSERT_MESSAGE(describe(r), r.ok());
      const Img img = decodeOutput(r.bytes, Fmt::Jpeg);
      CPPUNIT_ASSERT_EQUAL(3, img.ch);
      const double want[4][3] = {{255, 255, 255}, {255, 255, 255}, {127, 127, 227}, {40, 200, 40}};
      for (int q = 0; q < 4; ++q) {
        const auto m = quadrantMean(img, q);
        for (int c = 0; c < 3; ++c) {
          CPPUNIT_ASSERT_MESSAGE(
            std::string(pstName(preset)) + " quadrant " + std::to_string(q) + " channel " + std::to_string(c) +
              " composite on white: got " + std::to_string(m[static_cast<std::size_t>(c)]) + " want " +
              std::to_string(want[q][c]),
            std::abs(m[static_cast<std::size_t>(c)] - want[q][c]) <= 14
          );
        }
      }
    }
  }

  void testRgbaKeepsAlphaForPng() {
    const std::string path =
      m_dir.write("alpha2.png", rawcodec::writePng(codec_test::pngSpecFromImg(alphaQuadrants(1000, 700))));
    for (const Pst preset : PRESETS) {
      const RunOut r = render(path, Src::Png, preset, Fmt::Png);
      CPPUNIT_ASSERT_MESSAGE(describe(r), r.ok());
      const Img img = decodeOutput(r.bytes, Fmt::Png);
      CPPUNIT_ASSERT_EQUAL(4, img.ch);
      const int alpha[4] = {0, 0, 128, 255};
      for (int q = 0; q < 4; ++q) {
        int x = 0;
        int y = 0;
        codec_test::quadrantCentre(img.w, img.h, q, x, y);
        CPPUNIT_ASSERT_MESSAGE(
          std::string(pstName(preset)) + " quadrant " + std::to_string(q) + " alpha " + std::to_string(img.at(x, y, 3)),
          std::abs(img.at(x, y, 3) - alpha[q]) <= 3
        );
      }
      // Straight colour of the half-transparent and opaque quadrants survives (premultiplied filtering, then
      // un-premultiplied).
      int x = 0;
      int y = 0;
      codec_test::quadrantCentre(img.w, img.h, 2, x, y);
      CPPUNIT_ASSERT_MESSAGE("BL colour", std::abs(img.at(x, y, 2) - 200) <= 6 && img.at(x, y, 0) <= 6);
      codec_test::quadrantCentre(img.w, img.h, 3, x, y);
      CPPUNIT_ASSERT_MESSAGE("BR colour", std::abs(img.at(x, y, 1) - 200) <= 6 && std::abs(img.at(x, y, 0) - 40) <= 6);
    }
  }

  void testPaletteWithTransparencyKeepsAlphaForPng() {
    const rawcodec::PngSpec spec = rawcodec::makePngSpec(rawcodec::PNG_PALETTE, 8, 600, 400, false, true);
    const std::string path = m_dir.write("pal.png", rawcodec::writePng(spec));
    const RunOut r = render(path, Src::Png, Pst::Thumb, Fmt::Png);
    CPPUNIT_ASSERT_MESSAGE(describe(r), r.ok());
    rawcodec::PngInfo info;
    CPPUNIT_ASSERT(rawcodec::inspectPng(r.bytes, info));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("palette + tRNS is delivered as RGBA", rawcodec::PNG_RGBA, info.colorType);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(PipelinePngExactTest);
