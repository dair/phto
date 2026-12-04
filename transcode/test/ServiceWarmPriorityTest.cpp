#include <cppunit/extensions/HelperMacros.h>

#include <string>

#include "ServiceWarmCommon.h"

// TC-E10 (unit part): interactive requests have priority over library warm-up jobs (Admission::tryAcquire, plan 0023
// §8.3). These mirror the eager-thumbnail priority tests with warm jobs and add the "a warm job is never an admission
// waiter" property, which is what makes a warm-up unable to fill the bounded wait queue of interactive requests.

namespace {

using namespace svc_test;
using std::chrono::milliseconds;

class ServiceWarmPriorityTest: public WarmFixture {
  CPPUNIT_TEST_SUITE(ServiceWarmPriorityTest);
  CPPUNIT_TEST(testWarmYieldsToAWaitingInteractiveRequestForMemory);
  CPPUNIT_TEST(testInteractiveWaiterGoesBeforeAQueuedWarmJob);
  CPPUNIT_TEST(testWarmJobsAreNeverAdmissionWaiters);
  CPPUNIT_TEST(testInteractiveRequestIsNotBusyBecauseOfWarmJobs);
  CPPUNIT_TEST(testInteractiveRequestForAQueuedKeyIsServedAndTheWarmJobSkips);
  CPPUNIT_TEST(testWarmJobsRunOneAtATimeOnTheBackgroundWorker);
  CPPUNIT_TEST(testWarmAndUploadJobsAllRun);
  CPPUNIT_TEST_SUITE_END();

public:
  void testWarmYieldsToAWaitingInteractiveRequestForMemory() {
    // Memory budget 100: A (60) runs, B (80) waits for memory. A warm job C (10) would fit next to A but must not jump
    // ahead of the waiting interactive request.
    m_env->jobs.estimate = [](const std::string& s) {
      return s == makeId(40) ? std::size_t{60} : s == makeId(41) ? std::size_t{80} : std::size_t{10};
    };
    auto o = m_env->options();
    o.maxConcurrent = 2;
    o.maxWaiting = 2;
    o.maxMemoryBytes = 100;
    m_env->start(o);
    m_env->jobs.hold(makeId(40));
    AsyncGet a{*m_env, makeId(40)};
    CPPUNIT_ASSERT(waitUntil([&] { return m_env->jobs.running == 1; }));
    AsyncGet b{*m_env, makeId(41)};
    CPPUNIT_ASSERT(waitUntil([&] { return m_env->svc->snapshot().waiting == 1; }));
    CPPUNIT_ASSERT(warm(42) == WarmResult::Queued);
    std::this_thread::sleep_for(milliseconds{150});
    for (const auto& s : m_env->jobs.startOrder()) {
      CPPUNIT_ASSERT_MESSAGE("the warm job started although a request was waiting", s != makeId(42));
    }
    m_env->jobs.release(makeId(40));
    CPPUNIT_ASSERT(a.wait().ok());
    CPPUNIT_ASSERT(b.wait().ok());
    CPPUNIT_ASSERT(warmIdle());
    const auto order = m_env->jobs.startOrder();
    CPPUNIT_ASSERT_EQUAL(std::size_t{3}, order.size());
    CPPUNIT_ASSERT_EQUAL(makeId(40), order[0]);
    CPPUNIT_ASSERT_EQUAL(makeId(41), order[1]);
    CPPUNIT_ASSERT_EQUAL(makeId(42), order[2]);
  }

  void testInteractiveWaiterGoesBeforeAQueuedWarmJob() {
    startNarrow(8, 1);
    m_env->jobs.hold(makeId(50));
    AsyncGet a{*m_env, makeId(50)};
    CPPUNIT_ASSERT(waitUntil([&] { return m_env->jobs.running == 1; }));
    CPPUNIT_ASSERT(warm(51) == WarmResult::Queued); // queued first, cannot start: the only slot is busy
    std::this_thread::sleep_for(milliseconds{80});
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load());
    AsyncGet b{*m_env, makeId(52)};
    CPPUNIT_ASSERT(waitUntil([&] { return m_env->svc->snapshot().waiting == 1; }));
    m_env->jobs.release(makeId(50));
    CPPUNIT_ASSERT(a.wait().ok() && b.wait().ok());
    CPPUNIT_ASSERT(warmIdle());
    const auto order = m_env->jobs.startOrder();
    CPPUNIT_ASSERT_EQUAL(std::size_t{3}, order.size());
    CPPUNIT_ASSERT_EQUAL(makeId(52), order[1]); // the interactive waiter before the older warm job
    CPPUNIT_ASSERT_EQUAL(makeId(51), order[2]);
  }

