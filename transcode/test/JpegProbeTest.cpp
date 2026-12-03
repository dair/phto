// Plan 0023 §4.1/§4.4/§4.5, decisions 2, 4, 9: JPEG probe reports dimensions, layout, progressive mode, EXIF
// orientation (APP1) and ICC (APP2, possibly several chunks) from the header alone, and reports without applying.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <algorithm>
#include <chrono>
#include <string>
#include <utility>

#include "CodecFixtures.h"
#include "CodecSupport.h"
#include "TiffFixtures.h"

using namespace codec_test;

namespace {

rawcodec::JpegOpts withMarkers(std::vector<rawcodec::Marker> markers) {
  rawcodec::JpegOpts o;
  o.markers = std::move(markers);
  return o;
}

Bytes smallJpeg(const rawcodec::JpegOpts& o, int w = 40, int h = 30) {
  return flatJpeg(w, h, o);
}

Bytes patternBytes(std::size_t n, std::uint8_t seed) {
  Bytes b(n);
  for (std::size_t i = 0; i < n; ++i) {
    b[i] = static_cast<std::uint8_t>(seed + i * 7 + (i >> 8));
  }
  return b;
}

// Overwrites the SOF height/width fields without touching anything else.
Bytes patchSofDims(Bytes jpeg, unsigned w, unsigned h) {
  for (std::size_t p = 2; p + 9 < jpeg.size(); ++p) {
    if (jpeg[p] == 0xFF && (jpeg[p + 1] == 0xC0 || jpeg[p + 1] == 0xC2)) {
      jpeg[p + 5] = static_cast<std::uint8_t>(h >> 8);
      jpeg[p + 6] = static_cast<std::uint8_t>(h);
      jpeg[p + 7] = static_cast<std::uint8_t>(w >> 8);
      jpeg[p + 8] = static_cast<std::uint8_t>(w);
      return jpeg;
    }
  }
  return jpeg;
}

} // namespace

class JpegProbeTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(JpegProbeTest);
  CPPUNIT_TEST(testDimensionsAndLayouts);
  CPPUNIT_TEST(testProgressiveFlag);
  CPPUNIT_TEST(testCmykAndYcckReportRgbLayout);
  CPPUNIT_TEST(testOrientationOneToEightBothByteOrders);
  CPPUNIT_TEST(testNoExifOrBadOrientationMeansNormal);
  CPPUNIT_TEST(testFirstExifSegmentWinsAndOtherApp1Skipped);
  CPPUNIT_TEST(testIccSingleChunkByteEqual);
  CPPUNIT_TEST(testIccMultiChunkOverSixtyFourKiB);
  CPPUNIT_TEST(testIccChunksOutOfOrderStillReassemble);
  CPPUNIT_TEST(testGrayIccIsKept);
  CPPUNIT_TEST(testCmykIccIsDropped);
  CPPUNIT_TEST(testHeaderOnlyFileProbes);
  CPPUNIT_TEST(testHugeDeclaredDimensionsProbeWithoutAllocating);
  CPPUNIT_TEST(testCommittedFixture);
  CPPUNIT_TEST_SUITE_END();

