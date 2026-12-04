#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>

#include <memory>
#include <vector>

#include "SvcEnv.h"

// TC-U07: shutdown with a running job, a follower, an admission waiter and queued eager work (plan 0023 §8.3).

namespace {

using namespace svc_test;
using std::chrono::seconds;

class ServiceShutdownTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(ServiceShutdownTest);
  CPPUNIT_TEST(testShutdownWithEverythingInFlightReturnsPromptly);
  CPPUNIT_TEST(testShutdownResultsAreNeverRemembered);
  CPPUNIT_TEST(testBeginShutdownLetsARunningInteractiveJobFinish);
  CPPUNIT_TEST(testAfterBeginShutdownNewGenerationIsRefusedButHitsAreServed);
  CPPUNIT_TEST(testShutdownCancelsARunningEagerJob);
  CPPUNIT_TEST(testRequestsAfterShutdownAreRefused);
  CPPUNIT_TEST(testShutdownOfAnIdleServiceIsPromptAndIdempotent);
  CPPUNIT_TEST(testBeginShutdownThenShutdown);
  CPPUNIT_TEST(testGaugesAreZeroAfterShutdown);
  CPPUNIT_TEST(testDestructorAfterShutdownIsClean);
  CPPUNIT_TEST_SUITE_END();

  SvcEnv* m_env = nullptr;

public:
  void setUp() override {
    m_env = new SvcEnv;
  }

  void tearDown() override {
    delete m_env;
  }

  std::chrono::steady_clock::time_point in(int s) {
    return std::chrono::steady_clock::now() + seconds{s};
  }

