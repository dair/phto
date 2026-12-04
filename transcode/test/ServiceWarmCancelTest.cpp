#include <cppunit/extensions/HelperMacros.h>

#include <string>

#include "ServiceWarmCommon.h"

// TC-E10 (unit part): cancelWarm and beginShutdown - a blocked submitter is woken, queued warm jobs are dropped (upload
// jobs stay), a running warm job finishes after a cancel and is interrupted by a drain, a fresh run works afterwards
// (plan 0023 §8.3). eagerQueueCapacity 4 makes the warm limit 2 queued entries.

namespace {

using namespace svc_test;
using std::chrono::milliseconds;

class ServiceWarmCancelTest: public WarmFixture {
  CPPUNIT_TEST_SUITE(ServiceWarmCancelTest);
  CPPUNIT_TEST(testCancelledFlagReturnsCancelledWithoutQueueing);
  CPPUNIT_TEST(testCancelWakesABlockedSubmitter);
  CPPUNIT_TEST(testCancelWakesASubmitterBlockedBehindUploadJobs);
  CPPUNIT_TEST(testCancelWarmDropsQueuedWarmJobsAndKeepsUploadJobs);
  CPPUNIT_TEST(testRunningWarmJobFinishesAfterCancel);
  CPPUNIT_TEST(testCancelDropsAWarmJobWaitingForAnAdmissionSlot);
  CPPUNIT_TEST(testCancelWarmIsIdempotentAndAFreshRunWorksAfterwards);
  CPPUNIT_TEST(testWaitWarmIdleBlocksUntilTheJobsEnd);
  CPPUNIT_TEST(testWaitWarmIdleWaitsForTheLastRunningJob);
  CPPUNIT_TEST(testBeginShutdownWakesABlockedSubmitterAndDropsWarmJobs);
  CPPUNIT_TEST(testSubmitAfterShutdownIsCancelled);
  CPPUNIT_TEST_SUITE_END();

  bool queueWarmFull(AsyncWarm& blocked) {
    std::this_thread::sleep_for(milliseconds{150}); // negative check: a submitter that is not blocked returns at once
    return !blocked.done();
  }

public:
  void testCancelledFlagReturnsCancelledWithoutQueueing() {
    m_env->start();
    std::atomic<bool> cancelled{true};
    const auto r =
      m_env->svc->enqueueWarm(makeId(1), m_env->src(makeId(1)), SourceFormat::Jpeg, Preset::Thumb, cancelled);
    CPPUNIT_ASSERT(r == WarmResult::Cancelled);
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT_EQUAL(0u, m_env->jobs.planCalls.load());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().warmQueued);
  }

