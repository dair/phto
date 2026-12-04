#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <transcode/Admission.h>
#include <transcode/DerivativeCache.h>
#include <transcode/NegativeCache.h>
#include <transcode/TranscodeService.h>
#include <unistd.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <thread>
#include <vector>

#include "../CodecException.h"

using namespace transcode;
namespace fs = std::filesystem;

namespace {

const std::string ID(64, 'a');

fs::path freshDir(const char* name) {
  const fs::path d =
    fs::temp_directory_path() / (std::string("transcode_svc_sanity_") + std::to_string(::getpid()) + "_" + name);
  fs::remove_all(d);
  fs::create_directories(d);
  return d;
}

} // namespace

class ServiceSanityTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(ServiceSanityTest);
  CPPUNIT_TEST(testCachePublishLookupPurge);
  CPPUNIT_TEST(testCacheRejectsBadId);
  CPPUNIT_TEST(testAdmissionBasics);
  CPPUNIT_TEST(testNegativeCacheExpiry);
  CPPUNIT_TEST(testSingleFlight);
  CPPUNIT_TEST(testRealJpeg);
  CPPUNIT_TEST_SUITE_END();

public:
  void testCachePublishLookupPurge() {
    const fs::path dir = freshDir("cache");
    {
      DerivativeCache cache{{.dir = dir, .maxBytes = 1 << 20}};
      CPPUNIT_ASSERT(cache.waitIdle(std::chrono::steady_clock::now() + std::chrono::seconds{5}));
      CPPUNIT_ASSERT(!cache.lookup(ID, Preset::Thumb, OutputFormat::Jpeg));
      const std::vector<uint8_t> data(1000, 7);
      CPPUNIT_ASSERT(cache.publish(ID, Preset::Thumb, OutputFormat::Jpeg, data));
      const auto p = cache.lookup(ID, Preset::Thumb, OutputFormat::Jpeg);
      CPPUNIT_ASSERT(p && *p == dir / "r1" / "aa" / (ID + ".thumb.jpg"));
      CPPUNIT_ASSERT_EQUAL(uint64_t{1000}, cache.stats().bytes);
      CPPUNIT_ASSERT_EQUAL(uint64_t{1}, cache.stats().files);
      CPPUNIT_ASSERT((fs::status(*p).permissions() & fs::perms::others_read) == fs::perms::none);
      cache.purge(ID);
      cache.purge(ID);
      CPPUNIT_ASSERT(!cache.lookup(ID, Preset::Thumb, OutputFormat::Jpeg));
      CPPUNIT_ASSERT_EQUAL(uint64_t{0}, cache.stats().bytes);
    }
    fs::remove_all(dir);
  }

  void testCacheRejectsBadId() {
    const fs::path dir = freshDir("badid");
    DerivativeCache cache{{.dir = dir}};
    for (const std::string& bad :
         {std::string{}, std::string(63, 'a'), std::string(64, 'A'), "../" + std::string(61, 'a')}) {
      CPPUNIT_ASSERT_THROW(cache.lookup(bad, Preset::Thumb, OutputFormat::Jpeg), CodecException);
    }
    fs::remove_all(dir);
  }

  void testAdmissionBasics() {
    Admission adm{{.slots = 1, .memoryBytes = 100, .maxWaiting = 0}};
    const auto soon = Admission::Clock::now() + std::chrono::milliseconds{50};
    CPPUNIT_ASSERT(adm.acquire(101, soon).status == AdmissionStatus::TooLarge);
    auto a = adm.acquire(10, soon);
    CPPUNIT_ASSERT(a.status == AdmissionStatus::Ok);
    CPPUNIT_ASSERT_EQUAL(uint64_t{1}, adm.running());
    CPPUNIT_ASSERT(adm.acquire(10, soon).status == AdmissionStatus::Busy);
    CPPUNIT_ASSERT(adm.tryAcquire(10).status == AdmissionStatus::Busy);
    a.ticket.release();
    CPPUNIT_ASSERT_EQUAL(uint64_t{0}, adm.reservedBytes());
    CPPUNIT_ASSERT(adm.tryAcquire(10).status == AdmissionStatus::Ok);
    adm.beginShutdown();
    CPPUNIT_ASSERT(adm.acquire(1, soon).status == AdmissionStatus::ShuttingDown);
  }

  void testNegativeCacheExpiry() {
    auto now = std::chrono::system_clock::now();
    NegativeCache nc{2, std::chrono::minutes{10}, [&] { return now; }};
    const DerivativeKey k{ID, Preset::Thumb, OutputFormat::Jpeg};
    nc.put(k, TranscodeStatus::Failed, "x");
    CPPUNIT_ASSERT(nc.get(k));
    now += std::chrono::minutes{11};
    CPPUNIT_ASSERT(!nc.get(k));
    nc.put({ID, Preset::Thumb, OutputFormat::Png}, TranscodeStatus::Failed, "a");
    nc.put({ID, Preset::Preview, OutputFormat::Png}, TranscodeStatus::Failed, "b");
    nc.put({ID, Preset::Full, OutputFormat::Png}, TranscodeStatus::Failed, "c");
    CPPUNIT_ASSERT_EQUAL(size_t{2}, nc.size());
    nc.eraseId(ID);
    CPPUNIT_ASSERT_EQUAL(size_t{0}, nc.size());
  }

  void testSingleFlight() {
    const fs::path dir = freshDir("flight");
    std::atomic<int> runs{0};
    TranscodeService::Options o;
    o.cacheDir = dir;
    o.eagerThumbnails = false;
    o.plan = [](const fs::path& path, SourceFormat source, Preset preset, OutputFormat out, const PipelineLimits&) {
      RenditionPlan p;
      p.path = path;
      p.source = source;
      p.preset = preset;
      p.output = out;
      p.estimateBytes = 1000;
      return p;
    };
    o.run = [&](const RenditionPlan&, const Resampler::CancelCheck&) {
      ++runs;
      std::this_thread::sleep_for(std::chrono::milliseconds{200});
      RenditionResult r;
      r.bytes.assign(500, 1);
      return r;
    };
    TranscodeService svc{o};
    const auto rend = Rendition::derivative(Preset::Thumb, OutputFormat::Jpeg);
    std::vector<std::thread> threads;
    std::atomic<int> generated{0};
    for (int i = 0; i < 4; ++i) {
      threads.emplace_back([&] {
        const auto r = svc.get(
          ID, "/nonexistent", SourceFormat::Jpeg, rend, TranscodeService::Clock::now() + std::chrono::seconds{5}
        );
        if (r.status == TranscodeStatus::Generated && fs::exists(r.path)) {
          ++generated;
        }
      });
    }
    for (auto& t : threads) {
      t.join();
    }
    CPPUNIT_ASSERT_EQUAL(1, runs.load());
    CPPUNIT_ASSERT_EQUAL(4, generated.load());
    const auto again = svc.get(ID, "/nonexistent", SourceFormat::Jpeg, rend, TranscodeService::Clock::now());
    CPPUNIT_ASSERT(again.status == TranscodeStatus::Hit);
    CPPUNIT_ASSERT_EQUAL(1, runs.load());
    CPPUNIT_ASSERT(svc.shutdown(TranscodeService::Clock::now() + std::chrono::seconds{5}));
    fs::remove_all(dir);
  }

  void testRealJpeg() {
    const fs::path dir = freshDir("real");
    TranscodeService::Options o;
    o.cacheDir = dir;
    TranscodeService svc{o};
    const auto rend = Rendition::derivative(Preset::Thumb, OutputFormat::Jpeg);
    const auto r = svc.get(
      ID, TRANSCODE_TEST_JPEG, SourceFormat::Jpeg, rend, TranscodeService::Clock::now() + std::chrono::seconds{20}
    );
    CPPUNIT_ASSERT_MESSAGE(r.message, r.status == TranscodeStatus::Generated);
    CPPUNIT_ASSERT(fs::file_size(r.path) > 100);
    const auto missing = svc.get(
      std::string(64, 'b'),
      "/nonexistent.jpg",
      SourceFormat::Jpeg,
      rend,
      TranscodeService::Clock::now() + std::chrono::seconds{5}
    );
    CPPUNIT_ASSERT(missing.status == TranscodeStatus::Failed);
    const auto m = svc.snapshot();
    CPPUNIT_ASSERT_EQUAL(uint64_t{1}, m.jobsRun);
    CPPUNIT_ASSERT_EQUAL(uint64_t{1}, m.requests[0][static_cast<size_t>(RequestResult::Miss)]);
    CPPUNIT_ASSERT(svc.shutdown(TranscodeService::Clock::now() + std::chrono::seconds{5}));
    fs::remove_all(dir);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(ServiceSanityTest);
