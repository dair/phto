// Plan 0023 §4.1, decision 3: PNG decode paths. Fixtures are written with raw libpng for every colour type, bit depth
// and interlace mode; expectations come from independent arithmetic (RawPng::expectedPng), never from the decoder.
// Destination == source size makes the resampler a byte copy, so decoded pixels compare exactly.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <string>
#include <utility>
#include <vector>

#include "CodecFixtures.h"
#include "CodecSupport.h"
#include "PixelFixtures.h"
#include "TiffFixtures.h"

using namespace codec_test;
using rawcodec::PngSpec;

namespace {

const std::vector<std::pair<int, int>> SIZES = {{13, 9}, {1, 1}, {1, 9}, {9, 1}, {8, 8}, {17, 33}};

std::string name(const PngSpec& s) {
  return "colour " + std::to_string(s.colorType) + " depth " + std::to_string(s.bitDepth) +
         (s.adam7 ? " adam7 " : " plain ") + std::to_string(s.w) + "x" + std::to_string(s.h);
}

void check(const PngSpec& spec) {
  const Bytes file = rawcodec::writePng(spec);
  const Img want = rawcodec::expectedPng(spec);
  const DecodeOut out = decodePng(file, spec.w, spec.h);
  CPPUNIT_ASSERT_MESSAGE(name(spec) + ": " + out.failure.what, !out.failure.failed);
  CPPUNIT_ASSERT_EQUAL_MESSAGE(name(spec) + " channels", want.ch, out.image.ch);
  CPPUNIT_ASSERT_MESSAGE(name(spec) + ": " + pixel_test::describeDiff(want, out.image), want == out.image);
  CPPUNIT_ASSERT_EQUAL_MESSAGE(name(spec) + " scale", 8, out.scaleNum);
}

void sweep(int colorType, const std::vector<int>& depths, bool trns) {
  for (const int depth : depths) {
    for (const bool adam7 : {false, true}) {
      for (const auto& [w, h] : SIZES) {
        check(rawcodec::makePngSpec(colorType, depth, w, h, adam7, trns));
      }
    }
  }
}

} // namespace

class PngDecodeTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(PngDecodeTest);
  CPPUNIT_TEST(testGrayAllBitDepths);
  CPPUNIT_TEST(testGrayAlpha);
  CPPUNIT_TEST(testRgb);
  CPPUNIT_TEST(testRgba);
  CPPUNIT_TEST(testPaletteAllBitDepths);
  CPPUNIT_TEST(testPaletteWithTransparencyBecomesRgba);
  CPPUNIT_TEST(testGrayColourKeyBecomesRgba);
  CPPUNIT_TEST(testRgbColourKeyBecomesRgba);
  CPPUNIT_TEST(testSixteenBitIsScaledWithRounding);
  CPPUNIT_TEST(testAdam7GivesTheSamePixelsAsNonInterlaced);
  CPPUNIT_TEST(testStreamedDownscaleEqualsReferenceResample);
  CPPUNIT_TEST(testAdam7DownscaleEqualsReferenceResample);
  CPPUNIT_TEST(testOrientationIsReportedNotApplied);
  CPPUNIT_TEST(testEXifAfterImageDataIsReportedByDecode);
  CPPUNIT_TEST(testIccIsReportedByDecode);
  CPPUNIT_TEST(testCommittedFixtureDecodes);
  CPPUNIT_TEST_SUITE_END();