  void testWarmJobsAreNeverAdmissionWaiters() {
    startNarrow(8, 1); // one slot, ONE waiter place: a warm job that queued in Admission would take it
    m_env->jobs.hold(makeId(60));
    AsyncGet a{*m_env, makeId(60)};
    CPPUNIT_ASSERT(waitUntil([&] { return m_env->jobs.running == 1; }));
    for (unsigned n = 61; n <= 64; ++n) {
      CPPUNIT_ASSERT(warm(n) == WarmResult::Queued);
    }
    for (int i = 0; i < 10; ++i) { // sample the gauge over ~200 ms
      CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().waiting);
      std::this_thread::sleep_for(milliseconds{20});
    }
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load());
    m_env->jobs.release(makeId(60));
    CPPUNIT_ASSERT(a.wait().ok());
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{4}, m_env->svc->snapshot().warmGenerated);
  }

  void testInteractiveRequestIsNotBusyBecauseOfWarmJobs() {
    startNarrow(8, 1);
    m_env->jobs.hold(makeId(70));
    AsyncGet a{*m_env, makeId(70)};
    CPPUNIT_ASSERT(waitUntil([&] { return m_env->jobs.running == 1; }));
    for (unsigned n = 71; n <= 74; ++n) {
      CPPUNIT_ASSERT(warm(n) == WarmResult::Queued);
    }
    std::this_thread::sleep_for(milliseconds{100});
    AsyncGet b{*m_env, makeId(75)}; // must find the single waiter place free
    CPPUNIT_ASSERT(waitUntil([&] { return m_env->svc->snapshot().waiting == 1; }));
    m_env->jobs.release(makeId(70));
    CPPUNIT_ASSERT(a.wait().ok());
    const auto& rb = b.wait();
    CPPUNIT_ASSERT(rb.status == TranscodeStatus::Generated);
    CPPUNIT_ASSERT(warmIdle());
    const auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(
      std::uint64_t{0},
      snap.requests[static_cast<std::size_t>(Preset::Thumb)][static_cast<std::size_t>(transcode::RequestResult::Busy)]
    );
  }

  void testInteractiveRequestForAQueuedKeyIsServedAndTheWarmJobSkips() {
    m_env->start();
    m_env->jobs.hold(makeId(80));
    CPPUNIT_ASSERT(warm(80) == WarmResult::Queued);
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1));     // the worker holds job 80
    CPPUNIT_ASSERT(warm(81) == WarmResult::Queued); // queued behind it
    const auto r = m_env->get(makeId(81));          // the request does not wait for the warm worker
    CPPUNIT_ASSERT(r.status == TranscodeStatus::Generated);
    m_env->jobs.release(makeId(80));
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT_EQUAL(2u, m_env->jobs.runStarted.load()); // 80 by warm, 81 by the request: no second run of 81
    const auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, snap.warmGenerated);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, snap.warmSkipped);
  }

  void testWarmJobsRunOneAtATimeOnTheBackgroundWorker() {
    m_env->start(); // two slots are available, a warm-up still uses at most one
    for (unsigned n = 90; n < 100; ++n) {
      CPPUNIT_ASSERT(warm(n) == WarmResult::Queued);
    }
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT_EQUAL(10u, m_env->jobs.runFinished.load());
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.maxRunning.load());
  }

  void testWarmAndUploadJobsAllRun() {
    startNarrow(32); // the warm limit (16) must not be reached: the held job would block the submitter
    m_env->jobs.hold(makeId(100));
    CPPUNIT_ASSERT(warm(100) == WarmResult::Queued);
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1));
    for (unsigned n = 101; n < 106; ++n) {
      CPPUNIT_ASSERT(warm(n) == WarmResult::Queued);
      CPPUNIT_ASSERT(eager(n + 10));
    }
    m_env->jobs.release(makeId(100));
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT(idle());
    const auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{6}, snap.warmGenerated);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{5}, snap.eagerGenerated);
    CPPUNIT_ASSERT_EQUAL(std::size_t{11}, regularFiles(m_env->cacheDir() / "r1").size());
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(ServiceWarmPriorityTest);

} // namespace
