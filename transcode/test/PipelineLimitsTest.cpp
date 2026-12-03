// Plan 0023 §8.1, 0027 TC-U05, decision 1: planRendition reads headers only and throws TooLarge when the source pixels
// (64-bit arithmetic) exceed maxSourcePixels or the estimate exceeds maxMemoryBytes, before any decode. The pixel cap
// boundary is exact; a decompression bomb is rejected quickly without a big allocation.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <functional>

#include "NefFixtures.h"
#include "PipelineChecks.h"

using namespace pipe_test;

namespace {

constexpr Pst PRESETS[] = {Pst::Thumb, Pst::Preview, Pst::Full};

void assertTooLargeAtPlan(const std::string& what, const RunOut& r) {
  CPPUNIT_ASSERT_MESSAGE(what + ": plan must fail, got " + describe(r), r.planFailure.failed);
  CPPUNIT_ASSERT_MESSAGE(what + ": typed exception: " + r.planFailure.what, r.planFailure.typed);
  CPPUNIT_ASSERT_EQUAL_MESSAGE(what + ": error code", std::string("TooLarge"), r.planFailure.code);
  CPPUNIT_ASSERT_MESSAGE(what + ": nothing may have been run or produced", !r.runFailure.failed && r.bytes.empty());
}

// Exact boundary of the pixel cap: cap == pixels passes (plan and run), cap == pixels - 1 is TooLarge at plan time.
void checkCapBoundary(const std::string& label, const std::string& path, Src kind, std::uint64_t pixels) {
  for (const Pst preset : PRESETS) {
    const std::string what = label + " " + pstName(preset);
    Limits atCap;
    atCap.maxSourcePixels = pixels;
    const RunOut ok = render(path, kind, preset, Fmt::Jpeg, atCap);
    CPPUNIT_ASSERT_MESSAGE(what + " at the cap: " + describe(ok), ok.ok() && !ok.bytes.empty());
    Limits below;
    below.maxSourcePixels = pixels - 1;
    assertTooLargeAtPlan(what + " one pixel below the cap", render(path, kind, preset, Fmt::Jpeg, below));
  }
}

// Runs `fn` in a forked child; returns its exit code (99 when it did not exit normally, e.g. killed by the alarm).
int inChild(const std::function<int()>& fn) {
  const pid_t pid = fork();
  CPPUNIT_ASSERT_MESSAGE("fork failed", pid >= 0);
  if (pid == 0) {
    alarm(30);
    _exit(fn());
  }
  int status = 0;
  waitpid(pid, &status, 0);
  return WIFEXITED(status) ? WEXITSTATUS(status) : 99;
}

long maxRssKb() {
  rusage ru{};
  getrusage(RUSAGE_SELF, &ru);
  return ru.ru_maxrss;
}

// Child body: plan must throw TooLarge within 1 s and grow the peak RSS by less than 64 MiB.
int bombCheck(const std::string& path, Src kind) {
  const long before = maxRssKb();
  const auto t0 = std::chrono::steady_clock::now();
  const PlanOut p = plan(path, kind, Pst::Full, Fmt::Jpeg);
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
  if (!p.failure.failed || p.failure.code != "TooLarge") {
    return 1;
  }
  if (maxRssKb() - before > 64 * 1024) {
    return 2;
  }
  return ms > 1000 ? 3 : 0;
}

} // namespace

class PipelineLimitsTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(PipelineLimitsTest);
  CPPUNIT_TEST(testLibraryDefaultsAre100MpAnd1GiB);
  CPPUNIT_TEST(testPixelCapBoundaryJpeg);
  CPPUNIT_TEST(testPixelCapBoundaryPng);
  CPPUNIT_TEST(testPixelCapBoundaryHeic);
  CPPUNIT_TEST(testPixelCapBoundaryNefUsesTheRawSize);
  CPPUNIT_TEST(testPixelCapRejectsBeforeDecodingAnyData);
  CPPUNIT_TEST(testPngDeclaring60000By60000IsRejectedQuicklyWithoutAllocating);
  CPPUNIT_TEST(testJpegDeclaring60000By60000IsRejectedQuicklyWithoutAllocating);
  CPPUNIT_TEST(testPixelProductDoesNotWrapAt32Bits);
  CPPUNIT_TEST(testTinyMemoryBudgetIsTooLargeForEverySource);
  CPPUNIT_TEST(testMemoryBudgetRejectsBeforeDecodingAnyData);
  CPPUNIT_TEST(testMemoryBudgetBoundaryIsTheEstimate);
  CPPUNIT_TEST(testPlanReportsSourceSizeAndPath);
  CPPUNIT_TEST_SUITE_END();

  TempDir m_dir;

  std::string jpegPath() {
    return m_dir.write("a.jpg", jpegQuadrants(400, 300));
  }

