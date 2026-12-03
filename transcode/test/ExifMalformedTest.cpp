// Plan 0023 §4.4 / decision 6: malformed or hostile EXIF input yields orientation 1 and never crashes or throws.
// Includes truncation sweeps, single-byte mutation sweeps and deterministic pseudo-random buffers.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <algorithm>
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

void expectOne(const Bytes& data, const std::string& msg) {
  CPPUNIT_ASSERT_EQUAL_MESSAGE(msg, 1, exifOrientation(data));
}

void expectInRange(int v, const std::string& msg) {
  CPPUNIT_ASSERT_MESSAGE(msg + " -> " + std::to_string(v), v >= 1 && v <= 8);
}

} // namespace

class ExifMalformedTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(ExifMalformedTest);
  CPPUNIT_TEST(testEmptyAndTinyInputs);
  CPPUNIT_TEST(testBadHeader);
  CPPUNIT_TEST(testIfdOffsetOutOfBounds);
  CPPUNIT_TEST(testIfdOffsetInsideHeader);
  CPPUNIT_TEST(testEntryCountRunsPastEnd);
  CPPUNIT_TEST(testWrongTypeOrCount);
  CPPUNIT_TEST(testValuesOutsideOneToEight);
  CPPUNIT_TEST(testLoopingIfdChain);
  CPPUNIT_TEST(testInputLargerThanLimit);
  CPPUNIT_TEST(testApp1PrefixVariants);
  CPPUNIT_TEST(testEveryTruncationIsSafe);
  CPPUNIT_TEST(testEverySingleByteMutationStaysInRange);
  CPPUNIT_TEST(testPseudoRandomBuffers);
  CPPUNIT_TEST_SUITE_END();

