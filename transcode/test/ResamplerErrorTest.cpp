// Plan 0023 §8.2 / decisions 7-8: invalid input is a reported error (never UB, never a crash), and cooperative
// cancellation is polled once per input row and gives a result distinct from an error.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <climits>
#include <string>
#include <vector>

#include "PixelFixtures.h"
#include "PixelSupport.h"

using namespace pixel_test;

namespace {

struct Geo {
  int w, h, ch;
  long edge;
};

std::string label(const Geo& g, long rows) {
  return std::to_string(g.w) + "x" + std::to_string(g.h) + "x" + std::to_string(g.ch) + " L=" + std::to_string(g.edge) +
         " rows=" + std::to_string(rows);
}

const std::vector<Geo>& geometries() {
  static const std::vector<Geo> g = {
    {64, 48, 3, 16},  // k = 1..2, real reduction
    {10, 10, 1, 10},  // no resize needed
    {1, 1, 4, 1},     // minimum
    {200, 3, 1, 50},  // thin
    {100, 100, 4, 5}, // large k
    {97, 89, 3, 13},  // primes
  };
  return g;
}

} // namespace

class ResamplerErrorTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(ResamplerErrorTest);
  CPPUNIT_TEST(testExactRowCountSucceeds);
  CPPUNIT_TEST(testTooFewRowsIsAnError);
  CPPUNIT_TEST(testTooManyRowsIsAnError);
  CPPUNIT_TEST(testZeroRowsIsAnError);
  CPPUNIT_TEST(testZeroDimensionsAreErrors);
  CPPUNIT_TEST(testNegativeDimensionsAreErrors);
  CPPUNIT_TEST(testUnsupportedChannelCountsAreErrors);
  CPPUNIT_TEST(testSizeOverflowIsAnErrorBeforeAllocation);
  CPPUNIT_TEST(testImageCreationValidatesGeometry);
  CPPUNIT_TEST(testCancelPolledOncePerInputRow);
  CPPUNIT_TEST(testCancelAtAnyRowGivesCancelledNotError);
  CPPUNIT_TEST(testLongEdgeZeroIsAnError);
  CPPUNIT_TEST(testCancelWithoutBoxStage);
  CPPUNIT_TEST(testNoCancelCompletes);
  CPPUNIT_TEST_SUITE_END();

