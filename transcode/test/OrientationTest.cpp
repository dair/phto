// Plan 0023 §4.4 / decision 5: the eight EXIF orientation transforms applied to pixels. Values 5-8 swap width and
// height. Expected positions are the EXIF definitions (value = where row 0 / column 0 of the stored image sit).

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <string>
#include <utility>
#include <vector>

#include "PixelFixtures.h"
#include "PixelSupport.h"

using namespace pixel_test;

namespace {

using Dims = std::pair<int, int>;

// Independent reference: source coordinates of output pixel (x, y).
void sourceOf(int o, int w, int h, int x, int y, int& sx, int& sy) {
  switch (o) {
    case 2:
      sx = w - 1 - x;
      sy = y;
      break;
    case 3:
      sx = w - 1 - x;
      sy = h - 1 - y;
      break;
    case 4:
      sx = x;
      sy = h - 1 - y;
      break;
    case 5:
      sx = y;
      sy = x;
      break;
    case 6:
      sx = y;
      sy = h - 1 - x;
      break;
    case 7:
      sx = w - 1 - y;
      sy = h - 1 - x;
      break;
    case 8:
      sx = w - 1 - y;
      sy = x;
      break;
    default:
      sx = x;
      sy = y;
      break;
  }
}

Img reference(const Img& src, int o) {
  Img out = src;
  if (o >= 5) {
    out.w = src.h;
    out.h = src.w;
  }
  for (int y = 0; y < out.h; ++y) {
    for (int x = 0; x < out.w; ++x) {
      int sx = 0;
      int sy = 0;
      sourceOf(o, src.w, src.h, x, y, sx, sy);
      for (int c = 0; c < src.ch; ++c) {
        out.at(x, y, c) = src.at(sx, sy, c);
      }
    }
  }
  return out;
}

// Rows of single-channel values: 2x3 source is {{0,1},{10,11},{20,21}}.
Img fromRows(const std::vector<std::vector<int>>& rows) {
  Img img = flatImage(static_cast<int>(rows[0].size()), static_cast<int>(rows.size()), 1, 0);
  for (int y = 0; y < img.h; ++y) {
    for (int x = 0; x < img.w; ++x) {
      img.at(x, y, 0) = static_cast<std::uint8_t>(rows[y][x]);
    }
  }
  return img;
}

} // namespace

class OrientationTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(OrientationTest);
  CPPUNIT_TEST(testAllEightOnAsymmetric2x3WithLiteralExpectations);
  CPPUNIT_TEST(testWidthAndHeightSwapForFiveToEight);
  CPPUNIT_TEST(testMatchesReferenceOnAssortedGeometriesAndChannels);
  CPPUNIT_TEST(testChannelsTravelWithTheirPixel);
  CPPUNIT_TEST(testOrientationOneIsIdentity);
  CPPUNIT_TEST(testRotateFourTimesIsIdentity);
  CPPUNIT_TEST(testSelfInverseTransforms);
  CPPUNIT_TEST(testCompositionIdentities);
  CPPUNIT_TEST(testSixAndEightAreInverse);
  CPPUNIT_TEST(testDegenerateImages);
  CPPUNIT_TEST(testOutOfRangeValuesAreIdentity);
  CPPUNIT_TEST(testSourceIsNotModified);
  CPPUNIT_TEST_SUITE_END();

