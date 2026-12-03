// Plan 0023 §8.1: memory estimates for the HEIC and NEF paths are monotonic in the decoded size and the target, ordered
// the way the plan's table orders the paths, never wrap on absurd input, and flag invalid selections with SIZE_MAX.
// Absolute calibration belongs to step 5 (plan 0027 TC-R01); only the initial §8.1 per-pixel floors are asserted.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <cstddef>
#include <limits>

#include "HeicNefSupport.h"
#include "HeicTestUtil.h"
#include "NefSelectCommon.h"

using namespace hn_test;
using namespace nefsel;

namespace {

constexpr HeicSel PRIMARY{false, 0};
constexpr HeicSel THUMB0{true, 0};

HeicProbeIn heic(long w, long h, bool alpha = false) {
  return {{w, h}, {{w / 4, h / 4}}, alpha};
}

NefSel kind(NefKind k, int index = 0, int scale = 8) {
  NefSel s;
  s.kind = k;
  s.index = index;
  s.scaleNum = scale;
  return s;
}

std::string n(std::size_t v) {
  return std::to_string(v);
}

} // namespace

class HeicNefEstimateTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(HeicNefEstimateTest);
  CPPUNIT_TEST(testHeicEstimateGrowsWithTheSourceSize);
  CPPUNIT_TEST(testHeicEstimateGrowsWithTheTarget);
  CPPUNIT_TEST(testHeicAlphaCostsMoreThanOpaque);
  CPPUNIT_TEST(testHeicThumbnailIsCheaperThanPrimary);
  CPPUNIT_TEST(testHeicEstimateCoversTheInitialSixBytesPerPixelFigure);
  CPPUNIT_TEST(testHeicEstimateStaysWithinAPlausibleCeiling);
  CPPUNIT_TEST(testHeicInvalidSelectionIsSizeMax);
  CPPUNIT_TEST(testHeicAbsurdDimensionsDoNotWrap);
  CPPUNIT_TEST(testNefEstimatesGrowWithTheRawSize);
  CPPUNIT_TEST(testNefFullCostsMoreThanHalfSizeCostsMoreThanAPreview);
  CPPUNIT_TEST(testNefFullCoversTheInitialThirteenBytesPerPixelFigure);
  CPPUNIT_TEST(testNefPreviewEstimateShrinksWithTheDctScale);
  CPPUNIT_TEST(testNefEstimateGrowsWithTheTarget);
  CPPUNIT_TEST(testNefInvalidPreviewIndexIsSizeMax);
  CPPUNIT_TEST(testNefAbsurdDimensionsDoNotWrap);
  CPPUNIT_TEST_SUITE_END();

