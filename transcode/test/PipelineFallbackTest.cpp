// Plan 0023 §4.1 "For the step 5 pipeline", decision 5: a Corrupt HEIC thumbnail falls back to the HEIC primary, a
// Corrupt NEF preview to LibRaw half-size or full, and the result sets fellBack. TooLarge, OpenFailed and Cancelled
// never fall back. The pure selections (heicFallbackSelection / nefFallbackSelection) are checked exhaustively; the
// when-to-fall-back rule is inline in the pipeline, so it is proven by real integration: a thumbnail item (located
// through the `iloc` box) or an embedded NEF preview is damaged inside an otherwise valid file.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <algorithm>
#include <cstdlib>

#include "NefFixtures.h"
#include "PipelineChecks.h"
#include "PipelineHeicDamage.h"

using namespace pipe_test;

namespace {} // namespace

class PipelineFallbackTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(PipelineFallbackTest);
  CPPUNIT_TEST(testHeicFallbackSelectionIsThePrimary);
  CPPUNIT_TEST(testNefFallbackSelectionFollowsTheHalfSizeRule);
  CPPUNIT_TEST(testNefFallbackSelectionForFullIsAlwaysFull);
  CPPUNIT_TEST(testDamagedHeicThumbnailFallsBackToThePrimary);
  CPPUNIT_TEST(testDamagedHeicThumbnailIsIrrelevantForPreviewAndFull);
  CPPUNIT_TEST(testFallbackKeepsOrientationOfThePrimary);
  CPPUNIT_TEST(testDamagedHeicPrimaryStillServesTheThumbnail);
  CPPUNIT_TEST(testBothHeicItemsDamagedFailsAsCorruptWithoutFallbackFlag);
  CPPUNIT_TEST(testCancelledDecodeDoesNotFallBack);
  CPPUNIT_TEST(testVanishedSourceIsOpenFailedAndDoesNotFallBack);
  CPPUNIT_TEST(testFallbackThatExceedsTheBudgetIsTooLargeNotAFallback);
  CPPUNIT_TEST(testPlanReportsTheThumbnailPathEvenWhenTheRunFallsBack);
  CPPUNIT_TEST(testThumbnailOverThePixelCapIsTooLargeAndNeverFallsBack);
  CPPUNIT_TEST(testDamagedNefPreviewFallsBackToLibRaw);
  CPPUNIT_TEST_SUITE_END();

  TempDir m_dir;

  // 1200 x 800 HEIC with one 768 x 512 thumbnail (usable for thumb) whose coded data is destroyed.
  Bytes damagedThumbnailHeic(int orientation = 1) {
    const Bytes file = heicQuadrants(1200, 800, {{768, 512}}, orientation);
    const HeicItems items = heicItems(file);
    CPPUNIT_ASSERT_EQUAL(std::size_t{1}, items.thumbnails.size());
    const Bytes bad = damageItem(file, items.thumbnails[0]);
    // The oracle (libheif itself, strict): the thumbnail is now undecodable and the primary is intact.
    CPPUNIT_ASSERT_MESSAGE("fixture: damaged thumbnail must fail strict decoding", !strictDecodeSucceeds(bad, 0));
    CPPUNIT_ASSERT_MESSAGE("fixture: primary must stay decodable", strictDecodeSucceeds(bad, -1));
    return bad;
  }

