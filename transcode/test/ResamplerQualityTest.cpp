// Plan 0023 §4.2 / decision 3: image quality of the box + Lanczos-3 resampler: exact flat fields, monotonic
// gradients, mirror symmetry, mid-grey for fine checkerboards, clamped (never wrapped) overshoot.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <cmath>
#include <string>

#include "PixelFixtures.h"
#include "PixelSupport.h"

using namespace pixel_test;

namespace {

struct Size {
  int w, h;
  long edge;
};

std::string label(const Size& s, int ch) {
  return std::to_string(s.w) + "x" + std::to_string(s.h) + "x" + std::to_string(ch) + " L=" + std::to_string(s.edge);
}

Img mustResample(const Img& src, long edge, const std::string& msg) {
  const ResampleResult r = resample(src, edge);
  CPPUNIT_ASSERT_MESSAGE(msg + ": status", r.status == Status::Ok);
  return r.image;
}

} // namespace

class ResamplerQualityTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(ResamplerQualityTest);
  CPPUNIT_TEST(testFlatFieldIsExactForEveryChannelCountAndValue);
  CPPUNIT_TEST(testFlatFieldWithDistinctChannelValues);
  CPPUNIT_TEST(testHorizontalGradientIsMonotonicAndLinear);
  CPPUNIT_TEST(testVerticalGradientIsMonotonicAndLinear);
  CPPUNIT_TEST(testRgbGradientKeepsChannelsEqual);
  CPPUNIT_TEST(testMirroredInputGivesMirroredOutput);
  CPPUNIT_TEST(testMirrorSymmetryWithPartialBoxBlocks);
  CPPUNIT_TEST(testFineCheckerboardApproachesMidGrey);
  CPPUNIT_TEST(testCoarserCheckerboardStaysBounded);
  CPPUNIT_TEST(testStepEdgeIsClampedNotWrapped);
  CPPUNIT_TEST(testDeterministic);
  CPPUNIT_TEST(testHighContrastNoiseKeepsGeometryAndRange);
  CPPUNIT_TEST_SUITE_END();

