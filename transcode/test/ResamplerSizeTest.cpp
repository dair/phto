// Plan 0023 §4.2 / decisions 1-2: the resampler's output geometry is exactly targetSize() for every source size
// (primes, 1xN, Nx1, k = 1 and large k), channel count is preserved, and a source that already fits is unchanged.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <string>
#include <vector>

#include "PixelFixtures.h"
#include "PixelSupport.h"

using namespace pixel_test;

namespace {

struct Case {
  int w, h;
  long edge;
};

std::string label(const Case& c, int ch) {
  return std::to_string(c.w) + "x" + std::to_string(c.h) + "x" + std::to_string(ch) + " L=" + std::to_string(c.edge);
}

void expectExactSize(const Case& c, int ch) {
  const Img src = horizontalRamp(c.w, c.h, ch, 10, 240);
  const ResampleResult r = resample(src, c.edge);
  const Dim want = targetSize(c.w, c.h, c.edge);
  CPPUNIT_ASSERT_MESSAGE(label(c, ch) + ": status", r.status == Status::Ok);
  CPPUNIT_ASSERT_EQUAL_MESSAGE(label(c, ch) + ": width", static_cast<int>(want.w), r.image.w);
  CPPUNIT_ASSERT_EQUAL_MESSAGE(label(c, ch) + ": height", static_cast<int>(want.h), r.image.h);
  CPPUNIT_ASSERT_EQUAL_MESSAGE(label(c, ch) + ": channels", ch, r.image.ch);
  CPPUNIT_ASSERT_EQUAL_MESSAGE(
    label(c, ch) + ": buffer size", static_cast<std::size_t>(want.w * want.h * ch), r.image.px.size()
  );
}

} // namespace

class ResamplerSizeTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(ResamplerSizeTest);
  CPPUNIT_TEST(testOutputSizeEqualsTargetSizeForManyPairs);
  CPPUNIT_TEST(testPrimeDimensions);
  CPPUNIT_TEST(testOnePixelWideAndHighSources);
  CPPUNIT_TEST(testBoxFactorOneVersusLarge);
  CPPUNIT_TEST(testChannelCountPreserved);
  CPPUNIT_TEST(testSweepOfSmallSizes);
  CPPUNIT_TEST(testNoUpscaleReturnsSourceUnchanged);
  CPPUNIT_TEST(testSingleBoxBlockCoversWholeImage);
  CPPUNIT_TEST_SUITE_END();

public:
  void testOutputSizeEqualsTargetSizeForManyPairs() {
    for (const Case& c : std::vector<Case>{
           {640, 480, 100},
           {480, 640, 100},
           {640, 480, 320},
           {640, 480, 639},
           {640, 480, 640},
           {640, 480, 641},
           {1024, 768, 256},
           {768, 1024, 256},
           {800, 800, 64},
           {801, 799, 64},
           {1000, 1, 100},
           {1, 1000, 100},
           {3000, 2000, 75},
           {2000, 3000, 75},
         }) {
      expectExactSize(c, 3);
    }
  }

  void testPrimeDimensions() {
    for (const Case& c : std::vector<Case>{
           {997, 601, 61},
           {601, 997, 61},
           {997, 991, 13},
           {13, 17, 7},
           {251, 257, 100},
           {257, 251, 100},
           {101, 103, 2},
         }) {
      expectExactSize(c, 1);
      expectExactSize(c, 4);
    }
  }

  void testOnePixelWideAndHighSources() {
    for (const Case& c : std::vector<Case>{
           {1, 1, 1},
           {1, 1, 100},
           {1, 500, 50},
           {500, 1, 50},
           {1, 500, 1},
           {500, 1, 1},
           {1, 7, 3},
           {7, 1, 3},
           {1, 2, 1},
           {2, 1, 1},
           {1, 5000, 7},
           {5000, 1, 7},
         }) {
      for (int ch : {1, 3, 4}) {
        expectExactSize(c, ch);
      }
    }
  }

  void testBoxFactorOneVersusLarge() {
    // k = floor(min(srcW / (2 dstW), srcH / (2 dstH))): k = 1 when the source is under twice the target.
    for (const Case& c : std::vector<Case>{
           {150, 100, 100},   // k = 1 (ratio 1.5)
           {199, 133, 100},   // k = 1 (just under twice the target)
           {200, 133, 100},   // k = 1 (short axis: 133 / 134 < 1)
           {400, 300, 100},   // k = 2
           {1000, 800, 100},  // k = 5
           {2000, 2000, 10},  // k = 100
           {1999, 1999, 10},  // k = 99, partial edge blocks
           {2048, 1536, 128}, // k = 8
           {1501, 1001, 75},  // partial blocks on both axes
         }) {
      expectExactSize(c, 1);
      expectExactSize(c, 3);
    }
  }

  void testChannelCountPreserved() {
    for (int ch : {1, 3, 4}) {
      for (const Case& c : std::vector<Case>{{300, 200, 60}, {200, 300, 150}, {50, 40, 100}}) {
        expectExactSize(c, ch);
      }
    }
  }

  void testSweepOfSmallSizes() {
    for (int w = 1; w <= 24; w += 1) {
      for (int h = 1; h <= 24; h += 3) {
        for (long edge : {1L, 2L, 3L, 5L, 8L, 23L, 30L}) {
          expectExactSize(Case{w, h, edge}, 1);
        }
      }
    }
  }

  void testNoUpscaleReturnsSourceUnchanged() {
    // max(w, h) <= L: output has the source size. With a ratio of 1 the Lanczos kernel is a delta at the sample
    // points, so the pixels are expected to be byte-identical too (decision 3: weights normalised, no blur at 1:1).
    for (int ch : {1, 3, 4}) {
      for (const Case& c : std::vector<Case>{{60, 40, 60}, {60, 40, 61}, {60, 40, 4096}, {1, 1, 10}, {7, 3, 7}}) {
        const Img src = asymmetricScene(c.w, c.h, ch);
        const ResampleResult r = resample(src, c.edge);
        CPPUNIT_ASSERT_MESSAGE(label(c, ch), r.status == Status::Ok);
        CPPUNIT_ASSERT_MESSAGE(label(c, ch) + ": " + describeDiff(r.image, src), r.image == src);
      }
    }
  }

  void testSingleBoxBlockCoversWholeImage() {
    // 1xN reduced to 1xM and Nx1 to Mx1 keep the degenerate axis at exactly one pixel.
    for (long edge : {2L, 9L, 33L}) {
      const ResampleResult tall = resample(horizontalRamp(1, 400, 3, 0, 255), edge);
      CPPUNIT_ASSERT(tall.status == Status::Ok);
      CPPUNIT_ASSERT_EQUAL(1, tall.image.w);
      CPPUNIT_ASSERT_EQUAL(static_cast<int>(edge), tall.image.h);
      const ResampleResult wide = resample(verticalRamp(400, 1, 3, 0, 255), edge);
      CPPUNIT_ASSERT(wide.status == Status::Ok);
      CPPUNIT_ASSERT_EQUAL(1, wide.image.h);
      CPPUNIT_ASSERT_EQUAL(static_cast<int>(edge), wide.image.w);
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(ResamplerSizeTest);
