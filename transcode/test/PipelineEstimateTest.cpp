// Plan 0023 §8.1, 0027 TC-U05: properties of the memory estimate the plan computes from the headers. The calibrated
// constants are the implementation's business (measured in step 5); only invariants are asserted here. The estimate
// is RenditionPlan::estimateBytes, read with limits that never reject.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include "NefFixtures.h"
#include "PipelineFixtures.h"

using namespace pipe_test;

namespace {

constexpr Pst PRESETS[] = {Pst::Thumb, Pst::Preview, Pst::Full};
constexpr Fmt FORMATS[] = {Fmt::Jpeg, Fmt::Png};

std::uint64_t estimateOf(const std::string& path, Src src, Pst preset, Fmt fmt) {
  Limits l;
  l.maxMemoryBytes = 1ULL << 40;
  l.maxSourcePixels = 1ULL << 40;
  const PlanOut p = plan(path, src, preset, fmt, l);
  CPPUNIT_ASSERT_MESSAGE("plan: " + p.failure.what, !p.failure.failed);
  return p.estimate;
}

std::string label(const char* what, Pst preset, Fmt fmt) {
  return std::string(what) + " " + pstName(preset) + " -> " + fmtName(fmt);
}

} // namespace

class PipelineEstimateTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(PipelineEstimateTest);
  CPPUNIT_TEST(testJpegEstimateGrowsWithSourceSize);
  CPPUNIT_TEST(testPngEstimateGrowsWithSourceSize);
  CPPUNIT_TEST(testInterlacedPngEstimateGrowsWithSourceSize);
  CPPUNIT_TEST(testHeicEstimateGrowsWithSourceSize);
  CPPUNIT_TEST(testEstimateCoversThePlainOutputBuffer);
  CPPUNIT_TEST(testProgressiveJpegNeedsMoreThanBaseline);
  CPPUNIT_TEST(testInterlacedPngNeedsMoreThanPlain);
  CPPUNIT_TEST(testLargerPresetNeverNeedsLessForTheSameSource);
  CPPUNIT_TEST(testEstimateIsDeterministic);
  CPPUNIT_TEST_SUITE_END();

  TempDir m_dir;

  // Estimates for square sources of growing size: never decreasing, and strictly growing for `full`.
  void checkGrows(const char* what, Src kind, const std::vector<std::string>& paths) {
    for (const Pst preset : PRESETS) {
      for (const Fmt fmt : FORMATS) {
        std::uint64_t prev = 0;
        for (std::size_t i = 0; i < paths.size(); ++i) {
          const std::uint64_t est = estimateOf(paths[i], kind, preset, fmt);
          const std::string msg = label(what, preset, fmt) + " size #" + std::to_string(i);
          CPPUNIT_ASSERT_MESSAGE(
            msg + ": estimate must not shrink (" + std::to_string(est) + " < " + std::to_string(prev) + ")", est >= prev
          );
          if (preset == Pst::Full && i > 0) {
            CPPUNIT_ASSERT_MESSAGE(msg + ": full estimate must grow with the output", est > prev);
          }
          prev = est;
        }
      }
    }
  }

