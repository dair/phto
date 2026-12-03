// Plan 0023 §4.4/§4.5, decisions 4, 5, 7: JPEG output carries JFIF APP0 plus the ICC profile in APP2 and nothing else
// (no EXIF, GPS, XMP, IPTC, COM, Adobe). Markers are scanned with the independent walker in RawJpeg.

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

const Preset ALL_PRESETS[] = {Preset::Thumb, Preset::Preview, Preset::Full};

Bytes iccBytes(std::size_t n) {
  Bytes b(n);
  for (std::size_t i = 0; i < n; ++i) {
    b[i] = static_cast<std::uint8_t>(i * 31 + (i >> 9) + 3);
  }
  return b;
}

std::vector<rawcodec::FoundMarker> markersOf(const Bytes& jpeg) {
  std::vector<rawcodec::FoundMarker> m;
  CPPUNIT_ASSERT_MESSAGE("output is not a well-formed marker stream", rawcodec::scanMarkers(jpeg, m));
  return m;
}

bool contains(const Bytes& hay, const std::string& needle) {
  return std::search(hay.begin(), hay.end(), needle.begin(), needle.end()) != hay.end();
}

// Only SOI, APP0 (JFIF), tables, frame header, scans, EOI: no APP1..APP15 except ICC APP2, no COM.
void assertOnlyAllowedMarkers(const Bytes& jpeg, bool iccExpected, const std::string& msg) {
  const std::set<int> allowed = {0xD8, 0xE0, 0xDB, 0xC0, 0xC2, 0xC4, 0xDA, 0xD9, 0xDD};
  int app0 = 0;
  int app2 = 0;
  for (const auto& m : markersOf(jpeg)) {
    if (m.code == 0xE0) {
      ++app0;
      CPPUNIT_ASSERT_MESSAGE(
        msg + ": APP0 must be JFIF",
        m.payload.size() >= 5 && std::string(m.payload.begin(), m.payload.begin() + 5) == std::string("JFIF\0", 5)
      );
    } else if (m.code == 0xE2) {
      ++app2;
      CPPUNIT_ASSERT_MESSAGE(
        msg + ": APP2 must be an ICC_PROFILE chunk",
        m.payload.size() >= 14 && std::string(m.payload.begin(), m.payload.begin() + 11) == "ICC_PROFILE"
      );
    } else {
      CPPUNIT_ASSERT_MESSAGE(msg + ": unexpected marker FF" + std::to_string(m.code), allowed.count(m.code) == 1);
    }
  }
  CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + ": exactly one JFIF APP0", 1, app0);
  CPPUNIT_ASSERT_MESSAGE(msg + ": ICC chunk presence", (app2 > 0) == iccExpected);
}

} // namespace

class JpegMetadataTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(JpegMetadataTest);
  CPPUNIT_TEST(testOnlyJfifWithoutIcc);
  CPPUNIT_TEST(testIccRoundTripsByteEqualAtChunkBoundaries);
  CPPUNIT_TEST(testIccChunksAreNumberedConsistently);
  CPPUNIT_TEST(testMultiChunkIccOverSixtyFourKiB);
  CPPUNIT_TEST(testSourceMetadataDoesNotSurviveThePipeline);
  CPPUNIT_TEST(testGrayEncodeStripsToo);
  CPPUNIT_TEST(testIccTooLargeForChunksIsDroppedAndReported);
  CPPUNIT_TEST(testIccDroppedFlagStaysFalseOtherwise);
  CPPUNIT_TEST_SUITE_END();

