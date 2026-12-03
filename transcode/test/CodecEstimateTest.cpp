// Plan 0023 §8.1: memory estimates for the JPEG and PNG decode paths. Asserted properties follow the spec table:
// monotonic in source size, progressive JPEG > baseline (coefficient buffer), Adam7 PNG ~ 4 B per source pixel
// while streaming PNG / baseline JPEG stay small, no overflow wrap for absurd sizes. Calibration is step 5's job,
// so only the spec's orders of magnitude are pinned.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "CodecSupport.h"
#include "PixelSupport.h"

using namespace codec_test;

namespace {

constexpr std::size_t MIB = 1024u * 1024u;

// One aspect ratio (4:3), so the thumb destination also grows with the source and the estimate must not shrink.
const std::vector<std::pair<long, long>> SIZES = {
  {64, 48},
  {640, 480},
  {1024, 768},
  {2048, 1536},
  {2592, 1944},
  {4000, 3000},
  {6000, 4500},
  {8000, 6000},
  {12000, 9000},
  {20000, 15000}
};

std::size_t jpegEst(long w, long h, int ch, bool prog, long edge = 512) {
  const auto d = pixel_test::targetSize(w, h, edge);
  return estimateJpeg(w, h, ch, prog, d.w, d.h);
}

std::size_t pngEst(long w, long h, int ch, bool interlaced, long edge = 512) {
  const auto d = pixel_test::targetSize(w, h, edge);
  return estimatePng(w, h, ch, interlaced, d.w, d.h);
}

} // namespace

class CodecEstimateTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(CodecEstimateTest);
  CPPUNIT_TEST(testJpegEstimateGrowsWithSourceSize);
  CPPUNIT_TEST(testPngEstimateGrowsWithSourceSize);
  CPPUNIT_TEST(testProgressiveJpegCostsMoreThanBaseline);
  CPPUNIT_TEST(testInterlacedPngCostsMoreThanStreaming);
  CPPUNIT_TEST(testSpecOrdersOfMagnitudeAt24Megapixels);
  CPPUNIT_TEST(testEstimateGrowsWithDestination);
  CPPUNIT_TEST(testEstimateIsPositiveForTinyImages);
  CPPUNIT_TEST(testAbsurdDimensionsDoNotWrap);
  CPPUNIT_TEST_SUITE_END();

