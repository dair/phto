// Plan 0023 §4.2 / decision 1: target size from the long edge. Never upscale; long side exactly L; short side
// max(1, round(short * L / long)) with ties rounding half up.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <algorithm>
#include <string>

#include "PixelSupport.h"

using namespace pixel_test;

namespace {

struct Row {
  long long w, h, edge, outW, outH;
};

std::string label(long long w, long long h, long long edge) {
  return std::to_string(w) + "x" + std::to_string(h) + " L=" + std::to_string(edge);
}

// Independent integer reference of decision 1.
Dim reference(long long w, long long h, long long edge) {
  if (std::max(w, h) <= edge) {
    return {w, h};
  }
  const long long longSide = std::max(w, h);
  const long long shortSide = std::min(w, h);
  const long long shortOut = std::max<long long>(1, (2 * shortSide * edge + longSide) / (2 * longSide));
  return w >= h ? Dim{edge, shortOut} : Dim{shortOut, edge};
}

} // namespace

class TargetSizeTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(TargetSizeTest);
  CPPUNIT_TEST(testNoUpscale);
  CPPUNIT_TEST(testExactLongEdgeLandscapeAndPortrait);
  CPPUNIT_TEST(testRoundingTiesGoUp);
  CPPUNIT_TEST(testNearTiesRoundToNearest);
  CPPUNIT_TEST(testShortSideNeverBelowOne);
  CPPUNIT_TEST(testExtremeAspectRatios);
  CPPUNIT_TEST(testSquareAndTinySources);
  CPPUNIT_TEST(testLargeValuesDoNotOverflow);
  CPPUNIT_TEST(testExhaustiveSweepMatchesReference);
  CPPUNIT_TEST(testSweepInvariants);
  CPPUNIT_TEST(testZeroArgumentsGiveEmptyExtent);
  CPPUNIT_TEST_SUITE_END();

  static void check(const Row& r) {
    const Dim got = targetSize(r.w, r.h, r.edge);
    const std::string msg = label(r.w, r.h, r.edge) + " -> got " + std::to_string(got.w) + "x" + std::to_string(got.h) +
                            ", want " + std::to_string(r.outW) + "x" + std::to_string(r.outH);
    CPPUNIT_ASSERT_MESSAGE(msg, got == (Dim{r.outW, r.outH}));
  }

