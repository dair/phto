// Plan 0023 §4.2 / decision 4: RGBA is filtered premultiplied. Colour under transparent pixels must not bleed,
// fully transparent output pixels have RGB = 0, and the channel count is preserved.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <array>
#include <cstdlib>
#include <string>

#include "PixelFixtures.h"
#include "PixelSupport.h"

using namespace pixel_test;

namespace {

using Cfg = std::array<int, 3>; // w, h, long edge

Img mustResample(const Img& src, long edge) {
  const ResampleResult r = resample(src, edge);
  CPPUNIT_ASSERT_EQUAL(static_cast<int>(Status::Ok), static_cast<int>(r.status));
  CPPUNIT_ASSERT_EQUAL(4, r.image.ch);
  return r.image;
}

// Left half = `left`, right half = `right` (RGBA each), w x h.
Img halves(int w, int h, std::array<std::uint8_t, 4> left, std::array<std::uint8_t, 4> right) {
  Img img = flatImage(w, h, 4, 0);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      for (int c = 0; c < 4; ++c) {
        img.at(x, y, c) = x < w / 2 ? left[c] : right[c];
      }
    }
  }
  return img;
}

std::string at(int x, int y) {
  return " at (" + std::to_string(x) + "," + std::to_string(y) + ")";
}

} // namespace

class ResamplerAlphaTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(ResamplerAlphaTest);
  CPPUNIT_TEST(testTransparentGreenDoesNotTintOpaqueRed);
  CPPUNIT_TEST(testTransparentColourOnLeftDoesNotTintOpaqueWhite);
  CPPUNIT_TEST(testFullyTransparentImageGivesAllZeroOutput);
  CPPUNIT_TEST(testFullyTransparentWithColourGivesAllZeroOutput);
  CPPUNIT_TEST(testTransparentOutputPixelsHaveZeroRgb);
  CPPUNIT_TEST(testTransparentCheckerboardKeepsOpaqueColour);
  CPPUNIT_TEST(testFlatTranslucentFieldKeepsAlphaAndColour);
  CPPUNIT_TEST(testOpaqueRgbaMatchesRgb);
  CPPUNIT_TEST(testSameSizeIsAByteCopyEvenUnderTransparency);
  CPPUNIT_TEST_SUITE_END();

