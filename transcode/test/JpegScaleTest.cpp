// Plan 0023 §4.1 and decision 1: libjpeg DCT scaling picks the SMALLEST scale_num/8 whose output is >= the requested
// destination in BOTH dimensions; the decoder exposes the chosen scale and the scaled size. Expected scales come from
// literal hand-computed rows and from raw libjpeg (jpeg_calc_output_dimensions), never from the decoder under test.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <algorithm>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "CodecFixtures.h"
#include "CodecSupport.h"

using namespace codec_test;

namespace {

const Bytes& flatSource(int w, int h) {
  static std::map<std::pair<int, int>, Bytes> cache;
  auto it = cache.find({w, h});
  if (it == cache.end()) {
    it = cache.emplace(std::make_pair(w, h), flatJpeg(w, h)).first;
  }
  return it->second;
}

std::string label(int w, int h, long dw, long dh) {
  return std::to_string(w) + "x" + std::to_string(h) + " -> " + std::to_string(dw) + "x" + std::to_string(dh);
}

struct Row {
  int w;
  int h;
  long dstLongEdge;
  int scale;
  long scaledW;
  long scaledH;
};

} // namespace

class JpegScaleTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(JpegScaleTest);
  CPPUNIT_TEST(testLiteralTable);
  CPPUNIT_TEST(testPureChoiceMatchesCeilFormulaOnAGrid);
  CPPUNIT_TEST(testMatchesLibjpegReferenceAcrossSizesAndTargets);
  CPPUNIT_TEST(testExactBoundaryWidthKeepsOneEighth);
  CPPUNIT_TEST(testShortDimensionAloneForcesLargerScale);
  CPPUNIT_TEST(testFullSizeDestinationUsesNoScaling);
  CPPUNIT_TEST(testScaledDecodeHasRequestedSizeAndKeepsFlatValue);
  CPPUNIT_TEST(testGrayAndProgressiveFollowTheSameRule);
  CPPUNIT_TEST(testScaleIsNeverBelowNeededSize);
  CPPUNIT_TEST_SUITE_END();

