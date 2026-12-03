// Plan 0023 §4.1/§4.4/§4.5, decisions 3, 4, 9: PNG probe reads the header only (no pixel allocation, even for huge
// declared sizes) and reports size, delivered layout, interlace, eXIf orientation and iCCP profile.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <chrono>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "CodecFixtures.h"
#include "CodecSupport.h"
#include "TiffFixtures.h"

using namespace codec_test;
using rawcodec::PngSpec;

namespace {

PngSpec rgb(int w = 8, int h = 6) {
  return rawcodec::makePngSpec(rawcodec::PNG_RGB, 8, w, h, false, false);
}

// Offset of the first IDAT chunk (its length field).
std::size_t firstIdat(const Bytes& png) {
  std::size_t p = 8;
  while (p + 12 <= png.size()) {
    const std::size_t len = (static_cast<std::size_t>(png[p]) << 24) | (static_cast<std::size_t>(png[p + 1]) << 16) |
                            (static_cast<std::size_t>(png[p + 2]) << 8) | png[p + 3];
    if (std::string(
          png.begin() + static_cast<std::ptrdiff_t>(p + 4), png.begin() + static_cast<std::ptrdiff_t>(p + 8)
        ) == "IDAT") {
      return p;
    }
    p += 12 + len;
  }
  return png.size();
}

} // namespace

class PngProbeTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(PngProbeTest);
  CPPUNIT_TEST(testLayoutForEveryColourTypeAndDepth);
  CPPUNIT_TEST(testInterlaceFlag);
  CPPUNIT_TEST(testOrientationOneToEightBothByteOrders);
  CPPUNIT_TEST(testNoExifOrBadOrientationMeansNormal);
  CPPUNIT_TEST(testIccByteEqualIncludingLarge);
  CPPUNIT_TEST(testRejectedIccReportsNoProfile);
  CPPUNIT_TEST(testHeaderOnlyFileProbes);
  CPPUNIT_TEST(testHugeDeclaredDimensionsProbeWithoutAllocating);
  CPPUNIT_TEST(testCommittedFixture);
  CPPUNIT_TEST_SUITE_END();

