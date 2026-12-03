#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <transcode/Exif.h>
#include <transcode/Geometry.h>
#include <transcode/Image.h>
#include <transcode/Orient.h>
#include <transcode/PixelException.h>
#include <transcode/Resampler.h>

#include <array>
#include <vector>

using namespace transcode;

class PixelSanityTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(PixelSanityTest);
  CPPUNIT_TEST(testTargetSize);
  CPPUNIT_TEST(testImageValidation);
  CPPUNIT_TEST(testFlatField);
  CPPUNIT_TEST(testFlatRgba);
  CPPUNIT_TEST(testRowErrorsAndCancel);
  CPPUNIT_TEST(testOrientation);
  CPPUNIT_TEST(testExif);
  CPPUNIT_TEST_SUITE_END();

  static Image flat(uint32_t w, uint32_t h, PixelFormat f, std::initializer_list<uint8_t> px) {
    Image img(w, h, f);
    for (uint32_t y = 0; y < h; ++y) {
      for (uint32_t x = 0; x < w; ++x) {
        size_t c = 0;
        for (uint8_t v : px) {
          img.row(y)[x * img.channels() + c++] = v;
        }
      }
    }
    return img;
  }

public:
  void testTargetSize() {
    CPPUNIT_ASSERT(targetSize(4000, 3000, 512) == (Extent{512, 384}));
    CPPUNIT_ASSERT(targetSize(3000, 4000, 512) == (Extent{384, 512}));
    CPPUNIT_ASSERT(targetSize(300, 200, 512) == (Extent{300, 200}));
    CPPUNIT_ASSERT(targetSize(100000, 1, 512) == (Extent{512, 1}));
    CPPUNIT_ASSERT(targetSize(5, 3, 4) == (Extent{4, 2}));  // 2.4 -> 2
    CPPUNIT_ASSERT(targetSize(10, 5, 5) == (Extent{5, 3})); // 2.5 -> 3 (half up)
    CPPUNIT_ASSERT(targetSize(0, 5, 5) == Extent{});
    CPPUNIT_ASSERT_EQUAL(1u, boxFactor(100, 100, 100, 100));
    CPPUNIT_ASSERT_EQUAL(5u, boxFactor(1000, 1000, 100, 100));
    CPPUNIT_ASSERT_EQUAL(2u, boxFactor(1000, 400, 100, 100));
  }

  void testImageValidation() {
    auto code = [](uint32_t w, uint32_t h, PixelFormat f) {
      try {
        Image img(w, h, f);
      } catch (const PixelException& e) {
        return static_cast<int>(e.code());
      }
      return -1;
    };
    CPPUNIT_ASSERT_EQUAL(static_cast<int>(PixelErrorCode::InvalidDimensions), code(0, 5, PixelFormat::Rgb));
    CPPUNIT_ASSERT_EQUAL(static_cast<int>(PixelErrorCode::InvalidDimensions), code(5, 0, PixelFormat::Rgb));
    CPPUNIT_ASSERT_EQUAL(
      static_cast<int>(PixelErrorCode::InvalidDimensions), code(0xFFFFFFFFu, 0xFFFFFFFFu, PixelFormat::Rgba)
    );
    CPPUNIT_ASSERT_EQUAL(static_cast<int>(PixelErrorCode::InvalidFormat), code(5, 5, static_cast<PixelFormat>(2)));
    CPPUNIT_ASSERT_EQUAL(-1, code(5, 5, PixelFormat::Gray));
    const Image img(7, 3, PixelFormat::Rgb);
    CPPUNIT_ASSERT_EQUAL(size_t{21}, img.stride());
    CPPUNIT_ASSERT_EQUAL(size_t{63}, img.sizeBytes());
  }

  void testFlatField() {
    for (uint8_t v : {0, 1, 77, 128, 254, 255}) {
      for (auto [sw, sh, dw, dh] :
           {std::array<uint32_t, 4>{100, 70, 10, 7}, {64, 64, 63, 5}, {5, 5, 3, 3}, {9, 3, 20, 7}}) {
        const auto res = Resampler::resize(flat(sw, sh, PixelFormat::Gray, {v}), dw, dh);
        CPPUNIT_ASSERT(res.status == ResampleStatus::Ok);
        CPPUNIT_ASSERT_EQUAL(dw, res.image.width());
        CPPUNIT_ASSERT_EQUAL(dh, res.image.height());
        for (uint32_t y = 0; y < dh; ++y) {
          for (uint32_t x = 0; x < dw; ++x) {
            CPPUNIT_ASSERT_EQUAL(int{v}, int{res.image.row(y)[x]});
          }
        }
      }
    }
    const auto rgb = Resampler::resize(flat(101, 51, PixelFormat::Rgb, {10, 200, 255}), 13, 7);
    CPPUNIT_ASSERT_EQUAL(200, int{rgb.image.row(3)[3 * 5 + 1]});
    CPPUNIT_ASSERT_EQUAL(255, int{rgb.image.row(3)[3 * 5 + 2]});
  }

  void testFlatRgba() {
    const auto res = Resampler::resize(flat(64, 48, PixelFormat::Rgba, {200, 100, 50, 128}), 8, 6);
    CPPUNIT_ASSERT(res.status == ResampleStatus::Ok);
    const uint8_t* p = res.image.row(2) + 4 * 3;
    CPPUNIT_ASSERT_EQUAL(200, int{p[0]});
    CPPUNIT_ASSERT_EQUAL(100, int{p[1]});
    CPPUNIT_ASSERT_EQUAL(50, int{p[2]});
    CPPUNIT_ASSERT_EQUAL(128, int{p[3]});
    const auto clear = Resampler::resize(flat(16, 16, PixelFormat::Rgba, {90, 90, 90, 0}), 4, 4);
    for (size_t i = 0; i < clear.image.sizeBytes(); ++i) {
      CPPUNIT_ASSERT_EQUAL(0, int{clear.image.data()[i]});
    }
  }

  void testRowErrorsAndCancel() {
    const std::vector<uint8_t> row(4 * 3, 9);
    Resampler r(4, 2, 2, 1, PixelFormat::Rgb);
    CPPUNIT_ASSERT(r.pushRow(nullptr) == ResampleStatus::NullRow);
    CPPUNIT_ASSERT(r.pushRow(row.data()) == ResampleStatus::Ok);
    CPPUNIT_ASSERT(r.finish() == ResampleStatus::TooFewRows);
    CPPUNIT_ASSERT(r.release().empty());
    CPPUNIT_ASSERT(r.pushRow(row.data()) == ResampleStatus::Ok);
    CPPUNIT_ASSERT(r.pushRow(row.data()) == ResampleStatus::TooManyRows);
    CPPUNIT_ASSERT(r.finish() == ResampleStatus::Ok);
    CPPUNIT_ASSERT_EQUAL(uint32_t{2}, r.release().width());

    int polls = 0;
    const auto res = Resampler::resize(flat(8, 8, PixelFormat::Gray, {1}), 2, 2, [&] { return ++polls == 3; });
    CPPUNIT_ASSERT(res.status == ResampleStatus::Cancelled);
    CPPUNIT_ASSERT_EQUAL(3, polls);
    CPPUNIT_ASSERT_THROW(Resampler(0, 4, 2, 2, PixelFormat::Gray), PixelException);
    CPPUNIT_ASSERT_THROW(Resampler(4, 4, 0, 2, PixelFormat::Gray), PixelException);
  }

  void testOrientation() {
    // 2x3 (w x h) image with distinct values 1..6, row-major
    Image img(2, 3, PixelFormat::Gray);
    for (uint8_t i = 0; i < 6; ++i) {
      img.row(i / 2)[i % 2] = static_cast<uint8_t>(i + 1);
    }
    const std::array<std::vector<uint8_t>, 8> expect{{
      {1, 2, 3, 4, 5, 6},
      {2, 1, 4, 3, 6, 5},
      {6, 5, 4, 3, 2, 1},
      {5, 6, 3, 4, 1, 2},
      {1, 3, 5, 2, 4, 6},
      {5, 3, 1, 6, 4, 2},
      {6, 4, 2, 5, 3, 1},
      {2, 4, 6, 1, 3, 5},
    }};
    for (int v = 1; v <= 8; ++v) {
      const Image out = applyOrientation(img, static_cast<Orientation>(v));
      CPPUNIT_ASSERT_EQUAL(v >= 5 ? 3u : 2u, out.width());
      CPPUNIT_ASSERT_EQUAL(v >= 5 ? 2u : 3u, out.height());
      CPPUNIT_ASSERT(std::vector<uint8_t>(out.data(), out.data() + 6) == expect[v - 1]);
    }
  }

  void testExif() {
    auto tiff = [](bool little, uint16_t value) {
      auto put16 = [&](std::vector<uint8_t>& b, uint16_t v) {
        little ? (b.push_back(v & 255), b.push_back(v >> 8)) : (b.push_back(v >> 8), b.push_back(v & 255));
      };
      std::vector<uint8_t> b{static_cast<uint8_t>(little ? 'I' : 'M'), static_cast<uint8_t>(little ? 'I' : 'M')};
      put16(b, 42);
      put16(b, little ? 8 : 0);
      put16(b, little ? 0 : 8);
      put16(b, 1);
      put16(b, 0x0112);
      put16(b, 3);
      put16(b, little ? 1 : 0);
      put16(b, little ? 0 : 1);
      put16(b, value);
      put16(b, 0);
      return b;
    };
    for (bool little : {true, false}) {
      for (uint16_t v = 1; v <= 8; ++v) {
        CPPUNIT_ASSERT_EQUAL(int{v}, int{static_cast<uint8_t>(parseExifOrientation(tiff(little, v)))});
      }
      CPPUNIT_ASSERT(parseExifOrientation(tiff(little, 9)) == Orientation::Normal);
      auto t = tiff(little, 6);
      t.resize(t.size() - 5);
      CPPUNIT_ASSERT(parseExifOrientation(t) == Orientation::Normal);
    }
    CPPUNIT_ASSERT(parseExifOrientation({}) == Orientation::Normal);
    std::vector<uint8_t> app1{'E', 'x', 'i', 'f', 0, 0};
    const auto t = tiff(true, 8);
    app1.insert(app1.end(), t.begin(), t.end());
    CPPUNIT_ASSERT(parseJpegExifOrientation(app1) == Orientation::Rotate270Cw);
    CPPUNIT_ASSERT(parseJpegExifOrientation(t) == Orientation::Normal);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(PixelSanityTest);
