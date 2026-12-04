#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <transcode/CodecException.h>

#include <string>

#include "SvcEnv.h"

// TC-U08: the service-level negative cache (Failed / TooLarge remembered 10 min, never Busy / OpenFailed /
// shutdown), injected clock, key isolation, bounded LRU, job timeout, purge.

namespace {

using namespace svc_test;
using std::chrono::minutes;
using std::chrono::seconds;

class ServiceNegativeTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(ServiceNegativeTest);
  CPPUNIT_TEST(testFailedIsReusedWithoutRunningAgain);
  CPPUNIT_TEST(testEveryFailureKindIsRemembered);
  CPPUNIT_TEST(testPlanTooLargeIsRemembered);
  CPPUNIT_TEST(testAdmissionTooLargeIsRemembered);
  CPPUNIT_TEST(testRememberedForTenMinutesOnTheInjectedClock);
  CPPUNIT_TEST(testRetryAfterExpirySucceedsOnceTheSourceIsFine);
  CPPUNIT_TEST(testOtherKeysAreUnaffected);
  CPPUNIT_TEST(testOpenFailedIsNotRemembered);
  CPPUNIT_TEST(testBusyIsNotRemembered);
  CPPUNIT_TEST(testJobTimeoutIsFailedAndRemembered);
  CPPUNIT_TEST(testStoreIsBoundedAt4096);
  CPPUNIT_TEST(testPurgeClearsNegativesOfThatIdOnly);
  CPPUNIT_TEST(testPurgeRemovesCacheFilesAndNextGetRegenerates);
  CPPUNIT_TEST(testPurgeWithHostileIdTouchesNothingOutside);
  CPPUNIT_TEST_SUITE_END();

  SvcEnv* m_env = nullptr;

  std::uint64_t negatives() const {
    return m_env->svc->snapshot().negativeEntries;
  }

public:
  void setUp() override {
    m_env = new SvcEnv;
  }

  void tearDown() override {
    delete m_env;
  }