  void testCancelWakesABlockedSubmitter() {
    startNarrow(4);
    m_env->jobs.holdAll();
    CPPUNIT_ASSERT(warm(1) == WarmResult::Queued);
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1));
    CPPUNIT_ASSERT(warm(2) == WarmResult::Queued);
    CPPUNIT_ASSERT(warm(3) == WarmResult::Queued);
    AsyncWarm fourth{*m_env, 4};
    CPPUNIT_ASSERT(queueWarmFull(fourth));
    fourth.cancel();
    CPPUNIT_ASSERT_MESSAGE(
      "a cancelled submitter must return promptly", waitUntil([&] { return fourth.done(); }, 2000)
    );
    CPPUNIT_ASSERT(fourth.wait() == WarmResult::Cancelled);
    auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{3}, snap.warmQueued);  // job 4 was never queued
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{2}, snap.warmDropped); // jobs 2 and 3 were queued: cancelWarm dropped them
    m_env->jobs.releaseAll();
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runFinished.load()); // only the running job 1 completed
    CPPUNIT_ASSERT(!existsNoFollow(derivPath(4, "thumb")));
  }

  void testCancelWakesASubmitterBlockedBehindUploadJobs() {
    // The queue is full of UPLOAD jobs, so cancelWarm() drops nothing and only its wake-up can release the submitter;
    // the running job stays held (a running warm job is not cancelled), so no worker progress can wake it either.
    startNarrow(4);
    m_env->jobs.holdAll();
    CPPUNIT_ASSERT(eager(1));
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1)); // the worker holds the upload job 1
    CPPUNIT_ASSERT(eager(2));
    CPPUNIT_ASSERT(eager(3)); // 2 entries = the warm limit
    AsyncWarm submitter{*m_env, 4};
    CPPUNIT_ASSERT(queueWarmFull(submitter));
    submitter.cancel();
    CPPUNIT_ASSERT_MESSAGE(
      "cancelWarm() must wake a submitter that waits behind upload jobs",
      waitUntil([&] { return submitter.done(); }, 2000)
    );
    CPPUNIT_ASSERT(submitter.wait() == WarmResult::Cancelled);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().warmQueued);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().eagerDropped);
  }

  void testCancelWarmDropsQueuedWarmJobsAndKeepsUploadJobs() {
    auto o = m_env->options();
    o.maxConcurrent = 1;
    o.maxWaiting = 0;
    o.eagerQueueCapacity = 16;
    m_env->start(o);
    m_env->jobs.holdAll();
    CPPUNIT_ASSERT(warm(1) == WarmResult::Queued);
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1));
    CPPUNIT_ASSERT(warm(2) == WarmResult::Queued);
    CPPUNIT_ASSERT(eager(10));
    CPPUNIT_ASSERT(warm(3) == WarmResult::Queued);
    CPPUNIT_ASSERT(eager(11));
    m_env->svc->cancelWarm();
    auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{2}, snap.warmDropped);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.eagerDropped);
    m_env->jobs.releaseAll();
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT(idle());
    snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, snap.warmGenerated);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{2}, snap.eagerGenerated);
    CPPUNIT_ASSERT(fs::is_regular_file(derivPath(1, "thumb")));
    CPPUNIT_ASSERT(fs::is_regular_file(derivPath(10, "thumb")) && fs::is_regular_file(derivPath(11, "thumb")));
    CPPUNIT_ASSERT(!existsNoFollow(derivPath(2, "thumb")) && !existsNoFollow(derivPath(3, "thumb")));
    CPPUNIT_ASSERT_EQUAL(3u, m_env->jobs.runFinished.load());
  }

  void testRunningWarmJobFinishesAfterCancel() {
    m_env->start();
    m_env->jobs.hold(makeId(1));
    CPPUNIT_ASSERT(warm(1) == WarmResult::Queued);
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1));
    m_env->svc->cancelWarm();
    std::this_thread::sleep_for(milliseconds{100}); // negative check: a (wrong) cancel of the running job shows now
    CPPUNIT_ASSERT_EQUAL(0u, m_env->jobs.cancelSeen.load());
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.running.load());
    m_env->jobs.release(makeId(1));
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT(fs::is_regular_file(derivPath(1, "thumb")));
    const auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, snap.warmGenerated);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.warmDropped + snap.warmFailed);
  }

  void testCancelDropsAWarmJobWaitingForAnAdmissionSlot() {
    startNarrow(8);
    m_env->jobs.hold(makeId(99));
    AsyncGet request{*m_env, makeId(99)}; // the only slot is busy
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1));
    CPPUNIT_ASSERT(warm(1) == WarmResult::Queued);
    CPPUNIT_ASSERT(waitUntil([&] {
      return m_env->jobs.planCalls.load() >= 2;
    })); // the worker planned it, now polls Busy
    m_env->svc->cancelWarm();
    CPPUNIT_ASSERT_MESSAGE("a cancelled warm job must not wait for the slot", warmIdle(3000));
    CPPUNIT_ASSERT(!request.done()); // the interactive job still holds the slot
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, m_env->svc->snapshot().warmDropped);
    m_env->jobs.release(makeId(99));
    CPPUNIT_ASSERT(request.wait().status == TranscodeStatus::Generated);
    CPPUNIT_ASSERT(!existsNoFollow(derivPath(1, "thumb")));
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load());
  }

  void testCancelWarmIsIdempotentAndAFreshRunWorksAfterwards() {
    startNarrow(8);
    m_env->svc->cancelWarm(); // nothing queued: harmless, twice
    m_env->svc->cancelWarm();
    CPPUNIT_ASSERT(warmIdle(1000));
    m_env->jobs.hold(makeId(1));
    CPPUNIT_ASSERT(warm(1) == WarmResult::Queued);
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1));
    CPPUNIT_ASSERT(warm(2) == WarmResult::Queued);
    m_env->svc->cancelWarm();
    m_env->svc->cancelWarm();
    CPPUNIT_ASSERT(warm(3) == WarmResult::Queued); // a later run is not poisoned by the earlier cancel
    CPPUNIT_ASSERT(warm(4, Preset::Preview) == WarmResult::Queued);
    m_env->jobs.release(makeId(1));
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT(fs::is_regular_file(derivPath(1, "thumb")));
    CPPUNIT_ASSERT(!existsNoFollow(derivPath(2, "thumb"))); // dropped by the first cancel
    CPPUNIT_ASSERT(fs::is_regular_file(derivPath(3, "thumb")));
    CPPUNIT_ASSERT(fs::is_regular_file(derivPath(4, "preview")));
    const auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{3}, snap.warmGenerated);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, snap.warmDropped);
  }

  void testWaitWarmIdleBlocksUntilTheJobsEnd() {
    startNarrow(8);
    m_env->jobs.holdAll();
    CPPUNIT_ASSERT(warm(1) == WarmResult::Queued);
    CPPUNIT_ASSERT(warm(2) == WarmResult::Queued);
    std::atomic<bool> returned{false};
    std::thread waiter{[&] {
      m_env->svc->waitWarmIdle();
      returned = true;
    }};
    std::this_thread::sleep_for(milliseconds{150});
    const bool earlyReturn = returned.load();
    m_env->jobs.releaseAll();
    const bool ok = waitUntil([&] { return returned.load(); }, 5000);
    if (!ok) {
      m_env->abort();
    }
    waiter.join();
    CPPUNIT_ASSERT_MESSAGE("waitWarmIdle returned while jobs were queued or running", !earlyReturn);
    CPPUNIT_ASSERT(ok);
    CPPUNIT_ASSERT_EQUAL(2u, m_env->jobs.runFinished.load());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{2}, m_env->svc->snapshot().warmGenerated);
  }

  void testWaitWarmIdleWaitsForTheLastRunningJob() {
    startNarrow(8);
    m_env->jobs.hold(makeId(1));
    CPPUNIT_ASSERT(warm(1) == WarmResult::Queued);
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1)); // nothing is queued any more: the only warm job is running
    std::atomic<bool> returned{false};
    std::thread waiter{[&] {
      m_env->svc->waitWarmIdle();
      returned = true;
    }};
    std::this_thread::sleep_for(milliseconds{150});
    const bool earlyReturn = returned.load();
    CPPUNIT_ASSERT_EQUAL(0u, m_env->jobs.runFinished.load());
    m_env->jobs.release(makeId(1));
    const bool ok = waitUntil([&] { return returned.load(); }, 5000);
    if (!ok) {
      m_env->abort();
    }
    waiter.join();
    CPPUNIT_ASSERT_MESSAGE("waitWarmIdle returned while the last warm job was still running", !earlyReturn);
    CPPUNIT_ASSERT(ok);
    CPPUNIT_ASSERT(fs::is_regular_file(derivPath(1, "thumb"))); // the result is published when it returns
  }

  void testBeginShutdownWakesABlockedSubmitterAndDropsWarmJobs() {
    startNarrow(4);
    m_env->jobs.holdAll();
    CPPUNIT_ASSERT(warm(1) == WarmResult::Queued);
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1));
    CPPUNIT_ASSERT(warm(2) == WarmResult::Queued);
    CPPUNIT_ASSERT(warm(3) == WarmResult::Queued);
    AsyncWarm fourth{*m_env, 4};
    CPPUNIT_ASSERT(queueWarmFull(fourth));
    m_env->svc->beginShutdown();
    CPPUNIT_ASSERT_MESSAGE(
      "a blocked submitter must be woken by the drain", waitUntil([&] { return fourth.done(); }, 2000)
    );
    CPPUNIT_ASSERT(fourth.wait() == WarmResult::Cancelled);
    CPPUNIT_ASSERT_MESSAGE("the running warm job is cancelled by the drain", waitUntil([&] {
                             return m_env->jobs.cancelSeen == 1;
                           }));
    CPPUNIT_ASSERT(warmIdle(3000));
    const auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.warmGenerated + snap.warmFailed);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{3}, snap.warmDropped);  // two queued, one interrupted
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.eagerDropped); // warm jobs are not counted as dropped uploads
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, regularFiles(m_env->cacheDir() / "r1").size());
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load());
  }

  void testSubmitAfterShutdownIsCancelled() {
    m_env->start();
    m_env->svc->beginShutdown();
    CPPUNIT_ASSERT(warm(1) == WarmResult::Cancelled);
    CPPUNIT_ASSERT(warm(2, Preset::Preview) == WarmResult::Cancelled);
    CPPUNIT_ASSERT(warmIdle(1000));
    CPPUNIT_ASSERT_EQUAL(0u, m_env->jobs.planCalls.load());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().warmQueued);
    CPPUNIT_ASSERT(m_env->svc->shutdown(std::chrono::steady_clock::now() + std::chrono::seconds{5}));
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(ServiceWarmCancelTest);

} // namespace
