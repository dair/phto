// Plan 0023 §4.1, binding decision 2 (thumb / preview presets): the SMALLEST embedded JPEG preview whose long edge is
// >= the target and whose aspect is within 1 % of the raw output; without one, HalfSize when half the raw long edge
// reaches the target, else Full. Pure function: all branches with hand-made probes (plan 0027 TC-U04 selector seam).

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <string>

#include "HeicNefSupport.h"
#include "NefSelectCommon.h"

using namespace hn_test;
using namespace nefsel;

class NefSelectTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(NefSelectTest);
  CPPUNIT_TEST(testNoPreviewUsesHalfSizeWhenHalfReachesTheTarget);
  CPPUNIT_TEST(testNoPreviewFallsBackToFullWhenHalfIsTooSmall);
  CPPUNIT_TEST(testHalfSizeBoundaryIsInclusive);
  CPPUNIT_TEST(testHalfSizeUsesTheFloorOfTheRawLongEdge);
  CPPUNIT_TEST(testPreviewExactlyAtTargetQualifies);
  CPPUNIT_TEST(testPreviewOnePixelBelowTargetFallsBack);
  CPPUNIT_TEST(testSmallestQualifyingPreviewWinsNotTheLargest);
  CPPUNIT_TEST(testSmallestWinsRegardlessOfListOrder);
  CPPUNIT_TEST(testNonJpegPreviewsAreIgnored);
  CPPUNIT_TEST(testAspectMismatchRejectsThePreview);
  CPPUNIT_TEST(testAspectWithinOnePercentQualifies);
  CPPUNIT_TEST(testAspectOutsideOnePercentIsRejected);
  CPPUNIT_TEST(testMismatchedSmallerPreviewIsSkippedForAMatchingLargerOne);
  CPPUNIT_TEST(testPreviewSmallerThanNinetyPercentIsFineForThumbAndPreview);
  CPPUNIT_TEST(testPortraitRawWithFlipAcceptsTheUnrotatedLandscapePreview);
  CPPUNIT_TEST(testFlipDoesNotChangeTheLongEdgeMeasure);
  CPPUNIT_TEST(testStoredPortraitPreviewOfAFlippedRawQualifies);
  CPPUNIT_TEST(testPreviewWithUnknownSizeNeverQualifies);
  CPPUNIT_TEST(testTheDeliveredD40ProbeSelectsTheDocumentedPreviews);
  CPPUNIT_TEST(testScaleNumIsTheSmallestSufficientDctScaleForThePreview);
  CPPUNIT_TEST(testScaleNumIsEightWhenThePreviewBarelyCoversTheTarget);
  CPPUNIT_TEST(testLibRawKindsReportScaleEight);
  CPPUNIT_TEST_SUITE_END();

