#include <cppunit/extensions/HelperMacros.h>

#include <string>

#include "ServiceWarmCommon.h"

// TC-E10 (unit part): blocking backpressure of enqueueWarm, never dropping, cancelWarm and beginShutdown waking a
// blocked submitter, dropping queued warm jobs only, and the upload (eager) queue staying unaffected (plan 0023 §8.3).
// eagerQueueCapacity C = 4 makes the warm limit max(1, C / 2) = 2 queued entries; one more job is held by the worker.

namespace {

using namespace svc_test;
using std::chrono::milliseconds;

class ServiceWarmQueueTest: public WarmFixture {
  CPPUNIT_TEST_SUITE(ServiceWarmQueueTest);
  CPPUNIT_TEST(testSubmitterBlocksWhileTheQueueIsHalfFull);
  CPPUNIT_TEST(testBlockedSubmitterIsReleasedByWorkerProgress);
  CPPUNIT_TEST(testNeverDropsUnderBackpressure);
  CPPUNIT_TEST(testTwoSubmittersLoseNothing);
  CPPUNIT_TEST(testCapacityOneStillMakesProgress);
  CPPUNIT_TEST(testUploadHalfOfTheQueueStaysFreeAndItsDropsAreUnchanged);
  CPPUNIT_TEST_SUITE_END();

  bool queueWarmFull(AsyncWarm& blocked) {
    std::this_thread::sleep_for(milliseconds{150}); // negative check: a submitter that is not blocked returns at once
    return !blocked.done();
  }

public:
  void testSubmitterBlocksWhileTheQueueIsHalfFull() {
    startNarrow(4);
    m_env->jobs.holdAll();
    CPPUNIT_ASSERT(warm(1) == WarmResult::Queued);
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1)); // the worker holds job 1; the queue is empty
    CPPUNIT_ASSERT(warm(2) == WarmResult::Queued);
    CPPUNIT_ASSERT(warm(3) == WarmResult::Queued); // 2 entries = the warm limit
    AsyncWarm fourth{*m_env, 4};
    CPPUNIT_ASSERT_MESSAGE("enqueueWarm returned although the queue was at its limit", queueWarmFull(fourth));
    const auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{3}, snap.warmQueued);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.warmDropped + snap.eagerDropped);
    m_env->jobs.releaseAll();
    CPPUNIT_ASSERT(fourth.wait() == WarmResult::Queued);
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT_EQUAL(std::size_t{4}, regularFiles(m_env->cacheDir() / "r1").size());
  }

  void testBlockedSubmitterIsReleasedByWorkerProgress() {
    startNarrow(4);
    for (unsigned n = 1; n <= 4; ++n) {
      m_env->jobs.hold(makeId(n));
    }
    CPPUNIT_ASSERT(warm(1) == WarmResult::Queued);
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1));
    CPPUNIT_ASSERT(warm(2) == WarmResult::Queued);
    CPPUNIT_ASSERT(warm(3) == WarmResult::Queued);
    AsyncWarm fourth{*m_env, 4};
    CPPUNIT_ASSERT(queueWarmFull(fourth));
    m_env->jobs.release(makeId(1)); // job 1 ends, the worker takes job 2 from the queue: one place is free
    CPPUNIT_ASSERT(waitUntil([&] { return fourth.done(); }));
    CPPUNIT_ASSERT(fourth.wait() == WarmResult::Queued);
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runFinished.load()); // released by space in the queue, not by all jobs ending
    m_env->jobs.releaseAll();
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{4}, m_env->svc->snapshot().warmGenerated);
  }

  void testNeverDropsUnderBackpressure() {
    startNarrow(4);
    Feeder feeder{*m_env, 1, 41}; // 40 submissions through a queue that holds 2
    CPPUNIT_ASSERT(waitUntil([&] { return feeder.done(); }, 20000));
    CPPUNIT_ASSERT_EQUAL(40u, feeder.queued.load());
    CPPUNIT_ASSERT_EQUAL(0u, feeder.skipped.load() + feeder.cancelled.load());
    CPPUNIT_ASSERT(warmIdle(20000));
    const auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{40}, snap.warmQueued);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{40}, snap.warmGenerated);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.warmDropped + snap.warmFailed + snap.warmSkipped + snap.eagerDropped);
    CPPUNIT_ASSERT_EQUAL(std::size_t{40}, regularFiles(m_env->cacheDir() / "r1").size());
    CPPUNIT_ASSERT_EQUAL(40u, m_env->jobs.runFinished.load());
  }

  void testTwoSubmittersLoseNothing() {
    startNarrow(4);
    Feeder a{*m_env, 1, 21};
    Feeder b{*m_env, 21, 41};
    CPPUNIT_ASSERT(waitUntil([&] { return a.done() && b.done(); }, 20000));
    CPPUNIT_ASSERT_EQUAL(40u, a.queued.load() + b.queued.load());
    CPPUNIT_ASSERT(warmIdle(20000));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{40}, m_env->svc->snapshot().warmGenerated);
    CPPUNIT_ASSERT_EQUAL(std::size_t{40}, regularFiles(m_env->cacheDir() / "r1").size());
  }

  void testCapacityOneStillMakesProgress() {
    startNarrow(1); // max(1, 1 / 2) = 1: the warm limit never reaches zero
    Feeder feeder{*m_env, 1, 9};
    CPPUNIT_ASSERT(waitUntil([&] { return feeder.done(); }, 20000));
    CPPUNIT_ASSERT(warmIdle(20000));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{8}, m_env->svc->snapshot().warmGenerated);
  }

  void testUploadHalfOfTheQueueStaysFreeAndItsDropsAreUnchanged() {
    startNarrow(4);
    m_env->jobs.holdAll();
    CPPUNIT_ASSERT(warm(1) == WarmResult::Queued);
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1));
    CPPUNIT_ASSERT(warm(2) == WarmResult::Queued);
    CPPUNIT_ASSERT(warm(3) == WarmResult::Queued);
    AsyncWarm fourth{*m_env, 4};
    CPPUNIT_ASSERT(queueWarmFull(fourth));
    CPPUNIT_ASSERT(eager(10));  // uploads still find room although the warm-up is blocked
    CPPUNIT_ASSERT(eager(11));  // the queue is now exactly at its capacity of 4
    CPPUNIT_ASSERT(!eager(12)); // overflow of the upload queue: dropped and counted as before
    CPPUNIT_ASSERT(!eager(13));
    auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{2}, snap.eagerQueued);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{2}, snap.eagerDropped);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.warmDropped);
    CPPUNIT_ASSERT_MESSAGE("the blocked submitter must not be woken by an upload", !fourth.done());
    m_env->jobs.releaseAll();
    CPPUNIT_ASSERT(fourth.wait() == WarmResult::Queued);
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT(idle());
    snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{2}, snap.eagerGenerated);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{4}, snap.warmGenerated);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{2}, snap.eagerDropped);
    CPPUNIT_ASSERT(!existsNoFollow(derivPath(12, "thumb")) && !existsNoFollow(derivPath(13, "thumb")));
    CPPUNIT_ASSERT_EQUAL(std::size_t{6}, regularFiles(m_env->cacheDir() / "r1").size());
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(ServiceWarmQueueTest);

} // namespace
