#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "PipelineFixtures.h"
#include "SvcEnv.h"

// TC-U07 / TC-U08 with genuine pipeline generations (no fake jobs): small JPEG/PNG fixtures plus the committed HEIC
// and NEF files. Output dimensions are checked with libjpeg/libpng through the pipeline-test helpers.

namespace {

using namespace svc_test;
using pipe_test::Fmt;

constexpr int LONG_WAIT_MS = 30000;

bool startsWith(const Bytes& b, std::initializer_list<std::uint8_t> magic) {
  return b.size() >= magic.size() && std::equal(magic.begin(), magic.end(), b.begin());
}

class ServiceRealTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(ServiceRealTest);
  CPPUNIT_TEST(testJpegThumbIsGeneratedScaledAndThenHit);
  CPPUNIT_TEST(testSmallSourceIsNotUpscaled);
  CPPUNIT_TEST(testPngSourceKeepsPng);
  CPPUNIT_TEST(testJpegSourceToPngOutput);
  CPPUNIT_TEST(testPreviewAndFullAreSeparateFiles);
  CPPUNIT_TEST(testCommittedHeicAndNefFixtures);
  CPPUNIT_TEST(testManyThreadsOneRealJob);
  CPPUNIT_TEST(testDifferentRealKeysRunTogether);
  CPPUNIT_TEST(testCorruptSourceFailsAndIsRemembered);
  CPPUNIT_TEST(testMissingSourceIsRetriedOnceTheFileExists);
  CPPUNIT_TEST(testPixelCapIsTooLargeAndRemembered);
  CPPUNIT_TEST(testMemoryBudgetIsTooLarge);
  CPPUNIT_TEST(testEagerThumbnailsOfRealSources);
  CPPUNIT_TEST_SUITE_END();

  SvcEnv* m_env = nullptr;

public:
  void setUp() override {
    m_env = new SvcEnv;
    m_env->start(m_env->realOptions());
  }

  void tearDown() override {
    delete m_env;
  }