public:
  void testJpegEstimateGrowsWithSourceSize() {
    for (const int ch : {1, 3}) {
      for (const bool prog : {false, true}) {
        std::size_t prev = 0;
        for (const auto& [w, h] : SIZES) {
          const std::size_t e = jpegEst(w, h, ch, prog);
          CPPUNIT_ASSERT_MESSAGE(
            std::to_string(w) + "x" + std::to_string(h) + (prog ? " progressive" : " baseline") + ": " +
              std::to_string(e) + " < previous " + std::to_string(prev),
            e >= prev
          );
          prev = e;
        }
      }
    }
  }

  void testPngEstimateGrowsWithSourceSize() {
    for (const int ch : {1, 3, 4}) {
      for (const bool il : {false, true}) {
        std::size_t prev = 0;
        for (const auto& [w, h] : SIZES) {
          const std::size_t e = pngEst(w, h, ch, il);
          CPPUNIT_ASSERT_MESSAGE(
            std::to_string(w) + "x" + std::to_string(h) + (il ? " interlaced" : " streaming") + ": " +
              std::to_string(e) + " < previous " + std::to_string(prev),
            e >= prev
          );
          prev = e;
        }
      }
    }
  }

  void testProgressiveJpegCostsMoreThanBaseline() {
    for (const auto& [w, h] : SIZES) {
      for (const int ch : {1, 3}) {
        const std::size_t base = jpegEst(w, h, ch, false);
        const std::size_t prog = jpegEst(w, h, ch, true);
        CPPUNIT_ASSERT_MESSAGE(
          std::to_string(w) + "x" + std::to_string(h) + " ch " + std::to_string(ch) + ": progressive " +
            std::to_string(prog) + " <= baseline " + std::to_string(base),
          prog > base
        );
      }
    }
  }

  void testInterlacedPngCostsMoreThanStreaming() {
    for (const auto& [w, h] : SIZES) {
      for (const int ch : {1, 3, 4}) {
        CPPUNIT_ASSERT_MESSAGE(
          std::to_string(w) + "x" + std::to_string(h), pngEst(w, h, ch, true) > pngEst(w, h, ch, false)
        );
      }
    }
  }

  void testSpecOrdersOfMagnitudeAt24Megapixels() {
    const long w = 6000;
    const long h = 4000;
    const std::size_t px = static_cast<std::size_t>(w) * h;
    CPPUNIT_ASSERT_MESSAGE("baseline JPEG thumb: spec table says < 40 MB", jpegEst(w, h, 3, false) < 40 * MIB);
    CPPUNIT_ASSERT_MESSAGE("progressive JPEG: spec says 3-6 B per source pixel", jpegEst(w, h, 3, true) >= 3 * px);
    CPPUNIT_ASSERT_MESSAGE(
      "progressive JPEG estimate is far above the spec range", jpegEst(w, h, 3, true) <= 8 * px + 64 * MIB
    );
    CPPUNIT_ASSERT_MESSAGE("Adam7 PNG: spec says 4 B per source pixel", pngEst(w, h, 4, true) >= 4 * px);
    CPPUNIT_ASSERT_MESSAGE("streaming PNG must stay small", pngEst(w, h, 4, false) < 16 * MIB);
    CPPUNIT_ASSERT_MESSAGE(
      "streaming PNG is far cheaper than Adam7", pngEst(w, h, 4, false) * 4 < pngEst(w, h, 4, true)
    );
  }

  void testEstimateGrowsWithDestination() {
    const long w = 4000;
    const long h = 3000;
    std::size_t prevJ = 0;
    std::size_t prevP = 0;
    for (const long edge : {64L, 256L, 512L, 1024L, 2048L, 4000L}) {
      const std::size_t j = jpegEst(w, h, 3, false, edge);
      const std::size_t p = pngEst(w, h, 3, false, edge);
      CPPUNIT_ASSERT_MESSAGE("JPEG at edge " + std::to_string(edge), j >= prevJ);
      CPPUNIT_ASSERT_MESSAGE("PNG at edge " + std::to_string(edge), p >= prevP);
      prevJ = j;
      prevP = p;
    }
    CPPUNIT_ASSERT_MESSAGE(
      "a full-size job costs more than a thumb", jpegEst(w, h, 3, false, 4000) > jpegEst(w, h, 3, false, 512)
    );
  }

  void testEstimateIsPositiveForTinyImages() {
    CPPUNIT_ASSERT(estimateJpeg(1, 1, 3, false, 1, 1) > 0);
    CPPUNIT_ASSERT(estimateJpeg(1, 1, 1, true, 1, 1) > 0);
    CPPUNIT_ASSERT(estimatePng(1, 1, 4, true, 1, 1) > 0);
    CPPUNIT_ASSERT(estimatePng(1, 1, 1, false, 1, 1) > 0);
  }

  void testAbsurdDimensionsDoNotWrap() {
    // 60000 x 60000 interlaced RGBA is 14.4 GB at 4 B per pixel; 4e9 x 4e9 overflows size_t arithmetic and must
    // saturate rather than wrap to a small number.
    const std::size_t big = estimatePng(60000, 60000, 4, true, 512, 512);
    CPPUNIT_ASSERT_MESSAGE("60000x60000 Adam7: " + std::to_string(big), big >= 14000000000ull);
    const std::size_t huge = estimatePng(4000000000L, 4000000000L, 4, true, 512, 512);
    CPPUNIT_ASSERT_MESSAGE("4e9 x 4e9 Adam7 wrapped: " + std::to_string(huge), huge >= big);
    const std::size_t hugeJ = estimateJpeg(4000000000L, 4000000000L, 3, true, 512, 512);
    CPPUNIT_ASSERT_MESSAGE(
      "4e9 x 4e9 progressive wrapped: " + std::to_string(hugeJ), hugeJ >= estimateJpeg(65500, 65500, 3, true, 512, 512)
    );
    const std::size_t hugeDst = estimatePng(4000000000L, 4000000000L, 4, false, 4000000000L, 4000000000L);
    CPPUNIT_ASSERT_MESSAGE("4e9 x 4e9 destination wrapped: " + std::to_string(hugeDst), hugeDst >= big);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(CodecEstimateTest);
