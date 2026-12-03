// Plan 0023 §4.4 / decision 6: the EXIF orientation reader on well-formed input: both byte orders, values 1-8,
// IFD0 only, SHORT in-line, and the JPEG APP1 (`Exif\0\0`) helper.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <string>
#include <utility>
#include <vector>

#include "PixelSupport.h"
#include "TiffFixtures.h"

using namespace pixel_test;

namespace {

TiffSpec specWith(bool be, std::vector<IfdEntry> entries) {
  TiffSpec spec;
  spec.bigEndian = be;
  spec.entries = std::move(entries);
  return spec;
}

std::string name(bool be, int v) {
  return std::string(be ? "MM" : "II") + " value " + std::to_string(v);
}

} // namespace

class ExifTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(ExifTest);
  CPPUNIT_TEST(testEveryValueBothByteOrders);
  CPPUNIT_TEST(testOrientationAmongOtherEntries);
  CPPUNIT_TEST(testIfdAtLaterOffset);
  CPPUNIT_TEST(testOrientationAfterManyEntries);
  CPPUNIT_TEST(testUnusedBytesOfInlineShortAreIgnored);
  CPPUNIT_TEST(testOnlyIfd0IsRead);
  CPPUNIT_TEST(testNoOrientationTagMeansOne);
  CPPUNIT_TEST(testEmptyIfdMeansOne);
  CPPUNIT_TEST(testIfdOffsetPointingToItselfAsNextIfd);
  CPPUNIT_TEST(testMaximumAllowedSizeIsAccepted);
  CPPUNIT_TEST(testApp1HelperAcceptsExifPrefix);
  CPPUNIT_TEST(testApp1AndRawTiffAgree);
  CPPUNIT_TEST_SUITE_END();