  void testShutdownWithEverythingInFlightReturnsPromptly() {
    auto o = m_env->options();
    o.maxConcurrent = 1;
    o.maxWaiting = 2;
    m_env->start(o);
    m_env->jobs.holdAll();
    AsyncGet leader{*m_env, makeId(1)};
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1));
    AsyncGet follower{*m_env, makeId(1)};
    AsyncGet waiter{*m_env, makeId(2)};
    CPPUNIT_ASSERT(waitUntil([&] { return m_env->svc->snapshot().waiting == 1; }));
    CPPUNIT_ASSERT(m_env->svc->enqueueEager(makeId(3), m_env->src(makeId(3)), SourceFormat::Jpeg));
    CPPUNIT_ASSERT(m_env->svc->enqueueEager(makeId(4), m_env->src(makeId(4)), SourceFormat::Jpeg));
    const auto begin = std::chrono::steady_clock::now();
    CPPUNIT_ASSERT(m_env->svc->shutdown(in(5)));
    CPPUNIT_ASSERT(leader.wait().status == TranscodeStatus::ShuttingDown);
    CPPUNIT_ASSERT(follower.wait().status == TranscodeStatus::ShuttingDown);
    CPPUNIT_ASSERT(waiter.wait().status == TranscodeStatus::ShuttingDown);
    CPPUNIT_ASSERT_MESSAGE("everything returned promptly", std::chrono::steady_clock::now() - begin < seconds{3});
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load()); // neither the waiter nor the eager jobs ever ran
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.cancelSeen.load());
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, regularFiles(m_env->cacheDir() / "r1").size());
  }

  void testShutdownResultsAreNeverRemembered() {
    auto o = m_env->options();
    o.maxConcurrent = 1;
    o.maxWaiting = 1;
    m_env->start(o);
    m_env->jobs.holdAll();
    AsyncGet leader{*m_env, makeId(5)};
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1));
    AsyncGet waiter{*m_env, makeId(6)};
    CPPUNIT_ASSERT(waitUntil([&] { return m_env->svc->snapshot().waiting == 1; }));
    m_env->svc->beginShutdown();
    CPPUNIT_ASSERT(waiter.wait().status == TranscodeStatus::ShuttingDown);
    // beginShutdown() is the soft stop: the running interactive leader is not cancelled; shutdown() is the hard stop.
    CPPUNIT_ASSERT(m_env->svc->shutdown(in(5)));
    CPPUNIT_ASSERT(leader.wait().status == TranscodeStatus::ShuttingDown);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().negativeEntries);
  }

  // Plan 0023 §8.3 / drain ruling: a request already RUNNING when the drain starts completes and publishes.
  void testBeginShutdownLetsARunningInteractiveJobFinish() {
    m_env->start();
    m_env->jobs.holdAll();
    AsyncGet leader{*m_env, makeId(14)};
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1));
    m_env->svc->beginShutdown();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, m_env->svc->snapshot().running);
    CPPUNIT_ASSERT_EQUAL(0u, m_env->jobs.cancelSeen.load());
    m_env->jobs.releaseAll();
    const auto r = leader.wait();
    CPPUNIT_ASSERT(r.status == TranscodeStatus::Generated);
    CPPUNIT_ASSERT_EQUAL(0u, m_env->jobs.cancelSeen.load());
    CPPUNIT_ASSERT_EQUAL(std::size_t{1}, regularFiles(m_env->cacheDir() / "r1").size());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().negativeEntries);
    CPPUNIT_ASSERT(m_env->svc->shutdown(in(5)));
  }

  void testAfterBeginShutdownNewGenerationIsRefusedButHitsAreServed() {
    m_env->start();
    CPPUNIT_ASSERT(m_env->get(makeId(15)).ok());
    m_env->svc->beginShutdown();
    CPPUNIT_ASSERT(m_env->get(makeId(15)).status == TranscodeStatus::Hit);
    const unsigned plans = m_env->jobs.planCalls.load();
    CPPUNIT_ASSERT(m_env->get(makeId(16)).status == TranscodeStatus::ShuttingDown);
    CPPUNIT_ASSERT_EQUAL(plans, m_env->jobs.planCalls.load());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().negativeEntries);
  }

  void testShutdownCancelsARunningEagerJob() {
    m_env->start();
    m_env->jobs.holdAll();
    CPPUNIT_ASSERT(m_env->svc->enqueueEager(makeId(7), m_env->src(makeId(7)), SourceFormat::Jpeg));
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1));
    const auto begin = std::chrono::steady_clock::now();
    CPPUNIT_ASSERT(m_env->svc->shutdown(in(5)));
    CPPUNIT_ASSERT(std::chrono::steady_clock::now() - begin < seconds{3});
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.cancelSeen.load());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().negativeEntries);
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, regularFiles(m_env->cacheDir() / "r1").size());
  }

  void testRequestsAfterShutdownAreRefused() {
    m_env->start();
    m_env->svc->beginShutdown();
    CPPUNIT_ASSERT(m_env->get(makeId(8)).status == TranscodeStatus::ShuttingDown);
    CPPUNIT_ASSERT_EQUAL(0u, m_env->jobs.planCalls.load());
    CPPUNIT_ASSERT(!m_env->svc->enqueueEager(makeId(9), m_env->src(makeId(9)), SourceFormat::Jpeg));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().negativeEntries);
  }

  void testShutdownOfAnIdleServiceIsPromptAndIdempotent() {
    m_env->start();
    const auto begin = std::chrono::steady_clock::now();
    CPPUNIT_ASSERT(m_env->svc->shutdown(in(5)));
    CPPUNIT_ASSERT(m_env->svc->shutdown(in(5)));
    CPPUNIT_ASSERT(std::chrono::steady_clock::now() - begin < seconds{2});
  }

  void testBeginShutdownThenShutdown() {
    m_env->start();
    CPPUNIT_ASSERT(m_env->get(makeId(10)).ok());
    m_env->svc->beginShutdown();
    m_env->svc->beginShutdown();
    CPPUNIT_ASSERT(m_env->svc->shutdown(in(5)));
  }

  void testGaugesAreZeroAfterShutdown() {
    auto o = m_env->options();
    o.maxConcurrent = 1;
    o.maxWaiting = 1;
    m_env->start(o);
    m_env->jobs.holdAll();
    AsyncGet a{*m_env, makeId(11)};
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1));
    AsyncGet b{*m_env, makeId(12)};
    CPPUNIT_ASSERT(waitUntil([&] { return m_env->svc->snapshot().waiting == 1; }));
    CPPUNIT_ASSERT(m_env->svc->shutdown(in(5)));
    a.wait();
    b.wait();
    const auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.running);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.waiting);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.reservedBytes);
  }

  void testDestructorAfterShutdownIsClean() {
    m_env->start();
    CPPUNIT_ASSERT(m_env->get(makeId(13)).ok());
    CPPUNIT_ASSERT(m_env->svc->shutdown(in(5)));
    m_env->svc.reset();
    CPPUNIT_ASSERT_EQUAL(std::size_t{1}, regularFiles(m_env->cacheDir() / "r1").size());
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(ServiceShutdownTest);

} // namespace
