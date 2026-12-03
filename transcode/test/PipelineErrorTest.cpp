// Plan 0023 §4.1, §8.1, 0027 TC-U05: source and path failures are typed CodecExceptions (no raw std exceptions, no
// partial output), a damaged source never produces bytes, and a failure leaves nothing behind that breaks the next job.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <algorithm>

#include "NefFixtures.h"
#include "PipelineChecks.h"
#include "PipelineHeicDamage.h"

using namespace pipe_test;

namespace {

constexpr Src ALL_SOURCES[] = {Src::Jpeg, Src::Png, Src::Heic, Src::Nef};

std::string ext(Src s) {
  return s == Src::Jpeg ? ".jpg" : (s == Src::Png ? ".png" : (s == Src::Heic ? ".heic" : ".nef"));
}

void assertTypedFailure(const std::string& what, const RunOut& r, const std::vector<std::string>& codes) {
  CPPUNIT_ASSERT_MESSAGE(what + ": must fail, got " + describe(r), r.failed());
  CPPUNIT_ASSERT_MESSAGE(what + ": must be a typed CodecException, got: " + r.failure().what, r.failure().typed);
  CPPUNIT_ASSERT_MESSAGE(
    what + ": unexpected code " + r.failure().code,
    std::find(codes.begin(), codes.end(), r.failure().code) != codes.end()
  );
  CPPUNIT_ASSERT_MESSAGE(what + ": no bytes on failure", r.bytes.empty());
  CPPUNIT_ASSERT_MESSAGE(what + ": not a cancel", !r.cancelled);
  CPPUNIT_ASSERT_MESSAGE(what + ": no fallback flag on a failure", !r.fellBack);
}

} // namespace

class PipelineErrorTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(PipelineErrorTest);
  CPPUNIT_TEST(testMissingFileIsOpenFailed);
  CPPUNIT_TEST(testDirectoryIsATypedFailure);
  CPPUNIT_TEST(testEmptyFileIsATypedFailure);
  CPPUNIT_TEST(testGarbageIsCorruptForEverySource);
  CPPUNIT_TEST(testSourceOfAnotherFormatIsATypedFailure);
  CPPUNIT_TEST(testTruncatedJpegIsCorruptAtRunTime);
  CPPUNIT_TEST(testTruncatedProgressiveJpegIsCorrupt);
  CPPUNIT_TEST(testTruncatedPngIsCorruptAtRunTime);
  CPPUNIT_TEST(testCorruptPngDataIsCorrupt);
  CPPUNIT_TEST(testTruncatedHeicIsCorruptWithoutFallbackFlag);
  CPPUNIT_TEST(testTruncatedNefIsATypedFailure);
  CPPUNIT_TEST(testPlanFailureLeavesNoStateForTheNextJob);
  CPPUNIT_TEST(testRunFailureLeavesNoStateForTheNextJob);
  CPPUNIT_TEST_SUITE_END();

  TempDir m_dir;