public:
  void testEmptyAndTinyInputs() {
    expectOne({}, "empty");
    expectOne({'I'}, "1 byte");
    expectOne({'I', 'I'}, "2 bytes");
    expectOne({'I', 'I', 0x2A}, "3 bytes");
    expectOne({'I', 'I', 0x2A, 0}, "header magic only");
    expectOne({'M', 'M', 0, 0x2A, 0, 0, 0}, "header with 3 offset bytes");
    expectOne({'M', 'M', 0, 0x2A, 0, 0, 0, 8}, "header, IFD missing");
    expectOne({'I', 'I', 0x2A, 0, 8, 0, 0, 0, 1}, "count half missing");
    expectOne({'I', 'I', 0x2A, 0, 8, 0, 0, 0, 1, 0}, "count 1, no entry");
  }

  void testBadHeader() {
    const Bytes good = simpleTiff(false, 6);
    for (const auto& h : std::vector<Bytes>{
           {'I', 'I', 0x2B, 0},
           {'I', 'I', 0, 0x2A},
           {'M', 'M', 0x2A, 0},
           {'I', 'M', 0x2A, 0},
           {'M', 'I', 0, 0x2A},
           {'i', 'i', 0x2A, 0},
           {'X', 'X', 0x2A, 0},
           {0, 0, 0, 0},
           {0xFF, 0xD8, 0xFF, 0xE1},
           {'I', 'I', 0x2A, 1},
         }) {
      Bytes data = good;
      std::copy(h.begin(), h.end(), data.begin());
      expectOne(data, "header byte " + std::to_string(h[2]));
    }
    expectOne(Bytes(100, 'A'), "text");
    expectOne(Bytes(100, 0), "zeros");
    expectOne(Bytes(100, 0xFF), "0xFF");
    expectOne(withExifPrefix(good), "Exif prefix passed to the raw TIFF reader");
  }

  void testIfdOffsetOutOfBounds() {
    for (bool be : {false, true}) {
      const std::size_t size = simpleTiff(be, 6).size();
      for (std::uint32_t off :
           {static_cast<std::uint32_t>(size),
            static_cast<std::uint32_t>(size + 1),
            static_cast<std::uint32_t>(size - 1),
            static_cast<std::uint32_t>(size - 13),
            1000u,
            65535u,
            65536u,
            0x7FFFFFFFu,
            0x80000000u,
            0xFFFFFFFFu,
            0xFFFFFFF8u}) {
        Bytes data = simpleTiff(be, 6);
        const auto raw = inlineLong(be, off);
        std::copy(raw.begin(), raw.end(), data.begin() + 4);
        expectOne(data, std::string(be ? "MM" : "II") + " ifd offset " + std::to_string(off));
      }
    }
  }

  void testIfdOffsetInsideHeader() {
    for (bool be : {false, true}) {
      for (std::uint32_t off : {0u, 1u, 2u, 4u, 6u, 7u}) {
        Bytes data = simpleTiff(be, 6);
        const auto raw = inlineLong(be, off);
        std::copy(raw.begin(), raw.end(), data.begin() + 4);
        expectOne(data, "ifd offset " + std::to_string(off));
      }
    }
  }

  void testEntryCountRunsPastEnd() {
    for (bool be : {false, true}) {
      // Orientation is the first entry and fully present, but the declared count runs past the buffer.
      for (std::int32_t declared : {2, 3, 100, 1000, 65535}) {
        TiffSpec spec = specWith(be, {orientationEntry(be, 6)});
        spec.declaredCount = declared;
        expectOne(buildTiff(spec), "declared count " + std::to_string(declared));
      }
      // Orientation entry itself cut in the middle of its 12 bytes.
      Bytes cut = simpleTiff(be, 6);
      cut.resize(8 + 2 + 11);
      expectOne(cut, "entry cut at 11 of 12 bytes");
      // Count huge and the buffer is nearly empty.
      TiffSpec huge = specWith(be, {});
      huge.declaredCount = 65535;
      expectOne(buildTiff(huge), "huge count, no entries");
    }
  }

  void testWrongTypeOrCount() {
    for (bool be : {false, true}) {
      const auto v6 = inlineShort(be, 6);
      const auto l6 = inlineLong(be, 6);
      for (const IfdEntry& e : {
             IfdEntry{0x0112, 4, 1, l6},      // LONG
             IfdEntry{0x0112, 1, 1, v6},      // BYTE
             IfdEntry{0x0112, 2, 1, v6},      // ASCII
             IfdEntry{0x0112, 5, 1, l6},      // RATIONAL
             IfdEntry{0x0112, 0, 1, v6},      // type 0
             IfdEntry{0x0112, 0xFFFF, 1, v6}, // unknown type
             IfdEntry{0x0112, 3, 0, v6},      // count 0
             IfdEntry{0x0112, 3, 2, v6},      // count 2
             IfdEntry{0x0112, 3, 3, l6},      // count 3: value is an offset
             IfdEntry{0x0112, 3, 0xFFFFFFFFu, v6},
           }) {
        expectOne(buildTiff(specWith(be, {e})), "type " + std::to_string(e.type) + " count " + std::to_string(e.count));
      }
    }
  }

  void testValuesOutsideOneToEight() {
    for (bool be : {false, true}) {
      for (std::uint16_t v : {0, 9, 10, 15, 16, 255, 256, 257, 0x0106, 0x0600, 0x8000, 0xFFFF}) {
        expectOne(simpleTiff(be, v), std::string(be ? "MM" : "II") + " value " + std::to_string(v));
      }
    }
  }

  void testLoopingIfdChain() {
    for (bool be : {false, true}) {
      // IFD0 -> IFD1 -> IFD0 loop; only IFD0 is read and the call terminates.
      TiffSpec ifd0 = specWith(be, {otherEntry(be, 0x010F, 2, 4, 90)});
      ifd0.nextIfd = 64;
      TiffSpec ifd1 = specWith(be, {orientationEntry(be, 8)});
      ifd1.ifdOffset = 64;
      ifd1.nextIfd = 8;
      expectOne(appendIfd(buildTiff(ifd0), ifd1), "two-IFD loop");
      // A sub-IFD pointer back at IFD0 does not recurse.
      TiffSpec selfSub = specWith(be, {otherEntry(be, 0x8769, 4, 1, 8)});
      expectOne(buildTiff(selfSub), "sub-IFD pointing at IFD0");
    }
  }

  void testInputLargerThanLimit() {
    // Ruling: input beyond 64 KiB is truncated to its first 65536 bytes (not rejected); whatever then points past
    // byte 65536 is out of bounds and gives 1.
    for (bool be : {false, true}) {
      for (std::size_t size : {std::size_t{65537}, std::size_t{70000}, std::size_t{1} << 20}) {
        TiffSpec spec = specWith(be, {orientationEntry(be, 6)});
        spec.padTo = size;
        CPPUNIT_ASSERT_EQUAL_MESSAGE(
          "early orientation in " + std::to_string(size) + " bytes", 6, exifOrientation(buildTiff(spec))
        );
      }
      // IFD placed beyond the cap.
      for (std::uint32_t off : {65536u, 65540u, 70000u}) {
        TiffSpec far = specWith(be, {orientationEntry(be, 6)});
        far.ifdOffset = off;
        expectOne(buildTiff(far), "IFD at " + std::to_string(off));
      }
      // Entry table that starts inside the cap but crosses byte 65536.
      TiffSpec crossing = specWith(be, {orientationEntry(be, 6)});
      crossing.ifdOffset = 65530;
      expectOne(buildTiff(crossing), "entry table crossing the cap");
      // Entry table that ends exactly at the cap is fully visible.
      TiffSpec exact = specWith(be, {orientationEntry(be, 6)});
      exact.ifdOffset = 65536 - 2 - 12;
      exact.writeNextIfd = false;
      CPPUNIT_ASSERT_EQUAL(6, exifOrientation(buildTiff(exact)));
    }
    Bytes app1 = withExifPrefix(simpleTiff(false, 6));
    app1.resize(70000, 0);
    CPPUNIT_ASSERT_EQUAL(6, exifOrientationFromApp1(app1));
  }

  void testApp1PrefixVariants() {
    const Bytes tiff = simpleTiff(false, 6);
    CPPUNIT_ASSERT_EQUAL(1, exifOrientationFromApp1({}));
    CPPUNIT_ASSERT_EQUAL(1, exifOrientationFromApp1(tiff));                       // no prefix
    CPPUNIT_ASSERT_EQUAL(1, exifOrientationFromApp1({'E', 'x', 'i', 'f', 0, 0})); // prefix only
    CPPUNIT_ASSERT_EQUAL(1, exifOrientationFromApp1({'E', 'x', 'i', 'f', 0}));    // prefix cut
    for (const Bytes& prefix : std::vector<Bytes>{
           {'e', 'x', 'i', 'f', 0, 0},
           {'E', 'x', 'i', 'f', 0, 1},
           {'E', 'x', 'i', 'f', ' ', ' '},
           {'E', 'x', 'i', 'f', 0xFF, 0xFF},
           {'E', 'X', 'I', 'F', 0, 0},
           {'E', 'x', 'i', 'f', 0},
         }) {
      Bytes data = prefix;
      data.insert(data.end(), tiff.begin(), tiff.end());
      CPPUNIT_ASSERT_EQUAL_MESSAGE(
        "prefix " + std::string(prefix.begin(), prefix.end()), 1, exifOrientationFromApp1(data)
      );
    }
    CPPUNIT_ASSERT_EQUAL(1, exifOrientationFromApp1(withExifPrefix(withExifPrefix(tiff)))); // double prefix
    Bytes cut = withExifPrefix(tiff);
    cut.resize(cut.size() - 8);
    CPPUNIT_ASSERT_EQUAL(1, exifOrientationFromApp1(cut));
  }

  void testEveryTruncationIsSafe() {
    for (bool be : {false, true}) {
      const Bytes full = buildTiff(specWith(
        be,
        {otherEntry(be, 0x010F, 2, 6, 100),
         otherEntry(be, 0x0110, 2, 6, 110),
         orientationEntry(be, 6),
         otherEntry(be, 0x0131, 2, 4, 90)}
      ));
      const std::size_t orientationEntryEnd = 8 + 2 + 12 * 3;
      for (std::size_t n = 0; n < full.size(); ++n) {
        const Bytes cut(full.begin(), full.begin() + n);
        const int v = exifOrientation(cut);
        const std::string msg = std::string(be ? "MM" : "II") + " truncated to " + std::to_string(n);
        expectInRange(v, msg);
        if (n < orientationEntryEnd) {
          CPPUNIT_ASSERT_EQUAL_MESSAGE(msg, 1, v);
        }
      }
      CPPUNIT_ASSERT_EQUAL(6, exifOrientation(full));
    }
  }

  void testEverySingleByteMutationStaysInRange() {
    for (bool be : {false, true}) {
      const Bytes full = buildTiff(specWith(be, {otherEntry(be, 0x010F, 2, 6, 100), orientationEntry(be, 6)}));
      for (std::size_t i = 0; i < full.size(); ++i) {
        for (std::uint8_t b : {0x00, 0x01, 0x7F, 0x80, 0xFF, 0x2A}) {
          Bytes data = full;
          data[i] = b;
          expectInRange(exifOrientation(data), "byte " + std::to_string(i) + " = " + std::to_string(b));
        }
      }
    }
  }

  void testPseudoRandomBuffers() {
    std::uint32_t state = 12345;
    auto next = [&state] {
      state = state * 1664525u + 1013904223u;
      return state >> 16;
    };
    for (int i = 0; i < 4000; ++i) {
      Bytes data(next() % 160);
      for (auto& b : data) {
        b = static_cast<std::uint8_t>(next());
      }
      if (data.size() >= 8 && i % 3 != 0) {
        const bool be = i % 2 == 0;
        data[0] = data[1] = be ? 'M' : 'I';
        data[2] = be ? 0 : 0x2A;
        data[3] = be ? 0x2A : 0;
        if (i % 5 == 0) {
          data[4] = data[5] = data[6] = 0; // plausible small offset
          data[7] = 8;
        }
      }
      expectInRange(exifOrientation(data), "random buffer " + std::to_string(i));
      expectInRange(exifOrientationFromApp1(withExifPrefix(data)), "random app1 " + std::to_string(i));
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(ExifMalformedTest);