public:
  void testNoUpscale() {
    for (const Row& r : {
           Row{100, 50, 200, 100, 50},
           Row{200, 100, 200, 200, 100}, // long edge equals L: unchanged
           Row{50, 100, 100, 50, 100},
           Row{1, 1, 1, 1, 1},
           Row{1, 1, 4096, 1, 1},
           Row{640, 480, 1600, 640, 480},
           Row{480, 640, 640, 480, 640},
         }) {
      check(r);
    }
  }

  void testExactLongEdgeLandscapeAndPortrait() {
    for (const Row& r : {
           Row{4000, 3000, 1600, 1600, 1200},
           Row{3000, 4000, 1600, 1200, 1600},
           Row{4000, 3000, 256, 256, 192},
           Row{3000, 4000, 256, 192, 256},
           Row{201, 100, 200, 200, 100}, // 99.50 -> 100 (just above the tie)
           Row{100, 201, 200, 100, 200},
           Row{1920, 1080, 640, 640, 360},
           Row{1080, 1920, 640, 360, 640},
         }) {
      check(r);
    }
  }

  void testRoundingTiesGoUp() {
    // short * L / long is exactly k + 0.5: half-up gives k + 1 (banker's rounding would give 2 for 2.5).
    for (const Row& r : {
           Row{6, 3, 5, 5, 3},        // 2.5 -> 3
           Row{3, 6, 5, 3, 5},        // portrait
           Row{4, 3, 2, 2, 2},        // 1.5 -> 2
           Row{1000, 250, 10, 10, 3}, // 2.5 -> 3
           Row{20, 1, 10, 10, 1},     // 0.5 -> 1
           Row{10, 7, 5, 5, 4},       // 3.5 -> 4
           Row{10, 5, 3, 3, 2},       // 1.5 -> 2
           Row{8, 3, 5, 5, 2},        // 1.875 -> 2 (not a tie, control)
         }) {
      check(r);
    }
  }

  void testNearTiesRoundToNearest() {
    for (const Row& r : {
           Row{1000, 249, 10, 10, 2}, // 2.49 -> 2
           Row{1000, 251, 10, 10, 3}, // 2.51 -> 3
           Row{1000, 749, 10, 10, 7}, // 7.49 -> 7
           Row{1000, 751, 10, 10, 8}, // 7.51 -> 8
         }) {
      check(r);
    }
  }

  void testShortSideNeverBelowOne() {
    for (const Row& r : {
           Row{10000, 1, 10, 10, 1},   // 0.001
           Row{10000, 3, 100, 100, 1}, // 0.03
           Row{1, 10000, 10, 1, 10},
           Row{3, 10000, 100, 1, 100},
           Row{100, 49, 1, 1, 1}, // 0.49 -> 0 -> 1
           Row{49, 100, 1, 1, 1},
           Row{100, 50, 1, 1, 1}, // 0.5 tie -> 1
         }) {
      check(r);
    }
  }

  void testExtremeAspectRatios() {
    for (const Row& r : {
           Row{100000, 1, 2048, 2048, 1},
           Row{1, 100000, 2048, 1, 2048},
           Row{65535, 2, 4096, 4096, 1},
           Row{100000, 70000, 4096, 4096, 2867}, // 2867.2
           Row{70000, 100000, 4096, 2867, 4096},
         }) {
      check(r);
    }
  }

  void testSquareAndTinySources() {
    for (const Row& r : {
           Row{500, 500, 100, 100, 100},
           Row{101, 101, 100, 100, 100},
           Row{100, 100, 100, 100, 100},
           Row{2, 1, 1, 1, 1},
           Row{1, 2, 1, 1, 1},
           Row{3, 2, 2, 2, 1}, // 1.33 -> 1
           Row{2, 3, 2, 1, 2},
         }) {
      check(r);
    }
  }

  void testLargeValuesDoNotOverflow() {
    // short * L would overflow 32 bits (about 4e15) and 31-bit arithmetic must not be used.
    check(Row{2000000000, 1999999999, 2000000, 2000000, 2000000});
    check(Row{2000000000, 1000000000, 2000000, 2000000, 1000000});
    check(Row{1000000000, 2000000000, 3, 2, 3}); // 1.5 -> 2
  }

  void testExhaustiveSweepMatchesReference() {
    for (long long w = 1; w <= 40; ++w) {
      for (long long h = 1; h <= 40; ++h) {
        for (long long edge = 1; edge <= 45; ++edge) {
          const Dim want = reference(w, h, edge);
          check(Row{w, h, edge, want.w, want.h});
        }
      }
    }
  }

  void testZeroArgumentsGiveEmptyExtent() {
    // Error form of targetSize: {0, 0} for any zero (or unrepresentable) argument.
    for (const Row& r :
         {Row{0, 10, 5, 0, 0}, Row{10, 0, 5, 0, 0}, Row{10, 10, 0, 0, 0}, Row{0, 0, 0, 0, 0}, Row{-1, 10, 5, 0, 0}}) {
      check(r);
    }
  }

  void testSweepInvariants() {
    for (long long w : {1LL, 2LL, 7LL, 97LL, 640LL, 4003LL, 12000LL}) {
      for (long long h : {1LL, 3LL, 11LL, 480LL, 3001LL, 9000LL}) {
        for (long long edge : {1LL, 2LL, 5LL, 64LL, 100LL, 1600LL, 20000LL}) {
          const Dim d = targetSize(w, h, edge);
          const std::string msg = label(w, h, edge);
          CPPUNIT_ASSERT_MESSAGE(msg, d.w >= 1 && d.h >= 1);
          CPPUNIT_ASSERT_MESSAGE(msg, d.w <= w && d.h <= h);
          CPPUNIT_ASSERT_EQUAL_MESSAGE(msg, std::min(edge, std::max(w, h)), std::max(d.w, d.h));
          // The long side of the output is the long side of the source (a square stays square).
          CPPUNIT_ASSERT_MESSAGE(msg, (w >= h) == (d.w >= d.h) || w == h || d.w == d.h);
        }
      }
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(TargetSizeTest);