  void testFailedIsReusedWithoutRunningAgain() {
    m_env->jobs.mode = [](const std::string&, Preset) {
      return JobMode::RunCorrupt;
    };
    m_env->start();
    for (int i = 0; i < 4; ++i) {
      CPPUNIT_ASSERT(m_env->get(makeId(1)).status == TranscodeStatus::Failed);
    }
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.planCalls.load());
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, negatives());
  }

  void testEveryFailureKindIsRemembered() {
    m_env->start();
    const JobMode modes[] = {
      JobMode::PlanCorrupt,
      JobMode::PlanUnsupported,
      JobMode::RunCorrupt,
      JobMode::RunOutOfMemory,
      JobMode::RunEncodeFailed,
      JobMode::RunRuntimeError
    };
    unsigned n = 0;
    for (JobMode m : modes) {
      m_env->jobs.mode = [m](const std::string&, Preset) {
        return m;
      };
      const std::string id = makeId(100 + n);
      CPPUNIT_ASSERT(m_env->get(id).status == TranscodeStatus::Failed);
      const unsigned plansBefore = m_env->jobs.planCalls.load();
      CPPUNIT_ASSERT(m_env->get(id).status == TranscodeStatus::Failed);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("remembered: no second plan", plansBefore, m_env->jobs.planCalls.load());
      ++n;
    }
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{n}, negatives());
  }

  void testPlanTooLargeIsRemembered() {
    m_env->jobs.mode = [](const std::string&, Preset) {
      return JobMode::PlanTooLarge;
    };
    m_env->start();
    CPPUNIT_ASSERT(m_env->get(makeId(2)).status == TranscodeStatus::TooLarge);
    CPPUNIT_ASSERT(m_env->get(makeId(2)).status == TranscodeStatus::TooLarge);
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.planCalls.load());
    CPPUNIT_ASSERT_EQUAL(0u, m_env->jobs.runStarted.load());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, negatives());
  }

  void testAdmissionTooLargeIsRemembered() {
    m_env->jobs.estimate = [](const std::string&) {
      return std::size_t{5000};
    };
    auto o = m_env->options();
    o.maxMemoryBytes = 4000; // the estimate exceeds the whole budget
    m_env->start(o);
    CPPUNIT_ASSERT(m_env->get(makeId(3)).status == TranscodeStatus::TooLarge);
    CPPUNIT_ASSERT(m_env->get(makeId(3)).status == TranscodeStatus::TooLarge);
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.planCalls.load());
    CPPUNIT_ASSERT_EQUAL(0u, m_env->jobs.runStarted.load());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, negatives());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().reservedBytes);
  }

  void testRememberedForTenMinutesOnTheInjectedClock() {
    m_env->jobs.mode = [](const std::string&, Preset) {
      return JobMode::RunCorrupt;
    };
    m_env->start();
    CPPUNIT_ASSERT(m_env->get(makeId(4)).status == TranscodeStatus::Failed);
    m_env->clock.advance(minutes{9} + seconds{50});
    CPPUNIT_ASSERT(m_env->get(makeId(4)).status == TranscodeStatus::Failed);
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load()); // still remembered
    m_env->clock.advance(seconds{20});                       // 10 min 10 s after the failure
    CPPUNIT_ASSERT(m_env->get(makeId(4)).status == TranscodeStatus::Failed);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("expired: the job ran again", 2u, m_env->jobs.runStarted.load());
  }

  void testRetryAfterExpirySucceedsOnceTheSourceIsFine() {
    bool broken = true;
    m_env->jobs.mode = [&broken](const std::string&, Preset) {
      return broken ? JobMode::RunCorrupt : JobMode::Ok;
    };
    m_env->start();
    CPPUNIT_ASSERT(m_env->get(makeId(5)).status == TranscodeStatus::Failed);
    broken = false;
    CPPUNIT_ASSERT(m_env->get(makeId(5)).status == TranscodeStatus::Failed); // still remembered
    m_env->clock.advance(minutes{11});
    const auto r = m_env->get(makeId(5));
    CPPUNIT_ASSERT(r.status == TranscodeStatus::Generated);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, negatives()); // the stale entry is gone
    CPPUNIT_ASSERT(m_env->get(makeId(5)).status == TranscodeStatus::Hit);
  }

  void testOtherKeysAreUnaffected() {
    m_env->jobs.modeFull = [](const std::string& s, Preset p, OutputFormat f) {
      return s == makeId(6) && p == Preset::Thumb && f == OutputFormat::Jpeg ? JobMode::RunCorrupt : JobMode::Ok;
    };
    m_env->start();
    CPPUNIT_ASSERT(m_env->get(makeId(6), Preset::Thumb, OutputFormat::Jpeg).status == TranscodeStatus::Failed);
    CPPUNIT_ASSERT(m_env->get(makeId(6), Preset::Preview, OutputFormat::Jpeg).ok());
    CPPUNIT_ASSERT(m_env->get(makeId(6), Preset::Full, OutputFormat::Jpeg).ok());
    CPPUNIT_ASSERT_MESSAGE("same preset, other format", m_env->get(makeId(6), Preset::Thumb, OutputFormat::Png).ok());
    CPPUNIT_ASSERT_MESSAGE("other id", m_env->get(makeId(7), Preset::Thumb, OutputFormat::Jpeg).ok());
    CPPUNIT_ASSERT(m_env->get(makeId(6), Preset::Thumb, OutputFormat::Jpeg).status == TranscodeStatus::Failed);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, negatives());
  }

  void testOpenFailedIsNotRemembered() {
    bool missing = true;
    m_env->jobs.mode = [&missing](const std::string&, Preset) {
      return missing ? JobMode::PlanOpenFailed : JobMode::Ok;
    };
    m_env->start();
    CPPUNIT_ASSERT(m_env->get(makeId(8)).status == TranscodeStatus::Failed);
    CPPUNIT_ASSERT(m_env->get(makeId(8)).status == TranscodeStatus::Failed);
    CPPUNIT_ASSERT_EQUAL(2u, m_env->jobs.planCalls.load()); // asked again each time
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, negatives());
    missing = false; // the file is back
    CPPUNIT_ASSERT(m_env->get(makeId(8)).status == TranscodeStatus::Generated);
  }

  void testBusyIsNotRemembered() {
    auto o = m_env->options();
    o.maxConcurrent = 1;
    o.maxWaiting = 1;
    m_env->start(o);
    m_env->jobs.hold(makeId(9));
    AsyncGet blocker{*m_env, makeId(9)};
    CPPUNIT_ASSERT(waitUntil([&] { return m_env->jobs.running == 1; }));
    const auto r = m_env->get(makeId(10), Preset::Thumb, OutputFormat::Jpeg, 80); // waits, then the deadline passes
    CPPUNIT_ASSERT(r.status == TranscodeStatus::Busy);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, negatives());
    m_env->jobs.release(makeId(9));
    CPPUNIT_ASSERT(blocker.wait().ok());
    CPPUNIT_ASSERT(m_env->get(makeId(10)).status == TranscodeStatus::Generated); // retry works
  }

  void testJobTimeoutIsFailedAndRemembered() {
    auto o = m_env->options();
    o.jobTimeout = std::chrono::milliseconds{60};
    m_env->start(o);
    m_env->jobs.holdAll(); // the fake job only ends when the cancel check fires
    const auto r = m_env->get(makeId(11));
    CPPUNIT_ASSERT(r.status == TranscodeStatus::Failed);
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.cancelSeen.load());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, negatives());
    m_env->jobs.releaseAll();
    CPPUNIT_ASSERT(m_env->get(makeId(11)).status == TranscodeStatus::Failed); // remembered, not retried
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().running);
  }

  void testStoreIsBoundedAt4096() {
    m_env->jobs.mode = [](const std::string&, Preset) {
      return JobMode::PlanCorrupt;
    };
    m_env->start();
    const unsigned total = 4100;
    for (unsigned i = 0; i < total; ++i) {
      CPPUNIT_ASSERT(m_env->get(makeId(10'000 + i)).status == TranscodeStatus::Failed);
    }
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{4096}, negatives());
    const unsigned plans = m_env->jobs.planCalls.load();
    CPPUNIT_ASSERT(m_env->get(makeId(10'000 + total - 1)).status == TranscodeStatus::Failed); // newest: remembered
    CPPUNIT_ASSERT_EQUAL(plans, m_env->jobs.planCalls.load());
    CPPUNIT_ASSERT(m_env->get(makeId(10'000)).status == TranscodeStatus::Failed); // oldest: forgotten, retried
    CPPUNIT_ASSERT_EQUAL(plans + 1, m_env->jobs.planCalls.load());
  }

  void testPurgeClearsNegativesOfThatIdOnly() {
    m_env->jobs.mode = [](const std::string&, Preset) {
      return JobMode::RunCorrupt;
    };
    m_env->start();
    for (auto p : {Preset::Thumb, Preset::Preview}) {
      CPPUNIT_ASSERT(m_env->get(makeId(12), p).status == TranscodeStatus::Failed);
    }
    CPPUNIT_ASSERT(m_env->get(makeId(13)).status == TranscodeStatus::Failed);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{3}, negatives());
    m_env->svc->purge(makeId(12));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, negatives());
    m_env->jobs.mode = nullptr;
    CPPUNIT_ASSERT(m_env->get(makeId(12), Preset::Thumb).status == TranscodeStatus::Generated);
    CPPUNIT_ASSERT(m_env->get(makeId(12), Preset::Preview).status == TranscodeStatus::Generated);
    CPPUNIT_ASSERT(m_env->get(makeId(13)).status == TranscodeStatus::Failed); // untouched
    m_env->svc->purge(makeId(12));                                            // idempotent
    m_env->svc->purge(makeId(12));
  }

  void testPurgeRemovesCacheFilesAndNextGetRegenerates() {
    m_env->start();
    const auto first = m_env->get(makeId(14));
    CPPUNIT_ASSERT(first.status == TranscodeStatus::Generated);
    CPPUNIT_ASSERT(fs::exists(first.path));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, m_env->svc->snapshot().cacheFiles);
    m_env->svc->purge(makeId(14));
    CPPUNIT_ASSERT(!existsNoFollow(first.path));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().cacheFiles);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().cacheBytes);
    CPPUNIT_ASSERT(m_env->get(makeId(14)).status == TranscodeStatus::Generated);
    CPPUNIT_ASSERT_EQUAL(2u, m_env->jobs.runStarted.load());
  }

  void testPurgeWithHostileIdTouchesNothingOutside() {
    m_env->start();
    const fs::path victim = m_env->dir.path() / "victim.thumb.jpg";
    writeFile(victim, patternBytes(33));
    for (const std::string& bad :
         {std::string("../../victim"), std::string(".."), std::string(""), std::string("x/y")}) {
      try {
        m_env->svc->purge(bad);
      } catch (const transcode::CodecException&) {}
    }
    CPPUNIT_ASSERT_EQUAL(std::uintmax_t{33}, sizeOf(victim));
    CPPUNIT_ASSERT(fs::is_directory(m_env->cacheDir()));
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(ServiceNegativeTest);

} // namespace
