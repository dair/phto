// Plan 0023 §4.1 / decisions 1, 2: JPEG decode correctness. Fixtures are written with raw libjpeg; expectations are
// the known source pixels (lossy tolerance) and raw libjpeg decodes. Probe / metadata / errors live in other files.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <cmath>
#include <string>

#include "CodecFixtures.h"
#include "CodecSupport.h"
#include "PixelFixtures.h"
#include "TiffFixtures.h"

using namespace codec_test;

namespace {

rawcodec::JpegOpts opts(int sampling = 1, bool progressive = false) {
  rawcodec::JpegOpts o;
  o.quality = 95;
  o.sampling = sampling;
  o.progressive = progressive;
  return o;
}

// Four flat patches of stored CMYK values and the RGB each must decode to (K scales every channel).
struct CmykPatches {
  Img stored;   // 4 channels, written to the file as given
  Img expected; // 3 channels
};

CmykPatches cmykPatches(int w, int h, bool inverted) {
  static const int rgb[4][3] = {{200, 40, 40}, {40, 200, 40}, {40, 40, 200}, {220, 220, 60}};
  static const int k[4] = {255, 255, 128, 200}; // "no black" scale per quadrant (255 = none)
  CmykPatches p;
  p.stored.w = p.expected.w = w;
  p.stored.h = p.expected.h = h;
  p.stored.ch = 4;
  p.expected.ch = 3;
  p.stored.px.assign(static_cast<std::size_t>(w) * h * 4, 0);
  p.expected.px.assign(static_cast<std::size_t>(w) * h * 3, 0);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const int q = (y >= h / 2 ? 2 : 0) + (x >= w / 2 ? 1 : 0);
      for (int c = 0; c < 3; ++c) {
        // Adobe stores 255 - ink; plain CMYK stores the ink amount.
        p.stored.at(x, y, c) = static_cast<std::uint8_t>(inverted ? rgb[q][c] : 255 - rgb[q][c]);
        p.expected.at(x, y, c) = static_cast<std::uint8_t>(rgb[q][c] * k[q] / 255);
      }
      p.stored.at(x, y, 3) = static_cast<std::uint8_t>(inverted ? k[q] : 255 - k[q]);
    }
  }
  return p;
}

} // namespace

class JpegDecodeTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(JpegDecodeTest);
  CPPUNIT_TEST(testBaselineMatchesSourceAndLibjpeg);
  CPPUNIT_TEST(testSubsampled420MatchesLibjpeg);
  CPPUNIT_TEST(testProgressiveDecodesLikeBaseline);
  CPPUNIT_TEST(testQuadrantsSurviveDctScaledDecode);
  CPPUNIT_TEST(testScaledDecodeEqualsReferenceResample);
  CPPUNIT_TEST(testGrayStaysOneChannel);
  CPPUNIT_TEST(testAdobeCmykInvertedGivesRgb);
  CPPUNIT_TEST(testAdobeYcckGivesRgb);
  CPPUNIT_TEST(testPlainCmykWithoutAdobeMarkerGivesRgb);
  CPPUNIT_TEST(testOrientationIsReportedNotApplied);
  CPPUNIT_TEST(testCommittedFixtureDecodes);
  CPPUNIT_TEST(testDecodeTwiceGivesIdenticalPixels);
  CPPUNIT_TEST_SUITE_END();

  static void checkCmyk(const CmykPatches& p, const Bytes& file) {
    const DecodeOut out = decodeJpeg(file, p.expected.w, p.expected.h);
    CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
    CPPUNIT_ASSERT_EQUAL(3, out.image.ch);
    CPPUNIT_ASSERT_EQUAL(p.expected.w, out.image.w);
    for (int q = 0; q < 4; ++q) {
      int x = 0;
      int y = 0;
      quadrantCentre(p.expected.w, p.expected.h, q, x, y);
      const auto m = blockMean(out.image, x, y, 4);
      for (int c = 0; c < 3; ++c) {
        const double want = p.expected.at(x, y, c);
        CPPUNIT_ASSERT_MESSAGE(
          "quadrant " + std::to_string(q) + " channel " + std::to_string(c) + " got " + std::to_string(m[c]) +
            " want " + std::to_string(want),
          std::abs(m[static_cast<std::size_t>(c)] - want) <= 8.0
        );
      }
    }
  }

