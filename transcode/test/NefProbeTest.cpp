// Plan 0023 §4.1/§4.4: probeNef opens the file with LibRaw (no unpack) and reports the raw output size with the flip
// applied, the orientation and every thumbs_list entry in order. Oracle: LibRaw called directly (NefFixtures).

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <random>

#include "CodecFixtures.h"
#include "HeicNefSupport.h"
#include "HeicTestUtil.h"
#include "NefFixtures.h"

using namespace hn_test;

namespace {

NefProbeOut probeOk(const Bytes& file) {
  const NefProbeOut p = probeNef(file);
  CPPUNIT_ASSERT_MESSAGE("probe failed: " + failText(p.failure), !p.failure.failed);
  return p;
}

} // namespace

class NefProbeTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(NefProbeTest);
  CPPUNIT_TEST(testCommittedD40SizeAndOrientationMatchLibRaw);
  CPPUNIT_TEST(testCommittedD40ListsEveryThumbnailEntryInOrder);
  CPPUNIT_TEST(testBitmapThumbnailIsMarkedNonJpeg);
  CPPUNIT_TEST(testProbeIsHeaderOnlyAndSurvivesATruncatedRawPayload);
  CPPUNIT_TEST(testMissingFileIsOpenFailed);
  CPPUNIT_TEST(testEmptyAndShortReadableFilesAreCorrupt);
  CPPUNIT_TEST(testGarbageIsCorruptOrUnsupportedNeverOpenFailed);
  CPPUNIT_TEST(testDirectoryIsOpenFailed);
  CPPUNIT_TEST(testAJpegFileIsNotANef);
  CPPUNIT_TEST(testTinyTruncationIsTyped);
  CPPUNIT_TEST(testLibRawFlipMapsToTheExifOrientation);
  CPPUNIT_TEST(testFlipValuesLibRawNeverProducesAreIdentity);
  CPPUNIT_TEST_SUITE_END();

