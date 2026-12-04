#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <transcode/CodecException.h>

#include <array>
#include <map>
#include <string>
#include <utility>

#include "SvcEnv.h"

// TC-U07: metrics snapshot after scripted scenarios, publish-failure result, argument checks, restart and sweep.

namespace {

using namespace svc_test;
using std::chrono::seconds;
using transcode::RequestResult;
using transcode::TranscodeMetrics;

using Expected = std::map<std::pair<Preset, RequestResult>, std::uint64_t>;

class ServiceMetricsTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(ServiceMetricsTest);
  CPPUNIT_TEST(testScriptedScenarioCounters);
  CPPUNIT_TEST(testRouteDecidedResultsAreCountedByNote);
  CPPUNIT_TEST(testGaugesWhileJobsRunAndWait);
  CPPUNIT_TEST(testCacheGaugesAndEvictions);
  CPPUNIT_TEST(testWriteFailureReturnsBytesAndIsCounted);
  CPPUNIT_TEST(testInvalidArgumentsDoNothing);
  CPPUNIT_TEST(testRestartServesFromTheExistingCache);
  CPPUNIT_TEST(testStartupSweepThroughTheService);
  CPPUNIT_TEST_SUITE_END();

  SvcEnv* m_env = nullptr;

  static std::uint64_t cell(const TranscodeMetrics& m, Preset p, RequestResult r) {
    return m.requests[static_cast<std::size_t>(p)][static_cast<std::size_t>(r)];
  }

  static void expectCells(const TranscodeMetrics& m, const Expected& want) {
    for (auto p : {Preset::Thumb, Preset::Preview, Preset::Full}) {
      for (std::size_t r = 0; r < transcode::REQUEST_RESULT_COUNT; ++r) {
        const auto it = want.find({p, static_cast<RequestResult>(r)});
        const std::uint64_t expected = it == want.end() ? 0 : it->second;
        CPPUNIT_ASSERT_EQUAL_MESSAGE(
          "preset " + std::to_string(static_cast<int>(p)) + " result " + std::to_string(r),
          expected,
          m.requests[static_cast<std::size_t>(p)][r]
        );
      }
    }
  }

public:
  void setUp() override {
    m_env = new SvcEnv;
  }

  void tearDown() override {
    delete m_env;
  }