public:
  void testBaselineMatchesSourceAndLibjpeg() {
    const Img src = pixel_test::asymmetricScene(160, 120, 3);
    const Bytes file = rawcodec::writeJpeg(src, opts());
    const DecodeOut out = decodeJpeg(file, 160, 120);
    CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
    CPPUNIT_ASSERT_EQUAL(8, out.scaleNum);
    CPPUNIT_ASSERT_MESSAGE(
      "vs source: " + std::to_string(meanAbsDiff(src, out.image)), meanAbsDiff(src, out.image) <= 2.5
    );
    const Img ref = rawcodec::decodeJpegRaw(file, 8);
    CPPUNIT_ASSERT_MESSAGE(pixel_test::describeDiff(ref, out.image), pixel_test::maxAbsDiff(ref, out.image) <= 12);
    CPPUNIT_ASSERT_MESSAGE("vs libjpeg mean", meanAbsDiff(ref, out.image) <= 0.7);
  }

  void testSubsampled420MatchesLibjpeg() {
    const Img src = pixel_test::asymmetricScene(161, 121, 3); // odd size exercises MCU edge handling
    const Bytes file = rawcodec::writeJpeg(src, opts(2));
    const DecodeOut out = decodeJpeg(file, 161, 121);
    CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
    const Img ref = rawcodec::decodeJpegRaw(file, 8);
    CPPUNIT_ASSERT_MESSAGE("vs libjpeg mean", meanAbsDiff(ref, out.image) <= 1.0);
    CPPUNIT_ASSERT_MESSAGE(pixel_test::describeDiff(ref, out.image), pixel_test::maxAbsDiff(ref, out.image) <= 24);
  }

  void testProgressiveDecodesLikeBaseline() {
    const Img src = pixel_test::asymmetricScene(200, 150, 3);
    const DecodeOut base = decodeJpeg(rawcodec::writeJpeg(src, opts(2, false)), 200, 150);
    const DecodeOut prog = decodeJpeg(rawcodec::writeJpeg(src, opts(2, true)), 200, 150);
    CPPUNIT_ASSERT_MESSAGE(prog.failure.what, !prog.failure.failed);
    CPPUNIT_ASSERT_MESSAGE(
      "same coefficients must give the same pixels: " + pixel_test::describeDiff(base.image, prog.image),
      pixel_test::maxAbsDiff(base.image, prog.image) <= 1
    );
  }

  void testQuadrantsSurviveDctScaledDecode() {
    const Img src = quadrants(800, 600, 3);
    const DecodeOut out = decodeJpeg(rawcodec::writeJpeg(src, opts(2)), 200, 150);
    CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
    CPPUNIT_ASSERT_EQUAL(2, out.scaleNum); // 2/8 of 800x600 is exactly 200x150
    CPPUNIT_ASSERT_EQUAL(200, out.image.w);
    CPPUNIT_ASSERT_EQUAL(150, out.image.h);
    for (int q = 0; q < 4; ++q) {
      int x = 0;
      int y = 0;
      quadrantCentre(200, 150, q, x, y);
      const auto m = blockMean(out.image, x, y, 6);
      const auto want = quadrantColour(q, 3);
      for (int c = 0; c < 3; ++c) {
        CPPUNIT_ASSERT_MESSAGE(
          "quadrant " + std::to_string(q),
          std::abs(m[static_cast<std::size_t>(c)] - want[static_cast<std::size_t>(c)]) <= 6.0
        );
      }
    }
  }

  void testScaledDecodeEqualsReferenceResample() {
    const Img src = pixel_test::asymmetricScene(1600, 1200, 3);
    const Bytes file = rawcodec::writeJpeg(src, opts(2));
    const DecodeOut out = decodeJpeg(file, 512, 384);
    CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
    CPPUNIT_ASSERT_EQUAL(3, out.scaleNum); // 600x450 is the first scale covering 512x384
    const Img scaled = rawcodec::decodeJpegRaw(file, out.scaleNum);
    const auto ref = pixel_test::resample(scaled, 512);
    CPPUNIT_ASSERT(ref.status == pixel_test::Status::Ok);
    CPPUNIT_ASSERT_MESSAGE(
      pixel_test::describeDiff(ref.image, out.image), pixel_test::maxAbsDiff(ref.image, out.image) <= 3
    );
  }

  void testGrayStaysOneChannel() {
    rawcodec::JpegOpts o = opts();
    o.space = rawcodec::JpegSpace::Gray;
    const Img src = pixel_test::asymmetricScene(120, 90, 1);
    const DecodeOut out = decodeJpeg(rawcodec::writeJpeg(src, o), 120, 90);
    CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
    CPPUNIT_ASSERT_EQUAL(1, out.image.ch);
    CPPUNIT_ASSERT_MESSAGE("vs source", meanAbsDiff(src, out.image) <= 2.0);
    const ProbeInfo p = probeJpeg(rawcodec::writeJpeg(src, o));
    CPPUNIT_ASSERT_EQUAL(1, p.channels);
  }

  void testAdobeCmykInvertedGivesRgb() {
    const CmykPatches p = cmykPatches(96, 64, true);
    rawcodec::JpegOpts o = opts();
    o.space = rawcodec::JpegSpace::Cmyk;
    o.adobeMarker = true;
    const Bytes file = rawcodec::writeJpeg(p.stored, o);
    rawcodec::JpegInfo info;
    CPPUNIT_ASSERT(rawcodec::inspectJpeg(file, info) && info.adobe && info.components == 4);
    checkCmyk(p, file);
  }

  void testAdobeYcckGivesRgb() {
    const CmykPatches p = cmykPatches(96, 64, true);
    rawcodec::JpegOpts o = opts();
    o.space = rawcodec::JpegSpace::Ycck;
    const Bytes file = rawcodec::writeJpeg(p.stored, o);
    rawcodec::JpegInfo info;
    CPPUNIT_ASSERT(rawcodec::inspectJpeg(file, info) && info.adobe && info.components == 4);
    checkCmyk(p, file);
  }

  void testPlainCmykWithoutAdobeMarkerGivesRgb() {
    const CmykPatches p = cmykPatches(96, 64, false);
    rawcodec::JpegOpts o = opts();
    o.space = rawcodec::JpegSpace::Cmyk;
    o.adobeMarker = false;
    const Bytes file = rawcodec::writeJpeg(p.stored, o);
    rawcodec::JpegInfo info;
    CPPUNIT_ASSERT(rawcodec::inspectJpeg(file, info) && !info.adobe && info.components == 4);
    checkCmyk(p, file);
  }

  void testOrientationIsReportedNotApplied() {
    const Img src = quadrants(200, 100, 3);
    rawcodec::JpegOpts o = opts();
    o.markers.push_back(rawcodec::exifMarker(pixel_test::simpleTiff(false, 6)));
    const DecodeOut out = decodeJpeg(rawcodec::writeJpeg(src, o), 200, 100);
    CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
    CPPUNIT_ASSERT_EQUAL(200, out.image.w);
    CPPUNIT_ASSERT_EQUAL(100, out.image.h);
    const auto m = blockMean(out.image, 50, 25, 4);
    CPPUNIT_ASSERT(std::abs(m[0] - 200) <= 6 && std::abs(m[1] - 40) <= 6); // top-left quadrant still red
  }

  void testCommittedFixtureDecodes() {
    const Bytes file = committedJpeg();
    rawcodec::JpegInfo info;
    CPPUNIT_ASSERT(rawcodec::inspectJpeg(file, info));
    const DecodeOut out = decodeJpeg(file, info.width, info.height);
    CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
    const Img ref = rawcodec::decodeJpegRaw(file, 8);
    CPPUNIT_ASSERT_EQUAL(ref.ch, out.image.ch);
    CPPUNIT_ASSERT_MESSAGE(pixel_test::describeDiff(ref, out.image), pixel_test::maxAbsDiff(ref, out.image) <= 12);
    CPPUNIT_ASSERT(meanAbsDiff(ref, out.image) <= 0.7);
  }

  void testDecodeTwiceGivesIdenticalPixels() {
    const Bytes file = rawcodec::writeJpeg(pixel_test::asymmetricScene(300, 200, 3), opts(2));
    const DecodeOut a = decodeJpeg(file, 120, 80);
    const DecodeOut b = decodeJpeg(file, 120, 80);
    CPPUNIT_ASSERT(!a.failure.failed && !b.failure.failed);
    CPPUNIT_ASSERT(a.image == b.image);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(JpegDecodeTest);