public:
  void testLibraryDefaultsAre100MpAnd1GiB() {
    const Limits d = libraryDefaultLimits();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{100'000'000}, d.maxSourcePixels);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1} << 30, d.maxMemoryBytes);
  }

  void testPixelCapBoundaryJpeg() {
    checkCapBoundary("jpeg 400x300", jpegPath(), Src::Jpeg, 400ULL * 300);
  }

  void testPixelCapBoundaryPng() {
    checkCapBoundary("png 400x300", m_dir.write("a.png", pngQuadrants(400, 300, 3)), Src::Png, 400ULL * 300);
  }

  void testPixelCapBoundaryHeic() {
    checkCapBoundary("heic 640x480", m_dir.write("a.heic", heicQuadrants(640, 480)), Src::Heic, 640ULL * 480);
  }

  void testPixelCapBoundaryNefUsesTheRawSize() {
    // The source is the raw image (3039 x 2014) on every path, the embedded 3008 x 2000 preview included.
    const nef_test::RawRef raw = nef_test::inspectNef(nef_test::committedNefPath());
    checkCapBoundary("nef", nef_test::committedNefPath(), Src::Nef, static_cast<std::uint64_t>(raw.w) * raw.h);
  }

  void testPixelCapRejectsBeforeDecodingAnyData() {
    // A valid header over a truncated body: the verdict is TooLarge (header only), not Corrupt (which a decode gives).
    const Bytes full = jpegQuadrants(400, 300);
    const std::string path = m_dir.write("cut.jpg", codec_test::truncated(full, codec_test::jpegSosOffset(full) + 40));
    Limits cap;
    cap.maxSourcePixels = 400 * 300 - 1;
    assertTooLargeAtPlan("truncated jpeg over the cap", render(path, Src::Jpeg, Pst::Thumb, Fmt::Jpeg, cap));
    const std::string pngPath = m_dir.write("cut.png", codec_test::truncated(pngQuadrants(400, 300, 3), 200));
    assertTooLargeAtPlan("truncated png over the cap", render(pngPath, Src::Png, Pst::Full, Fmt::Png, cap));
  }

  void testPngDeclaring60000By60000IsRejectedQuicklyWithoutAllocating() {
    const std::string path = m_dir.write("bomb.png", rawcodec::patchPngDims(pngQuadrants(16, 16, 3), 60000, 60000));
    assertTooLargeAtPlan("png 60000x60000", render(path, Src::Png, Pst::Thumb, Fmt::Jpeg));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("child: 1 not TooLarge, 2 RSS grew, 3 slow", 0, inChild([&] {
                                   return bombCheck(path, Src::Png);
                                 }));
  }

  void testJpegDeclaring60000By60000IsRejectedQuicklyWithoutAllocating() {
    const std::string path = m_dir.write("bomb.jpg", patchJpegDims(jpegQuadrants(16, 16), 60000, 60000));
    assertTooLargeAtPlan("jpeg 60000x60000", render(path, Src::Jpeg, Pst::Thumb, Fmt::Jpeg));
    CPPUNIT_ASSERT_EQUAL_MESSAGE("child: 1 not TooLarge, 2 RSS grew, 3 slow", 0, inChild([&] {
                                   return bombCheck(path, Src::Jpeg);
                                 }));
  }

  void testPixelProductDoesNotWrapAt32Bits() {
    // 65536 x 65536 is 2^32 pixels: a 32-bit product wraps to 0 and would slip under any cap.
    const std::string png = m_dir.write("wrap.png", rawcodec::patchPngDims(pngQuadrants(16, 16, 3), 65536, 65536));
    assertTooLargeAtPlan("png 65536x65536", render(png, Src::Png, Pst::Thumb, Fmt::Jpeg));
    const std::string wide = m_dir.write("wide.png", rawcodec::patchPngDims(pngQuadrants(16, 16, 3), 262144, 16384));
    assertTooLargeAtPlan("png 262144x16384", render(wide, Src::Png, Pst::Thumb, Fmt::Jpeg));
    const std::string jpg = m_dir.write("wrap.jpg", patchJpegDims(jpegQuadrants(16, 16), 65500, 65500));
    assertTooLargeAtPlan("jpeg 65500x65500", render(jpg, Src::Jpeg, Pst::Full, Fmt::Png));
  }

  void testTinyMemoryBudgetIsTooLargeForEverySource() {
    Limits tiny;
    tiny.maxMemoryBytes = 1024;
    const std::string heic = m_dir.write("a.heic", heicQuadrants(640, 480));
    const std::string png = m_dir.write("a.png", pngQuadrants(400, 300, 3));
    const std::string adam = m_dir.write("adam.png", pngQuadrants(400, 300, 3, 1, true));
    const std::string prog = m_dir.write("p.jpg", jpegQuadrants(400, 300, 3, 1, true));
    const std::pair<const char*, std::pair<std::string, Src>> sources[] = {
      {"jpeg", {jpegPath(), Src::Jpeg}},
      {"progressive jpeg", {prog, Src::Jpeg}},
      {"png", {png, Src::Png}},
      {"adam7 png", {adam, Src::Png}},
      {"heic", {heic, Src::Heic}},
      {"nef", {nef_test::committedNefPath(), Src::Nef}},
    };
    for (const auto& [name, src] : sources) {
      for (const Pst preset : PRESETS) {
        for (const Fmt fmt : {Fmt::Jpeg, Fmt::Png}) {
          assertTooLargeAtPlan(
            std::string(name) + " " + pstName(preset) + " " + fmtName(fmt) + " with a 1 KiB budget",
            render(src.first, src.second, preset, fmt, tiny)
          );
        }
      }
    }
  }

  void testMemoryBudgetRejectsBeforeDecodingAnyData() {
    const Bytes full = jpegQuadrants(400, 300, 3, 1, true);
    const std::string path = m_dir.write("cut.jpg", codec_test::truncated(full, codec_test::jpegSosOffset(full) + 40));
    Limits tiny;
    tiny.maxMemoryBytes = 1024;
    assertTooLargeAtPlan("truncated progressive jpeg", render(path, Src::Jpeg, Pst::Preview, Fmt::Jpeg, tiny));
  }

  // The estimate is the exact budget boundary: estimate passes, estimate - 1 is TooLarge; never non-monotonic.
  void testMemoryBudgetBoundaryIsTheEstimate() {
    const std::string path = m_dir.write("big.jpg", jpegQuadrants(1500, 1000));
    for (const Pst preset : PRESETS) {
      Limits l;
      l.maxMemoryBytes = 1ULL << 40;
      const PlanOut p = plan(path, Src::Jpeg, preset, Fmt::Jpeg, l);
      CPPUNIT_ASSERT_MESSAGE(p.failure.what, !p.failure.failed);
      const std::uint64_t est = p.estimate;
      const std::string what = std::string("jpeg ") + pstName(preset) + " estimate " + std::to_string(est);
      for (const std::uint64_t budget : {est, est + 1, est * 2}) {
        l.maxMemoryBytes = budget;
        const RunOut r = render(path, Src::Jpeg, preset, Fmt::Jpeg, l);
        CPPUNIT_ASSERT_MESSAGE(what + ": budget " + std::to_string(budget) + " must pass: " + describe(r), r.ok());
      }
      for (const std::uint64_t budget : {est - 1, est / 2, std::uint64_t{1}}) {
        l.maxMemoryBytes = budget;
        assertTooLargeAtPlan(
          what + ": budget " + std::to_string(budget), render(path, Src::Jpeg, preset, Fmt::Jpeg, l)
        );
      }
      // The job holds its output image: the estimate cannot be below the plain output buffer.
      const auto [w, h] = refTarget(1500, 1000, presetEdge(preset));
      CPPUNIT_ASSERT_MESSAGE(what + " below the output buffer", est >= static_cast<std::uint64_t>(w * h * 3));
    }
  }

  void testPlanReportsSourceSizeAndPath() {
    const PlanOut jpeg = plan(jpegPath(), Src::Jpeg, Pst::Thumb, Fmt::Jpeg);
    CPPUNIT_ASSERT(!jpeg.failure.failed);
    CPPUNIT_ASSERT_EQUAL(400L, jpeg.sourceW);
    CPPUNIT_ASSERT_EQUAL(300L, jpeg.sourceH);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{120000}, jpeg.sourcePixels);
    CPPUNIT_ASSERT_EQUAL(std::string(pathName(Path::JpegScaled)), std::string(pathName(jpeg.path)));
    // HEIC: size after transformations (irot 6 swaps the stored 640 x 480).
    const PlanOut heic = plan(m_dir.write("r.heic", heicQuadrants(640, 480, {}, 6)), Src::Heic, Pst::Full, Fmt::Jpeg);
    CPPUNIT_ASSERT(!heic.failure.failed);
    CPPUNIT_ASSERT_EQUAL(480L, heic.sourceW);
    CPPUNIT_ASSERT_EQUAL(640L, heic.sourceH);
    // NEF: the visible raw size, not a preview's.
    const PlanOut nef = plan(nef_test::committedNefPath(), Src::Nef, Pst::Thumb, Fmt::Jpeg);
    CPPUNIT_ASSERT(!nef.failure.failed);
    CPPUNIT_ASSERT_EQUAL(3039L, nef.sourceW);
    CPPUNIT_ASSERT_EQUAL(2014L, nef.sourceH);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(PipelineLimitsTest);
