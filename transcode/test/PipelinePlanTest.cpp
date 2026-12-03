// Plan 0023 §4.1, §8.1: planRendition rejects sources without an image decoder, decodeMemoryLimit and presetLongEdge
// keep their contracts, and the measurement seam that forces the NEF raw paths (LibRaw half-size / full demosaic)
// produces correct renditions on the real Nikon file (the paths its previews never reach).

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <cstdlib>

#include "NefFixtures.h"
#include "PipelineChecks.h"

using namespace pipe_test;

class PipelinePlanTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(PipelinePlanTest);
  CPPUNIT_TEST(testSourcesWithoutAnImageDecoderAreInvalidArguments);
  CPPUNIT_TEST(testPresetLongEdges);
  CPPUNIT_TEST(testDecodeMemoryLimitCoversTheEstimateAndRespectsTheBudget);
  CPPUNIT_TEST(testForcedHalfSizeRendersTheRawPath);
  CPPUNIT_TEST(testForcedFullDemosaicRendersTheRawPath);
  CPPUNIT_TEST_SUITE_END();

  TempDir m_dir;

public:
  void testSourcesWithoutAnImageDecoderAreInvalidArguments() {
    const std::string path = m_dir.write("a.jpg", jpegQuadrants(64, 64));
    for (int kind = 0; kind < 4; ++kind) {
      const Failure f = planNonImage(kind, path);
      CPPUNIT_ASSERT_MESSAGE("kind " + std::to_string(kind) + " must be rejected", f.failed);
      CPPUNIT_ASSERT_MESSAGE("typed: " + f.what, f.typed);
      CPPUNIT_ASSERT_EQUAL(std::string("InvalidArgument"), f.code);
    }
  }

  void testPresetLongEdges() {
    CPPUNIT_ASSERT_EQUAL(512u, presetLongEdgeOf(Pst::Thumb, 100, 50));
    CPPUNIT_ASSERT_EQUAL(512u, presetLongEdgeOf(Pst::Thumb, 9000, 6000));
    CPPUNIT_ASSERT_EQUAL(2048u, presetLongEdgeOf(Pst::Preview, 100, 50));
    CPPUNIT_ASSERT_EQUAL(2048u, presetLongEdgeOf(Pst::Preview, 6000, 9000));
    CPPUNIT_ASSERT_EQUAL(4000u, presetLongEdgeOf(Pst::Full, 4000, 3000));
    CPPUNIT_ASSERT_EQUAL(3000u, presetLongEdgeOf(Pst::Full, 2000, 3000));
  }

  void testDecodeMemoryLimitCoversTheEstimateAndRespectsTheBudget() {
    Limits l;
    l.maxMemoryBytes = 1ULL << 30;
    for (const std::uint64_t est :
         {std::uint64_t{0}, std::uint64_t{1} << 20, std::uint64_t{50} << 20, std::uint64_t{600} << 20}) {
      const std::uint64_t lim = decodeMemoryLimitOf(est, l);
      CPPUNIT_ASSERT_MESSAGE("limit within the budget for estimate " + std::to_string(est), lim <= l.maxMemoryBytes);
      CPPUNIT_ASSERT_MESSAGE("limit covers the estimate " + std::to_string(est), lim >= est);
    }
    Limits tight;
    tight.maxMemoryBytes = 64ULL << 20;
    CPPUNIT_ASSERT_MESSAGE("capped at the budget", decodeMemoryLimitOf(60ULL << 20, tight) <= tight.maxMemoryBytes);
    CPPUNIT_ASSERT_MESSAGE(
      "saturating estimate does not wrap", decodeMemoryLimitOf(~std::uint64_t{0}, l) == l.maxMemoryBytes
    );
  }

  // Forced raw path through the pipeline: dimensions from the LibRaw render, pixels near LibRaw's own render.
  void checkForced(Pst preset, bool half, Path expected, long expectLong) {
    const std::string path = nef_test::committedNefPath();
    const RunOut r = renderNefForced(path, preset, Fmt::Jpeg, half);
    const std::string what = std::string(half ? "half-size " : "full demosaic ") + pstName(preset);
    CPPUNIT_ASSERT_MESSAGE(what + ": " + describe(r), r.ok());
    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      what + ": planned path", std::string(pathName(expected)), std::string(pathName(r.plannedPath))
    );
    CPPUNIT_ASSERT_EQUAL_MESSAGE(what + ": path taken", std::string(pathName(expected)), std::string(pathName(r.path)));
    CPPUNIT_ASSERT_MESSAGE(what + ": a forced path is not a fallback", !r.fellBack);
    CPPUNIT_ASSERT_MESSAGE(
      what + ": long edge " + std::to_string(std::max(r.w, r.h)), std::labs(std::max(r.w, r.h) - expectLong) <= 1
    );
    const Img ref = nef_test::referenceRender(path, half);
    const auto [w, h] = refTarget(ref.w, ref.h, presetEdge(preset));
    CPPUNIT_ASSERT_MESSAGE(what + ": width " + std::to_string(r.w), std::labs(r.w - w) <= 1);
    CPPUNIT_ASSERT_MESSAGE(what + ": height " + std::to_string(r.h), std::labs(r.h - h) <= 1);
    Want want;
    want.preset = preset;
    want.w = r.w;
    want.h = r.h;
    want.orientation = 0;
    checkContainer(what, r.bytes, want);
    const double diff = gridDiff(decodeOutput(r.bytes, Fmt::Jpeg), ref, 4);
    CPPUNIT_ASSERT_MESSAGE(what + ": differs from LibRaw's own render by " + std::to_string(diff), diff <= 10);
  }

  void testForcedHalfSizeRendersTheRawPath() {
    checkForced(Pst::Thumb, true, Path::NefHalfSize, 512);
    checkForced(Pst::Full, true, Path::NefHalfSize, nef_test::referenceRender(nef_test::committedNefPath(), true).w);
  }

  void testForcedFullDemosaicRendersTheRawPath() {
    checkForced(Pst::Thumb, false, Path::NefFull, 512);
    checkForced(Pst::Preview, false, Path::NefFull, 2048);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(PipelinePlanTest);
