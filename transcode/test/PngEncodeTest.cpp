// Plan 0023 §3, §4.3, decisions 3, 6, 7: PNG encoder. 8-bit, non-interlaced, channel layout kept, ICC in iCCP, no
// ancillary metadata chunks. Outputs are read back with raw libpng and walked chunk by chunk.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <algorithm>
#include <set>
#include <string>

#include "CodecFixtures.h"
#include "CodecSupport.h"
#include "PixelFixtures.h"
#include "TiffFixtures.h"

using namespace codec_test;

namespace {

Bytes mustEncode(const Img& img, const Bytes& icc = {}) {
  const EncodeOut out = encodePng(img, icc);
  CPPUNIT_ASSERT_MESSAGE("encode failed: " + out.failure.what, !out.failure.failed);
  return out.bytes;
}

rawcodec::PngInfo inspect(const Bytes& png) {
  rawcodec::PngInfo info;
  CPPUNIT_ASSERT_MESSAGE("output is not a readable PNG", rawcodec::inspectPng(png, info));
  return info;
}

void assertOnlyAllowedChunks(const rawcodec::PngInfo& info, bool iccExpected, const std::string& msg) {
  const std::set<std::string> allowed = {"IHDR", "IDAT", "IEND", "iCCP"};
  CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " first chunk", std::string("IHDR"), info.chunks.front());
  CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " last chunk", std::string("IEND"), info.chunks.back());
  for (const std::string& c : info.chunks) {
    CPPUNIT_ASSERT_MESSAGE(msg + ": unexpected chunk " + c, allowed.count(c) == 1);
  }
  CPPUNIT_ASSERT_MESSAGE(msg + ": IDAT missing", std::count(info.chunks.begin(), info.chunks.end(), "IDAT") >= 1);
  CPPUNIT_ASSERT_EQUAL_MESSAGE(
    msg + ": iCCP presence", iccExpected, std::count(info.chunks.begin(), info.chunks.end(), "iCCP") == 1
  );
}

bool contains(const Bytes& hay, const std::string& needle) {
  return std::search(hay.begin(), hay.end(), needle.begin(), needle.end()) != hay.end();
}

} // namespace

class PngEncodeTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(PngEncodeTest);
  CPPUNIT_TEST(testRoundTripKeepsLayoutAndPixels);
  CPPUNIT_TEST(testHeaderIsEightBitNonInterlaced);
  CPPUNIT_TEST(testAlphaAndHiddenColourSurvive);
  CPPUNIT_TEST(testOddAndDegenerateSizes);
  CPPUNIT_TEST(testOnlyCriticalChunksWithoutIcc);
  CPPUNIT_TEST(testIccRoundTripsByteEqual);
  CPPUNIT_TEST(testSourceMetadataDoesNotSurviveThePipeline);
  CPPUNIT_TEST(testRejectedIccIsDroppedAndReported);
  CPPUNIT_TEST(testEncodingIsDeterministic);
  CPPUNIT_TEST_SUITE_END();