public:
  void testTransparentGreenDoesNotTintOpaqueRed() {
    for (long edge : {100L, 37L, 400L}) {
      const Img out = mustResample(halves(1000, 40, {255, 0, 0, 255}, {0, 255, 0, 0}), edge);
      for (int y = 0; y < out.h; ++y) {
        for (int x = 0; x < out.w; ++x) {
          const int a = out.at(x, y, 3);
          CPPUNIT_ASSERT_EQUAL_MESSAGE("green bled" + at(x, y), 0, static_cast<int>(out.at(x, y, 1)));
          CPPUNIT_ASSERT_EQUAL_MESSAGE("blue" + at(x, y), 0, static_cast<int>(out.at(x, y, 2)));
          if (a >= 64) {
            CPPUNIT_ASSERT_MESSAGE("red lost" + at(x, y), out.at(x, y, 0) >= 245);
          }
          if (a == 0) {
            CPPUNIT_ASSERT_EQUAL_MESSAGE("red under transparent" + at(x, y), 0, static_cast<int>(out.at(x, y, 0)));
          }
        }
      }
      // Far from the edge the pixels are exactly opaque red / fully transparent.
      CPPUNIT_ASSERT(out.at(1, 0, 0) == 255 && out.at(1, 0, 3) == 255);
      CPPUNIT_ASSERT(out.at(out.w - 2, 0, 0) == 0 && out.at(out.w - 2, 0, 3) == 0);
    }
  }

  void testTransparentColourOnLeftDoesNotTintOpaqueWhite() {
    const Img out = mustResample(halves(800, 40, {0, 0, 255, 0}, {255, 255, 255, 255}), 100);
    for (int x = 0; x < out.w; ++x) {
      const int a = out.at(x, 0, 3);
      if (a >= 64) {
        for (int c = 0; c < 3; ++c) {
          CPPUNIT_ASSERT_MESSAGE("white tinted" + at(x, 0) + " c=" + std::to_string(c), out.at(x, 0, c) >= 245);
        }
      }
      if (a == 0) {
        for (int c = 0; c < 3; ++c) {
          CPPUNIT_ASSERT_EQUAL_MESSAGE("rgb under alpha 0" + at(x, 0), 0, static_cast<int>(out.at(x, 0, c)));
        }
      }
    }
  }

  void testFullyTransparentImageGivesAllZeroOutput() {
    for (const auto& s : {Cfg{640, 480, 100}, Cfg{50, 40, 100}, Cfg{97, 89, 13}, Cfg{1, 1, 4}, Cfg{1, 300, 20}}) {
      const Img out = mustResample(flatImage(s[0], s[1], 4, 0), s[2]);
      const Img want = flatImage(out.w, out.h, 4, 0);
      CPPUNIT_ASSERT_MESSAGE(describeDiff(out, want), out == want);
    }
  }

  void testFullyTransparentWithColourGivesAllZeroOutput() {
    // Every pixel is alpha 0 but carries loud RGB: nothing of it may survive (decision 4).
    for (const auto& s : {Cfg{640, 480, 100}, Cfg{120, 90, 100}, Cfg{97, 89, 13}}) {
      const Img out = mustResample(flatChannels(s[0], s[1], {255, 128, 7, 0}), s[2]);
      const Img want = flatImage(out.w, out.h, 4, 0);
      CPPUNIT_ASSERT_MESSAGE(describeDiff(out, want), out == want);
    }
  }

  void testTransparentOutputPixelsHaveZeroRgb() {
    // Random colours everywhere, but only a small square is opaque: ringing and the far field both occur.
    Img src = noise(600, 400, 4, 3);
    for (int y = 0; y < src.h; ++y) {
      for (int x = 0; x < src.w; ++x) {
        const bool inside = x >= 240 && x < 330 && y >= 150 && y < 240;
        src.at(x, y, 3) = inside ? 255 : 0;
      }
    }
    for (long edge : {100L, 60L, 300L}) {
      const Img out = mustResample(src, edge);
      int transparent = 0;
      for (int y = 0; y < out.h; ++y) {
        for (int x = 0; x < out.w; ++x) {
          if (out.at(x, y, 3) == 0) {
            ++transparent;
            for (int c = 0; c < 3; ++c) {
              CPPUNIT_ASSERT_EQUAL_MESSAGE("rgb under alpha 0" + at(x, y), 0, static_cast<int>(out.at(x, y, c)));
            }
          }
        }
      }
      CPPUNIT_ASSERT_MESSAGE("test image must produce transparent pixels", transparent > 0);
    }
  }

  void testTransparentCheckerboardKeepsOpaqueColour() {
    // Opaque white cells next to transparent cells whose RGB is red: the result is half-transparent white.
    Img src = flatImage(512, 512, 4, 0);
    for (int y = 0; y < src.h; ++y) {
      for (int x = 0; x < src.w; ++x) {
        const bool white = ((x / 2 + y / 2) % 2) == 0;
        const std::array<std::uint8_t, 4> px =
          white ? std::array<std::uint8_t, 4>{255, 255, 255, 255} : std::array<std::uint8_t, 4>{255, 0, 0, 0};
        for (int c = 0; c < 4; ++c) {
          src.at(x, y, c) = px[c];
        }
      }
    }
    const Img out = mustResample(src, 32);
    for (int y = 0; y < out.h; ++y) {
      for (int x = 0; x < out.w; ++x) {
        CPPUNIT_ASSERT_MESSAGE("alpha about half" + at(x, y), std::abs(out.at(x, y, 3) - 128) <= 3);
        for (int c = 0; c < 3; ++c) {
          CPPUNIT_ASSERT_MESSAGE("colour must stay white" + at(x, y), out.at(x, y, c) >= 250);
        }
      }
    }
  }

  void testFlatTranslucentFieldKeepsAlphaAndColour() {
    // Alpha is a flat field and stays exact; colour survives the premultiply round trip within one level.
    for (int alpha : {128, 200, 254}) {
      const auto a = static_cast<std::uint8_t>(alpha);
      const Img out = mustResample(flatChannels(300, 200, {200, 100, 50, a}), 60);
      const Img want = flatChannels(out.w, out.h, {200, 100, 50, a});
      CPPUNIT_ASSERT_MESSAGE(
        "alpha " + std::to_string(alpha) + ": " + describeDiff(out, want), maxAbsDiff(out, want) <= 1
      );
      for (int y = 0; y < out.h; ++y) {
        for (int x = 0; x < out.w; ++x) {
          CPPUNIT_ASSERT_EQUAL_MESSAGE("alpha exact" + at(x, y), alpha, static_cast<int>(out.at(x, y, 3)));
        }
      }
    }
  }

  void testSameSizeIsAByteCopyEvenUnderTransparency() {
    // Ruling: when dst == src the output is the input byte for byte, so colour under alpha 0 survives; the
    // "transparent output has RGB = 0" rule only applies when filtering happens.
    for (const auto& s : {Cfg{40, 30, 40}, Cfg{40, 30, 100}, Cfg{7, 3, 7}}) {
      const Img src = noise(s[0], s[1], 4, 31); // random RGB and alpha, including colour under alpha 0
      Img withZeros = src;
      for (int x = 0; x < withZeros.w; x += 2) {
        withZeros.at(x, 0, 3) = 0; // alpha 0 with non-zero RGB
      }
      const Img out = mustResample(withZeros, s[2]);
      CPPUNIT_ASSERT_MESSAGE(describeDiff(out, withZeros), out == withZeros);
    }
  }

  void testOpaqueRgbaMatchesRgb() {
    for (const auto& s : {Cfg{640, 480, 100}, Cfg{333, 211, 50}, Cfg{80, 60, 100}}) {
      const Img rgba = mustResample(asymmetricScene(s[0], s[1], 4), s[2]);
      const ResampleResult rgb = resample(asymmetricScene(s[0], s[1], 3), s[2]);
      CPPUNIT_ASSERT(rgb.status == Status::Ok);
      CPPUNIT_ASSERT_EQUAL(rgb.image.w, rgba.w);
      CPPUNIT_ASSERT_EQUAL(rgb.image.h, rgba.h);
      for (int y = 0; y < rgba.h; ++y) {
        for (int x = 0; x < rgba.w; ++x) {
          CPPUNIT_ASSERT_EQUAL_MESSAGE("alpha stays opaque" + at(x, y), 255, static_cast<int>(rgba.at(x, y, 3)));
          for (int c = 0; c < 3; ++c) {
            CPPUNIT_ASSERT_MESSAGE("colour" + at(x, y), std::abs(rgba.at(x, y, c) - rgb.image.at(x, y, c)) <= 1);
          }
        }
      }
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(ResamplerAlphaTest);