  void testJpegThumbIsGeneratedScaledAndThenHit() {
    const std::string id = makeId(1);
    m_env->writeSource(id, pipe_test::jpegQuadrants(1200, 800));
    const auto r = m_env->get(id);
    CPPUNIT_ASSERT(r.status == TranscodeStatus::Generated);
    CPPUNIT_ASSERT(r.bytes == nullptr);
    CPPUNIT_ASSERT(fs::is_regular_file(r.path));
    CPPUNIT_ASSERT_EQUAL(0640u, modeOf(r.path));
    const Bytes out = readFile(r.path);
    CPPUNIT_ASSERT(startsWith(out, {0xFF, 0xD8, 0xFF}));
    const auto img = pipe_test::decodeOutput(out, Fmt::Jpeg);
    const auto want = pipe_test::refTarget(1200, 800, 512);
    CPPUNIT_ASSERT_EQUAL(want.first, static_cast<long>(img.w));
    CPPUNIT_ASSERT(std::abs(want.second - img.h) <= 1);
    const auto again = m_env->get(id);
    CPPUNIT_ASSERT(again.status == TranscodeStatus::Hit);
    CPPUNIT_ASSERT_EQUAL(r.path.string(), again.path.string());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, m_env->svc->snapshot().jobsRun);
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, entryCount(m_env->cacheDir() / "tmp"));
  }

  void testSmallSourceIsNotUpscaled() {
    const std::string id = makeId(2);
    m_env->writeSource(id, pipe_test::jpegQuadrants(64, 48));
    const auto r = m_env->get(id);
    CPPUNIT_ASSERT(r.ok());
    const auto img = pipe_test::decodeOutput(readFile(r.path), Fmt::Jpeg);
    CPPUNIT_ASSERT(img.w == 64 && img.h == 48);
  }

  void testPngSourceKeepsPng() {
    const std::string id = makeId(3);
    m_env->writeSource(id, pipe_test::pngQuadrants(900, 600, 4), "png");
    const auto r = m_env->get(id, Preset::Thumb, OutputFormat::Png, 5000, SourceFormat::Png);
    CPPUNIT_ASSERT(r.status == TranscodeStatus::Generated);
    CPPUNIT_ASSERT_EQUAL(std::string("png"), r.path.extension().string().substr(1));
    const Bytes out = readFile(r.path);
    CPPUNIT_ASSERT(startsWith(out, {0x89, 'P', 'N', 'G'}));
    const auto img = pipe_test::decodeOutput(out, Fmt::Png);
    CPPUNIT_ASSERT_EQUAL(512, img.w);
    CPPUNIT_ASSERT_EQUAL(4, img.ch); // alpha kept
  }

  void testJpegSourceToPngOutput() {
    const std::string id = makeId(4);
    m_env->writeSource(id, pipe_test::jpegQuadrants(300, 200));
    const auto r = m_env->get(id, Preset::Thumb, OutputFormat::Png);
    CPPUNIT_ASSERT(r.ok());
    CPPUNIT_ASSERT(startsWith(readFile(r.path), {0x89, 'P', 'N', 'G'}));
    CPPUNIT_ASSERT(m_env->get(id, Preset::Thumb, OutputFormat::Jpeg).status == TranscodeStatus::Generated);
    CPPUNIT_ASSERT_EQUAL(std::size_t{2}, regularFiles(m_env->cacheDir() / "r1").size());
  }

  void testPreviewAndFullAreSeparateFiles() {
    const std::string id = makeId(5);
    m_env->writeSource(id, pipe_test::jpegQuadrants(800, 600));
    const auto t = m_env->get(id, Preset::Thumb);
    const auto p = m_env->get(id, Preset::Preview);
    const auto f = m_env->get(id, Preset::Full);
    CPPUNIT_ASSERT(t.ok() && p.ok() && f.ok());
    CPPUNIT_ASSERT(t.path != p.path && p.path != f.path);
    CPPUNIT_ASSERT_EQUAL(512, pipe_test::decodeOutput(readFile(t.path), Fmt::Jpeg).w);
    CPPUNIT_ASSERT_EQUAL(800, pipe_test::decodeOutput(readFile(p.path), Fmt::Jpeg).w); // never upscaled
    CPPUNIT_ASSERT_EQUAL(800, pipe_test::decodeOutput(readFile(f.path), Fmt::Jpeg).w);
  }

  void testCommittedHeicAndNefFixtures() {
    const std::string heic = makeId(6), nef = makeId(7);
    m_env->writeSource(heic, readFile(TRANSCODE_TEST_HEIC), "heic");
    m_env->writeSource(nef, readFile(TRANSCODE_TEST_NEF), "nef");
    const auto h = m_env->get(heic, Preset::Thumb, OutputFormat::Jpeg, LONG_WAIT_MS, SourceFormat::Heic);
    CPPUNIT_ASSERT_MESSAGE("HEIC: " + h.message, h.status == TranscodeStatus::Generated);
    CPPUNIT_ASSERT(startsWith(readFile(h.path), {0xFF, 0xD8, 0xFF}));
    const auto n = m_env->get(nef, Preset::Thumb, OutputFormat::Jpeg, LONG_WAIT_MS, SourceFormat::Nef);
    CPPUNIT_ASSERT_MESSAGE("NEF: " + n.message, n.status == TranscodeStatus::Generated);
    CPPUNIT_ASSERT(startsWith(readFile(n.path), {0xFF, 0xD8, 0xFF}));
    CPPUNIT_ASSERT(
      m_env->get(heic, Preset::Thumb, OutputFormat::Jpeg, 5000, SourceFormat::Heic).status == TranscodeStatus::Hit
    );
  }

  void testManyThreadsOneRealJob() {
    const std::string id = makeId(8);
    m_env->writeSource(id, pipe_test::jpegQuadrants(1600, 1200, 3, 1, true));
    std::vector<std::unique_ptr<AsyncGet>> gets;
    for (int i = 0; i < 6; ++i) {
      gets.push_back(std::make_unique<AsyncGet>(*m_env, id, Preset::Preview));
    }
    std::set<std::string> paths;
    for (auto& g : gets) {
      CPPUNIT_ASSERT(g->wait().ok());
      paths.insert(g->wait().path.string());
    }
    CPPUNIT_ASSERT_EQUAL(std::size_t{1}, paths.size());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, m_env->svc->snapshot().jobsRun);
    CPPUNIT_ASSERT_EQUAL(std::size_t{1}, regularFiles(m_env->cacheDir() / "r1").size());
  }

  void testDifferentRealKeysRunTogether() {
    m_env->svc.reset();
    auto o = m_env->realOptions();
    o.maxConcurrent = 3;
    o.maxWaiting = 0;
    m_env->start(o);
    std::vector<std::unique_ptr<AsyncGet>> gets;
    for (unsigned i = 0; i < 3; ++i) {
      m_env->writeSource(makeId(20 + i), pipe_test::jpegQuadrants(700 + 10 * i, 500));
      gets.push_back(std::make_unique<AsyncGet>(*m_env, makeId(20 + i)));
    }
    for (auto& g : gets) {
      CPPUNIT_ASSERT(g->wait().status == TranscodeStatus::Generated);
    }
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{3}, m_env->svc->snapshot().jobsRun);
  }

  void testCorruptSourceFailsAndIsRemembered() {
    const std::string id = makeId(9);
    m_env->writeSource(id, patternBytes(500, 3));
    const auto r = m_env->get(id);
    CPPUNIT_ASSERT(r.status == TranscodeStatus::Failed);
    CPPUNIT_ASSERT(!r.message.empty());
    CPPUNIT_ASSERT(m_env->get(id).status == TranscodeStatus::Failed);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, m_env->svc->snapshot().negativeEntries);
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, regularFiles(m_env->cacheDir() / "r1").size());
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, entryCount(m_env->cacheDir() / "tmp"));
  }

  void testMissingSourceIsRetriedOnceTheFileExists() {
    const std::string id = makeId(10);
    CPPUNIT_ASSERT(m_env->get(id).status == TranscodeStatus::Failed);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().negativeEntries);
    m_env->writeSource(id, pipe_test::jpegQuadrants(200, 100));
    CPPUNIT_ASSERT(m_env->get(id).status == TranscodeStatus::Generated);
  }

  void testPixelCapIsTooLargeAndRemembered() {
    m_env->svc.reset();
    auto o = m_env->realOptions();
    o.maxSourcePixels = 1000;
    m_env->start(o);
    const std::string id = makeId(11);
    m_env->writeSource(id, pipe_test::jpegQuadrants(64, 48)); // 3072 pixels
    CPPUNIT_ASSERT(m_env->get(id).status == TranscodeStatus::TooLarge);
    CPPUNIT_ASSERT(m_env->get(id).status == TranscodeStatus::TooLarge);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, m_env->svc->snapshot().negativeEntries);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().jobsRun);
  }

  void testMemoryBudgetIsTooLarge() {
    m_env->svc.reset();
    auto o = m_env->realOptions();
    o.maxMemoryBytes = 1000;
    m_env->start(o);
    const std::string id = makeId(12);
    m_env->writeSource(id, pipe_test::jpegQuadrants(1200, 800));
    CPPUNIT_ASSERT(m_env->get(id, Preset::Full).status == TranscodeStatus::TooLarge);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().reservedBytes);
  }

  void testEagerThumbnailsOfRealSources() {
    const std::string jpg = makeId(13), png = makeId(14);
    m_env->writeSource(jpg, pipe_test::jpegQuadrants(900, 600));
    m_env->writeSource(png, pipe_test::pngQuadrants(900, 600, 4), "png");
    CPPUNIT_ASSERT(m_env->svc->enqueueEager(jpg, m_env->src(jpg), SourceFormat::Jpeg));
    CPPUNIT_ASSERT(m_env->svc->enqueueEager(png, m_env->src(png, "png"), SourceFormat::Png));
    CPPUNIT_ASSERT(m_env->svc->waitIdle(std::chrono::steady_clock::now() + std::chrono::seconds{20}));
    const auto j = m_env->get(jpg, Preset::Thumb, OutputFormat::Jpeg);
    const auto p = m_env->get(png, Preset::Thumb, OutputFormat::Png, 5000, SourceFormat::Png);
    CPPUNIT_ASSERT(j.status == TranscodeStatus::Hit);
    CPPUNIT_ASSERT(p.status == TranscodeStatus::Hit);
    CPPUNIT_ASSERT(startsWith(readFile(p.path), {0x89, 'P', 'N', 'G'}));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{2}, m_env->svc->snapshot().jobsRun);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(ServiceRealTest);

} // namespace
