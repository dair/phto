#include <cppunit/extensions/HelperMacros.h>

#include <string>

#include "ServiceWarmCommon.h"

// TC-E10 (unit part): library warm-up through TranscodeService::enqueueWarm - presets, output formats, what is skipped,
// failures, and the per-origin outcome counters (plan 0023 §8.3, §16.4).

namespace {

using namespace svc_test;

class ServiceWarmTest: public WarmFixture {
  CPPUNIT_TEST_SUITE(ServiceWarmTest);
  CPPUNIT_TEST(testWarmGeneratesTheThumbInTheCache);
  CPPUNIT_TEST(testPreviewPresetGeneratesThePreview);
  CPPUNIT_TEST(testOutputIsPngForPngSourcesAndJpegOtherwise);
  CPPUNIT_TEST(testPresetFullIsSkippedWithoutAJob);
  CPPUNIT_TEST(testNonImagesAndInvalidIdsAreSkipped);
  CPPUNIT_TEST(testCachedRenditionIsSkipped);
  CPPUNIT_TEST(testOtherPresetCachedDoesNotSkip);
  CPPUNIT_TEST(testNegativeCachedRenditionIsSkipped);
  CPPUNIT_TEST(testFailingJobsAreCountedFailed);
  CPPUNIT_TEST(testFailedWarmJobIsRememberedForRequests);
  CPPUNIT_TEST(testTooLargeEstimateIsCountedFailed);
  CPPUNIT_TEST(testKeyBeingGeneratedByARequestIsSkipped);
  CPPUNIT_TEST(testWarmWorksWithEagerThumbnailsDisabled);
  CPPUNIT_TEST(testWarmResultServesTheNextRequestAsHit);
  CPPUNIT_TEST(testWarmJobsAreNotInteractiveRequests);
  CPPUNIT_TEST(testOutcomesAreCountedPerOrigin);
  CPPUNIT_TEST(testEveryCallHasExactlyOneOutcome);
  CPPUNIT_TEST_SUITE_END();

public:
  void testWarmGeneratesTheThumbInTheCache() {
    m_env->start();
    CPPUNIT_ASSERT(warm(1) == WarmResult::Queued);
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT(fs::is_regular_file(derivPath(1, "thumb")));
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runFinished.load());
    const auto plans = m_env->jobs.plans();
    CPPUNIT_ASSERT_EQUAL(std::size_t{1}, plans.size());
    CPPUNIT_ASSERT(plans[0].preset == Preset::Thumb);
    const auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, snap.warmQueued);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, snap.warmGenerated);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.warmFailed + snap.warmSkipped + snap.warmDropped);
  }

  void testPreviewPresetGeneratesThePreview() {
    m_env->start();
    CPPUNIT_ASSERT(warm(2, Preset::Preview) == WarmResult::Queued);
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT(fs::is_regular_file(derivPath(2, "preview")));
    CPPUNIT_ASSERT(!existsNoFollow(derivPath(2, "thumb")));
    const auto plans = m_env->jobs.plans();
    CPPUNIT_ASSERT_EQUAL(std::size_t{1}, plans.size());
    CPPUNIT_ASSERT(plans[0].preset == Preset::Preview);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, m_env->svc->snapshot().warmGenerated);
  }

  void testOutputIsPngForPngSourcesAndJpegOtherwise() {
    m_env->start();
    for (const Preset p : {Preset::Thumb, Preset::Preview}) {
      const char* name = p == Preset::Thumb ? "thumb" : "preview";
      const unsigned base = p == Preset::Thumb ? 10 : 20;
      CPPUNIT_ASSERT(warm(base, p, SourceFormat::Png, "png") == WarmResult::Queued);
      CPPUNIT_ASSERT(warm(base + 1, p, SourceFormat::Jpeg, "jpg") == WarmResult::Queued);
      CPPUNIT_ASSERT(warm(base + 2, p, SourceFormat::Heic, "heic") == WarmResult::Queued);
      CPPUNIT_ASSERT(warm(base + 3, p, SourceFormat::Nef, "nef") == WarmResult::Queued);
      CPPUNIT_ASSERT(warmIdle());
      CPPUNIT_ASSERT(fs::is_regular_file(derivPath(base, name, "png")));
      CPPUNIT_ASSERT(!existsNoFollow(derivPath(base, name, "jpg")));
      for (unsigned n = base + 1; n <= base + 3; ++n) {
        CPPUNIT_ASSERT(fs::is_regular_file(derivPath(n, name, "jpg")));
        CPPUNIT_ASSERT(!existsNoFollow(derivPath(n, name, "png")));
      }
    }
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{8}, m_env->svc->snapshot().warmGenerated);
  }

  void testPresetFullIsSkippedWithoutAJob() {
    m_env->start();
    CPPUNIT_ASSERT(warm(30, Preset::Full) == WarmResult::Skipped);
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT_EQUAL(0u, m_env->jobs.planCalls.load());
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, regularFiles(m_env->cacheDir() / "r1").size());
    const auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.warmQueued);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, snap.warmSkipped);
  }

  void testNonImagesAndInvalidIdsAreSkipped() {
    m_env->start();
    CPPUNIT_ASSERT(warm(31, Preset::Thumb, SourceFormat::Mov, "mov") == WarmResult::Skipped);
    CPPUNIT_ASSERT(warm(32, Preset::Thumb, SourceFormat::Mp4, "mp4") == WarmResult::Skipped);
    CPPUNIT_ASSERT(warm(33, Preset::Preview, SourceFormat::Aae, "aae") == WarmResult::Skipped);
    CPPUNIT_ASSERT(warm(34, Preset::Thumb, SourceFormat::Unknown, "bin") == WarmResult::Skipped);
    CPPUNIT_ASSERT(
      m_env->svc->enqueueWarm("not-an-id", m_env->src("x"), SourceFormat::Jpeg, Preset::Thumb, m_noCancel) ==
      WarmResult::Skipped
    );
    CPPUNIT_ASSERT(
      m_env->svc->enqueueWarm("../../etc/passwd", m_env->src("x"), SourceFormat::Jpeg, Preset::Thumb, m_noCancel) ==
      WarmResult::Skipped
    );
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT_EQUAL(0u, m_env->jobs.planCalls.load());
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, regularFiles(m_env->cacheDir() / "r1").size());
    const auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.warmQueued);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{6}, snap.warmSkipped);
  }

  void testCachedRenditionIsSkipped() {
    m_env->start();
    CPPUNIT_ASSERT(m_env->get(makeId(40)).status == TranscodeStatus::Generated);
    const unsigned runs = m_env->jobs.runStarted.load();
    CPPUNIT_ASSERT(warm(40) == WarmResult::Skipped);
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT_EQUAL(runs, m_env->jobs.runStarted.load());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, m_env->svc->snapshot().warmSkipped);
  }

  void testOtherPresetCachedDoesNotSkip() {
    m_env->start();
    CPPUNIT_ASSERT(m_env->get(makeId(41)).status == TranscodeStatus::Generated); // thumb is cached
    CPPUNIT_ASSERT(warm(41, Preset::Preview) == WarmResult::Queued);             // preview is not
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT(fs::is_regular_file(derivPath(41, "preview")));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, m_env->svc->snapshot().warmGenerated);
  }

  void testNegativeCachedRenditionIsSkipped() {
    m_env->jobs.mode = [](const std::string&, Preset) {
      return JobMode::RunCorrupt;
    };
    m_env->start();
    CPPUNIT_ASSERT(m_env->get(makeId(42)).status == TranscodeStatus::Failed);
    const unsigned runs = m_env->jobs.runStarted.load();
    CPPUNIT_ASSERT(warm(42) == WarmResult::Skipped);
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT_EQUAL(runs, m_env->jobs.runStarted.load());
    const auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, snap.warmSkipped);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.warmFailed);
  }

  void testFailingJobsAreCountedFailed() {
    m_env->jobs.mode = [](const std::string& s, Preset) {
      if (s == makeId(50)) {
        return JobMode::PlanCorrupt;
      }
      if (s == makeId(51)) {
        return JobMode::RunCorrupt;
      }
      if (s == makeId(52)) {
        return JobMode::RunEncodeFailed;
      }
      if (s == makeId(53)) {
        return JobMode::RunRuntimeError;
      }
      return JobMode::Ok;
    };
    m_env->start();
    for (unsigned n = 50; n <= 54; ++n) {
      CPPUNIT_ASSERT(warm(n) == WarmResult::Queued);
    }
    CPPUNIT_ASSERT(warmIdle());
    const auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{5}, snap.warmQueued);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, snap.warmGenerated);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{4}, snap.warmFailed);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.warmSkipped + snap.warmDropped);
    CPPUNIT_ASSERT(fs::is_regular_file(derivPath(54, "thumb")));
    for (unsigned n = 50; n <= 53; ++n) {
      CPPUNIT_ASSERT(!existsNoFollow(derivPath(n, "thumb")));
    }
  }

  void testFailedWarmJobIsRememberedForRequests() {
    m_env->jobs.mode = [](const std::string&, Preset) {
      return JobMode::RunCorrupt;
    };
    m_env->start();
    CPPUNIT_ASSERT(warm(55) == WarmResult::Queued);
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load());
    CPPUNIT_ASSERT(m_env->get(makeId(55)).status == TranscodeStatus::Failed);
    CPPUNIT_ASSERT(warm(55) == WarmResult::Skipped);
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load()); // neither the request nor a second warm-up retried
  }

  void testTooLargeEstimateIsCountedFailed() {
    m_env->jobs.estimate = [](const std::string&) {
      return std::size_t{5000};
    };
    auto o = m_env->options();
    o.maxMemoryBytes = 1000;
    m_env->start(o);
    CPPUNIT_ASSERT(warm(56) == WarmResult::Queued);
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT_EQUAL(0u, m_env->jobs.runStarted.load());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, m_env->svc->snapshot().warmFailed);
    CPPUNIT_ASSERT(m_env->get(makeId(56)).status == TranscodeStatus::TooLarge); // remembered
  }

  void testKeyBeingGeneratedByARequestIsSkipped() {
    m_env->start();
    m_env->jobs.hold(makeId(57));
    AsyncGet request{*m_env, makeId(57)};
    CPPUNIT_ASSERT(m_env->jobs.waitStarted(1));
    CPPUNIT_ASSERT(warm(57) == WarmResult::Queued); // not cached yet: the worker finds the flight and steps aside
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, m_env->svc->snapshot().warmSkipped);
    m_env->jobs.release(makeId(57));
    CPPUNIT_ASSERT(request.wait().status == TranscodeStatus::Generated);
  }

  void testWarmWorksWithEagerThumbnailsDisabled() {
    auto o = m_env->options();
    o.eagerThumbnails = false;
    m_env->start(o);
    CPPUNIT_ASSERT(!eager(58)); // uploads still get no eager thumbnail
    CPPUNIT_ASSERT(warm(59) == WarmResult::Queued);
    CPPUNIT_ASSERT(warm(60, Preset::Preview) == WarmResult::Queued);
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT(fs::is_regular_file(derivPath(59, "thumb")));
    CPPUNIT_ASSERT(fs::is_regular_file(derivPath(60, "preview")));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{2}, m_env->svc->snapshot().warmGenerated);
  }

  void testWarmResultServesTheNextRequestAsHit() {
    m_env->start();
    CPPUNIT_ASSERT(warm(61) == WarmResult::Queued);
    CPPUNIT_ASSERT(warmIdle());
    const auto r = m_env->get(makeId(61));
    CPPUNIT_ASSERT(r.status == TranscodeStatus::Hit);
    CPPUNIT_ASSERT_EQUAL(1u, m_env->jobs.runStarted.load());
  }

  void testWarmJobsAreNotInteractiveRequests() {
    m_env->start();
    CPPUNIT_ASSERT(warm(62) == WarmResult::Queued);
    CPPUNIT_ASSERT(warm(63) == WarmResult::Queued);
    CPPUNIT_ASSERT(warmIdle());
    const auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{2}, snap.jobsRun); // the work is counted as jobs...
    for (const auto& per : snap.requests) {               // ...but never as hit/miss/busy/failed requests
      for (const auto n : per) {
        CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, n);
      }
    }
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.eagerQueued + snap.eagerDropped);
  }

  void testOutcomesAreCountedPerOrigin() {
    m_env->jobs.mode = [](const std::string& s, Preset) {
      return s == makeId(71) || s == makeId(81) ? JobMode::RunCorrupt : JobMode::Ok;
    };
    m_env->start();
    CPPUNIT_ASSERT(eager(70));
    CPPUNIT_ASSERT(eager(71));
    CPPUNIT_ASSERT(warm(80) == WarmResult::Queued);
    CPPUNIT_ASSERT(warm(81) == WarmResult::Queued);
    CPPUNIT_ASSERT(warm(82) == WarmResult::Queued);
    CPPUNIT_ASSERT(idle());
    CPPUNIT_ASSERT(warmIdle());
    CPPUNIT_ASSERT(eager(70)); // cached now: the worker skips it
    CPPUNIT_ASSERT(idle());
    CPPUNIT_ASSERT(warm(80) == WarmResult::Skipped);
    const auto snap = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{3}, snap.eagerQueued);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, snap.eagerGenerated);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, snap.eagerFailed);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, snap.eagerSkipped);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{3}, snap.warmQueued);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{2}, snap.warmGenerated);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, snap.warmFailed);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, snap.warmSkipped);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, snap.warmDropped);
  }

  void testEveryCallHasExactlyOneOutcome() {
    m_env->jobs.mode = [](const std::string& s, Preset) {
      return s == makeId(93) ? JobMode::RunCorrupt : JobMode::Ok;
    };
    m_env->start();
    unsigned calls = 0;
    for (unsigned n = 90; n < 100; ++n, ++calls) {
      warm(n);
    }
    warm(100, Preset::Thumb, SourceFormat::Mov, "mov");
    warm(101, Preset::Full);
    calls += 2;
    for (unsigned n = 90; n < 95; ++n, ++calls) { // the second sweep: cached or negative-cached, all skipped
      CPPUNIT_ASSERT(warmIdle());
      warm(n);
    }
    CPPUNIT_ASSERT(warmIdle());
    const auto s = m_env->svc->snapshot();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{calls}, s.warmGenerated + s.warmFailed + s.warmSkipped + s.warmDropped);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{9}, s.warmGenerated);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, s.warmFailed);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{2 + 5}, s.warmSkipped);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(ServiceWarmTest);

} // namespace
