#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>

#include <memory>
#include <vector>

#include "SvcEnv.h"

// TC-U07 / TC-U08: single-flight, parallelism of different keys, follower deadlines, hits bypassing admission.

namespace {

using namespace svc_test;
using std::chrono::milliseconds;

class ServiceFlightTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(ServiceFlightTest);
  CPPUNIT_TEST(testSameKeyHasExactlyOneLeader);
  CPPUNIT_TEST(testFollowersGetTheLeadersPath);
  CPPUNIT_TEST(testFailureFansOutToEveryFollower);
  CPPUNIT_TEST(testFollowerTimesOutWhileLeaderContinues);
  CPPUNIT_TEST(testFollowerTimeoutIsNotRemembered);
  CPPUNIT_TEST(testDifferentKeysRunInParallel);
  CPPUNIT_TEST(testSameIdDifferentPresetOrFormatAreDifferentKeys);
  CPPUNIT_TEST(testSlotsBoundTheParallelism);
  CPPUNIT_TEST(testWaitingRequestStartsWhenASlotFrees);
  CPPUNIT_TEST(testHitNeverTouchesAdmission);
  CPPUNIT_TEST(testNegativeEntryAnswersBeforeAdmission);
  CPPUNIT_TEST(testNoSlotLeakAfterFailingJobs);
  CPPUNIT_TEST(testNoSlotLeakAfterCancelledAndBusyRequests);
  CPPUNIT_TEST_SUITE_END();

  SvcEnv* m_env = nullptr;

  static std::vector<std::unique_ptr<AsyncGet>> launch(SvcEnv& env, int n, const std::string& id) {
    std::vector<std::unique_ptr<AsyncGet>> v;
    for (int i = 0; i < n; ++i) {
      v.push_back(std::make_unique<AsyncGet>(env, id));
    }
    return v;
  }

public:
  void setUp() override {
    m_env = new SvcEnv;
  }

  void tearDown() override {
    delete m_env;
  }

