// Plan 0023 §4.1, binding decision 2 (full preset): an embedded preview is used only when it is a JPEG, matches the raw
// aspect within 1 % and is >= 90 % of the raw output in BOTH dimensions (smallest such one); otherwise Full (never
// HalfSize). Includes the flip-aware comparison for portrait files (selector seam; plan 0027 TC-U04).

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include "HeicNefSupport.h"
#include "NefSelectCommon.h"

using namespace hn_test;
using namespace nefsel;

namespace {

long longEdgeOf(Dim d) {
  return d.w > d.h ? d.w : d.h;
}

NefSel selectFull(const NefProbeIn& p) {
  return selectNef(p, Preset::Full, longEdgeOf(p.raw));
}

} // namespace

class NefSelectFullTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(NefSelectFullTest);
  CPPUNIT_TEST(testNearlyFullSizePreviewIsUsed);
  CPPUNIT_TEST(testPreviewAtExactlyNinetyPercentIsUsed);
  CPPUNIT_TEST(testPreviewOneColumnBelowNinetyPercentFallsBackToFull);
  CPPUNIT_TEST(testPreviewOneRowBelowNinetyPercentFallsBackToFull);
  CPPUNIT_TEST(testNoPreviewMeansFullNotHalfSize);
  CPPUNIT_TEST(testSmallPreviewMeansFullNotHalfSize);
  CPPUNIT_TEST(testSmallestPreviewAboveNinetyPercentWins);
  CPPUNIT_TEST(testBitmapPreviewsNeverQualify);
  CPPUNIT_TEST(testAspectMismatchRejectsALargePreview);
  CPPUNIT_TEST(testPreviewLargerThanTheRawOutputQualifies);
  CPPUNIT_TEST(testPortraitRawComparesTheRotatedPreview);
  CPPUNIT_TEST(testPortraitRawNinetyPercentEdges);
  CPPUNIT_TEST(testRotatedFlipsAreAllTreatedLikeSixAndEight);
  CPPUNIT_TEST(testRealD40ProbeUsesTheLargePreview);
  CPPUNIT_TEST(testFullPreviewScaleNumIsEightWhenThePreviewIsNearlyFullSize);
  CPPUNIT_TEST_SUITE_END();

public:
  void testNearlyFullSizePreviewIsUsed() {
    expectPreview("3008x2000 of 3039x2014", 1, selectFull(d40Probe()));
  }

  void testPreviewAtExactlyNinetyPercentIsUsed() {
    expectPreview("3600x2700 of 4000x3000", 0, selectFull(probe({4000, 3000}, {{true, {3600, 2700}}})));
  }

  void testPreviewOneColumnBelowNinetyPercentFallsBackToFull() {
    expectKind("3599x2700", NefKind::Full, selectFull(probe({4000, 3000}, {{true, {3599, 2700}}})));
  }

  void testPreviewOneRowBelowNinetyPercentFallsBackToFull() {
    expectKind("3600x2699", NefKind::Full, selectFull(probe({4000, 3000}, {{true, {3600, 2699}}})));
  }

  void testNoPreviewMeansFullNotHalfSize() {
    expectKind("no preview", NefKind::Full, selectFull(probe({4000, 3000}, {})));
  }

  void testSmallPreviewMeansFullNotHalfSize() {
    expectKind("2048x1536 preview", NefKind::Full, selectFull(probe({4000, 3000}, {{true, {2048, 1536}}})));
  }

  void testSmallestPreviewAboveNinetyPercentWins() {
    const NefProbeIn p = probe({4000, 3000}, {{true, {3900, 2925}}, {true, {3700, 2775}}, {true, {3000, 2250}}});
    expectPreview("3900, 3700, 3000", 1, selectFull(p));
    const NefProbeIn q = probe({4000, 3000}, {{true, {3700, 2775}}, {true, {3900, 2925}}});
    expectPreview("3700, 3900", 0, selectFull(q));
  }

  void testBitmapPreviewsNeverQualify() {
    expectKind("bitmap 4000x3000", NefKind::Full, selectFull(probe({4000, 3000}, {{false, {4000, 3000}}})));
    expectPreview(
      "bitmap then jpeg", 1, selectFull(probe({4000, 3000}, {{false, {3900, 2925}}, {true, {3700, 2775}}}))
    );
  }

  void testAspectMismatchRejectsALargePreview() {
    // 4000x2900 is >= 90 % in both dimensions but 3.4 % off the raw aspect (crop mode).
    expectKind("4000x2900", NefKind::Full, selectFull(probe({4000, 3000}, {{true, {4000, 2900}}})));
  }

  void testPreviewLargerThanTheRawOutputQualifies() {
    expectPreview("4200x3150", 0, selectFull(probe({4000, 3000}, {{true, {4200, 3150}}})));
  }

  void testPortraitRawComparesTheRotatedPreview() {
    // Flip 6: raw output 3000x4000, preview stored 4000x3000 (landscape). Compared unrotated its height is only
    // 75 % of 4000, so a selector that ignores the flip would fall back to Full.
    expectPreview("full-size landscape preview", 0, selectFull(probe({3000, 4000}, {{true, {4000, 3000}}}, 6)));
    expectPreview("flip 8", 0, selectFull(probe({3000, 4000}, {{true, {4000, 3000}}}, 8)));
  }

  void testPortraitRawNinetyPercentEdges() {
    expectPreview("exactly 90 %", 0, selectFull(probe({3000, 4000}, {{true, {3600, 2700}}}, 6)));
    expectKind("3599x2700", NefKind::Full, selectFull(probe({3000, 4000}, {{true, {3599, 2700}}}, 6)));
    expectKind("3600x2699", NefKind::Full, selectFull(probe({3000, 4000}, {{true, {3600, 2699}}}, 6)));
  }

  void testRotatedFlipsAreAllTreatedLikeSixAndEight() {
    for (int orientation : {5, 7}) {
      expectPreview(
        "orientation " + std::to_string(orientation),
        0,
        selectFull(probe({3000, 4000}, {{true, {4000, 3000}}}, orientation))
      );
    }
    expectPreview("upside down, not rotated", 0, selectFull(probe({4000, 3000}, {{true, {4000, 3000}}}, 3)));
  }

  void testRealD40ProbeUsesTheLargePreview() {
    expectPreview("D40", 1, selectFull(d40Probe()));
  }

  void testFullPreviewScaleNumIsEightWhenThePreviewIsNearlyFullSize() {
    const NefSel s = selectFull(d40Probe());
    CPPUNIT_ASSERT(s.kind == NefKind::Preview);
    // 3008 * 7 / 8 = 2632 < 3039 (the full output size): no DCT reduction is possible.
    CPPUNIT_ASSERT_EQUAL(8, s.scaleNum);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(NefSelectFullTest);
