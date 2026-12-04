#include <cppunit/extensions/HelperMacros.h>

#include <string>

#include "PipelineFixtures.h"
#include "ServiceWarmCommon.h"

// TC-E10 (unit part): library warm-up with the genuine pipeline (no fake jobs): real JPEG/PNG sources produce decodable
// thumbs and previews, a corrupt source is counted failed and remembered, and the results serve requests as hits.

namespace {

using namespace svc_test;

bool startsWith(const Bytes& b, std::initializer_list<std::uint8_t> magic) {
  return b.size() >= magic.size() && std::equal(magic.begin(), magic.end(), b.begin());
}

class ServiceWarmRealTest: public WarmFixture {
  CPPUNIT_TEST_SUITE(ServiceWarmRealTest);
  CPPUNIT_TEST(testRealSourcesProduceThumbsAndPreviews);
  CPPUNIT_TEST(testCorruptSourceIsFailedAndRemembered);
  CPPUNIT_TEST_SUITE_END();

public:
  void setUp() override {
    WarmFixture::setUp();
    m_env->start(m_env->realOptions());
  }

  void testRealSourcesProduceThumbsAndPreviews() {
    const std::string jpg = makeId(1), png = makeId(2);
    m_env->writeSource(jpg, pipe_test::jpegQuadrants(900, 600));
    m_env->writeSource(png, pipe_test::pngQuadrants(900, 600, 4), "png");
    for (const Preset p : {Preset::Thumb, Preset::Preview}) {
      CPPUNIT_ASSERT(warm(1, p, SourceFormat::Jpeg, "jpg") == WarmResult::Queued);
      CPPUNIT_ASSERT(warm(2, p, SourceFormat::Png, "png") == WarmResult::Queued);
    }
    CPPUNIT_ASSERT(m_env->svc->waitIdle(std::chrono::steady_clock::now() + std::chrono::seconds{30}));
    CPPUNIT_ASSERT(warmIdle(30000));
    const auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{4}, snap.warmGenerated);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.warmFailed + snap.warmSkipped + snap.warmDropped);
    const auto jt = m_env->get(jpg, Preset::Thumb, OutputFormat::Jpeg);
    const auto pt = m_env->get(png, Preset::Thumb, OutputFormat::Png, 5000, SourceFormat::Png);
    const auto jp = m_env->get(jpg, Preset::Preview, OutputFormat::Jpeg);
    CPPUNIT_ASSERT(
      jt.status == TranscodeStatus::Hit && pt.status == TranscodeStatus::Hit && jp.status == TranscodeStatus::Hit
    );
    CPPUNIT_ASSERT(startsWith(readFile(jt.path), {0xFF, 0xD8}));
    CPPUNIT_ASSERT(startsWith(readFile(pt.path), {0x89, 'P', 'N', 'G'}));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{4}, m_env->svc->snapshot().jobsRun); // the three requests ran no job
  }

  void testCorruptSourceIsFailedAndRemembered() {
    const std::string bad = makeId(3), good = makeId(4);
    m_env->writeSource(bad, patternBytes(4000, 7)); // not a JPEG
    m_env->writeSource(good, pipe_test::jpegQuadrants(300, 200));
    CPPUNIT_ASSERT(warm(3) == WarmResult::Queued);
    CPPUNIT_ASSERT(warm(4) == WarmResult::Queued);
    CPPUNIT_ASSERT(warmIdle(30000));
    auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, snap.warmGenerated);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, snap.warmFailed);
    CPPUNIT_ASSERT(!existsNoFollow(derivPath(3, "thumb")));
    CPPUNIT_ASSERT(warm(3) == WarmResult::Skipped); // remembered: a second warm-up does not retry it
    CPPUNIT_ASSERT(m_env->get(bad).status == TranscodeStatus::Failed);
    CPPUNIT_ASSERT_EQUAL(
      std::uint64_t{1}, m_env->svc->snapshot().jobsRun
    ); // the corrupt source fails at plan time, no job
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(ServiceWarmRealTest);

} // namespace
