// Plan 0023 §4.1, binding decision 2: selectHeicSource picks the SMALLEST thumbnail item whose long edge is >= the
// target and whose aspect ratio is within 1 % of the primary's; otherwise the primary. Pure function: every branch
// is exercised with hand-made probes (plan 0027 TC-U04 selector seam).

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <string>

#include "HeicNefSupport.h"

using namespace hn_test;

namespace {

constexpr HeicSel PRIMARY{false, 0};

HeicSel thumb(int i) {
  return {true, i};
}

std::string describe(HeicSel s) {
  return s.thumbnail ? "Thumbnail(" + std::to_string(s.index) + ")" : "Primary";
}

void expectSel(const std::string& what, HeicSel want, const HeicProbeIn& probe, long target) {
  const HeicSel got = selectHeic(probe, target);
  CPPUNIT_ASSERT_MESSAGE(what + ": expected " + describe(want) + ", got " + describe(got), want == got);
}

HeicProbeIn landscape(std::vector<Dim> thumbs) {
  return {{1200, 800}, std::move(thumbs), false};
}

} // namespace

class HeicSelectTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(HeicSelectTest);
  CPPUNIT_TEST(testNoThumbnailSelectsPrimary);
  CPPUNIT_TEST(testThumbnailBelowTargetSelectsPrimary);
  CPPUNIT_TEST(testThumbnailExactlyAtTargetQualifies);
  CPPUNIT_TEST(testThumbnailOneBelowTargetDoesNot);
  CPPUNIT_TEST(testThumbnailAboveTargetQualifies);
  CPPUNIT_TEST(testSmallestQualifyingThumbnailWinsNotTheLargest);
  CPPUNIT_TEST(testSmallestWinsRegardlessOfFileOrder);
  CPPUNIT_TEST(testSmallestQualifyingSkipsThumbnailsBelowTarget);
  CPPUNIT_TEST(testLongEdgeIsMeasuredNotWidth);
  CPPUNIT_TEST(testAspectMismatchSelectsPrimary);
  CPPUNIT_TEST(testAspectMismatchedSmallerThumbnailIsSkippedForAMatchingLargerOne);
  CPPUNIT_TEST(testAspectWithinOnePercentQualifies);
  CPPUNIT_TEST(testAspectJustOutsideOnePercentIsRejected);
  CPPUNIT_TEST(testAspectExactlyOnePercentIsAccepted);
  CPPUNIT_TEST(testAspectEdgeIsSymmetricForNarrowerAndWiderThumbnails);
  CPPUNIT_TEST(testPortraitPrimaryNeedsPortraitThumbnail);
  CPPUNIT_TEST(testTargetFollowsTheRequestedPreset);
  CPPUNIT_TEST(testPrimarySmallerThanTargetNeverSelectsAThumbnail);
  CPPUNIT_TEST(testTiedThumbnailsGiveAThumbnailAndNeverPrimary);
  CPPUNIT_TEST(testSourceSizeFollowsTheSelection);
  CPPUNIT_TEST_SUITE_END();