public:
  void testNoPreviewUsesHalfSizeWhenHalfReachesTheTarget() {
    expectKind("thumb", NefKind::HalfSize, selectNef(probe({4000, 3000}, {}), Preset::Thumb, 512));
    expectKind("preview", NefKind::HalfSize, selectNef(probe({4000, 3000}, {}), Preset::Preview, 1500));
  }

  void testNoPreviewFallsBackToFullWhenHalfIsTooSmall() {
    expectKind("preview 2048 of 4000", NefKind::Full, selectNef(probe({4000, 3000}, {}), Preset::Preview, 2048));
    expectKind("small raw", NefKind::Full, selectNef(probe({800, 600}, {}), Preset::Thumb, 512));
  }

  void testHalfSizeBoundaryIsInclusive() {
    const NefProbeIn p = probe({4000, 3000}, {});
    expectKind("half == target", NefKind::HalfSize, selectNef(p, Preset::Preview, 2000));
    expectKind("half == target - 1", NefKind::Full, selectNef(p, Preset::Preview, 2001));
  }

  void testHalfSizeUsesTheFloorOfTheRawLongEdge() {
    // Ruling: floor(rawLong / 2) >= target (conservative; LibRaw's half output of the 3039 px fixture is 1519 px).
    expectKind("raw 2t+1 qualifies", NefKind::HalfSize, selectNef(probe({4001, 3001}, {}), Preset::Preview, 2000));
    expectKind("floor(4001/2) < 2001", NefKind::Full, selectNef(probe({4001, 3001}, {}), Preset::Preview, 2001));
    expectKind("raw 2t-1 does not", NefKind::Full, selectNef(probe({3999, 2999}, {}), Preset::Preview, 2000));
    expectKind("raw 2t", NefKind::HalfSize, selectNef(probe({4000, 3000}, {}), Preset::Preview, 2000));
  }

  void testPreviewExactlyAtTargetQualifies() {
    expectPreview("512x384 for 512", 0, selectNef(probe({4000, 3000}, {{true, {512, 384}}}), Preset::Thumb, 512));
  }

  void testPreviewOnePixelBelowTargetFallsBack() {
    expectKind("511x383", NefKind::HalfSize, selectNef(probe({4000, 3000}, {{true, {511, 383}}}), Preset::Thumb, 512));
  }

  void testSmallestQualifyingPreviewWinsNotTheLargest() {
    // Largest-instead-of-smallest would give index 0; first-listed would too.
    const NefProbeIn p = probe({4000, 3000}, {{true, {3000, 2250}}, {true, {1024, 768}}, {true, {640, 480}}});
    expectPreview("3000, 1024, 640", 2, selectNef(p, Preset::Thumb, 512));
    expectPreview("target 700", 1, selectNef(p, Preset::Thumb, 700));
    expectPreview("target 1025", 0, selectNef(p, Preset::Thumb, 1025));
  }

  void testSmallestWinsRegardlessOfListOrder() {
    const std::vector<NefPreviewIn> a{{true, {640, 480}}, {true, {3000, 2250}}, {true, {1024, 768}}};
    const std::vector<NefPreviewIn> b{{true, {1024, 768}}, {true, {640, 480}}, {true, {3000, 2250}}};
    expectPreview("640 first", 0, selectNef(probe({4000, 3000}, a), Preset::Thumb, 512));
    expectPreview("640 middle", 1, selectNef(probe({4000, 3000}, b), Preset::Thumb, 512));
  }

  void testNonJpegPreviewsAreIgnored() {
    expectPreview(
      "bitmap 1024x768 then jpeg 640x480",
      1,
      selectNef(probe({4000, 3000}, {{false, {1024, 768}}, {true, {640, 480}}}), Preset::Thumb, 512)
    );
    expectKind(
      "only a large bitmap",
      NefKind::HalfSize,
      selectNef(probe({4000, 3000}, {{false, {3000, 2250}}}), Preset::Thumb, 512)
    );
  }

  void testAspectMismatchRejectsThePreview() {
    expectKind(
      "640x400 of a 4:3 raw",
      NefKind::HalfSize,
      selectNef(probe({4000, 3000}, {{true, {640, 400}}}), Preset::Thumb, 512)
    );
    expectKind(
      "16:9 large preview",
      NefKind::HalfSize,
      selectNef(probe({4000, 3000}, {{true, {1920, 1080}}}), Preset::Thumb, 512)
    );
  }

  void testAspectWithinOnePercentQualifies() {
    const Dim raw{4000, 4000};
    expectPreview("600x595 (0.84 %)", 0, selectNef(probe(raw, {{true, {600, 595}}}), Preset::Thumb, 512));
    expectPreview("595x600 (0.84 %)", 0, selectNef(probe(raw, {{true, {595, 600}}}), Preset::Thumb, 512));
  }

  void testAspectOutsideOnePercentIsRejected() {
    const Dim raw{4000, 4000};
    expectKind("600x593 (1.2 %)", NefKind::HalfSize, selectNef(probe(raw, {{true, {600, 593}}}), Preset::Thumb, 512));
    expectKind("593x600 (1.2 %)", NefKind::HalfSize, selectNef(probe(raw, {{true, {593, 600}}}), Preset::Thumb, 512));
  }

  void testMismatchedSmallerPreviewIsSkippedForAMatchingLargerOne() {
    const NefProbeIn p = probe({4000, 3000}, {{true, {640, 400}}, {true, {3000, 2250}}});
    expectPreview("bad 640x400, good 3000x2250", 1, selectNef(p, Preset::Thumb, 512));
  }

  void testPreviewSmallerThanNinetyPercentIsFineForThumbAndPreview() {
    // The 90 % rule belongs to the full preset only.
    const NefProbeIn p = probe({4000, 3000}, {{true, {2400, 1800}}});
    expectPreview("thumb", 0, selectNef(p, Preset::Thumb, 512));
    expectPreview("preview", 0, selectNef(p, Preset::Preview, 2048));
  }

  void testPortraitRawWithFlipAcceptsTheUnrotatedLandscapePreview() {
    // Flip 6: LibRaw output (rawSize) is portrait, the embedded preview is stored landscape and is not rotated.
    const NefProbeIn p = probe({3000, 4000}, {{true, {640, 480}}}, 6);
    expectPreview("640x480 stored, 3000x4000 raw", 0, selectNef(p, Preset::Thumb, 512));
    expectPreview("flip 8", 0, selectNef(probe({3000, 4000}, {{true, {640, 480}}}, 8), Preset::Thumb, 512));
  }

  void testFlipDoesNotChangeTheLongEdgeMeasure() {
    const NefProbeIn p = probe({3000, 4000}, {{true, {512, 384}}, {true, {511, 383}}}, 6);
    expectPreview("512 long edge", 0, selectNef(p, Preset::Thumb, 512));
    expectKind(
      "511 long edge", NefKind::HalfSize, selectNef(probe({3000, 4000}, {{true, {511, 383}}}, 6), Preset::Thumb, 512)
    );
  }

  void testStoredPortraitPreviewOfAFlippedRawQualifies() {
    // Ruling: aspect is compared as long/short, independent of the flip, so a preview stored portrait qualifies too.
    const NefProbeIn p = probe({3000, 4000}, {{true, {480, 640}}}, 6);
    expectPreview("480x640 stored, 3000x4000 raw, flip 6", 0, selectNef(p, Preset::Thumb, 512));
  }

  void testPreviewWithUnknownSizeNeverQualifies() {
    // LibRaw lists size {0, 0} when it does not know the stored size.
    expectKind("0x0 preview", NefKind::HalfSize, selectNef(probe({4000, 3000}, {{true, {0, 0}}}), Preset::Thumb, 512));
  }

  void testTheDeliveredD40ProbeSelectsTheDocumentedPreviews() {
    // Probe of validations/nef/test/fixtures/valid.nef (see NefProbeTest): bitmap 160x120, jpeg 3008x2000, jpeg
    // 570x375.
    const NefProbeIn p = d40Probe();
    expectPreview("thumb 512", 2, selectNef(p, Preset::Thumb, 512));
    expectPreview("thumb 570 (exactly the small preview)", 2, selectNef(p, Preset::Thumb, 570));
    expectPreview("thumb 571", 1, selectNef(p, Preset::Thumb, 571));
    expectPreview("preview 2048", 1, selectNef(p, Preset::Preview, 2048));
    expectKind("preview 3009: nothing, half 1520 too small", NefKind::Full, selectNef(p, Preset::Preview, 3009));
  }

  void testScaleNumIsTheSmallestSufficientDctScaleForThePreview() {
    const NefProbeIn p = d40Probe();
    const NefSel big = selectNef(p, Preset::Preview, 2048);
    CPPUNIT_ASSERT(big.kind == NefKind::Preview);
    CPPUNIT_ASSERT_EQUAL(refScale({3008, 2000}, targetOf(p.raw, 2048)), big.scaleNum);
    CPPUNIT_ASSERT_MESSAGE("3008 -> 2048 needs a scale below 8", big.scaleNum < 8);
    CPPUNIT_ASSERT_EQUAL(6, big.scaleNum);

    const NefProbeIn onlyBig = probe({3039, 2014}, {{true, {3008, 2000}}});
    const NefSel thumbOfBig = selectNef(onlyBig, Preset::Thumb, 512);
    CPPUNIT_ASSERT_EQUAL(refScale({3008, 2000}, targetOf({3039, 2014}, 512)), thumbOfBig.scaleNum);
    CPPUNIT_ASSERT_EQUAL(2, thumbOfBig.scaleNum);
  }

  void testScaleNumIsEightWhenThePreviewBarelyCoversTheTarget() {
    const NefSel s = selectNef(d40Probe(), Preset::Thumb, 512);
    CPPUNIT_ASSERT(s.kind == NefKind::Preview);
    CPPUNIT_ASSERT_EQUAL(8, s.scaleNum); // 570 * 7 / 8 = 499 < 512
  }

  void testLibRawKindsReportScaleEight() {
    CPPUNIT_ASSERT_EQUAL(8, selectNef(probe({4000, 3000}, {}), Preset::Thumb, 512).scaleNum);
    CPPUNIT_ASSERT_EQUAL(8, selectNef(probe({4000, 3000}, {}), Preset::Preview, 2048).scaleNum);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(NefSelectTest);