public:
  void testMissingFileIsOpenFailed() {
    for (const Src s : ALL_SOURCES) {
      for (const Pst preset : {Pst::Thumb, Pst::Full}) {
        const RunOut r = render(m_dir.dir() + "/missing" + ext(s), s, preset, Fmt::Jpeg);
        assertTypedFailure(std::string(srcName(s)) + " missing", r, {"OpenFailed"});
      }
    }
  }

  void testDirectoryIsATypedFailure() {
    for (const Src s : ALL_SOURCES) {
      assertTypedFailure(
        std::string(srcName(s)) + " directory", render(m_dir.dir(), s, Pst::Thumb, Fmt::Jpeg), {"OpenFailed", "Corrupt"}
      );
    }
  }

  void testEmptyFileIsATypedFailure() {
    for (const Src s : ALL_SOURCES) {
      const std::string path = m_dir.write("empty" + ext(s), Bytes{});
      assertTypedFailure(
        std::string(srcName(s)) + " empty",
        render(path, s, Pst::Thumb, Fmt::Jpeg),
        {"Corrupt", "OpenFailed", "Unsupported"}
      );
    }
  }

  void testGarbageIsCorruptForEverySource() {
    Bytes junk(4096);
    for (std::size_t i = 0; i < junk.size(); ++i) {
      junk[i] = static_cast<std::uint8_t>(i * 131 + 17);
    }
    for (const Src s : ALL_SOURCES) {
      const std::string path = m_dir.write("junk" + ext(s), junk);
      for (const Pst preset : {Pst::Thumb, Pst::Full}) {
        assertTypedFailure(
          std::string(srcName(s)) + " garbage", render(path, s, preset, Fmt::Png), {"Corrupt", "Unsupported"}
        );
      }
    }
  }

  void testSourceOfAnotherFormatIsATypedFailure() {
    const std::string jpg = m_dir.write("really.jpg", jpegQuadrants(200, 100));
    const std::string png = m_dir.write("really.png", pngQuadrants(200, 100, 3));
    const std::string heic = m_dir.write("really.heic", heicQuadrants(200, 100));
    const std::pair<std::string, Src> wrong[] = {
      {png, Src::Jpeg},
      {heic, Src::Jpeg},
      {jpg, Src::Png},
      {heic, Src::Png},
      {jpg, Src::Heic},
      {png, Src::Heic},
      {jpg, Src::Nef},
      {png, Src::Nef},
    };
    for (const auto& [path, as] : wrong) {
      assertTypedFailure(
        std::string("content declared as ") + srcName(as),
        render(path, as, Pst::Thumb, Fmt::Jpeg),
        {"Corrupt", "Unsupported"}
      );
    }
  }

  void testTruncatedJpegIsCorruptAtRunTime() {
    const Bytes full = jpegQuadrants(800, 600);
    for (const std::size_t keep : {codec_test::jpegSosOffset(full) + 40, full.size() / 2, full.size() - 30}) {
      const std::string path = m_dir.write("cut" + std::to_string(keep) + ".jpg", codec_test::truncated(full, keep));
      const RunOut r = render(path, Src::Jpeg, Pst::Thumb, Fmt::Jpeg);
      assertTypedFailure("jpeg cut at " + std::to_string(keep), r, {"Corrupt"});
      CPPUNIT_ASSERT_MESSAGE("a readable header means the plan succeeds", !r.planFailure.failed);
    }
  }

  void testTruncatedProgressiveJpegIsCorrupt() {
    const Bytes full = jpegQuadrants(800, 600, 3, 1, true);
    const std::string path = m_dir.write("cutp.jpg", codec_test::truncated(full, full.size() * 2 / 3));
    for (const Pst preset : {Pst::Thumb, Pst::Preview}) {
      assertTypedFailure("progressive jpeg cut", render(path, Src::Jpeg, preset, Fmt::Jpeg), {"Corrupt"});
    }
  }

  void testTruncatedPngIsCorruptAtRunTime() {
    const Bytes full = pngQuadrants(800, 600, 3);
    for (const std::size_t keep : {std::size_t{200}, full.size() / 2, full.size() - 20}) {
      const std::string path = m_dir.write("cut" + std::to_string(keep) + ".png", codec_test::truncated(full, keep));
      assertTypedFailure(
        "png cut at " + std::to_string(keep), render(path, Src::Png, Pst::Full, Fmt::Png), {"Corrupt"}
      );
    }
    const Bytes adam = pngQuadrants(400, 300, 3, 1, true);
    const std::string path = m_dir.write("cutadam.png", codec_test::truncated(adam, adam.size() / 2));
    assertTypedFailure("adam7 png cut", render(path, Src::Png, Pst::Thumb, Fmt::Jpeg), {"Corrupt"});
  }

  void testCorruptPngDataIsCorrupt() {
    Bytes png = pngQuadrants(400, 300, 3);
    std::fill(
      png.begin() + static_cast<std::ptrdiff_t>(png.size() / 2),
      png.begin() + static_cast<std::ptrdiff_t>(png.size() / 2 + 40),
      std::uint8_t{0x5A}
    );
    assertTypedFailure(
      "png with damaged IDAT", render(m_dir.write("bad.png", png), Src::Png, Pst::Full, Fmt::Png), {"Corrupt"}
    );
  }

  void testTruncatedHeicIsCorruptWithoutFallbackFlag() {
    const Bytes full = heicQuadrants(800, 600, {{640, 480}});
    for (const Pst preset : {Pst::Thumb, Pst::Preview}) {
      const std::string path = m_dir.write("cut.heic", codec_test::truncated(full, full.size() / 4));
      assertTypedFailure(
        std::string("heic cut ") + pstName(preset), render(path, Src::Heic, preset, Fmt::Jpeg), {"Corrupt"}
      );
    }
  }

  void testTruncatedNefIsATypedFailure() {
    const Bytes full = codec_test::readFile(nef_test::committedNefPath());
    const std::string path = m_dir.write("cut.nef", codec_test::truncated(full, 20000));
    assertTypedFailure("nef cut", render(path, Src::Nef, Pst::Thumb, Fmt::Jpeg), {"Corrupt", "Unsupported"});
  }

  void testPlanFailureLeavesNoStateForTheNextJob() {
    const std::string good = m_dir.write("good.jpg", jpegQuadrants(900, 600));
    const RunOut before = render(good, Src::Jpeg, Pst::Thumb, Fmt::Jpeg);
    Limits tiny;
    tiny.maxSourcePixels = 10;
    CPPUNIT_ASSERT(render(good, Src::Jpeg, Pst::Thumb, Fmt::Jpeg, tiny).failed());
    CPPUNIT_ASSERT(render(m_dir.dir() + "/nope.jpg", Src::Jpeg, Pst::Thumb, Fmt::Jpeg).failed());
    const RunOut after = render(good, Src::Jpeg, Pst::Thumb, Fmt::Jpeg);
    CPPUNIT_ASSERT_MESSAGE(describe(after), after.ok());
    CPPUNIT_ASSERT_MESSAGE("same bytes after failures", before.bytes == after.bytes);
  }

  void testRunFailureLeavesNoStateForTheNextJob() {
    const Bytes full = pngQuadrants(600, 400, 3);
    const std::string bad = m_dir.write("bad.png", codec_test::truncated(full, full.size() / 2));
    const std::string good = m_dir.write("good.png", full);
    const RunOut before = render(good, Src::Png, Pst::Thumb, Fmt::Png);
    CPPUNIT_ASSERT(render(bad, Src::Png, Pst::Thumb, Fmt::Png).failed());
    const RunOut after = render(good, Src::Png, Pst::Thumb, Fmt::Png);
    CPPUNIT_ASSERT_MESSAGE(describe(after), after.ok());
    CPPUNIT_ASSERT_MESSAGE("same bytes after a failed run", before.bytes == after.bytes);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(PipelineErrorTest);
