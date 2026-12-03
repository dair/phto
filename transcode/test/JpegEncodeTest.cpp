// Plan 0023 §3, §4.3, decision 5: JPEG encoder presets, sampling, gray input and white compositing. Every output is
// inspected with raw libjpeg and the independent marker scanner.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <cmath>
#include <string>

#include "CodecFixtures.h"
#include "CodecSupport.h"
#include "PixelFixtures.h"

using namespace codec_test;

namespace {

struct PresetCase {
  Preset preset;
  const char* name;
  int quality;
  bool progressive;
};

const PresetCase PRESETS[] = {
  {Preset::Thumb, "thumb", 80, false},
  {Preset::Preview, "preview", 85, true},
  {Preset::Full, "full", 90, false},
};

rawcodec::JpegInfo inspect(const Bytes& jpeg) {
  rawcodec::JpegInfo info;
  CPPUNIT_ASSERT_MESSAGE("output is not a readable JPEG", rawcodec::inspectJpeg(jpeg, info));
  return info;
}

Bytes mustEncode(const Img& img, Preset p, const Bytes& icc = {}) {
  const EncodeOut out = encodeJpeg(img, p, icc);
  CPPUNIT_ASSERT_MESSAGE("encode failed: " + out.failure.what, !out.failure.failed);
  return out.bytes;
}

} // namespace

class JpegEncodeTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(JpegEncodeTest);
  CPPUNIT_TEST(testPresetModeQualityAndSampling);
  CPPUNIT_TEST(testThumbUsesOptimizedHuffmanTables);
  CPPUNIT_TEST(testQualityOrdersFileSizes);
  CPPUNIT_TEST(testRoundTripDimensionsAndPixels);
  CPPUNIT_TEST(testGrayInputGivesOneComponent);
  CPPUNIT_TEST(testRgbaIsCompositedOnWhite);
  CPPUNIT_TEST(testOddAndDegenerateSizes);
  CPPUNIT_TEST(testEncodingIsDeterministic);
  CPPUNIT_TEST(testEncoderDoesNotRotate);
  CPPUNIT_TEST(testOutputIsAJfifFile);
  CPPUNIT_TEST_SUITE_END();