public:
  void testHeicEstimateGrowsWithTheSourceSize() {
    std::size_t prev = 0;
    for (const long edge : {500L, 1000L, 2000L, 4000L, 8000L}) {
      const std::size_t e = estimateHeic(heic(edge * 3 / 2, edge), PRIMARY, {512, 341});
      CPPUNIT_ASSERT_MESSAGE("edge " + str(edge) + ": " + n(e) + " <= " + n(prev), e > prev);
      prev = e;
    }
  }

  void testHeicEstimateGrowsWithTheTarget() {
    const HeicProbeIn p = heic(6000, 4000);
    CPPUNIT_ASSERT(estimateHeic(p, PRIMARY, {6000, 4000}) > estimateHeic(p, PRIMARY, {512, 341}));
    CPPUNIT_ASSERT(estimateHeic(p, PRIMARY, {2048, 1365}) >= estimateHeic(p, PRIMARY, {512, 341}));
  }

  void testHeicAlphaCostsMoreThanOpaque() {
    CPPUNIT_ASSERT(
      estimateHeic(heic(4000, 3000, true), PRIMARY, {512, 384}) >
      estimateHeic(heic(4000, 3000, false), PRIMARY, {512, 384})
    );
  }

  void testHeicThumbnailIsCheaperThanPrimary() {
    const HeicProbeIn p = heic(4000, 3000);
    CPPUNIT_ASSERT(estimateHeic(p, THUMB0, {250, 188}) < estimateHeic(p, PRIMARY, {250, 188}));
  }

  void testHeicEstimateCoversTheInitialSixBytesPerPixelFigure() {
    const std::size_t e = estimateHeic(heic(4000, 3000), PRIMARY, {512, 384});
    CPPUNIT_ASSERT_MESSAGE("12 MP HEIC estimate " + n(e), e >= 6ull * 4000 * 3000);
  }

  void testHeicEstimateStaysWithinAPlausibleCeiling() {
    const std::size_t e = estimateHeic(heic(4000, 3000), PRIMARY, {512, 384});
    CPPUNIT_ASSERT_MESSAGE("12 MP HEIC estimate " + n(e), e <= 40ull * 4000 * 3000);
  }

  void testHeicInvalidSelectionIsSizeMax() {
    CPPUNIT_ASSERT_EQUAL(
      std::numeric_limits<std::size_t>::max(), estimateHeic(heic(100, 100), HeicSel{true, 9}, {50, 50})
    );
  }

  void testHeicAbsurdDimensionsDoNotWrap() {
    const std::size_t big = estimateHeic(heic(60000, 60000), PRIMARY, {512, 512});
    CPPUNIT_ASSERT_MESSAGE("60000x60000: " + n(big), big >= 6ull * 60000 * 60000);
    const std::size_t huge = estimateHeic(heic(4000000000L, 4000000000L), PRIMARY, {512, 512});
    CPPUNIT_ASSERT_MESSAGE("4e9 x 4e9 wrapped: " + n(huge), huge >= big);
    const std::size_t hugeAlpha =
      estimateHeic(heic(4000000000L, 4000000000L, true), PRIMARY, {4000000000L, 4000000000L});
    CPPUNIT_ASSERT_MESSAGE("4e9 x 4e9 destination wrapped: " + n(hugeAlpha), hugeAlpha >= big);
  }

  void testNefEstimatesGrowWithTheRawSize() {
    for (const NefKind k : {NefKind::HalfSize, NefKind::Full}) {
      std::size_t prev = 0;
      for (const long edge : {1000L, 2000L, 4000L, 8000L}) {
        const NefProbeIn p = probe({edge * 4 / 3, edge}, {});
        const std::size_t e = estimateNef(p, kind(k), {512, 384});
        CPPUNIT_ASSERT_MESSAGE(kindName(k) + " edge " + str(edge) + ": " + n(e) + " <= " + n(prev), e > prev);
        prev = e;
      }
    }
  }

  void testNefFullCostsMoreThanHalfSizeCostsMoreThanAPreview() {
    const NefProbeIn p = probe({8256, 5504}, {{true, {1024, 680}}});
    const std::size_t full = estimateNef(p, kind(NefKind::Full), {512, 341});
    const std::size_t half = estimateNef(p, kind(NefKind::HalfSize), {512, 341});
    const std::size_t prev = estimateNef(p, kind(NefKind::Preview, 0, 8), {512, 341});
    CPPUNIT_ASSERT_MESSAGE("full " + n(full) + " half " + n(half), full > half);
    CPPUNIT_ASSERT_MESSAGE("half " + n(half) + " preview " + n(prev), half > prev);
  }

  void testNefFullCoversTheInitialThirteenBytesPerPixelFigure() {
    const std::size_t e = estimateNef(probe({8256, 5504}, {}), kind(NefKind::Full), {2048, 1365});
    CPPUNIT_ASSERT_MESSAGE("45.7 MP full estimate " + n(e), e >= 13ull * 8256 * 5504);
  }

  void testNefPreviewEstimateShrinksWithTheDctScale() {
    const NefProbeIn p = probe({3039, 2014}, {{true, {3008, 2000}}});
    const std::size_t full = estimateNef(p, kind(NefKind::Preview, 0, 8), {3008, 2000});
    const std::size_t half = estimateNef(p, kind(NefKind::Preview, 0, 4), {1504, 1000});
    const std::size_t small = estimateNef(p, kind(NefKind::Preview, 0, 2), {752, 500});
    CPPUNIT_ASSERT_MESSAGE("8/8 " + n(full) + " 4/8 " + n(half), full >= half);
    CPPUNIT_ASSERT_MESSAGE("4/8 " + n(half) + " 2/8 " + n(small), half >= small);
    CPPUNIT_ASSERT_MESSAGE("8/8 must exceed 2/8", full > small);
  }

  void testNefEstimateGrowsWithTheTarget() {
    const NefProbeIn p = probe({6000, 4000}, {});
    CPPUNIT_ASSERT(estimateNef(p, kind(NefKind::Full), {6000, 4000}) > estimateNef(p, kind(NefKind::Full), {512, 341}));
    CPPUNIT_ASSERT(
      estimateNef(p, kind(NefKind::HalfSize), {3000, 2000}) > estimateNef(p, kind(NefKind::HalfSize), {512, 341})
    );
  }

  void testNefInvalidPreviewIndexIsSizeMax() {
    const NefProbeIn p = probe({4000, 3000}, {{true, {640, 480}}});
    CPPUNIT_ASSERT_EQUAL(
      std::numeric_limits<std::size_t>::max(), estimateNef(p, kind(NefKind::Preview, 4, 8), {512, 384})
    );
  }

  void testNefAbsurdDimensionsDoNotWrap() {
    const std::size_t big = estimateNef(probe({60000, 60000}, {}), kind(NefKind::Full), {512, 512});
    CPPUNIT_ASSERT_MESSAGE("60000x60000: " + n(big), big >= 13ull * 60000 * 60000);
    const std::size_t huge = estimateNef(probe({4000000000L, 4000000000L}, {}), kind(NefKind::Full), {512, 512});
    CPPUNIT_ASSERT_MESSAGE("4e9 x 4e9 wrapped: " + n(huge), huge >= big);
    const std::size_t hugeHalf =
      estimateNef(probe({4000000000L, 4000000000L}, {}), kind(NefKind::HalfSize), {512, 512});
    CPPUNIT_ASSERT_MESSAGE(
      "4e9 x 4e9 half wrapped: " + n(hugeHalf),
      hugeHalf >= estimateNef(probe({60000, 60000}, {}), kind(NefKind::HalfSize), {512, 512})
    );
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(HeicNefEstimateTest);
