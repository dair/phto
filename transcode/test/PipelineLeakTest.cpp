// 0027 TC-U05 "reservations/resources are released on every outcome": error, TooLarge, cancel and fallback paths of the
// pipeline leave neither heap nor file descriptors behind. Same protocol as the codec leak loops (steps 3 and 4):
// warm up, then compare heap in use (glibc mallinfo2) and open descriptors over many failing/cancelled jobs.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <algorithm>
#include <functional>

#include "NefFixtures.h"
#include "PipelineChecks.h"
#include "PipelineHeicDamage.h"

using namespace pipe_test;

namespace {

void assertNoGrowth(const std::function<void()>& round, int iterations, const std::string& msg) {
  for (int i = 0; i < 5; ++i) {
    round(); // warm-up: plugin loading, thread pools, allocator arenas
  }
  const std::size_t heap0 = codec_test::heapInUse();
  const std::size_t fds0 = codec_test::openFdCount();
  for (int i = 0; i < iterations; ++i) {
    round();
  }
  const std::size_t heap1 = codec_test::heapInUse();
  const std::size_t grown = heap1 > heap0 ? heap1 - heap0 : 0;
  CPPUNIT_ASSERT_MESSAGE(
    msg + ": heap grew by " + std::to_string(grown) + " bytes over " + std::to_string(iterations) + " rounds",
    grown < 768 * 1024
  );
  CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + ": open descriptors", fds0, codec_test::openFdCount());
}

} // namespace

class PipelineLeakTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(PipelineLeakTest);
  CPPUNIT_TEST(testSourceErrorsLeakNothing);
  CPPUNIT_TEST(testLimitRejectionsLeakNothing);
  CPPUNIT_TEST(testCancelledJobsLeakNothing);
  CPPUNIT_TEST(testHeicFallbackLeaksNothing);
  CPPUNIT_TEST(testNefFallbackLeaksNothing);
  CPPUNIT_TEST(testSuccessfulJobsLeakNothing);
  CPPUNIT_TEST_SUITE_END();

  TempDir m_dir;