public:
  void testEveryValueBothByteOrders() {
    for (bool be : {false, true}) {
      for (int v = 1; v <= 8; ++v) {
        CPPUNIT_ASSERT_EQUAL_MESSAGE(name(be, v), v, exifOrientation(simpleTiff(be, static_cast<std::uint16_t>(v))));
      }
    }
  }

  void testOrientationAmongOtherEntries() {
    for (bool be : {false, true}) {
      // Typical camera IFD0: Make, Model, Orientation, Software, DateTime (ASCII values stored out of line).
      const TiffSpec spec = specWith(
        be,
        {otherEntry(be, 0x010F, 2, 6, 200),
         otherEntry(be, 0x0110, 2, 9, 210),
         orientationEntry(be, 6),
         otherEntry(be, 0x0131, 2, 12, 220),
         otherEntry(be, 0x0132, 2, 20, 240)}
      );
      CPPUNIT_ASSERT_EQUAL_MESSAGE(name(be, 6), 6, exifOrientation(buildTiff(spec)));
      // First and last position.
      CPPUNIT_ASSERT_EQUAL(
        3, exifOrientation(buildTiff(specWith(be, {orientationEntry(be, 3), otherEntry(be, 0x0131, 2, 4, 90)})))
      );
      CPPUNIT_ASSERT_EQUAL(
        8, exifOrientation(buildTiff(specWith(be, {otherEntry(be, 0x0131, 2, 4, 90), orientationEntry(be, 8)})))
      );
    }
  }

  void testIfdAtLaterOffset() {
    for (bool be : {false, true}) {
      for (std::uint32_t off : {10u, 16u, 100u, 1000u}) {
        TiffSpec spec = specWith(be, {orientationEntry(be, 5)});
        spec.ifdOffset = off;
        CPPUNIT_ASSERT_EQUAL_MESSAGE("offset " + std::to_string(off), 5, exifOrientation(buildTiff(spec)));
      }
    }
  }

  void testOrientationAfterManyEntries() {
    for (bool be : {false, true}) {
      std::vector<IfdEntry> entries;
      for (int i = 0; i < 60; ++i) {
        entries.push_back(otherEntry(be, static_cast<std::uint16_t>(0x0200 + i), 4, 1, i));
      }
      entries.push_back(orientationEntry(be, 7));
      CPPUNIT_ASSERT_EQUAL(7, exifOrientation(buildTiff(specWith(be, entries))));
    }
  }

  void testUnusedBytesOfInlineShortAreIgnored() {
    for (bool be : {false, true}) {
      IfdEntry e = orientationEntry(be, 6);
      e.raw[2] = 0xFF;
      e.raw[3] = 0xFF;
      CPPUNIT_ASSERT_EQUAL(6, exifOrientation(buildTiff(specWith(be, {e}))));
    }
  }

  void testOnlyIfd0IsRead() {
    for (bool be : {false, true}) {
      // IFD0 has orientation 6 and a next-IFD pointer to an IFD1 saying 8: IFD0 wins.
      TiffSpec ifd0 = specWith(be, {orientationEntry(be, 6)});
      ifd0.nextIfd = 64;
      TiffSpec ifd1 = specWith(be, {orientationEntry(be, 8)});
      ifd1.ifdOffset = 64;
      CPPUNIT_ASSERT_EQUAL(6, exifOrientation(appendIfd(buildTiff(ifd0), ifd1)));

      // IFD0 without the tag, IFD1 with it: IFD1 is not consulted.
      TiffSpec bare = specWith(be, {otherEntry(be, 0x010F, 2, 4, 90)});
      bare.nextIfd = 64;
      CPPUNIT_ASSERT_EQUAL(1, exifOrientation(appendIfd(buildTiff(bare), ifd1)));

      // Orientation inside an Exif sub-IFD (tag 0x8769) is not IFD0.
      TiffSpec withSub = specWith(be, {otherEntry(be, 0x8769, 4, 1, 64)});
      TiffSpec sub = specWith(be, {orientationEntry(be, 6)});
      sub.ifdOffset = 64;
      CPPUNIT_ASSERT_EQUAL(1, exifOrientation(appendIfd(buildTiff(withSub), sub)));
    }
  }

  void testNoOrientationTagMeansOne() {
    for (bool be : {false, true}) {
      CPPUNIT_ASSERT_EQUAL(
        1,
        exifOrientation(buildTiff(specWith(be, {otherEntry(be, 0x010F, 2, 6, 100), otherEntry(be, 0x0131, 2, 9, 120)})))
      );
      // Neighbouring tag numbers are not orientation.
      CPPUNIT_ASSERT_EQUAL(
        1,
        exifOrientation(buildTiff(
          specWith(be, {IfdEntry{0x0111, 3, 1, inlineShort(be, 6)}, IfdEntry{0x0113, 3, 1, inlineShort(be, 6)}})
        ))
      );
    }
  }

  void testEmptyIfdMeansOne() {
    for (bool be : {false, true}) {
      CPPUNIT_ASSERT_EQUAL(1, exifOrientation(buildTiff(specWith(be, {}))));
    }
  }

  void testIfdOffsetPointingToItselfAsNextIfd() {
    // A looping next-IFD pointer must neither hang nor change the answer: IFD0 only is read.
    for (bool be : {false, true}) {
      TiffSpec loop = specWith(be, {orientationEntry(be, 6)});
      loop.nextIfd = loop.ifdOffset;
      CPPUNIT_ASSERT_EQUAL(6, exifOrientation(buildTiff(loop)));
      TiffSpec bare = specWith(be, {otherEntry(be, 0x010F, 2, 4, 90)});
      bare.nextIfd = bare.ifdOffset;
      CPPUNIT_ASSERT_EQUAL(1, exifOrientation(buildTiff(bare)));
    }
  }

  void testMaximumAllowedSizeIsAccepted() {
    // The cap is 64 KiB inclusive; one byte more is rejected (see ExifMalformedTest).
    for (bool be : {false, true}) {
      TiffSpec spec = specWith(be, {orientationEntry(be, 6)});
      spec.padTo = 65536;
      CPPUNIT_ASSERT_EQUAL(6, exifOrientation(buildTiff(spec)));
    }
  }

  void testApp1HelperAcceptsExifPrefix() {
    for (bool be : {false, true}) {
      for (int v = 1; v <= 8; ++v) {
        const Bytes payload = withExifPrefix(simpleTiff(be, static_cast<std::uint16_t>(v)));
        CPPUNIT_ASSERT_EQUAL_MESSAGE(name(be, v), v, exifOrientationFromApp1(payload));
      }
    }
  }

  void testApp1AndRawTiffAgree() {
    // The IFD offset is relative to the TIFF header, not to the start of the APP1 payload.
    for (bool be : {false, true}) {
      TiffSpec spec = specWith(be, {otherEntry(be, 0x010F, 2, 6, 100), orientationEntry(be, 4)});
      spec.ifdOffset = 24;
      const Bytes tiff = buildTiff(spec);
      CPPUNIT_ASSERT_EQUAL(exifOrientation(tiff), exifOrientationFromApp1(withExifPrefix(tiff)));
      CPPUNIT_ASSERT_EQUAL(4, exifOrientationFromApp1(withExifPrefix(tiff)));
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(ExifTest);