public:
  void testLayoutForEveryColourTypeAndDepth() {
    const std::vector<std::tuple<int, int, bool>> cases = {
      {rawcodec::PNG_GRAY, 1, false},    {rawcodec::PNG_GRAY, 2, false},       {rawcodec::PNG_GRAY, 4, false},
      {rawcodec::PNG_GRAY, 8, false},    {rawcodec::PNG_GRAY, 16, false},      {rawcodec::PNG_GRAY, 1, true},
      {rawcodec::PNG_GRAY, 16, true},    {rawcodec::PNG_GRAY_ALPHA, 8, false}, {rawcodec::PNG_GRAY_ALPHA, 16, false},
      {rawcodec::PNG_RGB, 8, false},     {rawcodec::PNG_RGB, 16, false},       {rawcodec::PNG_RGB, 8, true},
      {rawcodec::PNG_RGB, 16, true},     {rawcodec::PNG_RGBA, 8, false},       {rawcodec::PNG_RGBA, 16, false},
      {rawcodec::PNG_PALETTE, 1, false}, {rawcodec::PNG_PALETTE, 4, false},    {rawcodec::PNG_PALETTE, 8, false},
      {rawcodec::PNG_PALETTE, 2, true},  {rawcodec::PNG_PALETTE, 8, true},
    };
    for (const auto& [type, depth, trns] : cases) {
      const PngSpec s = rawcodec::makePngSpec(type, depth, 11, 7, false, trns);
      const ProbeInfo p = probePng(rawcodec::writePng(s));
      const std::string msg =
        "colour " + std::to_string(type) + " depth " + std::to_string(depth) + (trns ? " tRNS" : "");
      CPPUNIT_ASSERT_MESSAGE(msg + ": " + p.failure.what, !p.failure.failed);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " width", 11L, p.w);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " height", 7L, p.h);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " channels", rawcodec::expectedPng(s).ch, p.channels);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " orientation", 1, p.orientation);
      CPPUNIT_ASSERT_MESSAGE(msg + " icc", p.icc.empty());
    }
  }

  void testInterlaceFlag() {
    PngSpec s = rgb();
    CPPUNIT_ASSERT(!probePng(rawcodec::writePng(s)).progressive);
    s.adam7 = true;
    CPPUNIT_ASSERT(probePng(rawcodec::writePng(s)).progressive);
  }

  void testOrientationOneToEightBothByteOrders() {
    for (const bool be : {false, true}) {
      for (int v = 1; v <= 8; ++v) {
        PngSpec s = rgb();
        s.exifTiff = pixel_test::simpleTiff(be, static_cast<std::uint16_t>(v));
        const ProbeInfo p = probePng(rawcodec::writePng(s));
        CPPUNIT_ASSERT_MESSAGE(p.failure.what, !p.failure.failed);
        CPPUNIT_ASSERT_EQUAL_MESSAGE(std::string(be ? "MM " : "II ") + std::to_string(v), v, p.orientation);
        CPPUNIT_ASSERT_EQUAL(8L, p.w); // reported, not applied
        CPPUNIT_ASSERT_EQUAL(6L, p.h);
      }
    }
  }

  void testNoExifOrBadOrientationMeansNormal() {
    for (const int bad : {0, 9, 300, 65535}) {
      PngSpec s = rgb();
      s.exifTiff = pixel_test::simpleTiff(true, static_cast<std::uint16_t>(bad));
      const ProbeInfo p = probePng(rawcodec::writePng(s));
      CPPUNIT_ASSERT_MESSAGE(p.failure.what, !p.failure.failed);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("value " + std::to_string(bad), 1, p.orientation);
    }
    PngSpec junk = rgb();
    junk.exifTiff = {'M', 'M', 0, '*', 0x7F, 0xFF, 0xFF, 0xFF, 0, 1};
    const ProbeInfo p = probePng(rawcodec::writePng(junk));
    CPPUNIT_ASSERT(!p.failure.failed);
    CPPUNIT_ASSERT_EQUAL(1, p.orientation);
  }

  void testIccByteEqualIncludingLarge() {
    for (const std::size_t n : {std::size_t{176}, std::size_t{3000}, std::size_t{70000}, std::size_t{200000}}) {
      PngSpec s = rgb();
      s.icc = rawcodec::makeIccProfile(n);
      const ProbeInfo p = probePng(rawcodec::writePng(s));
      CPPUNIT_ASSERT_MESSAGE(p.failure.what, !p.failure.failed);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("ICC " + std::to_string(n), n, p.icc.size());
      CPPUNIT_ASSERT_MESSAGE("ICC " + std::to_string(n) + " byte-equal", p.icc == s.icc);
    }
    PngSpec g = rawcodec::makePngSpec(rawcodec::PNG_GRAY, 8, 8, 8, false, false);
    g.icc = rawcodec::makeIccProfile(400, true);
    CPPUNIT_ASSERT(probePng(rawcodec::writePng(g)).icc == g.icc);
  }

  void testRejectedIccReportsNoProfile() {
    // A hand-inserted iCCP chunk whose payload is not a valid compressed profile: libpng rejects it, the probe
    // reports "no profile" and does not fail (PngCodec.h: "empty when absent or rejected by libpng").
    Bytes payload = {'I', 'C', 'C', 0, 0, 'n', 'o', 't', ' ', 'z', 'l', 'i', 'b'};
    const Bytes file = rawcodec::insertChunkAfterIhdr(rawcodec::writePng(rgb()), "iCCP", payload);
    const ProbeInfo p = probePng(file);
    CPPUNIT_ASSERT_MESSAGE(p.failure.what, !p.failure.failed);
    CPPUNIT_ASSERT(p.icc.empty());
    CPPUNIT_ASSERT_EQUAL(8L, p.w);
  }

  void testHeaderOnlyFileProbes() {
    PngSpec s = rgb(64, 48);
    s.exifTiff = pixel_test::simpleTiff(false, 5);
    const Bytes full = rawcodec::writePng(s);
    const Bytes head = truncated(full, firstIdat(full) + 8); // IDAT length + name, no data, no IEND
    const ProbeInfo p = probePng(head);
    CPPUNIT_ASSERT_MESSAGE("probe reads the header only: " + p.failure.what, !p.failure.failed);
    CPPUNIT_ASSERT_EQUAL(64L, p.w);
    CPPUNIT_ASSERT_EQUAL(48L, p.h);
    CPPUNIT_ASSERT_EQUAL(5, p.orientation);
    CPPUNIT_ASSERT(decodePng(head, 64, 48).failure.failed);
  }

  void testHugeDeclaredDimensionsProbeWithoutAllocating() {
    const Bytes huge = rawcodec::patchPngDims(rawcodec::writePng(rgb(4, 4)), 60000, 60000);
    const std::size_t before = heapInUse();
    const auto t0 = std::chrono::steady_clock::now();
    const ProbeInfo p = probePng(huge);
    const auto ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    CPPUNIT_ASSERT_MESSAGE("probe must not refuse (step 5 owns the cap): " + p.failure.what, !p.failure.failed);
    CPPUNIT_ASSERT_EQUAL(60000L, p.w);
    CPPUNIT_ASSERT_EQUAL(60000L, p.h);
    CPPUNIT_ASSERT_EQUAL(3, p.channels);
    CPPUNIT_ASSERT_MESSAGE("probe allocated pixel-sized memory", heapInUse() < before + 8u * 1024 * 1024);
    CPPUNIT_ASSERT_MESSAGE("probe took " + std::to_string(ms) + " ms", ms < 1000);
    PngSpec adam = rgb(4, 4);
    adam.adam7 = true;
    const ProbeInfo q = probePng(rawcodec::patchPngDims(rawcodec::writePng(adam), 60000, 60000));
    CPPUNIT_ASSERT_MESSAGE(q.failure.what, !q.failure.failed);
    CPPUNIT_ASSERT(q.progressive);
    CPPUNIT_ASSERT_MESSAGE("interlaced probe allocated pixel-sized memory", heapInUse() < before + 8u * 1024 * 1024);
  }

  void testCommittedFixture() {
    const Bytes file = committedPng();
    rawcodec::PngInfo info;
    CPPUNIT_ASSERT(rawcodec::inspectPng(file, info));
    const ProbeInfo p = probePng(file);
    CPPUNIT_ASSERT_MESSAGE(p.failure.what, !p.failure.failed);
    CPPUNIT_ASSERT_EQUAL(static_cast<long>(info.width), p.w);
    CPPUNIT_ASSERT_EQUAL(static_cast<long>(info.height), p.h);
    CPPUNIT_ASSERT_EQUAL(info.interlace != 0, p.progressive);
    CPPUNIT_ASSERT(p.icc == info.icc);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(PngProbeTest);