public:
  void testGrayAllBitDepths() {
    sweep(rawcodec::PNG_GRAY, {1, 2, 4, 8, 16}, false);
  }

  void testGrayAlpha() {
    sweep(rawcodec::PNG_GRAY_ALPHA, {8, 16}, false);
  }

  void testRgb() {
    sweep(rawcodec::PNG_RGB, {8, 16}, false);
  }

  void testRgba() {
    sweep(rawcodec::PNG_RGBA, {8, 16}, false);
  }

  void testPaletteAllBitDepths() {
    sweep(rawcodec::PNG_PALETTE, {1, 2, 4, 8}, false);
  }

  void testPaletteWithTransparencyBecomesRgba() {
    sweep(rawcodec::PNG_PALETTE, {1, 2, 4, 8}, true);
    CPPUNIT_ASSERT_EQUAL(
      4, rawcodec::expectedPng(rawcodec::makePngSpec(rawcodec::PNG_PALETTE, 8, 5, 5, false, true)).ch
    );
  }

  void testGrayColourKeyBecomesRgba() {
    sweep(rawcodec::PNG_GRAY, {1, 2, 4, 8, 16}, true);
  }

  void testRgbColourKeyBecomesRgba() {
    sweep(rawcodec::PNG_RGB, {8, 16}, true);
  }

  void testSixteenBitIsScaledWithRounding() {
    PngSpec s;
    s.w = 7;
    s.h = 1;
    s.colorType = rawcodec::PNG_GRAY;
    s.bitDepth = 16;
    s.samples = {0x0000, 0x00FF, 0x8000, 0xFF00, 0xFFFF, 0x0080, 0x7FFF};
    const DecodeOut out = decodePng(rawcodec::writePng(s), 7, 1);
    CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
    const int literal[7] = {
      0, 1, 128, 254, 255, 0, 127
    }; // 0x00FF rounds up to 1, 0xFF00 down to 254 (truncation: 0, 255)
    for (int i = 0; i < 7; ++i) {
      if (i == 5) {
        continue; // 0x0080 sits on a rounding tie: only the formula below applies
      }
      CPPUNIT_ASSERT_EQUAL_MESSAGE(
        "sample " + std::to_string(i), literal[i], static_cast<int>(out.image.px[static_cast<std::size_t>(i)])
      );
    }
    for (int i = 0; i < 7; ++i) {
      CPPUNIT_ASSERT_EQUAL_MESSAGE(
        "png_set_scale_16 rule, sample " + std::to_string(i),
        static_cast<int>(rawcodec::scale16(s.samples[static_cast<std::size_t>(i)])),
        static_cast<int>(out.image.px[static_cast<std::size_t>(i)])
      );
    }
  }

  void testAdam7GivesTheSamePixelsAsNonInterlaced() {
    const Img src = pixel_test::noise(37, 29, 4, 11);
    const DecodeOut plain = decodePng(rawcodec::writePng(pngSpecFromImg(src, false)), 37, 29);
    const DecodeOut adam = decodePng(rawcodec::writePng(pngSpecFromImg(src, true)), 37, 29);
    CPPUNIT_ASSERT_MESSAGE(plain.failure.what, !plain.failure.failed);
    CPPUNIT_ASSERT_MESSAGE(adam.failure.what, !adam.failure.failed);
    CPPUNIT_ASSERT(plain.image == src);
    CPPUNIT_ASSERT_MESSAGE(pixel_test::describeDiff(plain.image, adam.image), plain.image == adam.image);
  }

  void testStreamedDownscaleEqualsReferenceResample() {
    for (const int ch : {1, 3, 4}) {
      const Img src = pixel_test::asymmetricScene(300, 200, ch);
      const auto ref = pixel_test::resample(src, 75);
      const DecodeOut out = decodePng(rawcodec::writePng(pngSpecFromImg(src, false)), ref.image.w, ref.image.h);
      CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
      CPPUNIT_ASSERT_MESSAGE(
        "channels " + std::to_string(ch) + ": " + pixel_test::describeDiff(ref.image, out.image), ref.image == out.image
      );
    }
  }

  void testAdam7DownscaleEqualsReferenceResample() {
    const Img src = pixel_test::asymmetricScene(123, 77, 3);
    const auto ref = pixel_test::resample(src, 40);
    const DecodeOut out = decodePng(rawcodec::writePng(pngSpecFromImg(src, true)), ref.image.w, ref.image.h);
    CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
    CPPUNIT_ASSERT_MESSAGE(pixel_test::describeDiff(ref.image, out.image), ref.image == out.image);
  }

  void testOrientationIsReportedNotApplied() {
    for (const bool be : {false, true}) {
      for (int v = 1; v <= 8; ++v) {
        PngSpec s = rawcodec::makePngSpec(rawcodec::PNG_RGB, 8, 8, 4, false, false);
        s.exifTiff = pixel_test::simpleTiff(be, static_cast<std::uint16_t>(v));
        const DecodeOut out = decodePng(rawcodec::writePng(s), 8, 4);
        CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
        CPPUNIT_ASSERT_EQUAL(v, out.orientation);
        CPPUNIT_ASSERT_EQUAL(8, out.image.w);
        CPPUNIT_ASSERT_EQUAL(4, out.image.h);
        CPPUNIT_ASSERT(out.image == rawcodec::expectedPng(s));
      }
    }
  }

  void testEXifAfterImageDataIsReportedByDecode() {
    // Documented in PngCodec.h: the decode result also considers an eXIf chunk after the image data.
    const Bytes plain = rawcodec::writePng(rawcodec::makePngSpec(rawcodec::PNG_RGB, 8, 6, 6, false, false));
    const Bytes withExif = rawcodec::insertChunkBeforeIend(plain, "eXIf", pixel_test::simpleTiff(true, 3));
    const DecodeOut out = decodePng(withExif, 6, 6);
    CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
    CPPUNIT_ASSERT_EQUAL(3, out.orientation);
  }

  void testIccIsReportedByDecode() {
    PngSpec s = rawcodec::makePngSpec(rawcodec::PNG_RGB, 8, 8, 8, false, false);
    s.icc = rawcodec::makeIccProfile(2000);
    const DecodeOut out = decodePng(rawcodec::writePng(s), 8, 8);
    CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
    CPPUNIT_ASSERT(out.icc == s.icc);
  }

  void testCommittedFixtureDecodes() {
    const Bytes file = committedPng();
    rawcodec::PngInfo info;
    CPPUNIT_ASSERT(rawcodec::inspectPng(file, info));
    const DecodeOut out = decodePng(file, info.width, info.height);
    CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
    CPPUNIT_ASSERT_EQUAL(info.width, out.image.w);
    CPPUNIT_ASSERT_EQUAL(info.height, out.image.h);
    if (info.bitDepth == 8 && info.colorType != rawcodec::PNG_PALETTE && info.colorType != rawcodec::PNG_GRAY_ALPHA) {
      CPPUNIT_ASSERT_MESSAGE("committed PNG pixels", rawcodec::decodePngRaw(file) == out.image);
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(PngDecodeTest);
