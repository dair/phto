#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>

#include <string>
#include <vector>

#include "SvcEnv.h"

// TC-U07: eager thumbnail queue - output rule, bounded queue with counted drops, skip-if-cached / negative,
// background priority through Admission::tryAcquire, shutdown (plan 0023 §8.3).

namespace {

using namespace svc_test;
using std::chrono::milliseconds;
using std::chrono::seconds;

class ServiceEagerTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(ServiceEagerTest);
  CPPUNIT_TEST(testEagerGeneratesTheThumbInTheCache);
  CPPUNIT_TEST(testOutputIsPngForPngSourcesAndJpegOtherwise);
  CPPUNIT_TEST(testNonImageAndInvalidInputsAreRefused);
  CPPUNIT_TEST(testDisabledEagerAcceptsNothing);
  CPPUNIT_TEST(testQueueOverflowIsDroppedAndCounted);
  CPPUNIT_TEST(testAlreadyCachedKeyIsSkipped);
  CPPUNIT_TEST(testNegativeCachedKeyIsSkipped);
  CPPUNIT_TEST(testEagerResultServesTheNextInteractiveRequestAsHit);
  CPPUNIT_TEST(testEagerYieldsToAWaitingInteractiveRequest);
  CPPUNIT_TEST(testEagerWaitsForASlotAndTheInteractiveWaiterGoesFirst);
  CPPUNIT_TEST(testEagerFailureIsRememberedForInteractiveRequests);
  CPPUNIT_TEST(testQueueStopsAcceptingAfterBeginShutdown);
  CPPUNIT_TEST_SUITE_END();

  SvcEnv* m_env = nullptr;

  bool enqueue(unsigned n, SourceFormat s = SourceFormat::Jpeg, const char* ext = "jpg") {
    return m_env->svc->enqueueEager(makeId(n), m_env->src(makeId(n), ext), s);
  }

  bool idle() {
    return m_env->svc->waitIdle(std::chrono::steady_clock::now() + seconds{10});
  }

public:
  void setUp() override {
    m_env = new SvcEnv;
  }

  void tearDown() override {
    delete m_env;
  }