public:
  void testLiteralTable() {
    const std::vector<Row> rows = {
      {4096, 3072, 512, 1, 512, 384},  // exact fit at 1/8
      {4097, 3072, 512, 1, 513, 384},  // one pixel wider, ceil() keeps 1/8
      {4088, 3072, 512, 2, 1022, 768}, // 511 < 512: 1/8 is one pixel short
      {6000, 4000, 2048, 3, 2250, 1500},
      {6000, 4000, 512, 1, 750, 500},
      {8192, 5464, 2048, 2, 2048, 1366}, // exact boundary at 2/8
      {3000, 4000, 512, 2, 750, 1000},   // portrait: 375 < 384 at 1/8
      {2560, 1440, 2048, 7, 2240, 1260},
      {2049, 1366, 2048, 8, 2049, 1366}, // 7/8 gives 1793 < 2048
      {1500, 1000, 2048, 8, 1500, 1000}, // never upscaled: destination is the source size
      {100, 75, 100, 8, 100, 75},
      {1, 1, 512, 1, 1, 1},
      {4000, 1, 512, 2, 1000, 1},
    };
    for (const Row& r : rows) {
      const auto dst = pixel_test::targetSize(r.w, r.h, r.dstLongEdge);
      const DecodeOut out = decodeJpeg(flatSource(r.w, r.h), dst.w, dst.h);
      const std::string msg = label(r.w, r.h, dst.w, dst.h);
      CPPUNIT_ASSERT_MESSAGE(msg + " failed: " + out.failure.what, !out.failure.failed);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " scale", r.scale, out.scaleNum);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " scaled width", r.scaledW, out.scaledW);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " scaled height", r.scaledH, out.scaledH);
      const ScaleChoice pure = chooseScale(r.w, r.h, dst.w, dst.h);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " pure choice scale", r.scale, pure.num);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " pure choice width", r.scaledW, pure.w);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " pure choice height", r.scaledH, pure.h);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " decoder agrees with choice", out.chosenNum, out.scaleNum);
    }
  }

  void testPureChoiceMatchesCeilFormulaOnAGrid() {
    // Independent reference: libjpeg's output size is ceil(dim * n / 8).
    const auto ceilDiv = [](long a, long b) {
      return (a + b - 1) / b;
    };
    for (const long w : {1L, 2L, 7L, 8L, 9L, 100L, 511L, 512L, 513L, 1023L, 1024L, 4088L, 4096L, 4097L}) {
      for (const long h : {1L, 3L, 8L, 100L, 3072L}) {
        for (const long dw : {1L, w / 8, w / 8 + 1, w / 4, w / 2, w - 1, w}) {
          for (const long dh : {1L, h / 8, h / 8 + 1, h / 2, h}) {
            if (dw < 1 || dh < 1 || dw > w || dh > h) {
              continue;
            }
            int want = 8;
            for (int n = 1; n <= 8; ++n) {
              if (ceilDiv(w * n, 8) >= dw && ceilDiv(h * n, 8) >= dh) {
                want = n;
                break;
              }
            }
            const ScaleChoice got = chooseScale(w, h, dw, dh);
            const std::string msg = label(static_cast<int>(w), static_cast<int>(h), dw, dh);
            CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " scale", want, got.num);
            CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " width", ceilDiv(w * want, 8), got.w);
            CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " height", ceilDiv(h * want, 8), got.h);
          }
        }
      }
    }
  }

  void testMatchesLibjpegReferenceAcrossSizesAndTargets() {
    const std::vector<std::pair<int, int>> sources = {
      {640, 480},
      {1024, 768},
      {1600, 1200},
      {4000, 3000},
      {4096, 3072},
      {3000, 4000},
      {4090, 3000},
      {2049, 1366},
      {2560, 1440},
      {6000, 4000},
      {1, 1},
      {7, 5},
      {1, 3000},
      {3000, 1},
      {513, 512}
    };
    for (const auto& [w, h] : sources) {
      for (const long edge : {512L, 2048L}) {
        const auto dst = pixel_test::targetSize(w, h, edge);
        const Bytes& file = flatSource(w, h);
        const DecodeOut out = decodeJpeg(file, dst.w, dst.h);
        const std::string msg = label(w, h, dst.w, dst.h);
        CPPUNIT_ASSERT_MESSAGE(msg + " failed: " + out.failure.what, !out.failure.failed);
        const int expected = rawcodec::smallestScaleRaw(file, dst.w, dst.h);
        CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " scale", expected, out.scaleNum);
        int rw = 0;
        int rh = 0;
        rawcodec::scaledSizeRaw(file, expected, rw, rh);
        CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " scaled width", static_cast<long>(rw), out.scaledW);
        CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " scaled height", static_cast<long>(rh), out.scaledH);
      }
    }
  }

  void testExactBoundaryWidthKeepsOneEighth() {
    // 4096 / 8 == 512 exactly, 4097 -> ceil 513, 4088 -> 511: the choice flips exactly at the boundary.
    CPPUNIT_ASSERT_EQUAL(1, decodeJpeg(flatSource(4096, 3072), 512, 384).scaleNum);
    CPPUNIT_ASSERT_EQUAL(1, decodeJpeg(flatSource(4097, 3072), 512, 384).scaleNum);
    CPPUNIT_ASSERT_EQUAL(2, decodeJpeg(flatSource(4088, 3072), 512, 385).scaleNum);
  }

  void testShortDimensionAloneForcesLargerScale() {
    // 4090x3000 -> 512x376: at 1/8 the width is 512 (enough) but the height is only 375, so BOTH-dimensions rule
    // moves to 2/8.
    const auto dst = pixel_test::targetSize(4090, 3000, 512);
    CPPUNIT_ASSERT_EQUAL(512LL, dst.w);
    CPPUNIT_ASSERT_EQUAL(376LL, dst.h);
    const DecodeOut out = decodeJpeg(flatSource(4090, 3000), dst.w, dst.h);
    CPPUNIT_ASSERT(!out.failure.failed);
    CPPUNIT_ASSERT_EQUAL(2, out.scaleNum);
    CPPUNIT_ASSERT_EQUAL(1023L, out.scaledW);
    CPPUNIT_ASSERT_EQUAL(750L, out.scaledH);
  }

  void testFullSizeDestinationUsesNoScaling() {
    for (const auto& [w, h] : std::vector<std::pair<int, int>>{{640, 480}, {1600, 1200}, {13, 7}}) {
      const DecodeOut out = decodeJpeg(flatSource(w, h), w, h);
      CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
      CPPUNIT_ASSERT_EQUAL(8, out.scaleNum);
      CPPUNIT_ASSERT_EQUAL(static_cast<long>(w), out.scaledW);
      CPPUNIT_ASSERT_EQUAL(static_cast<long>(h), out.scaledH);
      CPPUNIT_ASSERT_EQUAL(w, out.image.w);
      CPPUNIT_ASSERT_EQUAL(h, out.image.h);
    }
  }

  void testScaledDecodeHasRequestedSizeAndKeepsFlatValue() {
    const auto dst = pixel_test::targetSize(4096, 3072, 512);
    const DecodeOut out = decodeJpeg(flatSource(4096, 3072), dst.w, dst.h);
    CPPUNIT_ASSERT(!out.failure.failed);
    CPPUNIT_ASSERT_EQUAL(512, out.image.w);
    CPPUNIT_ASSERT_EQUAL(384, out.image.h);
    CPPUNIT_ASSERT_EQUAL(3, out.image.ch);
    for (const std::uint8_t v : out.image.px) {
      CPPUNIT_ASSERT_MESSAGE("flat 128 source drifted to " + std::to_string(v), v >= 126 && v <= 130);
    }
  }

  void testGrayAndProgressiveFollowTheSameRule() {
    rawcodec::JpegOpts gray;
    gray.space = rawcodec::JpegSpace::Gray;
    rawcodec::JpegOpts prog;
    prog.progressive = true;
    for (const rawcodec::JpegOpts& o : {gray, prog}) {
      const Bytes file = flatJpeg(2560, 1440, o);
      const auto dst = pixel_test::targetSize(2560, 1440, 2048);
      const DecodeOut out = decodeJpeg(file, dst.w, dst.h);
      CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
      CPPUNIT_ASSERT_EQUAL(7, out.scaleNum);
      CPPUNIT_ASSERT_EQUAL(2240L, out.scaledW);
      CPPUNIT_ASSERT_EQUAL(1260L, out.scaledH);
      CPPUNIT_ASSERT_EQUAL(o.space == rawcodec::JpegSpace::Gray ? 1 : 3, out.image.ch);
    }
  }

  void testScaleIsNeverBelowNeededSize() {
    // Property over many (source, target) pairs: the chosen output covers the destination and the next smaller scale
    // would not.
    for (int w = 200; w <= 233; w += 3) {
      const Bytes file = flatJpeg(w, 150);
      for (const long dw : {1L, 25L, 26L, 27L, 50L, 100L, 150L, 200L}) {
        const long dh = std::max(1L, dw * 150 / w);
        const DecodeOut out = decodeJpeg(file, std::min<long>(dw, w), dh);
        CPPUNIT_ASSERT(!out.failure.failed);
        CPPUNIT_ASSERT(out.scaledW >= out.image.w && out.scaledH >= out.image.h);
        if (out.scaleNum > 1) {
          int pw = 0;
          int ph = 0;
          rawcodec::scaledSizeRaw(file, out.scaleNum - 1, pw, ph);
          CPPUNIT_ASSERT_MESSAGE(
            label(w, 150, dw, dh) + ": a smaller scale would have sufficed", pw < out.image.w || ph < out.image.h
          );
        }
      }
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(JpegScaleTest);