public:
  void testHeicFallbackSelectionIsThePrimary() {
    CPPUNIT_ASSERT_EQUAL(std::string(pathName(Path::HeicPrimary)), std::string(pathName(heicFallbackPath())));
  }

  void testNefFallbackSelectionFollowsTheHalfSizeRule() {
    // HalfSize when floor(rawLong / 2) >= target (LibRaw rounds the half size down), else the full demosaic.
    struct Case {
      long rawW;
      long rawH;
      std::uint32_t target;
      Path expected;
    };

    const Case cases[] = {
      {3039, 2014, 512, Path::NefHalfSize},
      {3039, 2014, 1519, Path::NefHalfSize},
      {3039, 2014, 1520, Path::NefFull},
      {3040, 2014, 1520, Path::NefHalfSize},
      {3040, 2014, 1521, Path::NefFull},
      {3039, 2014, 2048, Path::NefFull},
      {1024, 683, 512, Path::NefHalfSize},
      {1023, 683, 512, Path::NefFull},
      {8256, 5504, 2048, Path::NefHalfSize},
      {8256, 5504, 4129, Path::NefFull},
      {2014, 3039, 512, Path::NefHalfSize},
      {2014, 3039, 1520, Path::NefFull},
    };
    for (const Case& c : cases) {
      for (const Pst preset : {Pst::Thumb, Pst::Preview}) {
        CPPUNIT_ASSERT_EQUAL_MESSAGE(
          "raw " + std::to_string(c.rawW) + "x" + std::to_string(c.rawH) + " target " + std::to_string(c.target) + " " +
            pstName(preset),
          std::string(pathName(c.expected)),
          std::string(pathName(nefFallbackPath(c.rawW, c.rawH, preset, c.target)))
        );
      }
    }
  }

  void testNefFallbackSelectionForFullIsAlwaysFull() {
    for (const std::uint32_t target : {512u, 1519u, 3039u}) {
      CPPUNIT_ASSERT_EQUAL(
        std::string(pathName(Path::NefFull)), std::string(pathName(nefFallbackPath(3039, 2014, Pst::Full, target)))
      );
    }
  }

  void testDamagedHeicThumbnailFallsBackToThePrimary() {
    const std::string path = m_dir.write("bad-thumb.heic", damagedThumbnailHeic());
    for (const Fmt fmt : {Fmt::Jpeg, Fmt::Png}) {
      const RunOut r = render(path, Src::Heic, Pst::Thumb, fmt);
      const auto [w, h] = refTarget(1200, 800, 512);
      Want want;
      want.fmt = fmt;
      want.preset = Pst::Thumb;
      want.w = w;
      want.h = h;
      checkRendition(std::string("damaged thumbnail -> ") + fmtName(fmt), r, want);
      CPPUNIT_ASSERT_MESSAGE("fellBack must be set", r.fellBack);
      CPPUNIT_ASSERT_EQUAL(std::string(pathName(Path::HeicPrimary)), std::string(pathName(r.path)));
    }
    // Control: the undamaged file takes the thumbnail and does not report a fallback.
    const std::string good = m_dir.write("good-thumb.heic", heicQuadrants(1200, 800, {{768, 512}}));
    const RunOut ok = render(good, Src::Heic, Pst::Thumb, Fmt::Jpeg);
    CPPUNIT_ASSERT_MESSAGE(describe(ok), ok.ok() && !ok.fellBack);
    CPPUNIT_ASSERT_EQUAL(std::string(pathName(Path::HeicThumbnail)), std::string(pathName(ok.path)));
  }

  void testDamagedHeicThumbnailIsIrrelevantForPreviewAndFull() {
    const std::string path = m_dir.write("bad-thumb2.heic", damagedThumbnailHeic());
    for (const Pst preset : {Pst::Preview, Pst::Full}) {
      const RunOut r = render(path, Src::Heic, preset, Fmt::Jpeg);
      CPPUNIT_ASSERT_MESSAGE(describe(r), r.ok());
      CPPUNIT_ASSERT_MESSAGE(
        std::string(pstName(preset)) + ": the thumbnail is not involved, so no fallback", !r.fellBack
      );
      CPPUNIT_ASSERT_EQUAL(std::string(pathName(Path::HeicPrimary)), std::string(pathName(r.path)));
    }
  }

  void testFallbackKeepsOrientationOfThePrimary() {
    for (const int o : {3, 6, 8}) {
      const std::string path = m_dir.write("bad-thumb-o" + std::to_string(o) + ".heic", damagedThumbnailHeic(o));
      const auto [ow, oh] = orientedSize(1200, 800, o);
      const auto [w, h] = refTarget(ow, oh, 512);
      Want want;
      want.preset = Pst::Thumb;
      want.w = w;
      want.h = h;
      want.orientation = o;
      const RunOut r = render(path, Src::Heic, Pst::Thumb, Fmt::Jpeg);
      checkRendition("fallback with orientation " + std::to_string(o), r, want);
      CPPUNIT_ASSERT(r.fellBack);
    }
  }

  void testDamagedHeicPrimaryStillServesTheThumbnail() {
    const Bytes file = heicQuadrants(1200, 800, {{768, 512}});
    const Bytes bad = damageItem(file, heicItems(file).primary);
    CPPUNIT_ASSERT_MESSAGE("fixture: damaged primary must fail", !strictDecodeSucceeds(bad, -1));
    const std::string path = m_dir.write("bad-primary.heic", bad);
    const RunOut thumb = render(path, Src::Heic, Pst::Thumb, Fmt::Jpeg);
    CPPUNIT_ASSERT_MESSAGE(describe(thumb), thumb.ok() && !thumb.fellBack);
    CPPUNIT_ASSERT_EQUAL(std::string(pathName(Path::HeicThumbnail)), std::string(pathName(thumb.path)));
    const RunOut preview = render(path, Src::Heic, Pst::Preview, Fmt::Jpeg);
    CPPUNIT_ASSERT_MESSAGE(
      "a damaged primary cannot be served: " + describe(preview), preview.failed() && preview.failure().typed
    );
    CPPUNIT_ASSERT_EQUAL(std::string("Corrupt"), preview.failure().code);
    CPPUNIT_ASSERT_MESSAGE("no bytes from a failed rendition", preview.bytes.empty() && !preview.fellBack);
  }

  void testBothHeicItemsDamagedFailsAsCorruptWithoutFallbackFlag() {
    const Bytes file = heicQuadrants(1200, 800, {{768, 512}});
    const HeicItems items = heicItems(file);
    const Bytes bad = damageItem(damageItem(file, items.thumbnails[0]), items.primary);
    const std::string path = m_dir.write("bad-both.heic", bad);
    const RunOut r = render(path, Src::Heic, Pst::Thumb, Fmt::Jpeg);
    CPPUNIT_ASSERT_MESSAGE(describe(r), r.failed() && r.failure().typed);
    CPPUNIT_ASSERT_EQUAL(std::string("Corrupt"), r.failure().code);
    CPPUNIT_ASSERT_MESSAGE("a failed rendition has no bytes", r.bytes.empty());
  }

  void testCancelledDecodeDoesNotFallBack() {
    const std::string path = m_dir.write("bad-thumb3.heic", damagedThumbnailHeic());
    const RunOut r = renderCancelledImmediately(path, Src::Heic, Pst::Thumb, Fmt::Jpeg);
    CPPUNIT_ASSERT_MESSAGE("cancel is a status, not an error: " + describe(r), !r.failed() && r.cancelled);
    CPPUNIT_ASSERT_MESSAGE("no bytes after a cancel", r.bytes.empty());
    CPPUNIT_ASSERT_MESSAGE("cancel never falls back", !r.fellBack);
  }

  void testVanishedSourceIsOpenFailedAndDoesNotFallBack() {
    const std::string path = m_dir.write("vanish.heic", damagedThumbnailHeic());
    const RunOut r = renderRemovingSourceAfterPlan(path, Src::Heic, Pst::Thumb, Fmt::Jpeg);
    CPPUNIT_ASSERT_MESSAGE("plan succeeded", !r.planFailure.failed);
    CPPUNIT_ASSERT_MESSAGE(describe(r), r.runFailure.failed && r.runFailure.typed);
    CPPUNIT_ASSERT_EQUAL(std::string("OpenFailed"), r.runFailure.code);
    CPPUNIT_ASSERT_MESSAGE("OpenFailed never falls back", !r.fellBack && r.bytes.empty());
  }

  void testFallbackThatExceedsTheBudgetIsTooLargeNotAFallback() {
    // The plan fits (thumbnail path), the fallback (primary path) needs more: TooLarge from the run, not a silent
    // retry.
    const std::string bad = m_dir.write("budget.heic", damagedThumbnailHeic());
    const std::string twin = m_dir.write("twin.heic", heicQuadrants(1200, 800));
    Limits roomy;
    const PlanOut viaThumb = plan(bad, Src::Heic, Pst::Thumb, Fmt::Jpeg, roomy);
    const PlanOut viaPrimary = plan(twin, Src::Heic, Pst::Thumb, Fmt::Jpeg, roomy);
    CPPUNIT_ASSERT(!viaThumb.failure.failed && !viaPrimary.failure.failed);
    CPPUNIT_ASSERT_EQUAL(std::string(pathName(Path::HeicThumbnail)), std::string(pathName(viaThumb.path)));
    CPPUNIT_ASSERT_MESSAGE(
      "fixture: the primary path needs more memory than the thumbnail path", viaThumb.estimate < viaPrimary.estimate
    );
    Limits tight;
    tight.maxMemoryBytes = (viaThumb.estimate + viaPrimary.estimate) / 2;
    const RunOut r = render(bad, Src::Heic, Pst::Thumb, Fmt::Jpeg, tight);
    CPPUNIT_ASSERT_MESSAGE("the plan fits: " + describe(r), !r.planFailure.failed);
    CPPUNIT_ASSERT_MESSAGE("the fallback does not fit: " + describe(r), r.runFailure.failed && r.runFailure.typed);
    CPPUNIT_ASSERT_EQUAL(std::string("TooLarge"), r.runFailure.code);
    CPPUNIT_ASSERT_MESSAGE("no bytes", r.bytes.empty() && !r.fellBack);
    // With room for the primary path the same file succeeds through the fallback.
    Limits fits;
    fits.maxMemoryBytes = viaPrimary.estimate * 2;
    const RunOut ok = render(bad, Src::Heic, Pst::Thumb, Fmt::Jpeg, fits);
    CPPUNIT_ASSERT_MESSAGE(describe(ok), ok.ok() && ok.fellBack);
  }

  void testPlanReportsTheThumbnailPathEvenWhenTheRunFallsBack() {
    // Planning reads headers only, so it cannot know the thumbnail is damaged: result.path is what actually decoded.
    const std::string path = m_dir.write("plan.heic", damagedThumbnailHeic());
    const RunOut r = render(path, Src::Heic, Pst::Thumb, Fmt::Jpeg);
    CPPUNIT_ASSERT_MESSAGE(describe(r), r.ok());
    CPPUNIT_ASSERT_EQUAL(std::string(pathName(Path::HeicThumbnail)), std::string(pathName(r.plannedPath)));
    CPPUNIT_ASSERT_EQUAL(std::string(pathName(Path::HeicPrimary)), std::string(pathName(r.path)));
  }

  void testThumbnailOverThePixelCapIsTooLargeAndNeverFallsBack() {
    // The cap is checked on the primary only at plan time; a (malformed) thumbnail with more pixels than the cap makes
    // libheif refuse it: TooLarge, which must not be retried on the primary (that one would fit).
    const std::string path = m_dir.write("huge-thumb.heic", heicQuadrants(1200, 800, {{1800, 1200}}));
    Limits cap;
    cap.maxSourcePixels = 1200ULL * 800;
    const PlanOut p = plan(path, Src::Heic, Pst::Thumb, Fmt::Jpeg, cap);
    CPPUNIT_ASSERT_MESSAGE(p.failure.what, !p.failure.failed);
    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "fixture: the thumbnail is selected", std::string(pathName(Path::HeicThumbnail)), std::string(pathName(p.path))
    );
    const RunOut r = render(path, Src::Heic, Pst::Thumb, Fmt::Jpeg, cap);
    CPPUNIT_ASSERT_MESSAGE(describe(r), r.runFailure.failed && r.runFailure.typed);
    CPPUNIT_ASSERT_EQUAL(std::string("TooLarge"), r.runFailure.code);
    CPPUNIT_ASSERT_MESSAGE("no bytes, no fallback", r.bytes.empty() && !r.fellBack);
  }

  void testDamagedNefPreviewFallsBackToLibRaw() {
    const std::string orig = nef_test::committedNefPath();
    const nef_test::RawRef raw = nef_test::inspectNef(orig);
    const Bytes file = codec_test::readFile(orig);
    Bytes damaged = file;
    // Zero 64 bytes in the middle of both embedded JPEG previews: libjpeg reports corrupt data in either.
    for (const std::size_t idx : {std::size_t{1}, std::size_t{2}}) {
      const Bytes& jpeg = raw.previews[idx].bytes;
      const auto at = std::search(file.begin(), file.end(), jpeg.begin(), jpeg.begin() + 256);
      CPPUNIT_ASSERT_MESSAGE("preview bytes located in the file", at != file.end());
      const std::size_t off = static_cast<std::size_t>(at - file.begin()) + jpeg.size() / 2;
      std::fill_n(damaged.begin() + static_cast<std::ptrdiff_t>(off), 64, std::uint8_t{0});
    }
    const std::string path = m_dir.write("bad-preview.nef", damaged);
    const nef_test::RawRef after = nef_test::inspectNef(path);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("fixture keeps its preview list", raw.previews.size(), after.previews.size());

    struct Case {
      Pst preset;
      Path expected;
      long w;
      long h;
      bool half;
    };

    // thumb: raw 3039 -> half 1519 >= 512; preview/full: 1519 < 2048 -> full demosaic (3039 x 2014, flip 0).
    const Case cases[] = {
      {Pst::Thumb, Path::NefHalfSize, 512, refTarget(1519, 1007, 512).second, true},
      {Pst::Preview, Path::NefFull, 2048, refTarget(3039, 2014, 2048).second, false},
      {Pst::Full, Path::NefFull, 3039, 2014, false},
    };
    for (const Case& c : cases) {
      const RunOut r = render(path, Src::Nef, c.preset, Fmt::Jpeg);
      const std::string what = std::string("damaged NEF previews, ") + pstName(c.preset);
      CPPUNIT_ASSERT_MESSAGE(what + ": " + describe(r), r.ok());
      CPPUNIT_ASSERT_MESSAGE(what + ": fellBack", r.fellBack);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(what + ": path", std::string(pathName(c.expected)), std::string(pathName(r.path)));
      CPPUNIT_ASSERT_EQUAL_MESSAGE(what + ": width", c.w, r.w);
      CPPUNIT_ASSERT_MESSAGE(what + ": height " + std::to_string(r.h), std::abs(r.h - c.h) <= 1);
      Want want;
      want.preset = c.preset;
      want.w = r.w;
      want.h = r.h;
      want.orientation = 0;
      checkContainer(what, r.bytes, want);
      const Img reference = nef_test::referenceRender(orig, c.half);
      const double diff = gridDiff(decodeOutput(r.bytes, Fmt::Jpeg), reference, 4);
      CPPUNIT_ASSERT_MESSAGE(what + ": differs from LibRaw's own render by " + std::to_string(diff), diff <= 10);
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(PipelineFallbackTest);