public:
  void testNoThumbnailSelectsPrimary() {
    expectSel("no thumbnail items", PRIMARY, landscape({}), 512);
  }

  void testThumbnailBelowTargetSelectsPrimary() {
    expectSel("450x300 for target 512", PRIMARY, landscape({{450, 300}}), 512);
  }

  void testThumbnailExactlyAtTargetQualifies() {
    expectSel("512x341 for target 512", thumb(0), landscape({{512, 341}}), 512);
  }

  void testThumbnailOneBelowTargetDoesNot() {
    expectSel("511x341 for target 512", PRIMARY, landscape({{511, 341}}), 512);
  }

  void testThumbnailAboveTargetQualifies() {
    expectSel("600x400 for target 512", thumb(0), landscape({{600, 400}}), 512);
  }

  void testSmallestQualifyingThumbnailWinsNotTheLargest() {
    // Largest-instead-of-smallest (the plan 0023 §4.1 wording of the original draft) would give index 2.
    expectSel("600, 800, 1000", thumb(0), landscape({{600, 400}, {900, 600}, {1050, 700}}), 512);
    expectSel("1050, 900, 600", thumb(2), landscape({{1050, 700}, {900, 600}, {600, 400}}), 512);
  }

  void testSmallestWinsRegardlessOfFileOrder() {
    expectSel("900, 513, 700", thumb(1), landscape({{900, 600}, {513, 342}, {705, 470}}), 512);
    expectSel("513, 900, 700", thumb(0), landscape({{513, 342}, {900, 600}, {705, 470}}), 512);
  }

  void testSmallestQualifyingSkipsThumbnailsBelowTarget() {
    expectSel("300, 450, 520, 900", thumb(2), landscape({{300, 200}, {450, 300}, {525, 350}, {900, 600}}), 512);
  }

  void testLongEdgeIsMeasuredNotWidth() {
    // 400x600 portrait thumbnail of a portrait primary: its long edge (600) is what counts.
    const HeicProbeIn portrait{{800, 1200}, {{400, 600}}, false};
    expectSel("portrait thumbnail", thumb(0), portrait, 512);
    expectSel("portrait thumbnail, narrower than the target", thumb(0), portrait, 600);
    expectSel("portrait thumbnail, one over", PRIMARY, portrait, 601);
  }

  void testAspectMismatchSelectsPrimary() {
    expectSel("square thumbnail of a 3:2 primary", PRIMARY, landscape({{600, 600}}), 512);
    expectSel("16:9 thumbnail of a 3:2 primary", PRIMARY, landscape({{800, 450}}), 512);
  }

  void testAspectMismatchedSmallerThumbnailIsSkippedForAMatchingLargerOne() {
    expectSel("bad 600x600 then good 900x600", thumb(1), landscape({{600, 600}, {900, 600}}), 512);
  }

  void testAspectWithinOnePercentQualifies() {
    // Primary 1000x1000 (aspect 1.0). 600x595 is 0.84 % off, 595x600 is 0.83 % off.
    const HeicProbeIn sq{{1000, 1000}, {}, false};
    HeicProbeIn p = sq;
    p.thumbs = {{600, 595}};
    expectSel("600x595", thumb(0), p, 512);
    p.thumbs = {{595, 600}};
    expectSel("595x600", thumb(0), p, 512);
  }

  void testAspectJustOutsideOnePercentIsRejected() {
    HeicProbeIn p{{1000, 1000}, {{600, 593}}, false}; // 1.18 %
    expectSel("600x593", PRIMARY, p, 512);
    p.thumbs = {{593, 600}}; // 1.17 %
    expectSel("593x600", PRIMARY, p, 512);
  }

  void testAspectExactlyOnePercentIsAccepted() {
    // Ruling/assumption (docs/testing/transcode-heic-nef.md): "within 1 %" is inclusive. 606x600 and 594x600 are
    // exactly 1 % off a square primary (|w - h| * 1000 == 1000 * h / 100).
    HeicProbeIn p{{1000, 1000}, {{606, 600}}, false};
    expectSel("606x600", thumb(0), p, 512);
    p.thumbs = {{594, 600}};
    expectSel("594x600", thumb(0), p, 512);
    p.thumbs = {{607, 600}};
    expectSel("607x600", PRIMARY, p, 512);
    p.thumbs = {{593, 600}};
    expectSel("593x600", PRIMARY, p, 512);
  }

  void testAspectEdgeIsSymmetricForNarrowerAndWiderThumbnails() {
    HeicProbeIn p{{2000, 1000}, {{1212, 600}}, false}; // 2.02 vs 2.0 = exactly 1 %
    expectSel("wider by exactly 1 %", thumb(0), p, 512);
    p.thumbs = {{1188, 600}};
    expectSel("narrower by exactly 1 %", thumb(0), p, 512);
    p.thumbs = {{1213, 600}};
    expectSel("wider by 1.08 %", PRIMARY, p, 512);
  }

  void testPortraitPrimaryNeedsPortraitThumbnail() {
    // Sizes are post-transform on both sides (probe contract): a landscape thumbnail of a portrait primary does not
    // match.
    const HeicProbeIn p{{3024, 4032}, {{800, 600}, {450, 600}}, false};
    expectSel("landscape then portrait", thumb(1), p, 512);
  }

  void testTargetFollowsTheRequestedPreset() {
    const HeicProbeIn p = landscape({{600, 400}, {1050, 700}});
    expectSel("target 512", thumb(0), p, 512);
    expectSel("target 601", thumb(1), p, 601);
    expectSel("target 1050", thumb(1), p, 1050);
    expectSel("target 1051", PRIMARY, p, 1051);
    expectSel("target 2048", PRIMARY, p, 2048);
    expectSel("target 100", thumb(0), p, 100);
  }

  void testPrimarySmallerThanTargetNeverSelectsAThumbnail() {
    const HeicProbeIn small{{400, 300}, {{200, 150}}, false};
    expectSel("400x300 primary, 200x150 thumbnail", PRIMARY, small, 512);
  }

  void testTiedThumbnailsGiveAThumbnailAndNeverPrimary() {
    const HeicSel got = selectHeic(landscape({{600, 400}, {600, 400}}), 512);
    CPPUNIT_ASSERT_MESSAGE("a qualifying thumbnail must be chosen: " + describe(got), got.thumbnail);
    // Documented by HeicDecoder.h: the first of equally small ones.
    CPPUNIT_ASSERT_EQUAL(0, got.index);
  }

  void testSourceSizeFollowsTheSelection() {
    const HeicProbeIn p = landscape({{450, 300}, {600, 400}});
    CPPUNIT_ASSERT(heicSourceSize(p, PRIMARY) == (Dim{1200, 800}));
    CPPUNIT_ASSERT(heicSourceSize(p, thumb(1)) == (Dim{600, 400}));
    CPPUNIT_ASSERT(heicSourceSize(p, thumb(5)) == (Dim{0, 0}));
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(HeicSelectTest);