public:
  void testJpegEstimateGrowsWithSourceSize() {
    std::vector<std::string> paths;
    for (const int n : {500, 1000, 2000, 4000}) {
      paths.push_back(m_dir.write("j" + std::to_string(n) + ".jpg", codec_test::flatJpeg(n, n)));
    }
    checkGrows("baseline jpeg", Src::Jpeg, paths);
  }

  void testPngEstimateGrowsWithSourceSize() {
    std::vector<std::string> paths;
    for (const int n : {500, 1000, 2000}) {
      paths.push_back(m_dir.write("p" + std::to_string(n) + ".png", pngQuadrants(n, n, 3)));
    }
    checkGrows("png", Src::Png, paths);
  }

  void testInterlacedPngEstimateGrowsWithSourceSize() {
    std::vector<std::string> paths;
    for (const int n : {500, 1000, 2000}) {
      paths.push_back(m_dir.write("a" + std::to_string(n) + ".png", pngQuadrants(n, n, 3, 1, true)));
    }
    checkGrows("adam7 png", Src::Png, paths);
  }

  void testHeicEstimateGrowsWithSourceSize() {
    std::vector<std::string> paths;
    for (const int n : {400, 800, 1600}) {
      paths.push_back(m_dir.write("h" + std::to_string(n) + ".heic", heicQuadrants(n, n * 3 / 4)));
    }
    checkGrows("heic", Src::Heic, paths);
  }

  void testEstimateCoversThePlainOutputBuffer() {
    struct Case {
      const char* name;
      Src kind;
      std::string path;
      long w;
      long h;
    };

    const std::vector<Case> cases = {
      {"jpeg", Src::Jpeg, m_dir.write("o.jpg", jpegQuadrants(2400, 1600)), 2400, 1600},
      {"png", Src::Png, m_dir.write("o.png", pngQuadrants(1600, 1200, 3)), 1600, 1200},
      {"heic", Src::Heic, m_dir.write("o.heic", heicQuadrants(1200, 800)), 1200, 800},
    };
    for (const Case& c : cases) {
      for (const Pst preset : PRESETS) {
        for (const Fmt fmt : FORMATS) {
          const auto [w, h] = refTarget(c.w, c.h, presetEdge(preset));
          const std::uint64_t buffer = static_cast<std::uint64_t>(w) * static_cast<std::uint64_t>(h) * 3;
          const std::uint64_t est = estimateOf(c.path, c.kind, preset, fmt);
          CPPUNIT_ASSERT_MESSAGE(
            label(c.name, preset, fmt) + ": estimate " + std::to_string(est) + " below the output buffer " +
              std::to_string(buffer),
            est >= buffer
          );
        }
      }
    }
  }

  void testProgressiveJpegNeedsMoreThanBaseline() {
    const std::string base = m_dir.write("b.jpg", jpegQuadrants(1500, 1000));
    const std::string prog = m_dir.write("g.jpg", jpegQuadrants(1500, 1000, 3, 1, true));
    for (const Pst preset : PRESETS) {
      for (const Fmt fmt : FORMATS) {
        const std::uint64_t b = estimateOf(base, Src::Jpeg, preset, fmt);
        const std::uint64_t p = estimateOf(prog, Src::Jpeg, preset, fmt);
        CPPUNIT_ASSERT_MESSAGE(
          label("jpeg", preset, fmt) + ": progressive " + std::to_string(p) + " must exceed baseline " +
            std::to_string(b),
          p > b
        );
      }
    }
  }

  void testInterlacedPngNeedsMoreThanPlain() {
    // Adam7 files need the whole decoded image (plan 0023 §4.1): it must be counted.
    const std::string plain = m_dir.write("plain.png", pngQuadrants(1500, 1000, 3));
    const std::string adam = m_dir.write("adam.png", pngQuadrants(1500, 1000, 3, 1, true));
    for (const Pst preset : PRESETS) {
      const std::uint64_t a = estimateOf(adam, Src::Png, preset, Fmt::Jpeg);
      const std::uint64_t p = estimateOf(plain, Src::Png, preset, Fmt::Jpeg);
      CPPUNIT_ASSERT_MESSAGE(
        std::string(pstName(preset)) + ": adam7 " + std::to_string(a) + " must exceed plain " + std::to_string(p), a > p
      );
      CPPUNIT_ASSERT_MESSAGE(
        std::string(pstName(preset)) + ": adam7 holds at least the whole image", a >= 1500ULL * 1000 * 3
      );
    }
  }

  void testLargerPresetNeverNeedsLessForTheSameSource() {
    const std::string jpeg = m_dir.write("l.jpg", codec_test::flatJpeg(3000, 2000));
    const std::string png = m_dir.write("l.png", pngQuadrants(1600, 1200, 3));
    for (const Fmt fmt : FORMATS) {
      for (const auto& [path, kind] : {std::pair{jpeg, Src::Jpeg}, std::pair{png, Src::Png}}) {
        const std::uint64_t t = estimateOf(path, kind, Pst::Thumb, fmt);
        const std::uint64_t p = estimateOf(path, kind, Pst::Preview, fmt);
        const std::uint64_t f = estimateOf(path, kind, Pst::Full, fmt);
        CPPUNIT_ASSERT_MESSAGE(std::string(srcName(kind)) + " thumb <= preview", t <= p);
        CPPUNIT_ASSERT_MESSAGE(std::string(srcName(kind)) + " preview <= full", p <= f);
      }
    }
  }

  void testEstimateIsDeterministic() {
    const std::string path = m_dir.write("d.jpg", jpegQuadrants(800, 600));
    CPPUNIT_ASSERT_EQUAL(
      estimateOf(path, Src::Jpeg, Pst::Preview, Fmt::Jpeg), estimateOf(path, Src::Jpeg, Pst::Preview, Fmt::Jpeg)
    );
    const std::string nef = nef_test::committedNefPath();
    CPPUNIT_ASSERT_EQUAL(
      estimateOf(nef, Src::Nef, Pst::Thumb, Fmt::Jpeg), estimateOf(nef, Src::Nef, Pst::Thumb, Fmt::Jpeg)
    );
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(PipelineEstimateTest);