public:
  void testFlatFieldIsExactForEveryChannelCountAndValue() {
    // Decision 3: a flat field maps to exactly the same value (weights are normalised per output pixel).
    const Size sizes[] = {
      {640, 480, 100},
      {200, 150, 100},
      {97, 89, 13},
      {50, 40, 100},
      {1, 1, 8},
      {1, 300, 20},
      {301, 1, 20},
      {1999, 7, 31},
      {333, 333, 3}
    };
    for (const Size& s : sizes) {
      for (int ch : {1, 3, 4}) {
        for (int v : {0, 1, 127, 255}) {
          // RGBA uses an opaque alpha: translucent flat fields are covered in ResamplerAlphaTest.
          const auto b = static_cast<std::uint8_t>(v);
          const Img in = ch == 4 ? flatChannels(s.w, s.h, {b, b, b, 255}) : flatImage(s.w, s.h, ch, b);
          const Img out = mustResample(in, s.edge, label(s, ch));
          const Img want = ch == 4 ? flatChannels(out.w, out.h, {b, b, b, 255}) : flatImage(out.w, out.h, ch, b);
          CPPUNIT_ASSERT_MESSAGE(
            label(s, ch) + " value " + std::to_string(v) + ": " + describeDiff(out, want), out == want
          );
        }
      }
    }
  }

  void testFlatFieldWithDistinctChannelValues() {
    for (const Size& s : {Size{500, 300, 50}, Size{120, 90, 100}, Size{77, 191, 11}}) {
      const Img rgb = mustResample(flatChannels(s.w, s.h, {0, 128, 255}), s.edge, label(s, 3));
      CPPUNIT_ASSERT(rgb == flatChannels(rgb.w, rgb.h, {0, 128, 255}));
      const Img rgba = mustResample(flatChannels(s.w, s.h, {255, 1, 127, 255}), s.edge, label(s, 4));
      CPPUNIT_ASSERT(rgba == flatChannels(rgba.w, rgba.h, {255, 1, 127, 255}));
    }
  }

  void checkRamp(const Img& out, bool horizontal, int lo, int hi, int srcLen, const std::string& msg) {
    const int len = horizontal ? out.w : out.h;
    for (int c = 0; c < out.ch; ++c) {
      int prev = -1;
      for (int i = 0; i < len; ++i) {
        const int v = horizontal ? out.at(i, out.h / 2, c) : out.at(out.w / 2, i, c);
        CPPUNIT_ASSERT_MESSAGE(msg + ": monotonic at " + std::to_string(i), v >= prev);
        prev = v;
        // Ideal value at the source position of this output pixel centre.
        const double pos = (i + 0.5) * srcLen / len - 0.5;
        const double ideal = lo + (hi - lo) * pos / (srcLen - 1);
        CPPUNIT_ASSERT_MESSAGE(msg + ": near-linear at " + std::to_string(i), std::abs(v - ideal) <= 3.0);
      }
    }
  }

  void testHorizontalGradientIsMonotonicAndLinear() {
    for (const Size& s :
         {Size{1000, 100, 100}, Size{1000, 100, 250}, Size{640, 64, 160}, Size{999, 50, 37}, Size{300, 20, 200}}) {
      const Img out = mustResample(horizontalRamp(s.w, s.h, 1, 40, 215), s.edge, label(s, 1));
      checkRamp(out, true, 40, 215, s.w, label(s, 1));
      // All rows of a horizontal gradient are equal up to float rounding at a .5 tie (one level).
      for (int y = 1; y < out.h; ++y) {
        for (int x = 0; x < out.w; ++x) {
          CPPUNIT_ASSERT_MESSAGE(label(s, 1) + ": rows differ", std::abs(out.at(x, 0, 0) - out.at(x, y, 0)) <= 1);
        }
      }
    }
  }

  void testVerticalGradientIsMonotonicAndLinear() {
    for (const Size& s : {Size{100, 1000, 100}, Size{50, 999, 37}, Size{20, 640, 160}, Size{200, 300, 150}}) {
      const Img out = mustResample(verticalRamp(s.w, s.h, 1, 40, 215), s.edge, label(s, 1));
      checkRamp(out, false, 40, 215, s.h, label(s, 1));
      for (int x = 1; x < out.w; ++x) {
        for (int y = 0; y < out.h; ++y) {
          CPPUNIT_ASSERT_MESSAGE(label(s, 1) + ": columns differ", std::abs(out.at(0, y, 0) - out.at(x, y, 0)) <= 1);
        }
      }
    }
  }

  void testRgbGradientKeepsChannelsEqual() {
    const Img out = mustResample(horizontalRamp(800, 40, 3, 20, 230), 100, "rgb ramp");
    for (int x = 0; x < out.w; ++x) {
      CPPUNIT_ASSERT_EQUAL(static_cast<int>(out.at(x, 0, 0)), static_cast<int>(out.at(x, 0, 1)));
      CPPUNIT_ASSERT_EQUAL(static_cast<int>(out.at(x, 0, 0)), static_cast<int>(out.at(x, 0, 2)));
    }
  }

  void testMirroredInputGivesMirroredOutput() {
    // Sizes are multiples of the box factor so that the box stage blocks mirror exactly as well.
    for (int ch : {1, 3, 4}) {
      for (const Size& s : {Size{640, 480, 160}, Size{480, 640, 160}, Size{300, 200, 100}, Size{128, 96, 64}}) {
        const Img src = asymmetricScene(s.w, s.h, ch);
        const Img a = mustResample(src, s.edge, label(s, ch));
        const Img mh = mustResample(mirrorHorizontal(src), s.edge, label(s, ch));
        const Img mv = mustResample(mirrorVertical(src), s.edge, label(s, ch));
        CPPUNIT_ASSERT_MESSAGE(
          label(s, ch) + " H: " + describeDiff(mirrorHorizontal(a), mh),
          maxAbsDiff(mirrorHorizontal(a), mh) >= 0 && maxAbsDiff(mirrorHorizontal(a), mh) <= 1
        );
        CPPUNIT_ASSERT_MESSAGE(
          label(s, ch) + " V: " + describeDiff(mirrorVertical(a), mv),
          maxAbsDiff(mirrorVertical(a), mv) >= 0 && maxAbsDiff(mirrorVertical(a), mv) <= 1
        );
      }
    }
  }

  void testMirrorSymmetryWithPartialBoxBlocks() {
    // Sizes that are not multiples of k: partial blocks sit on opposite edges after mirroring, so the output is
    // only approximately symmetric: bound the mean difference (hard rectangle edges may shift by one block).
    for (const Size& s : {Size{1003, 497, 100}, Size{497, 1003, 100}, Size{333, 211, 50}}) {
      const Img src = asymmetricScene(s.w, s.h, 1);
      const Img a = mustResample(src, s.edge, label(s, 1));
      const Img mh = mustResample(mirrorHorizontal(src), s.edge, label(s, 1));
      CPPUNIT_ASSERT_MESSAGE(label(s, 1) + ": geometry", maxAbsDiff(mirrorHorizontal(a), mh) >= 0);
      long total = 0;
      const Img m = mirrorHorizontal(a);
      for (std::size_t i = 0; i < m.px.size(); ++i) {
        total += std::abs(static_cast<int>(m.px[i]) - static_cast<int>(mh.px[i]));
      }
      CPPUNIT_ASSERT_MESSAGE(label(s, 1) + ": mean difference", static_cast<double>(total) / m.px.size() <= 2.0);
    }
  }

  void testFineCheckerboardApproachesMidGrey() {
    // 1- and 2-pixel cells average exactly to 127.5 in every box block.
    for (int cell : {1, 2, 4}) {
      for (int ch : {1, 3}) {
        const Img out = mustResample(checkerboard(1024, 1024, ch, cell), 32, "checker " + std::to_string(cell));
        for (std::uint8_t v : out.px) {
          CPPUNIT_ASSERT_MESSAGE("cell " + std::to_string(cell) + " value " + std::to_string(v), v >= 124 && v <= 131);
        }
      }
    }
  }

  void testCoarserCheckerboardStaysBounded() {
    // Cells that do not divide the box block leave a small residual, but there must be no aliasing blow-up.
    for (int cell : {3, 5, 7}) {
      const Img out = mustResample(checkerboard(600, 600, 1, cell), 30, "checker " + std::to_string(cell));
      for (std::uint8_t v : out.px) {
        CPPUNIT_ASSERT_MESSAGE("cell " + std::to_string(cell) + " value " + std::to_string(v), v >= 100 && v <= 155);
      }
    }
  }

  void testStepEdgeIsClampedNotWrapped() {
    // Lanczos rings around a 0|255 edge; the overshoot must clamp to 0..255 instead of wrapping around.
    const int outW = 100;
    for (int ch : {1, 3}) {
      const Img out = mustResample(verticalStep(1000, 100, ch, 0, 255), outW, "step");
      CPPUNIT_ASSERT_EQUAL(outW, out.w);
      for (int c = 0; c < ch; ++c) {
        for (int x = 0; x < out.w; ++x) {
          const int v = out.at(x, out.h / 2, c);
          if (x < out.w / 2) {
            CPPUNIT_ASSERT_MESSAGE("dark side x=" + std::to_string(x) + " v=" + std::to_string(v), v <= 127);
          } else {
            CPPUNIT_ASSERT_MESSAGE("bright side x=" + std::to_string(x) + " v=" + std::to_string(v), v >= 128);
          }
          if (x < out.w / 2 - 4) {
            CPPUNIT_ASSERT_EQUAL_MESSAGE("flat dark x=" + std::to_string(x), 0, v);
          }
          if (x >= out.w / 2 + 4) {
            CPPUNIT_ASSERT_EQUAL_MESSAGE("flat bright x=" + std::to_string(x), 255, v);
          }
        }
      }
    }
  }

  void testDeterministic() {
    const Img src = noise(257, 131, 3, 7);
    CPPUNIT_ASSERT(mustResample(src, 41, "a") == mustResample(src, 41, "b"));
  }

  void testHighContrastNoiseKeepsGeometryAndRange() {
    for (int ch : {1, 3, 4}) {
      const Img src = noise(321, 213, ch, 99);
      const Img out = mustResample(src, 64, "noise");
      const Dim want = targetSize(321, 213, 64);
      CPPUNIT_ASSERT_EQUAL(static_cast<int>(want.w), out.w);
      CPPUNIT_ASSERT_EQUAL(static_cast<int>(want.h), out.h);
      CPPUNIT_ASSERT_EQUAL(static_cast<std::size_t>(want.w * want.h * ch), out.px.size());
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(ResamplerQualityTest);