public:
  void testRoundTripKeepsLayoutAndPixels() {
    for (const int ch : {1, 3, 4}) {
      const Img src = pixel_test::asymmetricScene(97, 61, ch);
      const Bytes png = mustEncode(src);
      const rawcodec::PngInfo info = inspect(png);
      const int expected = ch == 1 ? rawcodec::PNG_GRAY : (ch == 3 ? rawcodec::PNG_RGB : rawcodec::PNG_RGBA);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("colour type for " + std::to_string(ch) + " channels", expected, info.colorType);
      const Img back = rawcodec::decodePngRaw(png);
      CPPUNIT_ASSERT_MESSAGE(pixel_test::describeDiff(src, back), src == back);
    }
  }

  void testHeaderIsEightBitNonInterlaced() {
    for (const int ch : {1, 3, 4}) {
      const rawcodec::PngInfo info = inspect(mustEncode(pixel_test::noise(33, 21, ch, 5)));
      CPPUNIT_ASSERT_EQUAL(8, info.bitDepth);
      CPPUNIT_ASSERT_EQUAL(0, info.interlace);
      CPPUNIT_ASSERT_EQUAL(33, info.width);
      CPPUNIT_ASSERT_EQUAL(21, info.height);
    }
  }

  void testAlphaAndHiddenColourSurvive() {
    const Img src = pixel_test::noise(40, 40, 4, 99); // random alpha, including 0 with arbitrary RGB underneath
    const Img back = rawcodec::decodePngRaw(mustEncode(src));
    CPPUNIT_ASSERT_MESSAGE(
      "RGBA must be written untouched (no premultiplication): " + pixel_test::describeDiff(src, back), src == back
    );
  }

  void testOddAndDegenerateSizes() {
    for (const auto& [w, h] : std::vector<std::pair<int, int>>{{1, 1}, {1, 17}, {17, 1}, {3, 5}, {255, 3}}) {
      for (const int ch : {1, 3, 4}) {
        const Img src = pixel_test::noise(w, h, ch, 3);
        CPPUNIT_ASSERT_MESSAGE(pixel_test::geometry(src), rawcodec::decodePngRaw(mustEncode(src)) == src);
      }
    }
  }

  void testOnlyCriticalChunksWithoutIcc() {
    for (const int ch : {1, 3, 4}) {
      assertOnlyAllowedChunks(inspect(mustEncode(pixel_test::asymmetricScene(20, 20, ch))), false, "no ICC");
    }
  }

  void testIccRoundTripsByteEqual() {
    for (const std::size_t n : {std::size_t{176}, std::size_t{4000}, std::size_t{70000}, std::size_t{200000}}) {
      for (const int ch : {3, 4}) {
        const Bytes icc = rawcodec::makeIccProfile(n);
        const EncodeOut out = encodePng(pixel_test::asymmetricScene(24, 24, ch), icc);
        const std::string msg = "RGB ICC " + std::to_string(n) + " / " + std::to_string(ch) + " ch";
        CPPUNIT_ASSERT_MESSAGE(msg + ": " + out.failure.what, !out.failure.failed);
        CPPUNIT_ASSERT_MESSAGE(msg + " reported dropped", !out.iccDropped);
        const rawcodec::PngInfo info = inspect(out.bytes);
        assertOnlyAllowedChunks(info, true, msg);
        CPPUNIT_ASSERT_MESSAGE(msg + " not byte-equal", info.hasIcc && info.icc == icc);
      }
    }
    const Bytes grayIcc = rawcodec::makeIccProfile(600, true);
    const EncodeOut g = encodePng(pixel_test::asymmetricScene(24, 24, 1), grayIcc);
    CPPUNIT_ASSERT(!g.failure.failed && !g.iccDropped);
    CPPUNIT_ASSERT(inspect(g.bytes).icc == grayIcc);
  }

  void testSourceMetadataDoesNotSurviveThePipeline() {
    rawcodec::PngSpec s = rawcodec::makePngSpec(rawcodec::PNG_RGBA, 8, 30, 20, false, false);
    s.extraChunks = true; // tEXt, zTXt, iTXt, tIME, pHYs
    s.exifTiff = pixel_test::simpleTiff(false, 6);
    s.icc = rawcodec::makeIccProfile(3000);
    const Bytes source = rawcodec::writePng(s);
    rawcodec::PngInfo srcInfo = inspect(source);
    for (const char* c : {"tEXt", "zTXt", "iTXt", "tIME", "eXIf", "iCCP"}) {
      CPPUNIT_ASSERT_MESSAGE(
        std::string("fixture lacks ") + c, std::count(srcInfo.chunks.begin(), srcInfo.chunks.end(), c) == 1
      );
    }
    const ProbeInfo probe = probePng(source);
    CPPUNIT_ASSERT(!probe.failure.failed);
    CPPUNIT_ASSERT_EQUAL(6, probe.orientation);
    const DecodeOut dec = decodePng(source, 30, 20);
    CPPUNIT_ASSERT_MESSAGE(dec.failure.what, !dec.failure.failed);
    const EncodeOut out = encodePng(dec.image, probe.icc);
    CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
    const rawcodec::PngInfo info = inspect(out.bytes);
    assertOnlyAllowedChunks(info, true, "pipeline");
    CPPUNIT_ASSERT(info.icc == s.icc);
    CPPUNIT_ASSERT(!contains(out.bytes, "SECRET"));
    CPPUNIT_ASSERT_MESSAGE("pixels must survive", rawcodec::decodePngRaw(out.bytes) == dec.image);
  }

  void testRejectedIccIsDroppedAndReported() {
    Bytes garbage(300);
    for (std::size_t i = 0; i < garbage.size(); ++i) {
      garbage[i] = static_cast<std::uint8_t>(i * 13 + 5);
    }
    Bytes tooShort = rawcodec::makeIccProfile(400);
    tooShort.resize(60);
    Bytes wrongLength = rawcodec::makeIccProfile(400);
    wrongLength[3] = 0x10; // header says 0x10 bytes, not 400
    const Bytes grayProfileOnRgb = rawcodec::makeIccProfile(400, true);
    const Img src = pixel_test::asymmetricScene(32, 32, 3);
    const std::vector<std::pair<std::string, Bytes>> bad = {
      {"garbage", garbage},
      {"too short", tooShort},
      {"wrong length field", wrongLength},
      {"GRAY profile on RGB", grayProfileOnRgb}
    };
    for (const auto& [label, icc] : bad) {
      const EncodeOut out = encodePng(src, icc);
      CPPUNIT_ASSERT_MESSAGE(label + ": output must still be produced: " + out.failure.what, !out.failure.failed);
      CPPUNIT_ASSERT_MESSAGE(label + ": drop must be reported", out.iccDropped);
      const rawcodec::PngInfo info = inspect(out.bytes);
      assertOnlyAllowedChunks(info, false, label);
      CPPUNIT_ASSERT_MESSAGE(label + ": pixels", rawcodec::decodePngRaw(out.bytes) == src);
    }
    const EncodeOut rgbOnGray = encodePng(pixel_test::asymmetricScene(16, 16, 1), rawcodec::makeIccProfile(400));
    CPPUNIT_ASSERT(!rgbOnGray.failure.failed);
    CPPUNIT_ASSERT_MESSAGE("RGB profile on a gray image is rejected by libpng", rgbOnGray.iccDropped);
  }

  void testEncodingIsDeterministic() {
    const Img src = pixel_test::asymmetricScene(70, 50, 4);
    CPPUNIT_ASSERT(mustEncode(src) == mustEncode(src));
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(PngEncodeTest);