public:
  void testExactRowCountSucceeds() {
    for (const Geo& g : geometries()) {
      const ResampleResult r = resampleRowCount(g.w, g.h, g.ch, g.edge, g.h);
      CPPUNIT_ASSERT_MESSAGE(label(g, g.h), r.status == Status::Ok);
    }
  }

  void testTooFewRowsIsAnError() {
    for (const Geo& g : geometries()) {
      for (long rows : {1L, static_cast<long>(g.h) - 1}) {
        if (rows < 1 || rows >= g.h) {
          continue;
        }
        const ResampleResult r = resampleRowCount(g.w, g.h, g.ch, g.edge, rows);
        CPPUNIT_ASSERT_MESSAGE(label(g, rows), r.status == Status::Error);
      }
    }
  }

  void testTooManyRowsIsAnError() {
    for (const Geo& g : geometries()) {
      for (long extra : {1L, 2L, 100L}) {
        const ResampleResult r = resampleRowCount(g.w, g.h, g.ch, g.edge, g.h + extra);
        CPPUNIT_ASSERT_MESSAGE(label(g, g.h + extra), r.status == Status::Error);
      }
    }
  }

  void testZeroRowsIsAnError() {
    for (const Geo& g : geometries()) {
      CPPUNIT_ASSERT_MESSAGE(label(g, 0), resampleRowCount(g.w, g.h, g.ch, g.edge, 0).status == Status::Error);
    }
  }

  void testZeroDimensionsAreErrors() {
    for (const Geo& g : std::vector<Geo>{{0, 10, 3, 5}, {10, 0, 3, 5}, {0, 0, 3, 5}, {0, 0, 1, 1}, {0, 5, 4, 100}}) {
      CPPUNIT_ASSERT_MESSAGE(label(g, 0), resampleGeometry(g.w, g.h, g.ch, g.edge).status == Status::Error);
    }
  }

  void testNegativeDimensionsAreErrors() {
    for (const Geo& g : std::vector<Geo>{{-1, 10, 3, 5}, {10, -1, 3, 5}, {-5, -5, 1, 5}, {INT_MIN, 4, 3, 5}}) {
      CPPUNIT_ASSERT_MESSAGE(label(g, 0), resampleGeometry(g.w, g.h, g.ch, g.edge).status == Status::Error);
    }
  }

  void testUnsupportedChannelCountsAreErrors() {
    // Image is 8-bit gray (1), RGB (3) or RGBA (4) only.
    for (int ch : {0, 2, 5, 8, -1}) {
      CPPUNIT_ASSERT_MESSAGE("ch=" + std::to_string(ch), resampleGeometry(16, 16, ch, 8).status == Status::Error);
    }
  }

  void testSizeOverflowIsAnErrorBeforeAllocation() {
    // w * h * channels exceeds 64 bits: must be rejected up front, not wrapped to a small allocation.
    const long long max32 = 4294967295LL;
    for (int ch : {3, 4}) {
      CPPUNIT_ASSERT_MESSAGE(
        "max x max, ch " + std::to_string(ch), resampleGeometry(max32, max32, ch, 100).status == Status::Error
      );
      CPPUNIT_ASSERT_MESSAGE(
        "max x 2^31, ch " + std::to_string(ch), resampleGeometry(max32, 1LL << 31, ch, 100).status == Status::Error
      );
    }
    CPPUNIT_ASSERT(resampleGeometry(1LL << 31, max32, 4, 100).status == Status::Error);
  }

  void testImageCreationValidatesGeometry() {
    const long long max32 = 4294967295LL;
    for (int ch : {1, 3, 4}) {
      CPPUNIT_ASSERT(createImage(1, 1, ch) == Status::Ok);
      CPPUNIT_ASSERT(createImage(17, 5, ch) == Status::Ok);
      CPPUNIT_ASSERT(createImage(0, 5, ch) == Status::Error);
      CPPUNIT_ASSERT(createImage(5, 0, ch) == Status::Error);
    }
    CPPUNIT_ASSERT(createImage(max32, max32, 3) == Status::Error);
    CPPUNIT_ASSERT(createImage(max32, max32, 4) == Status::Error);
    CPPUNIT_ASSERT(createImage(max32, 1LL << 31, 4) == Status::Error);
    CPPUNIT_ASSERT(createImage(4, 4, 0) == Status::Error);
    CPPUNIT_ASSERT(createImage(4, 4, 2) == Status::Error);
    CPPUNIT_ASSERT(createImage(4, 4, 5) == Status::Error);
  }

  void testCancelPolledOncePerInputRow() {
    // Decision 7 / ruling: polled at least once per input row (the exact number is not specified).
    for (const Geo& g : geometries()) {
      const ResampleResult r = resampleCancelAt(noise(g.w, g.h, g.ch, 5), g.edge, 0);
      CPPUNIT_ASSERT_MESSAGE(label(g, g.h) + " status", r.status == Status::Ok);
      CPPUNIT_ASSERT_MESSAGE(label(g, g.h) + " polls=" + std::to_string(r.polls), r.polls >= g.h);
    }
  }

  void testCancelAtAnyRowGivesCancelledNotError() {
    const Geo g{64, 48, 3, 16};
    const Img src = noise(g.w, g.h, g.ch, 6);
    for (long at : {1L, 2L, 17L, 24L, 47L, 48L}) {
      const ResampleResult r = resampleCancelAt(src, g.edge, at);
      CPPUNIT_ASSERT_MESSAGE("cancel at poll " + std::to_string(at), r.status == Status::Cancelled);
    }
  }

  void testLongEdgeZeroIsAnError() {
    // targetSize reports {0, 0}; the resampler rejects the resulting zero destination.
    CPPUNIT_ASSERT(targetSize(100, 50, 0) == (Dim{0, 0}));
    CPPUNIT_ASSERT(targetSize(100, 50, -1) == (Dim{0, 0}));
    CPPUNIT_ASSERT(targetSize(0, 50, 10) == (Dim{0, 0}));
    CPPUNIT_ASSERT(targetSize(100, 0, 10) == (Dim{0, 0}));
    for (int ch : {1, 3, 4}) {
      CPPUNIT_ASSERT(resample(flatImage(40, 30, ch, 9), 0).status == Status::Error);
      CPPUNIT_ASSERT(resample(flatImage(40, 30, ch, 9), -5).status == Status::Error);
      CPPUNIT_ASSERT(resampleGeometry(40, 30, ch, 0).status == Status::Error);
    }
  }

  void testCancelWithoutBoxStage() {
    // k = 1 (no box reduction) and a no-upscale pass-through both poll per row as well.
    for (const Geo& g : std::vector<Geo>{{150, 100, 3, 100}, {40, 30, 1, 100}}) {
      const Img src = noise(g.w, g.h, g.ch, 8);
      CPPUNIT_ASSERT(resampleCancelAt(src, g.edge, 1).status == Status::Cancelled);
      CPPUNIT_ASSERT(resampleCancelAt(src, g.edge, g.h / 2).status == Status::Cancelled);
    }
  }

  void testNoCancelCompletes() {
    const Img src = noise(120, 80, 4, 9);
    const ResampleResult withHook = resampleCancelAt(src, 40, 0);
    CPPUNIT_ASSERT(withHook.status == Status::Ok);
    // The cancellation hook must not change the pixels.
    CPPUNIT_ASSERT(withHook.image == resample(src, 40).image);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(ResamplerErrorTest);