  void testEagerGeneratesTheThumbInTheCache() {
    m_env->start();
    CPPUNIT_ASSERT(enqueue(1));
    CPPUNIT_ASSERT(idle());
    CPPUNIT_ASSERT(fs::is_regular_file(derivPathOf(1, "jpg")));
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runFinished.load());
    const auto plans = m_env->jobs.plans();
    CPPUNIT_ASSERT_EQUAL(std::size_t{1}, plans.size());
    CPPUNIT_ASSERT(plans[0].preset == Preset::Thumb);
    const auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, snap.eagerQueued);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.eagerDropped);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, snap.jobsRun);
  }

  fs::path derivPathOf(unsigned n, const char* ext) const {
    const std::string id = makeId(n);
    return m_env->cacheDir() / "r1" / id.substr(0, 2) / (id + ".thumb." + ext);
  }

  void testOutputIsPngForPngSourcesAndJpegOtherwise() {
    m_env->start();
    CPPUNIT_ASSERT(enqueue(2, SourceFormat::Png, "png"));
    CPPUNIT_ASSERT(enqueue(3, SourceFormat::Jpeg, "jpg"));
    CPPUNIT_ASSERT(enqueue(4, SourceFormat::Heic, "heic"));
    CPPUNIT_ASSERT(enqueue(5, SourceFormat::Nef, "nef"));
    CPPUNIT_ASSERT(idle());
    CPPUNIT_ASSERT(fs::is_regular_file(derivPathOf(2, "png")));
    CPPUNIT_ASSERT(!existsNoFollow(derivPathOf(2, "jpg")));
    for (unsigned n : {3u, 4u, 5u}) {
      CPPUNIT_ASSERT(fs::is_regular_file(derivPathOf(n, "jpg")));
      CPPUNIT_ASSERT(!existsNoFollow(derivPathOf(n, "png")));
    }
    for (const auto& p : m_env->jobs.plans()) {
      CPPUNIT_ASSERT(p.preset == Preset::Thumb);
      CPPUNIT_ASSERT((p.stem == makeId(2)) == (p.output == OutputFormat::Png));
    }
  }

  void testNonImageAndInvalidInputsAreRefused() {
    m_env->start();
    CPPUNIT_ASSERT(!enqueue(6, SourceFormat::Mov, "mov"));
    CPPUNIT_ASSERT(!enqueue(7, SourceFormat::Mp4, "mp4"));
    CPPUNIT_ASSERT(!enqueue(8, SourceFormat::Aae, "aae"));
    CPPUNIT_ASSERT(!enqueue(9, SourceFormat::Unknown, "bin"));
    CPPUNIT_ASSERT(!m_env->svc->enqueueEager("not-an-id", m_env->src("x"), SourceFormat::Jpeg));
    CPPUNIT_ASSERT(!m_env->svc->enqueueEager("../../etc/passwd", m_env->src("x"), SourceFormat::Jpeg));
    CPPUNIT_ASSERT(idle());
    CPPUNIT_ASSERT_EQUAL(0u, m_env->jobs.planCalls.load());
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, regularFiles(m_env->cacheDir() / "r1").size());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().eagerQueued);
  }

  void testDisabledEagerAcceptsNothing() {
    auto o = m_env->options();
    o.eagerThumbnails = false;
    m_env->start(o);
    CPPUNIT_ASSERT(!enqueue(10));
    CPPUNIT_ASSERT(idle());
    CPPUNIT_ASSERT_EQUAL(0u, m_env->jobs.planCalls.load());
  }

  void testQueueOverflowIsDroppedAndCounted() {
    auto o = m_env->options();
    o.maxConcurrent = 1;
    o.maxWaiting = 0;
    o.eagerQueueCapacity = 4;
    m_env->start(o);
    m_env->jobs.holdAll();
    CPPUNIT_ASSERT(enqueue(20));
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1)); // the worker holds job 20; the queue itself is empty
    unsigned accepted = 0, refused = 0;
    for (unsigned n = 21; n < 30; ++n) {
      (enqueue(n) ? accepted : refused)++;
    }
    CPPUNIT_ASSERT_EQUAL(4u, accepted);
    CPPUNIT_ASSERT_EQUAL(5u, refused);
    auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{5}, snap.eagerQueued);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{5}, snap.eagerDropped);
    m_env->jobs.releaseAll();
    CPPUNIT_ASSERT(idle());
    CPPUNIT_ASSERT_EQUAL(std::size_t{5}, regularFiles(m_env->cacheDir() / "r1").size()); // dropped ones never run
    CPPUNIT_ASSERT_EQUAL(5u, m_env->jobs.runFinished.load());
  }

  void testAlreadyCachedKeyIsSkipped() {
    m_env->start();
    CPPUNIT_ASSERT(m_env->get(makeId(30)).status == TranscodeStatus::Generated);
    const unsigned runs = m_env->jobs.runStarted.load();
    enqueue(30);
    CPPUNIT_ASSERT(idle());
    CPPUNIT_ASSERT_EQUAL(runs, m_env->jobs.runStarted.load());
  }

  void testNegativeCachedKeyIsSkipped() {
    m_env->jobs.mode = [](const std::string&, Preset) {
      return JobMode::RunCorrupt;
    };
    m_env->start();
    CPPUNIT_ASSERT(m_env->get(makeId(31)).status == TranscodeStatus::Failed);
    const unsigned runs = m_env->jobs.runStarted.load();
    enqueue(31);
    CPPUNIT_ASSERT(idle());
    CPPUNIT_ASSERT_EQUAL(runs, m_env->jobs.runStarted.load());
  }

  void testEagerResultServesTheNextInteractiveRequestAsHit() {
    m_env->start();
    CPPUNIT_ASSERT(enqueue(32));
    CPPUNIT_ASSERT(idle());
    const auto r = m_env->get(makeId(32));
    CPPUNIT_ASSERT(r.status == TranscodeStatus::Hit);
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load());
  }

  void testEagerYieldsToAWaitingInteractiveRequest() {
    // memory budget 100: A (60) running, B (80) waits for memory; eager C (10) would fit next to A, but must not
    // jump ahead of the waiting interactive request.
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
    CPPUNIT_ASSERT(enqueue(42));
    std::this_thread::sleep_for(milliseconds{150});
    for (const auto& s : m_env->jobs.startOrder()) {
      CPPUNIT_ASSERT_MESSAGE("the eager job started although a request was waiting", s != makeId(42));
    }
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load());
    m_env->jobs.release(makeId(40));
    CPPUNIT_ASSERT(a.wait().ok());
    CPPUNIT_ASSERT(b.wait().ok());
    CPPUNIT_ASSERT(idle());
    const auto order = m_env->jobs.startOrder(); // the interactive request went first, the eager job came last
    CPPUNIT_ASSERT_EQUAL(std::size_t{3}, order.size());
    CPPUNIT_ASSERT_EQUAL(makeId(40), order[0]);
    CPPUNIT_ASSERT_EQUAL(makeId(41), order[1]);
    CPPUNIT_ASSERT_EQUAL(makeId(42), order[2]);
  }

  void testEagerWaitsForASlotAndTheInteractiveWaiterGoesFirst() {
    // One slot, busy. The eager job (queued first) cannot start; an interactive request that arrives later waits in
    // Admission. When the slot frees, the interactive waiter is served before the eager job.
    auto o = m_env->options();
    o.maxConcurrent = 1;
    o.maxWaiting = 1;
    m_env->start(o);
    m_env->jobs.hold(makeId(50));
    AsyncGet a{*m_env, makeId(50)};
    CPPUNIT_ASSERT(waitUntil([&] { return m_env->jobs.running == 1; }));
    enqueue(51);
    std::this_thread::sleep_for(milliseconds{80});
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load()); // eager waits for a free slot
    AsyncGet b{*m_env, makeId(52)};
    CPPUNIT_ASSERT(waitUntil([&] { return m_env->svc->snapshot().waiting == 1; }));
    m_env->jobs.release(makeId(50));
    CPPUNIT_ASSERT(a.wait().ok() && b.wait().ok());
    CPPUNIT_ASSERT(idle());
    const auto order = m_env->jobs.startOrder();
    CPPUNIT_ASSERT_EQUAL(makeId(52), order.at(1)); // the interactive waiter before the eager job
  }

  void testEagerFailureIsRememberedForInteractiveRequests() {
    m_env->jobs.mode = [](const std::string&, Preset) {
      return JobMode::RunCorrupt;
    };
    m_env->start();
    CPPUNIT_ASSERT(enqueue(60));
    CPPUNIT_ASSERT(idle());
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load());
    CPPUNIT_ASSERT(m_env->get(makeId(60)).status == TranscodeStatus::Failed);
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load());
  }

  void testQueueStopsAcceptingAfterBeginShutdown() {
    auto o = m_env->options();
    o.maxConcurrent = 1;
    m_env->start(o);
    m_env->jobs.holdAll();
    CPPUNIT_ASSERT(enqueue(70));
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1));
    CPPUNIT_ASSERT(enqueue(71));
    CPPUNIT_ASSERT(enqueue(72));
    m_env->svc->beginShutdown();
    const auto before = m_env->svc->snapshot().eagerDropped;
    CPPUNIT_ASSERT(!enqueue(73));
    CPPUNIT_ASSERT_EQUAL(before + 1, m_env->svc->snapshot().eagerDropped);
    CPPUNIT_ASSERT(m_env->svc->shutdown(std::chrono::steady_clock::now() + seconds{5}));
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load()); // the queued ones were dropped, not run
    CPPUNIT_ASSERT(m_env->svc->snapshot().eagerDropped >= before + 1);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(ServiceEagerTest);

} // namespace