public:
  void testAllEightOnAsymmetric2x3WithLiteralExpectations() {
    const Img src = labelled(2, 3, 1); // {{0,1},{10,11},{20,21}}
    const std::vector<std::vector<std::vector<int>>> want = {
      {{0, 1}, {10, 11}, {20, 21}}, // 1 identity
      {{1, 0}, {11, 10}, {21, 20}}, // 2 mirror horizontal
      {{21, 20}, {11, 10}, {1, 0}}, // 3 rotate 180
      {{20, 21}, {10, 11}, {0, 1}}, // 4 mirror vertical
      {{0, 10, 20}, {1, 11, 21}},   // 5 transpose
      {{20, 10, 0}, {21, 11, 1}},   // 6 rotate 90 clockwise
      {{21, 11, 1}, {20, 10, 0}},   // 7 transverse
      {{1, 11, 21}, {0, 10, 20}},   // 8 rotate 90 counter-clockwise
    };
    for (int o = 1; o <= 8; ++o) {
      const Img got = orient(src, o);
      const Img exp = fromRows(want[o - 1]);
      CPPUNIT_ASSERT_MESSAGE("orientation " + std::to_string(o) + ": " + describeDiff(got, exp), got == exp);
    }
  }

  void testWidthAndHeightSwapForFiveToEight() {
    for (const auto& dims : {Dims{2, 3}, Dims{7, 1}, Dims{1, 7}, Dims{5, 5}, Dims{64, 48}}) {
      const Img src = labelled(dims.first, dims.second, 1);
      for (int o = 1; o <= 8; ++o) {
        const Img got = orient(src, o);
        const bool swap = o >= 5;
        CPPUNIT_ASSERT_EQUAL_MESSAGE("w, o=" + std::to_string(o), swap ? dims.second : dims.first, got.w);
        CPPUNIT_ASSERT_EQUAL_MESSAGE("h, o=" + std::to_string(o), swap ? dims.first : dims.second, got.h);
        CPPUNIT_ASSERT_EQUAL(src.ch, got.ch);
        CPPUNIT_ASSERT_EQUAL(src.px.size(), got.px.size());
      }
    }
  }

  void testMatchesReferenceOnAssortedGeometriesAndChannels() {
    for (int ch : {1, 3, 4}) {
      for (const auto& dims :
           {Dims{2, 3}, Dims{3, 2}, Dims{8, 5}, Dims{5, 8}, Dims{17, 31}, Dims{31, 17}, Dims{64, 64}}) {
        const Img src = noise(dims.first, dims.second, ch, 40 + ch);
        for (int o = 1; o <= 8; ++o) {
          const Img got = orient(src, o);
          const Img exp = reference(src, o);
          CPPUNIT_ASSERT_MESSAGE(geometry(src) + " o=" + std::to_string(o) + ": " + describeDiff(got, exp), got == exp);
        }
      }
    }
  }

  void testChannelsTravelWithTheirPixel() {
    const Img src = labelled(3, 2, 4); // channel c of pixel v is v + 100 c
    for (int o = 1; o <= 8; ++o) {
      const Img got = orient(src, o);
      for (int y = 0; y < got.h; ++y) {
        for (int x = 0; x < got.w; ++x) {
          for (int c = 1; c < 4; ++c) {
            CPPUNIT_ASSERT_EQUAL_MESSAGE(
              "o=" + std::to_string(o),
              static_cast<int>(static_cast<std::uint8_t>(got.at(x, y, 0) + 100 * c)),
              static_cast<int>(got.at(x, y, c))
            );
          }
        }
      }
    }
  }

  void testOrientationOneIsIdentity() {
    for (int ch : {1, 3, 4}) {
      const Img src = noise(13, 9, ch, 3);
      CPPUNIT_ASSERT(orient(src, 1) == src);
    }
  }

  void testRotateFourTimesIsIdentity() {
    for (int o : {6, 8}) {
      for (const auto& dims : {Dims{2, 3}, Dims{9, 4}, Dims{1, 6}}) {
        const Img src = noise(dims.first, dims.second, 3, 5);
        Img cur = src;
        for (int i = 0; i < 4; ++i) {
          cur = orient(cur, o);
        }
        CPPUNIT_ASSERT_MESSAGE("o=" + std::to_string(o) + " x4", cur == src);
      }
    }
  }

  void testSelfInverseTransforms() {
    // Mirrors, the 180 degree rotation, the transpose and the transverse are involutions.
    const Img src = noise(11, 7, 3, 6);
    for (int o : {2, 3, 4, 5, 7}) {
      CPPUNIT_ASSERT_MESSAGE("o=" + std::to_string(o), orient(orient(src, o), o) == src);
    }
    CPPUNIT_ASSERT(orient(orient(src, 6), 6) == orient(src, 3));
    CPPUNIT_ASSERT(orient(orient(src, 8), 8) == orient(src, 3));
  }

  void testCompositionIdentities() {
    const Img src = noise(11, 7, 3, 7);
    CPPUNIT_ASSERT(orient(orient(src, 6), 2) == orient(src, 5)); // rotate cw, mirror h = transpose
    CPPUNIT_ASSERT(orient(orient(src, 6), 4) == orient(src, 7)); // rotate cw, mirror v = transverse
    CPPUNIT_ASSERT(orient(orient(src, 2), 4) == orient(src, 3)); // both mirrors = rotate 180
    CPPUNIT_ASSERT(orient(orient(orient(src, 6), 6), 6) == orient(src, 8));
    CPPUNIT_ASSERT(orient(orient(orient(src, 8), 8), 8) == orient(src, 6));
  }

  void testSixAndEightAreInverse() {
    for (int ch : {1, 3, 4}) {
      const Img src = noise(10, 6, ch, 8);
      CPPUNIT_ASSERT(orient(orient(src, 6), 8) == src);
      CPPUNIT_ASSERT(orient(orient(src, 8), 6) == src);
      CPPUNIT_ASSERT(orient(orient(src, 5), 5) == src);
    }
  }

  void testDegenerateImages() {
    for (int o = 1; o <= 8; ++o) {
      const Img one = labelled(1, 1, 3);
      CPPUNIT_ASSERT_MESSAGE("1x1 o=" + std::to_string(o), orient(one, o) == one);
      CPPUNIT_ASSERT_MESSAGE(
        "1x9 o=" + std::to_string(o), orient(labelled(1, 9, 1), o) == reference(labelled(1, 9, 1), o)
      );
      CPPUNIT_ASSERT_MESSAGE(
        "9x1 o=" + std::to_string(o), orient(labelled(9, 1, 1), o) == reference(labelled(9, 1, 1), o)
      );
    }
  }

  void testOutOfRangeValuesAreIdentity() {
    // Ruling: a value outside 1..8 means "as stored" (no error, no crash).
    const Img src = noise(7, 5, 3, 21);
    for (int o : {0, 9, 10, 255}) {
      CPPUNIT_ASSERT_MESSAGE("o=" + std::to_string(o), orient(src, o) == src);
    }
  }

  void testSourceIsNotModified() {
    const Img src = labelled(5, 4, 3);
    const Img copy = src;
    for (int o = 1; o <= 8; ++o) {
      (void)orient(src, o);
      CPPUNIT_ASSERT(src == copy);
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(OrientationTest);