public:
  void testDimensionsAndLayouts() {
    rawcodec::JpegOpts gray;
    gray.space = rawcodec::JpegSpace::Gray;
    const ProbeInfo g = probeJpeg(smallJpeg(gray, 37, 11));
    CPPUNIT_ASSERT_MESSAGE(g.failure.what, !g.failure.failed);
    CPPUNIT_ASSERT_EQUAL(37L, g.w);
    CPPUNIT_ASSERT_EQUAL(11L, g.h);
    CPPUNIT_ASSERT_EQUAL(1, g.channels);
    const ProbeInfo c = probeJpeg(smallJpeg({}, 41, 17));
    CPPUNIT_ASSERT_EQUAL(41L, c.w);
    CPPUNIT_ASSERT_EQUAL(17L, c.h);
    CPPUNIT_ASSERT_EQUAL(3, c.channels);
    CPPUNIT_ASSERT_EQUAL(1, c.orientation);
    CPPUNIT_ASSERT(c.icc.empty());
    const ProbeInfo one = probeJpeg(smallJpeg({}, 1, 1));
    CPPUNIT_ASSERT_EQUAL(1L, one.w);
    CPPUNIT_ASSERT_EQUAL(1L, one.h);
  }

  void testProgressiveFlag() {
    rawcodec::JpegOpts prog;
    prog.progressive = true;
    CPPUNIT_ASSERT(probeJpeg(smallJpeg(prog)).progressive);
    CPPUNIT_ASSERT(!probeJpeg(smallJpeg({})).progressive);
  }

  void testCmykAndYcckReportRgbLayout() {
    for (const auto space : {rawcodec::JpegSpace::Cmyk, rawcodec::JpegSpace::Ycck}) {
      rawcodec::JpegOpts o;
      o.space = space;
      const ProbeInfo p = probeJpeg(smallJpeg(o, 24, 16));
      CPPUNIT_ASSERT_MESSAGE(p.failure.what, !p.failure.failed);
      CPPUNIT_ASSERT_EQUAL(3, p.channels); // decision 2: naive RGB
      CPPUNIT_ASSERT_EQUAL(24L, p.w);
    }
  }

  void testOrientationOneToEightBothByteOrders() {
    for (const bool be : {false, true}) {
      for (int v = 1; v <= 8; ++v) {
        const ProbeInfo p = probeJpeg(
          smallJpeg(withMarkers({rawcodec::exifMarker(pixel_test::simpleTiff(be, static_cast<std::uint16_t>(v)))}))
        );
        CPPUNIT_ASSERT_MESSAGE(p.failure.what, !p.failure.failed);
        CPPUNIT_ASSERT_EQUAL_MESSAGE(std::string(be ? "MM " : "II ") + std::to_string(v), v, p.orientation);
        CPPUNIT_ASSERT_EQUAL(40L, p.w); // reported, not applied: dimensions are the stored ones
        CPPUNIT_ASSERT_EQUAL(30L, p.h);
      }
    }
  }

  void testNoExifOrBadOrientationMeansNormal() {
    for (const int bad : {0, 9, 255, 65535}) {
      const ProbeInfo p = probeJpeg(
        smallJpeg(withMarkers({rawcodec::exifMarker(pixel_test::simpleTiff(false, static_cast<std::uint16_t>(bad)))}))
      );
      CPPUNIT_ASSERT_MESSAGE(p.failure.what, !p.failure.failed);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("value " + std::to_string(bad), 1, p.orientation);
    }
    const Bytes junk = {'I', 'I', '*', 0, 0xFF, 0xFF, 0xFF, 0x7F, 1, 2, 3};
    const ProbeInfo q = probeJpeg(smallJpeg(withMarkers({rawcodec::exifMarker(junk)})));
    CPPUNIT_ASSERT(!q.failure.failed);
    CPPUNIT_ASSERT_EQUAL(1, q.orientation);
    const ProbeInfo r = probeJpeg(smallJpeg(withMarkers({rawcodec::comMarker("hello")})));
    CPPUNIT_ASSERT_EQUAL(1, r.orientation);
  }

  void testFirstExifSegmentWinsAndOtherApp1Skipped() {
    const auto exif6 = rawcodec::exifMarker(pixel_test::simpleTiff(true, 6));
    const auto exif3 = rawcodec::exifMarker(pixel_test::simpleTiff(false, 3));
    const auto xmp = rawcodec::xmpMarker("<x:xmpmeta/>");
    CPPUNIT_ASSERT_EQUAL(6, probeJpeg(smallJpeg(withMarkers({xmp, exif6, exif3}))).orientation);
    CPPUNIT_ASSERT_EQUAL(
      3, probeJpeg(smallJpeg(withMarkers({rawcodec::comMarker("c"), xmp, exif3, exif6}))).orientation
    );
  }

  void testIccSingleChunkByteEqual() {
    const Bytes icc = patternBytes(3000, 5);
    const ProbeInfo p = probeJpeg(smallJpeg(withMarkers(rawcodec::iccMarkers(icc))));
    CPPUNIT_ASSERT_MESSAGE(p.failure.what, !p.failure.failed);
    CPPUNIT_ASSERT(p.icc == icc);
  }

  void testIccMultiChunkOverSixtyFourKiB() {
    const Bytes icc = patternBytes(150000, 9); // 3 standard chunks
    CPPUNIT_ASSERT_EQUAL(3, static_cast<int>(rawcodec::iccMarkers(icc).size()));
    const ProbeInfo p = probeJpeg(smallJpeg(withMarkers(rawcodec::iccMarkers(icc))));
    CPPUNIT_ASSERT_MESSAGE(p.failure.what, !p.failure.failed);
    CPPUNIT_ASSERT_EQUAL(icc.size(), p.icc.size());
    CPPUNIT_ASSERT(p.icc == icc);
    const Bytes small = patternBytes(100000, 3); // many small chunks
    const ProbeInfo q = probeJpeg(smallJpeg(withMarkers(rawcodec::iccMarkers(small, 7000))));
    CPPUNIT_ASSERT(q.icc == small);
  }

  void testIccChunksOutOfOrderStillReassemble() {
    const Bytes icc = patternBytes(90000, 1);
    auto markers = rawcodec::iccMarkers(icc, 30000);
    std::reverse(markers.begin(), markers.end());
    const ProbeInfo p = probeJpeg(smallJpeg(withMarkers(markers)));
    CPPUNIT_ASSERT_MESSAGE(p.failure.what, !p.failure.failed);
    CPPUNIT_ASSERT(p.icc == icc);
  }

  void testGrayIccIsKept() {
    rawcodec::JpegOpts o = withMarkers(rawcodec::iccMarkers(patternBytes(500, 2)));
    o.space = rawcodec::JpegSpace::Gray;
    CPPUNIT_ASSERT(probeJpeg(smallJpeg(o)).icc == patternBytes(500, 2));
  }

  void testCmykIccIsDropped() {
    rawcodec::JpegOpts o = withMarkers(rawcodec::iccMarkers(patternBytes(2000, 4)));
    o.space = rawcodec::JpegSpace::Cmyk;
    const ProbeInfo p = probeJpeg(smallJpeg(o));
    CPPUNIT_ASSERT_MESSAGE(p.failure.what, !p.failure.failed);
    CPPUNIT_ASSERT_MESSAGE("a CMYK profile cannot describe naive RGB output (§4.5)", p.icc.empty());
  }

  void testHeaderOnlyFileProbes() {
    const Bytes full = smallJpeg(withMarkers({rawcodec::exifMarker(pixel_test::simpleTiff(false, 8))}), 64, 48);
    const Bytes head = truncated(full, jpegSosOffset(full) + 14); // SOS header (14 bytes for 3 components) and no data
    const ProbeInfo p = probeJpeg(head);
    CPPUNIT_ASSERT_MESSAGE("probe reads the header only: " + p.failure.what, !p.failure.failed);
    CPPUNIT_ASSERT_EQUAL(64L, p.w);
    CPPUNIT_ASSERT_EQUAL(48L, p.h);
    CPPUNIT_ASSERT_EQUAL(8, p.orientation);
    CPPUNIT_ASSERT(decodeJpeg(head, 64, 48).failure.failed);
  }

  void testHugeDeclaredDimensionsProbeWithoutAllocating() {
    const Bytes huge = patchSofDims(smallJpeg({}), 65000, 65000);
    const std::size_t before = heapInUse();
    const auto t0 = std::chrono::steady_clock::now();
    const ProbeInfo p = probeJpeg(huge);
    const auto ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    CPPUNIT_ASSERT_MESSAGE("probe must not refuse (step 5 owns the cap): " + p.failure.what, !p.failure.failed);
    CPPUNIT_ASSERT_EQUAL(65000L, p.w);
    CPPUNIT_ASSERT_EQUAL(65000L, p.h);
    CPPUNIT_ASSERT_MESSAGE("probe allocated pixel-sized memory", heapInUse() < before + 8u * 1024 * 1024);
    CPPUNIT_ASSERT_MESSAGE("probe took " + std::to_string(ms) + " ms", ms < 1000);
  }

  void testCommittedFixture() {
    const Bytes file = committedJpeg();
    rawcodec::JpegInfo info;
    CPPUNIT_ASSERT(rawcodec::inspectJpeg(file, info));
    const ProbeInfo p = probeJpeg(file);
    CPPUNIT_ASSERT_MESSAGE(p.failure.what, !p.failure.failed);
    CPPUNIT_ASSERT_EQUAL(static_cast<long>(info.width), p.w);
    CPPUNIT_ASSERT_EQUAL(static_cast<long>(info.height), p.h);
    CPPUNIT_ASSERT_EQUAL(info.components == 1 ? 1 : 3, p.channels);
    CPPUNIT_ASSERT_EQUAL(info.progressive, p.progressive);
    CPPUNIT_ASSERT(p.icc == info.icc);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(JpegProbeTest);