public:
  void testPresetModeQualityAndSampling() {
    const Img src = pixel_test::asymmetricScene(256, 192, 3);
    for (const PresetCase& pc : PRESETS) {
      const rawcodec::JpegInfo info = inspect(mustEncode(src, pc.preset));
      const std::string msg = pc.name;
      CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " width", 256, info.width);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " height", 192, info.height);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " components", 3, info.components);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " progressive", pc.progressive, info.progressive);
      unsigned want[64];
      rawcodec::expectedLumaQuant(pc.quality, want);
      for (int i = 0; i < 64; ++i) {
        CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " luma quant entry " + std::to_string(i), want[i], info.lumaQuant[i]);
      }
      CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " Y h", 2, info.sampling[0].first); // 4:2:0
      CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " Y v", 2, info.sampling[0].second);
      for (int c = 1; c < 3; ++c) {
        CPPUNIT_ASSERT_EQUAL(1, info.sampling[static_cast<std::size_t>(c)].first);
        CPPUNIT_ASSERT_EQUAL(1, info.sampling[static_cast<std::size_t>(c)].second);
      }
    }
  }

  void testThumbUsesOptimizedHuffmanTables() {
    const Img src = pixel_test::asymmetricScene(320, 240, 3);
    rawcodec::JpegOpts plain;
    plain.quality = 80;
    plain.sampling = 2;
    rawcodec::JpegOpts optimized = plain;
    optimized.optimize = true;
    const std::size_t standard = rawcodec::writeJpeg(src, plain).size();
    const std::size_t best = rawcodec::writeJpeg(src, optimized).size();
    const std::size_t thumb = mustEncode(src, Preset::Thumb).size();
    CPPUNIT_ASSERT_MESSAGE("raw optimized must be smaller for this check to mean anything", best < standard);
    CPPUNIT_ASSERT_MESSAGE(
      "thumb " + std::to_string(thumb) + " not smaller than standard tables " + std::to_string(standard),
      thumb < standard
    );
    CPPUNIT_ASSERT_MESSAGE(
      "thumb size " + std::to_string(thumb) + " vs raw optimized " + std::to_string(best),
      thumb <= best + best / 50 + 32
    );
  }

  void testQualityOrdersFileSizes() {
    const Img src = pixel_test::noise(160, 160, 3, 7);
    const std::size_t thumb = mustEncode(src, Preset::Thumb).size();
    const std::size_t preview = mustEncode(src, Preset::Preview).size();
    const std::size_t full = mustEncode(src, Preset::Full).size();
    CPPUNIT_ASSERT_MESSAGE("q80 < q85 progressive", thumb < preview);
    CPPUNIT_ASSERT_MESSAGE("q85 < q90", preview < full);
  }

  void testRoundTripDimensionsAndPixels() {
    const Img src = pixel_test::asymmetricScene(200, 150, 3);
    const double limits[] = {3.5, 3.5, 3.0}; // thumb, preview, full: mean absolute error, 4:2:0 smooth content
    int i = 0;
    for (const PresetCase& pc : PRESETS) {
      const Img back = rawcodec::decodeJpegRaw(mustEncode(src, pc.preset), 8);
      CPPUNIT_ASSERT_EQUAL(200, back.w);
      CPPUNIT_ASSERT_EQUAL(150, back.h);
      CPPUNIT_ASSERT_EQUAL(3, back.ch);
      const double err = meanAbsDiff(src, back);
      CPPUNIT_ASSERT_MESSAGE(std::string(pc.name) + " mean error " + std::to_string(err), err <= limits[i++]);
    }
    const Img q = quadrants(128, 128, 3);
    const Img qb = rawcodec::decodeJpegRaw(mustEncode(q, Preset::Full), 8);
    for (int k = 0; k < 4; ++k) {
      int x = 0;
      int y = 0;
      quadrantCentre(128, 128, k, x, y);
      const auto m = blockMean(qb, x, y, 4);
      for (int c = 0; c < 3; ++c) {
        CPPUNIT_ASSERT(
          std::abs(m[static_cast<std::size_t>(c)] - quadrantColour(k, 3)[static_cast<std::size_t>(c)]) <= 4.0
        );
      }
    }
  }

  void testGrayInputGivesOneComponent() {
    const Img src = pixel_test::asymmetricScene(96, 64, 1);
    for (const PresetCase& pc : PRESETS) {
      const Bytes jpeg = mustEncode(src, pc.preset);
      const rawcodec::JpegInfo info = inspect(jpeg);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(pc.name, 1, info.components);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(pc.name, pc.progressive, info.progressive);
      const Img back = rawcodec::decodeJpegRaw(jpeg, 8);
      CPPUNIT_ASSERT_EQUAL(1, back.ch);
      CPPUNIT_ASSERT_MESSAGE(pc.name, meanAbsDiff(src, back) <= 3.0);
    }
  }

  void testRgbaIsCompositedOnWhite() {
    // Quadrants: TL alpha 0 with loud red, TR opaque blue, BL alpha 128 red, BR opaque green.
    Img src;
    src.w = src.h = 128;
    src.ch = 4;
    src.px.assign(128 * 128 * 4, 0);
    const std::uint8_t cells[4][4] = {{255, 0, 0, 0}, {0, 0, 255, 255}, {255, 0, 0, 128}, {0, 255, 0, 255}};
    for (int y = 0; y < 128; ++y) {
      for (int x = 0; x < 128; ++x) {
        const auto* c = cells[(y >= 64 ? 2 : 0) + (x >= 64 ? 1 : 0)];
        for (int k = 0; k < 4; ++k) {
          src.at(x, y, k) = c[k];
        }
      }
    }
    for (const PresetCase& pc : PRESETS) {
      const Bytes jpeg = mustEncode(src, pc.preset);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(pc.name, 3, inspect(jpeg).components);
      const Img back = rawcodec::decodeJpegRaw(jpeg, 8);
      const double want[4][3] = {{255, 255, 255}, {0, 0, 255}, {255, 127, 127}, {0, 255, 0}};
      for (int k = 0; k < 4; ++k) {
        int x = 0;
        int y = 0;
        quadrantCentre(128, 128, k, x, y);
        const auto m = blockMean(back, x, y, 4);
        for (int c = 0; c < 3; ++c) {
          CPPUNIT_ASSERT_MESSAGE(
            std::string(pc.name) + " quadrant " + std::to_string(k) + " channel " + std::to_string(c) + " got " +
              std::to_string(m[static_cast<std::size_t>(c)]),
            std::abs(m[static_cast<std::size_t>(c)] - want[k][c]) <= 6.0
          );
        }
      }
    }
  }

  void testOddAndDegenerateSizes() {
    for (const auto& [w, h] : std::vector<std::pair<int, int>>{{1, 1}, {1, 17}, {17, 1}, {3, 5}, {15, 17}, {101, 57}}) {
      for (const int ch : {1, 3, 4}) {
        for (const PresetCase& pc : PRESETS) {
          const Bytes jpeg = mustEncode(pixel_test::flatImage(w, h, ch, 100), pc.preset);
          const Img back = rawcodec::decodeJpegRaw(jpeg, 8);
          const std::string msg = std::string(pc.name) + " " + pixel_test::geometry(pixel_test::flatImage(w, h, ch, 0));
          CPPUNIT_ASSERT_EQUAL_MESSAGE(msg, w, back.w);
          CPPUNIT_ASSERT_EQUAL_MESSAGE(msg, h, back.h);
          CPPUNIT_ASSERT_EQUAL_MESSAGE(msg, ch == 1 ? 1 : 3, back.ch);
        }
      }
    }
  }

  void testEncodingIsDeterministic() {
    const Img src = pixel_test::asymmetricScene(90, 70, 3);
    for (const PresetCase& pc : PRESETS) {
      CPPUNIT_ASSERT_MESSAGE(pc.name, mustEncode(src, pc.preset) == mustEncode(src, pc.preset));
    }
  }

  void testEncoderDoesNotRotate() {
    const Img src = quadrants(160, 80, 3);
    const Img back = rawcodec::decodeJpegRaw(mustEncode(src, Preset::Full), 8);
    CPPUNIT_ASSERT_EQUAL(160, back.w);
    CPPUNIT_ASSERT_EQUAL(80, back.h);
  }

  void testOutputIsAJfifFile() {
    for (const PresetCase& pc : PRESETS) {
      const rawcodec::JpegInfo info = inspect(mustEncode(pixel_test::flatImage(20, 20, 3, 9), pc.preset));
      CPPUNIT_ASSERT_MESSAGE(pc.name, info.jfif);
      CPPUNIT_ASSERT_MESSAGE(pc.name, !info.adobe);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(pc.name, 0xD8, info.markers.front().code);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(pc.name, 0xD9, info.markers.back().code);
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(JpegEncodeTest);