  void testSameKeyHasExactlyOneLeader() {
    auto o = m_env->options();
    o.maxConcurrent = 4;
    o.maxWaiting = 4;
    m_env->start(o);
    m_env->jobs.holdAll();
    auto gets = launch(*m_env, 8, makeId(1));
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1));
    std::this_thread::sleep_for(milliseconds{100}); // room for a (wrong) second leader to appear
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load());
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.planCalls.load());
    m_env->jobs.releaseAll();
    for (auto& g : gets) {
      CPPUNIT_ASSERT(g->wait().ok());
    }
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, m_env->svc->snapshot().jobsRun);
    CPPUNIT_ASSERT_EQUAL(std::size_t{1}, regularFiles(m_env->cacheDir() / "r1").size());
  }

  void testFollowersGetTheLeadersPath() {
    m_env->start();
    m_env->jobs.holdAll();
    auto gets = launch(*m_env, 5, makeId(2));
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1));
    std::this_thread::sleep_for(milliseconds{60});
    m_env->jobs.releaseAll();
    const auto expected = m_env->cacheDir() / "r1" / makeId(2).substr(0, 2) / (makeId(2) + ".thumb.jpg");
    for (auto& g : gets) {
      const auto& r = g->wait();
      CPPUNIT_ASSERT(r.ok());
      CPPUNIT_ASSERT_EQUAL(expected.string(), r.path.string());
    }
    CPPUNIT_ASSERT(readFile(expected) == m_env->jobs.expectedBytes(makeId(2)));
  }

  void testFailureFansOutToEveryFollower() {
    m_env->jobs.mode = [](const std::string&, Preset) {
      return JobMode::RunCorrupt;
    };
    m_env->start();
    m_env->jobs.holdAll();
    auto gets = launch(*m_env, 6, makeId(3));
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1));
    std::this_thread::sleep_for(milliseconds{80});
    m_env->jobs.releaseAll();
    for (auto& g : gets) {
      CPPUNIT_ASSERT(g->wait().status == TranscodeStatus::Failed);
      CPPUNIT_ASSERT(!g->wait().message.empty());
    }
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load());
    CPPUNIT_ASSERT(m_env->get(makeId(3)).status == TranscodeStatus::Failed); // a later request: remembered
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load());
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.planCalls.load());
  }

  void testFollowerTimesOutWhileLeaderContinues() {
    m_env->start();
    m_env->jobs.holdAll();
    AsyncGet leader{*m_env, makeId(4)};
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1));
    const auto begin = std::chrono::steady_clock::now();
    const auto follower = m_env->get(makeId(4), Preset::Thumb, OutputFormat::Jpeg, 120);
    const auto took = std::chrono::steady_clock::now() - begin;
    CPPUNIT_ASSERT(follower.status == TranscodeStatus::Busy);
    CPPUNIT_ASSERT(took >= milliseconds{100});
    CPPUNIT_ASSERT(took < std::chrono::seconds{3});
    CPPUNIT_ASSERT_MESSAGE("the leader was not cancelled by its follower", m_env->jobs.cancelSeen.load() == 0);
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.running.load());
    CPPUNIT_ASSERT(!leader.done());
    m_env->jobs.releaseAll();
    CPPUNIT_ASSERT(leader.wait().status == TranscodeStatus::Generated);
    CPPUNIT_ASSERT_EQUAL(0u, m_env->jobs.cancelSeen.load());
  }

  void testFollowerTimeoutIsNotRemembered() {
    m_env->start();
    m_env->jobs.holdAll();
    AsyncGet leader{*m_env, makeId(5)};
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1));
    CPPUNIT_ASSERT(m_env->get(makeId(5), Preset::Thumb, OutputFormat::Jpeg, 60).status == TranscodeStatus::Busy);
    m_env->jobs.releaseAll();
    CPPUNIT_ASSERT(leader.wait().ok());
    CPPUNIT_ASSERT(m_env->get(makeId(5)).status == TranscodeStatus::Hit);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().negativeEntries);
  }

  void testDifferentKeysRunInParallel() {
    auto o = m_env->options();
    o.maxConcurrent = 3;
    o.maxWaiting = 0;
    m_env->start(o);
    m_env->jobs.holdAll();
    AsyncGet a{*m_env, makeId(10)}, b{*m_env, makeId(11)}, c{*m_env, makeId(12)};
    CPPUNIT_ASSERT_MESSAGE("three jobs inside run() at once", waitUntil([&] { return m_env->jobs.running == 3; }));
    const auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{3}, snap.running);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{3000}, snap.reservedBytes);
    m_env->jobs.releaseAll();
    CPPUNIT_ASSERT(a.wait().ok() && b.wait().ok() && c.wait().ok());
    CPPUNIT_ASSERT_EQUAL(3u, m_env->jobs.maxRunning.load());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().running);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().reservedBytes);
  }

  void testSameIdDifferentPresetOrFormatAreDifferentKeys() {
    auto o = m_env->options();
    o.maxConcurrent = 3;
    m_env->start(o);
    m_env->jobs.holdAll();
    AsyncGet a{*m_env, makeId(13), Preset::Thumb, OutputFormat::Jpeg};
    AsyncGet b{*m_env, makeId(13), Preset::Preview, OutputFormat::Jpeg};
    AsyncGet c{*m_env, makeId(13), Preset::Thumb, OutputFormat::Png};
    CPPUNIT_ASSERT(waitUntil([&] { return m_env->jobs.running == 3; }));
    m_env->jobs.releaseAll();
    CPPUNIT_ASSERT(a.wait().ok() && b.wait().ok() && c.wait().ok());
    CPPUNIT_ASSERT_EQUAL(std::size_t{3}, regularFiles(m_env->cacheDir() / "r1").size());
  }

  void testSlotsBoundTheParallelism() {
    auto o = m_env->options();
    o.maxConcurrent = 2;
    o.maxWaiting = 0;
    m_env->start(o);
    m_env->jobs.holdAll();
    AsyncGet a{*m_env, makeId(14)}, b{*m_env, makeId(15)};
    CPPUNIT_ASSERT(waitUntil([&] { return m_env->jobs.running == 2; }));
    const auto begin = std::chrono::steady_clock::now();
    CPPUNIT_ASSERT(m_env->get(makeId(16)).status == TranscodeStatus::Busy);
    CPPUNIT_ASSERT_MESSAGE(
      "no waiting room: Busy at once", std::chrono::steady_clock::now() - begin < milliseconds{500}
    );
    CPPUNIT_ASSERT_EQUAL(0u, m_env->jobs.cancelSeen.load());
    m_env->jobs.releaseAll();
    CPPUNIT_ASSERT(a.wait().ok() && b.wait().ok());
    CPPUNIT_ASSERT(m_env->get(makeId(16)).status == TranscodeStatus::Generated); // Busy was not remembered
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().negativeEntries);
  }

  void testWaitingRequestStartsWhenASlotFrees() {
    auto o = m_env->options();
    o.maxConcurrent = 2;
    o.maxWaiting = 1;
    m_env->start(o);
    m_env->jobs.hold(makeId(20));
    m_env->jobs.hold(makeId(21));
    AsyncGet a{*m_env, makeId(20)}, b{*m_env, makeId(21)};
    CPPUNIT_ASSERT(waitUntil([&] { return m_env->jobs.running == 2; }));
    AsyncGet c{*m_env, makeId(22)};
    CPPUNIT_ASSERT(waitUntil([&] { return m_env->svc->snapshot().waiting == 1; }));
    std::this_thread::sleep_for(milliseconds{50});
    CPPUNIT_ASSERT(!c.done());
    CPPUNIT_ASSERT_EQUAL(2u, m_env->jobs.runStarted.load());
    m_env->jobs.release(makeId(20));
    CPPUNIT_ASSERT(c.wait().ok()); // c is not held
    CPPUNIT_ASSERT(a.wait().ok());
    m_env->jobs.release(makeId(21));
    CPPUNIT_ASSERT(b.wait().ok());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().waiting);
  }

  void testHitNeverTouchesAdmission() {
    auto o = m_env->options();
    o.maxConcurrent = 1;
    o.maxWaiting = 0;
    m_env->start(o);
    CPPUNIT_ASSERT(m_env->get(makeId(30)).status == TranscodeStatus::Generated);
    m_env->jobs.hold(makeId(31));
    AsyncGet blocker{*m_env, makeId(31)};
    CPPUNIT_ASSERT(waitUntil([&] { return m_env->jobs.running == 1; })); // the only slot is taken
    const auto hit = m_env->get(makeId(30));
    CPPUNIT_ASSERT(hit.status == TranscodeStatus::Hit);
    CPPUNIT_ASSERT(!hit.path.empty());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, m_env->svc->snapshot().running);
    CPPUNIT_ASSERT(m_env->get(makeId(32)).status == TranscodeStatus::Busy); // contrast: a miss cannot get in
    m_env->jobs.release(makeId(31));
    CPPUNIT_ASSERT(blocker.wait().ok());
  }

  void testNegativeEntryAnswersBeforeAdmission() {
    auto o = m_env->options();
    o.maxConcurrent = 1;
    o.maxWaiting = 0;
    m_env->start(o);
    m_env->jobs.mode = [](const std::string& s, Preset) {
      return s == makeId(40) ? JobMode::RunCorrupt : JobMode::Ok;
    };
    CPPUNIT_ASSERT(m_env->get(makeId(40)).status == TranscodeStatus::Failed);
    m_env->jobs.hold(makeId(41));
    AsyncGet blocker{*m_env, makeId(41)};
    CPPUNIT_ASSERT(waitUntil([&] { return m_env->jobs.running == 1; }));
    CPPUNIT_ASSERT(m_env->get(makeId(40)).status == TranscodeStatus::Failed); // not Busy
    m_env->jobs.release(makeId(41));
    CPPUNIT_ASSERT(blocker.wait().ok());
  }

  void testNoSlotLeakAfterFailingJobs() {
    auto o = m_env->options();
    o.maxConcurrent = 1;
    o.maxWaiting = 0;
    m_env->start(o);
    m_env->jobs.mode = [](const std::string&, Preset) {
      return JobMode::RunCorrupt;
    };
    for (unsigned i = 0; i < 6; ++i) {
      CPPUNIT_ASSERT(m_env->get(makeId(50 + i)).status == TranscodeStatus::Failed); // never Busy: slot came back
    }
    m_env->jobs.mode = [](const std::string&, Preset) {
      return JobMode::RunRuntimeError;
    };
    for (unsigned i = 0; i < 3; ++i) {
      CPPUNIT_ASSERT(m_env->get(makeId(60 + i)).status == TranscodeStatus::Failed);
    }
    m_env->jobs.mode = nullptr;
    CPPUNIT_ASSERT(m_env->get(makeId(70)).status == TranscodeStatus::Generated);
    const auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.running);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.reservedBytes);
  }

  void testNoSlotLeakAfterCancelledAndBusyRequests() {
    auto o = m_env->options();
    o.maxConcurrent = 1;
    o.maxWaiting = 1;
    o.jobTimeout = milliseconds{40};
    m_env->start(o);
    m_env->jobs.holdAll(); // jobs end by timeout (Cancelled -> Failed)
    for (unsigned i = 0; i < 3; ++i) {
      CPPUNIT_ASSERT(m_env->get(makeId(80 + i)).status == TranscodeStatus::Failed);
    }
    m_env->jobs.releaseAll();
    CPPUNIT_ASSERT(m_env->get(makeId(90)).status == TranscodeStatus::Generated);
    CPPUNIT_ASSERT(m_env->get(makeId(91)).status == TranscodeStatus::Generated);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().running);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().reservedBytes);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(ServiceFlightTest);

} // namespace