public:
  void testOnlyJfifWithoutIcc() {
    const Img src = pixel_test::asymmetricScene(64, 48, 3);
    for (const Preset p : ALL_PRESETS) {
      const EncodeOut out = encodeJpeg(src, p, {});
      CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
      assertOnlyAllowedMarkers(out.bytes, false, "no ICC");
    }
  }

  void testIccRoundTripsByteEqualAtChunkBoundaries() {
    const Img src = pixel_test::asymmetricScene(40, 30, 3);
    for (const std::size_t n :
         {std::size_t{128},
          std::size_t{1000},
          std::size_t{65518},
          std::size_t{65519},
          std::size_t{65520},
          std::size_t{131038},
          std::size_t{131039}}) {
      const Bytes icc = iccBytes(n);
      for (const Preset p : ALL_PRESETS) {
        const EncodeOut out = encodeJpeg(src, p, icc);
        const std::string msg = "ICC " + std::to_string(n) + " bytes";
        CPPUNIT_ASSERT_MESSAGE(msg + ": " + out.failure.what, !out.failure.failed);
        CPPUNIT_ASSERT_MESSAGE(msg + " reported dropped", !out.iccDropped);
        assertOnlyAllowedMarkers(out.bytes, true, msg);
        rawcodec::JpegInfo info;
        CPPUNIT_ASSERT(rawcodec::inspectJpeg(out.bytes, info));
        CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + " size", n, info.icc.size());
        CPPUNIT_ASSERT_MESSAGE(msg + " not byte-equal", info.icc == icc);
      }
    }
  }

  void testIccChunksAreNumberedConsistently() {
    const Bytes icc = iccBytes(200000); // 4 chunks of at most 65519 bytes
    const EncodeOut out = encodeJpeg(pixel_test::asymmetricScene(32, 32, 3), Preset::Full, icc);
    CPPUNIT_ASSERT(!out.failure.failed);
    std::vector<int> seqs;
    int declared = 0;
    for (const auto& m : markersOf(out.bytes)) {
      if (m.code == 0xE2) {
        seqs.push_back(m.payload[12]);
        declared = m.payload[13];
        CPPUNIT_ASSERT_MESSAGE("APP2 payload within the 65533-byte limit", m.payload.size() <= 65533);
      }
    }
    CPPUNIT_ASSERT_EQUAL(4, declared);
    CPPUNIT_ASSERT_EQUAL(4, static_cast<int>(seqs.size()));
    for (int i = 0; i < 4; ++i) {
      CPPUNIT_ASSERT_EQUAL(i + 1, seqs[static_cast<std::size_t>(i)]);
    }
  }

  void testMultiChunkIccOverSixtyFourKiB() {
    const Bytes icc = iccBytes(150000);
    const Bytes jpeg = encodeJpeg(pixel_test::asymmetricScene(48, 32, 3), Preset::Preview, icc).bytes;
    int chunks = 0;
    for (const auto& m : markersOf(jpeg)) {
      chunks += m.code == 0xE2 ? 1 : 0;
    }
    CPPUNIT_ASSERT_EQUAL(3, chunks);
    rawcodec::JpegInfo info;
    CPPUNIT_ASSERT(rawcodec::inspectJpeg(jpeg, info));
    CPPUNIT_ASSERT(info.icc == icc);
  }

  void testSourceMetadataDoesNotSurviveThePipeline() {
    // Source with EXIF (incl. a GPS-looking payload), XMP, IPTC, COM and an ICC profile: probe -> decode -> encode.
    Bytes exif = pixel_test::simpleTiff(false, 6);
    const std::string gps = "SECRET-GPS-LATITUDE-48.8566N";
    exif.insert(exif.end(), gps.begin(), gps.end());
    rawcodec::JpegOpts o;
    o.markers = {
      rawcodec::exifMarker(exif),
      rawcodec::xmpMarker("<x:xmpmeta>SECRET-XMP-CREATOR</x:xmpmeta>"),
      rawcodec::iptcMarker("SECRET-IPTC-CAPTION"),
      rawcodec::comMarker("SECRET-COMMENT")
    };
    const Bytes icc = iccBytes(4000);
    for (const auto& m : rawcodec::iccMarkers(icc)) {
      o.markers.push_back(m);
    }
    const Bytes source = rawcodec::writeJpeg(pixel_test::asymmetricScene(120, 90, 3), o);
    CPPUNIT_ASSERT_MESSAGE("fixture must carry the secret", contains(source, "SECRET-GPS-LATITUDE"));

    const ProbeInfo probe = probeJpeg(source);
    CPPUNIT_ASSERT(!probe.failure.failed);
    CPPUNIT_ASSERT_EQUAL(6, probe.orientation);
    CPPUNIT_ASSERT(probe.icc == icc);
    const DecodeOut dec = decodeJpeg(source, 60, 45);
    CPPUNIT_ASSERT_MESSAGE(dec.failure.what, !dec.failure.failed);
    for (const Preset p : ALL_PRESETS) {
      const EncodeOut out = encodeJpeg(dec.image, p, probe.icc);
      CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
      assertOnlyAllowedMarkers(out.bytes, true, "pipeline");
      for (const char* secret : {"SECRET", "Exif", "http://ns.adobe.com", "Photoshop", "GPS"}) {
        CPPUNIT_ASSERT_MESSAGE(std::string("leaked: ") + secret, !contains(out.bytes, secret));
      }
      rawcodec::JpegInfo info;
      CPPUNIT_ASSERT(rawcodec::inspectJpeg(out.bytes, info));
      CPPUNIT_ASSERT_MESSAGE("ICC must pass through byte-equal", info.icc == icc);
      CPPUNIT_ASSERT(!info.adobe);
    }
  }

  void testGrayEncodeStripsToo() {
    const Bytes icc = iccBytes(900);
    const EncodeOut out = encodeJpeg(pixel_test::asymmetricScene(30, 20, 1), Preset::Thumb, icc);
    CPPUNIT_ASSERT(!out.failure.failed);
    assertOnlyAllowedMarkers(out.bytes, true, "gray");
  }

  void testIccTooLargeForChunksIsDroppedAndReported() {
    // More than 255 APP2 chunks cannot be written: the profile is dropped, the image is still produced.
    const Bytes icc = iccBytes(255u * 65519u + 1u);
    const EncodeOut out = encodeJpeg(pixel_test::asymmetricScene(24, 24, 3), Preset::Full, icc);
    CPPUNIT_ASSERT_MESSAGE("encode must still succeed: " + out.failure.what, !out.failure.failed);
    CPPUNIT_ASSERT_MESSAGE("drop must be reported", out.iccDropped);
    assertOnlyAllowedMarkers(out.bytes, false, "rejected ICC");
    const Img back = rawcodec::decodeJpegRaw(out.bytes, 8);
    CPPUNIT_ASSERT_EQUAL(24, back.w);
  }

  void testIccDroppedFlagStaysFalseOtherwise() {
    CPPUNIT_ASSERT(!encodeJpeg(pixel_test::flatImage(8, 8, 3, 7), Preset::Full, {}).iccDropped);
    CPPUNIT_ASSERT(!encodeJpeg(pixel_test::flatImage(8, 8, 3, 7), Preset::Full, iccBytes(500)).iccDropped);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(JpegMetadataTest);