public:
  void testSourceErrorsLeakNothing() {
    const Bytes jpeg = jpegQuadrants(600, 400);
    const Bytes progressive = jpegQuadrants(600, 400, 3, 1, true);
    const Bytes png = pngQuadrants(600, 400, 3);
    const Bytes adam = pngQuadrants(300, 200, 3, 1, true);
    const std::string cutJpeg = m_dir.write("a.jpg", codec_test::truncated(jpeg, jpeg.size() / 2));
    const std::string cutProg = m_dir.write("p.jpg", codec_test::truncated(progressive, progressive.size() / 2));
    const std::string cutPng = m_dir.write("a.png", codec_test::truncated(png, png.size() / 2));
    const std::string cutAdam = m_dir.write("i.png", codec_test::truncated(adam, adam.size() / 2));
    const Bytes heic = heicQuadrants(400, 300, {{320, 240}});
    const std::string badHeic =
      m_dir.write("a.heic", damageItem(damageItem(heic, heicItems(heic).primary), heicItems(heic).thumbnails[0]));
    const std::string junkNef = m_dir.write("a.nef", Bytes(2048, 0x42));
    const std::string missing = m_dir.dir() + "/missing.jpg";
    assertNoGrowth(
      [&] {
        (void)render(cutJpeg, Src::Jpeg, Pst::Thumb, Fmt::Jpeg);
        (void)render(cutProg, Src::Jpeg, Pst::Preview, Fmt::Png);
        (void)render(cutPng, Src::Png, Pst::Full, Fmt::Png);
        (void)render(cutAdam, Src::Png, Pst::Thumb, Fmt::Jpeg);
        (void)render(badHeic, Src::Heic, Pst::Thumb, Fmt::Jpeg);
        (void)render(junkNef, Src::Nef, Pst::Preview, Fmt::Jpeg);
        (void)render(missing, Src::Jpeg, Pst::Thumb, Fmt::Jpeg);
      },
      100,
      "source errors"
    );
  }

  void testLimitRejectionsLeakNothing() {
    const std::string jpeg = m_dir.write("l.jpg", jpegQuadrants(600, 400));
    const std::string png = m_dir.write("l.png", rawcodec::patchPngDims(pngQuadrants(16, 16, 3), 60000, 60000));
    const std::string heic = m_dir.write("l.heic", heicQuadrants(400, 300));
    Limits cap;
    cap.maxSourcePixels = 1000;
    Limits budget;
    budget.maxMemoryBytes = 1024;
    assertNoGrowth(
      [&] {
        (void)render(jpeg, Src::Jpeg, Pst::Thumb, Fmt::Jpeg, cap);
        (void)render(jpeg, Src::Jpeg, Pst::Full, Fmt::Png, budget);
        (void)render(png, Src::Png, Pst::Thumb, Fmt::Jpeg);
        (void)render(heic, Src::Heic, Pst::Preview, Fmt::Jpeg, cap);
        (void)render(nef_test::committedNefPath(), Src::Nef, Pst::Thumb, Fmt::Jpeg, cap);
        (void)render(nef_test::committedNefPath(), Src::Nef, Pst::Thumb, Fmt::Jpeg, budget);
      },
      150,
      "limit rejections"
    );
  }

  void testCancelledJobsLeakNothing() {
    const std::string jpeg = m_dir.write("c.jpg", jpegQuadrants(1600, 1200));
    const std::string prog = m_dir.write("cp.jpg", jpegQuadrants(1600, 1200, 3, 1, true));
    const std::string png = m_dir.write("c.png", pngQuadrants(1200, 900, 3));
    const std::string adam = m_dir.write("ci.png", pngQuadrants(800, 600, 3, 1, true));
    const std::string heic = m_dir.write("c.heic", heicQuadrants(800, 600, {{640, 480}}));
    const std::string nef = nef_test::committedNefPath();
    assertNoGrowth(
      [&] {
        (void)render(jpeg, Src::Jpeg, Pst::Full, Fmt::Jpeg, {}, 200);
        (void)render(prog, Src::Jpeg, Pst::Preview, Fmt::Jpeg, {}, 3);
        (void)render(png, Src::Png, Pst::Full, Fmt::Png, {}, 150);
        (void)render(adam, Src::Png, Pst::Thumb, Fmt::Jpeg, {}, 100);
        (void)render(heic, Src::Heic, Pst::Thumb, Fmt::Jpeg, {}, 1);
        (void)render(heic, Src::Heic, Pst::Full, Fmt::Png, {}, 2);
        (void)render(nef, Src::Nef, Pst::Thumb, Fmt::Jpeg, {}, 1);
        (void)render(nef, Src::Nef, Pst::Full, Fmt::Jpeg, {}, 2);
        (void)renderCancelledImmediately(jpeg, Src::Jpeg, Pst::Thumb, Fmt::Jpeg);
      },
      100,
      "cancelled jobs"
    );
  }

  void testHeicFallbackLeaksNothing() {
    const Bytes heic = heicQuadrants(800, 600, {{640, 480}});
    const std::string path = m_dir.write("f.heic", damageItem(heic, heicItems(heic).thumbnails[0]));
    assertNoGrowth(
      [&] {
        const RunOut r = render(path, Src::Heic, Pst::Thumb, Fmt::Jpeg);
        CPPUNIT_ASSERT_MESSAGE(describe(r), r.ok() && r.fellBack);
      },
      30,
      "heic fallback"
    );
  }

  void testNefFallbackLeaksNothing() {
    // The fallback decodes with LibRaw half-size after the preview failed: all LibRaw state must be released.
    const std::string orig = nef_test::committedNefPath();
    const nef_test::RawRef raw = nef_test::inspectNef(orig);
    Bytes file = codec_test::readFile(orig);
    for (const std::size_t idx : {std::size_t{1}, std::size_t{2}}) {
      const Bytes& jpeg = raw.previews[idx].bytes;
      const auto at = std::search(file.begin(), file.end(), jpeg.begin(), jpeg.begin() + 256);
      CPPUNIT_ASSERT(at != file.end());
      std::fill_n(at + static_cast<std::ptrdiff_t>(jpeg.size() / 2), 64, std::uint8_t{0});
    }
    const std::string path = m_dir.write("f.nef", file);
    assertNoGrowth(
      [&] {
        const RunOut r = render(path, Src::Nef, Pst::Thumb, Fmt::Jpeg);
        CPPUNIT_ASSERT_MESSAGE(describe(r), r.ok() && r.fellBack);
      },
      10,
      "nef fallback"
    );
  }

  void testSuccessfulJobsLeakNothing() {
    const std::string jpeg = m_dir.write("s.jpg", jpegQuadrants(900, 600));
    const std::string png = m_dir.write("s.png", pngQuadrants(900, 600, 4));
    const std::string heic = m_dir.write("s.heic", heicQuadrants(600, 400, {{320, 214}}, 6));
    assertNoGrowth(
      [&] {
        (void)render(jpeg, Src::Jpeg, Pst::Thumb, Fmt::Jpeg);
        (void)render(jpeg, Src::Jpeg, Pst::Preview, Fmt::Png);
        (void)render(png, Src::Png, Pst::Thumb, Fmt::Jpeg);
        (void)render(png, Src::Png, Pst::Full, Fmt::Png);
        (void)render(heic, Src::Heic, Pst::Thumb, Fmt::Jpeg);
      },
      30,
      "successful jobs"
    );
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(PipelineLeakTest);