public:
  void testCommittedD40SizeAndOrientationMatchLibRaw() {
    const nef_test::RawRef ref = nef_test::inspectNef(nef_test::committedNefPath());
    const NefProbeOut p = probeOk(committedNef());
    CPPUNIT_ASSERT_EQUAL(3039L, p.probe.raw.w);
    CPPUNIT_ASSERT_EQUAL(2014L, p.probe.raw.h);
    CPPUNIT_ASSERT_EQUAL(static_cast<long>(ref.w), p.probe.raw.w);
    CPPUNIT_ASSERT_EQUAL(static_cast<long>(ref.h), p.probe.raw.h);
    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "flip 0 is orientation 1 (the only flip the committed file has)", 1, p.probe.orientation
    );
  }

  void testCommittedD40ListsEveryThumbnailEntryInOrder() {
    const nef_test::RawRef ref = nef_test::inspectNef(nef_test::committedNefPath());
    const NefProbeOut p = probeOk(committedNef());
    CPPUNIT_ASSERT_EQUAL(std::size_t{3}, p.probe.previews.size());
    CPPUNIT_ASSERT_EQUAL(ref.previews.size(), p.probe.previews.size());
    for (std::size_t i = 0; i < ref.previews.size(); ++i) {
      const std::string what = "preview " + std::to_string(i);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(what + " format", ref.previews[i].jpeg, p.probe.previews[i].jpeg);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(what + " width", static_cast<long>(ref.previews[i].w), p.probe.previews[i].size.w);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(what + " height", static_cast<long>(ref.previews[i].h), p.probe.previews[i].size.h);
    }
    CPPUNIT_ASSERT(p.probe.previews[1].size == (Dim{3008, 2000}));
    CPPUNIT_ASSERT(p.probe.previews[2].size == (Dim{570, 375}));
  }

  void testBitmapThumbnailIsMarkedNonJpeg() {
    const NefProbeOut p = probeOk(committedNef());
    CPPUNIT_ASSERT(!p.probe.previews.at(0).jpeg);
    CPPUNIT_ASSERT(p.probe.previews.at(0).size == (Dim{160, 120}));
    CPPUNIT_ASSERT(p.probe.previews.at(1).jpeg);
    CPPUNIT_ASSERT(p.probe.previews.at(2).jpeg);
  }

  void testProbeIsHeaderOnlyAndSurvivesATruncatedRawPayload() {
    // The raw sensor data sits behind the previews (the largest ends at byte 840832); a 1 MB prefix still has every
    // header, so a probe that never unpacks must succeed with the same answer.
    const Bytes prefix = codec_test::truncated(committedNef(), 1000000);
    const NefProbeOut p = probeNef(prefix);
    CPPUNIT_ASSERT_MESSAGE("probe of a 1 MB prefix: " + failText(p.failure), !p.failure.failed);
    CPPUNIT_ASSERT(p.probe.raw == (Dim{3039, 2014}));
    CPPUNIT_ASSERT_EQUAL(std::size_t{3}, p.probe.previews.size());
  }

  void testMissingFileIsOpenFailed() {
    const NefProbeOut p = probeNefPath("/nonexistent/dir/missing.nef");
    CPPUNIT_ASSERT_MESSAGE(failText(p.failure), p.failure.failed && p.failure.typed);
    CPPUNIT_ASSERT_EQUAL(std::string("OpenFailed"), p.failure.code);
  }

  void testEmptyAndShortReadableFilesAreCorrupt() {
    // Ruling: a readable empty or short file is Corrupt (not OpenFailed).
    for (const Bytes& b : {Bytes{}, Bytes{1, 2, 3}}) {
      const NefProbeOut p = probeNef(b);
      CPPUNIT_ASSERT_MESSAGE(
        "size " + std::to_string(b.size()) + ": " + failText(p.failure), p.failure.failed && p.failure.typed
      );
      CPPUNIT_ASSERT_EQUAL_MESSAGE("size " + std::to_string(b.size()), std::string("Corrupt"), p.failure.code);
    }
  }

  void testGarbageIsCorruptOrUnsupportedNeverOpenFailed() {
    std::mt19937 rng(5);
    Bytes junk(4096);
    for (auto& v : junk) {
      v = static_cast<std::uint8_t>(rng());
    }
    const NefProbeOut p = probeNef(junk);
    CPPUNIT_ASSERT_MESSAGE(failText(p.failure), p.failure.failed && p.failure.typed);
    CPPUNIT_ASSERT_MESSAGE("code " + p.failure.code, p.failure.code == "Corrupt" || p.failure.code == "Unsupported");
  }

  void testDirectoryIsOpenFailed() {
    const NefProbeOut p = probeNefPath("/tmp");
    CPPUNIT_ASSERT_MESSAGE(failText(p.failure), p.failure.failed && p.failure.typed);
    CPPUNIT_ASSERT_EQUAL(std::string("OpenFailed"), p.failure.code);
  }

  void testAJpegFileIsNotANef() {
    const NefProbeOut p = probeNef(codec_test::committedJpeg());
    CPPUNIT_ASSERT_MESSAGE(failText(p.failure), p.failure.failed && p.failure.typed);
  }

  void testLibRawFlipMapsToTheExifOrientation() {
    // Binding decision 5: 0 -> 1, 3 -> 3 (180), 5 -> 8 (270 CW), 6 -> 6 (90 CW). The committed file has flip 0 only, so
    // this table is the proof for the other three (docs/testing/transcode-heic-nef.md, gaps).
    CPPUNIT_ASSERT_EQUAL(1, orientationFromFlip(0));
    CPPUNIT_ASSERT_EQUAL(3, orientationFromFlip(3));
    CPPUNIT_ASSERT_EQUAL(8, orientationFromFlip(5));
    CPPUNIT_ASSERT_EQUAL(6, orientationFromFlip(6));
  }

  void testFlipValuesLibRawNeverProducesAreIdentity() {
    // Assumption (not in the spec): anything but 3, 5, 6 means "not rotated".
    for (const int flip : {1, 2, 4, 7, -1, 99}) {
      CPPUNIT_ASSERT_EQUAL_MESSAGE("flip " + std::to_string(flip), 1, orientationFromFlip(flip));
    }
  }

  void testTinyTruncationIsTyped() {
    for (std::size_t n : {std::size_t{8}, std::size_t{64}, std::size_t{1024}}) {
      const NefProbeOut p = probeNef(codec_test::truncated(committedNef(), n));
      CPPUNIT_ASSERT_MESSAGE(
        "cut at " + std::to_string(n) + ": " + failText(p.failure), p.failure.failed && p.failure.typed
      );
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(NefProbeTest);