  void testScriptedScenarioCounters() {
    m_env->jobs.modeFull = [](const std::string& s, Preset p, OutputFormat) {
      if (s == makeId(2)) {
        return JobMode::RunCorrupt;
      }
      return s == makeId(3) && p == Preset::Full ? JobMode::PlanTooLarge : JobMode::Ok;
    };
    auto o = m_env->options();
    o.maxConcurrent = 1;
    o.maxWaiting = 0;
    m_env->start(o);
    CPPUNIT_ASSERT(m_env->get(makeId(1)).status == TranscodeStatus::Generated);
    CPPUNIT_ASSERT(m_env->get(makeId(1)).status == TranscodeStatus::Hit);
    CPPUNIT_ASSERT(m_env->get(makeId(2), Preset::Preview).status == TranscodeStatus::Failed);
    CPPUNIT_ASSERT(m_env->get(makeId(2), Preset::Preview).status == TranscodeStatus::Failed); // remembered replay
    CPPUNIT_ASSERT(m_env->get(makeId(3), Preset::Full).status == TranscodeStatus::TooLarge);
    m_env->jobs.hold(makeId(4));
    AsyncGet holder{*m_env, makeId(4)};
    CPPUNIT_ASSERT(waitUntil([&] { return m_env->jobs.running == 1; }));
    CPPUNIT_ASSERT(m_env->get(makeId(5)).status == TranscodeStatus::Busy);
    m_env->jobs.release(makeId(4));
    CPPUNIT_ASSERT(holder.wait().ok());
    const auto snap = m_env->svc->snapshot();
    expectCells(
      snap,
      {{{Preset::Thumb, RequestResult::Miss}, 2},
       {{Preset::Thumb, RequestResult::Hit}, 1},
       {{Preset::Thumb, RequestResult::Busy}, 1},
       {{Preset::Preview, RequestResult::Failed}, 2},
       {{Preset::Full, RequestResult::TooLarge}, 1}}
    );
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{3}, snap.jobsRun); // ids 1, 2 (failed in run) and 4; plan failures run nothing
  }

  void testRouteDecidedResultsAreCountedByNote() {
    m_env->start();
    for (int i = 0; i < 3; ++i) {
      m_env->svc->note(Preset::Thumb, RequestResult::Original);
    }
    m_env->svc->note(Preset::Preview, RequestResult::NotModified);
    m_env->svc->note(Preset::Preview, RequestResult::NotModified);
    m_env->svc->note(Preset::Full, RequestResult::Unsupported);
    m_env->svc->note(Preset::Thumb, RequestResult::Busy);
    expectCells(
      m_env->svc->snapshot(),
      {{{Preset::Thumb, RequestResult::Original}, 3},
       {{Preset::Preview, RequestResult::NotModified}, 2},
       {{Preset::Full, RequestResult::Unsupported}, 1},
       {{Preset::Thumb, RequestResult::Busy}, 1}}
    );
    const auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.jobsRun);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.evictions);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.writeFailures);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.eagerQueued);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.eagerDropped);
  }

  void testGaugesWhileJobsRunAndWait() {
    m_env->jobs.estimate = [](const std::string&) {
      return std::size_t{4000};
    };
    auto o = m_env->options();
    o.maxConcurrent = 1;
    o.maxWaiting = 2;
    m_env->start(o);
    m_env->jobs.holdAll();
    auto idle = m_env->svc->snapshot();
    CPPUNIT_ASSERT(idle.running == 0 && idle.waiting == 0 && idle.reservedBytes == 0);
    AsyncGet a{*m_env, makeId(10)};
    CPPUNIT_ASSERT(waitUntil([&] { return m_env->jobs.running == 1; }));
    AsyncGet b{*m_env, makeId(11)};
    CPPUNIT_ASSERT(waitUntil([&] { return m_env->svc->snapshot().waiting == 1; }));
    auto busy = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, busy.running);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, busy.waiting);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{4000}, busy.reservedBytes);
    m_env->jobs.releaseAll();
    CPPUNIT_ASSERT(a.wait().ok() && b.wait().ok());
    auto done = m_env->svc->snapshot();
    CPPUNIT_ASSERT(done.running == 0 && done.waiting == 0 && done.reservedBytes == 0);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{2}, done.jobsRun);
  }

  void testCacheGaugesAndEvictions() {
    auto o = m_env->options();
    o.cacheMaxBytes = 250; // three 120-byte derivatives exceed it
    m_env->start(o);
    CPPUNIT_ASSERT(m_env->get(makeId(20)).ok());
    auto one = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, one.cacheFiles);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{120}, one.cacheBytes);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, one.evictions);
    CPPUNIT_ASSERT(m_env->get(makeId(21)).ok());
    CPPUNIT_ASSERT(m_env->get(makeId(22)).ok());
    CPPUNIT_ASSERT(m_env->svc->waitIdle(std::chrono::steady_clock::now() + seconds{10}));
    const auto after = m_env->svc->snapshot();
    CPPUNIT_ASSERT(after.evictions >= 1);
    CPPUNIT_ASSERT(after.cacheBytes <= 250);
    CPPUNIT_ASSERT_EQUAL(after.cacheBytes, static_cast<std::uint64_t>(totalBytes(m_env->cacheDir() / "r1")));
    CPPUNIT_ASSERT_EQUAL(static_cast<std::uint64_t>(regularFiles(m_env->cacheDir() / "r1").size()), after.cacheFiles);
  }

  void testWriteFailureReturnsBytesAndIsCounted() {
    if (runningAsRoot()) {
      return; // permission faults do not bind root
    }
    m_env->start();
    fs::permissions(m_env->cacheDir() / "r1", fs::perms::owner_read | fs::perms::owner_exec);
    const auto r = m_env->get(makeId(30));
    CPPUNIT_ASSERT(r.status == TranscodeStatus::Generated);
    CPPUNIT_ASSERT(r.path.empty());
    CPPUNIT_ASSERT(r.bytes != nullptr);
    CPPUNIT_ASSERT(*r.bytes == m_env->jobs.expectedBytes(makeId(30)));
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, entryCount(m_env->cacheDir() / "tmp"));
    const auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, snap.writeFailures);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.cacheFiles);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.negativeEntries); // an I/O fault is not the source's fault
    fs::permissions(m_env->cacheDir() / "r1", fs::perms::owner_all);
    const auto again = m_env->get(makeId(30));
    CPPUNIT_ASSERT(again.status == TranscodeStatus::Generated); // regenerated, not a hit
    CPPUNIT_ASSERT(!again.path.empty() && again.bytes == nullptr);
    CPPUNIT_ASSERT_EQUAL(2u, m_env->jobs.runStarted.load());
    CPPUNIT_ASSERT(m_env->get(makeId(30)).status == TranscodeStatus::Hit);
  }

  void testInvalidArgumentsDoNothing() {
    m_env->start();
    const auto deadline = std::chrono::steady_clock::now() + seconds{2};
    for (const std::string& bad :
         {std::string("abc"), std::string(64, 'G'), std::string(65, 'a'), std::string("../../x"), std::string("")}) {
      const auto r = m_env->svc->get(
        bad, m_env->src("x"), SourceFormat::Jpeg, Rendition::derivative(Preset::Thumb, OutputFormat::Jpeg), deadline
      );
      CPPUNIT_ASSERT_MESSAGE("bad id '" + bad + "'", r.status == TranscodeStatus::InvalidArgument);
    }
    const auto id = makeId(40);
    CPPUNIT_ASSERT(
      m_env->svc->get(id, m_env->src(id), SourceFormat::Jpeg, Rendition::original(), deadline).status ==
      TranscodeStatus::InvalidArgument
    );
    CPPUNIT_ASSERT(
      m_env->svc
        ->get(id, m_env->src(id), SourceFormat::Jpeg, Rendition::failure(transcode::ErrorKind::BadRequest), deadline)
        .status == TranscodeStatus::InvalidArgument
    );
    CPPUNIT_ASSERT_EQUAL(0u, m_env->jobs.planCalls.load());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, m_env->svc->snapshot().negativeEntries);
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, regularFiles(m_env->cacheDir() / "r1").size());
  }

  void testRestartServesFromTheExistingCache() {
    m_env->start();
    const auto first = m_env->get(makeId(50));
    CPPUNIT_ASSERT(first.status == TranscodeStatus::Generated);
    CPPUNIT_ASSERT(m_env->svc->shutdown(std::chrono::steady_clock::now() + seconds{5}));
    m_env->svc.reset();
    m_env->start();
    CPPUNIT_ASSERT(m_env->svc->waitIdle(std::chrono::steady_clock::now() + seconds{10}));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, m_env->svc->snapshot().cacheFiles);
    const auto second = m_env->get(makeId(50));
    CPPUNIT_ASSERT(second.status == TranscodeStatus::Hit);
    CPPUNIT_ASSERT_EQUAL(first.path.string(), second.path.string());
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load());
  }

  void testStartupSweepThroughTheService() {
    const fs::path cache = m_env->cacheDir();
    writeFile(cache / "tmp" / "crash-leftover", patternBytes(77));
    writeFile(cache / "r0" / "ab" / "stale", patternBytes(10));
    m_env->start();
    CPPUNIT_ASSERT(m_env->svc->waitIdle(std::chrono::steady_clock::now() + seconds{10}));
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, entryCount(cache / "tmp"));
    CPPUNIT_ASSERT(!existsNoFollow(cache / "r0"));
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(ServiceMetricsTest);

} // namespace
