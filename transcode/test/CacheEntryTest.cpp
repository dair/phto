#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cmath>
#include <string>
#include <thread>

#include "CacheCommon.h"

// TC-U06: entry types (only a regular file is a hit), the 24 h mtime refresh with an injected clock, purge.

namespace {

using namespace svc_test;
using std::chrono::hours;
using std::chrono::minutes;
using std::chrono::seconds;

class CacheEntryTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(CacheEntryTest);
  CPPUNIT_TEST(testSymlinkIsAMissAndPublishReplacesIt);
  CPPUNIT_TEST(testDanglingSymlinkIsAMiss);
  CPPUNIT_TEST(testDirectoryIsAMissAndPublishReplacesIt);
  CPPUNIT_TEST(testFifoIsAMissAndPublishReplacesIt);
  CPPUNIT_TEST(testStaleHitIsTouched);
  CPPUNIT_TEST(testRecentHitIsNotTouched);
  CPPUNIT_TEST(testTouchThresholdFollowsTheClock);
  CPPUNIT_TEST(testTouchedFileIsNotTouchedAgainWithinADay);
  CPPUNIT_TEST(testPurgeRemovesAllSixPathsOnly);
  CPPUNIT_TEST(testPurgeAdjustsAccounting);
  CPPUNIT_TEST(testPurgeIsIdempotent);
  CPPUNIT_TEST(testPurgeRemovesWhateverIsThere);
  CPPUNIT_TEST_SUITE_END();

  ScopedDir* m_dir = nullptr;

  fs::path pathOf(const std::string& id, const char* p = "thumb", const char* e = "jpg") const {
    return derivPath(m_dir->path(), id, p, e);
  }

  static double secondsBetween(SysTime a, SysTime b) {
    return std::abs(std::chrono::duration<double>(a - b).count());
  }

public:
  void setUp() override {
    m_dir = new ScopedDir;
  }

  void tearDown() override {
    delete m_dir;
  }

  void testSymlinkIsAMissAndPublishReplacesIt() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    const std::string id = makeId(1);
    const fs::path outside = m_dir->path() / "outside.bin";
    writeFile(outside, patternBytes(64, 3));
    fs::create_directories(pathOf(id).parent_path());
    fs::create_symlink(outside, pathOf(id));
    CPPUNIT_ASSERT(!cache->lookup(id, Preset::Thumb, OutputFormat::Jpeg).has_value());
    const Bytes data = patternBytes(200, 4);
    CPPUNIT_ASSERT(cache->publish(id, Preset::Thumb, OutputFormat::Jpeg, view(data)));
    CPPUNIT_ASSERT(!fs::is_symlink(pathOf(id)));
    CPPUNIT_ASSERT(readFile(pathOf(id)) == data);
    CPPUNIT_ASSERT_MESSAGE("never written through the link", readFile(outside) == patternBytes(64, 3));
    CPPUNIT_ASSERT(cache->lookup(id, Preset::Thumb, OutputFormat::Jpeg).has_value());
  }

  void testDanglingSymlinkIsAMiss() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    const std::string id = makeId(2);
    fs::create_directories(pathOf(id).parent_path());
    fs::create_symlink(m_dir->path() / "nowhere", pathOf(id));
    CPPUNIT_ASSERT(!cache->lookup(id, Preset::Thumb, OutputFormat::Jpeg).has_value());
    CPPUNIT_ASSERT(cache->publish(id, Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(10))));
    CPPUNIT_ASSERT(fs::is_regular_file(pathOf(id)) && !fs::is_symlink(pathOf(id)));
    CPPUNIT_ASSERT(!fs::exists(m_dir->path() / "nowhere"));
  }

  void testDirectoryIsAMissAndPublishReplacesIt() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    const std::string id = makeId(3);
    fs::create_directories(pathOf(id));
    CPPUNIT_ASSERT(!cache->lookup(id, Preset::Thumb, OutputFormat::Jpeg).has_value());
    CPPUNIT_ASSERT(cache->publish(id, Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(10))));
    CPPUNIT_ASSERT(fs::is_regular_file(pathOf(id)));
    CPPUNIT_ASSERT(cache->lookup(id, Preset::Thumb, OutputFormat::Jpeg).has_value());
  }

  void testFifoIsAMissAndPublishReplacesIt() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    const std::string id = makeId(4);
    fs::create_directories(pathOf(id).parent_path());
    CPPUNIT_ASSERT_EQUAL(0, mkfifo(pathOf(id).c_str(), 0600));
    CPPUNIT_ASSERT(!cache->lookup(id, Preset::Thumb, OutputFormat::Jpeg).has_value()); // must not block on open
    // A publisher that opens the FIFO instead of replacing it blocks forever: run it on a thread with a watchdog.
    std::atomic<int> state{0}; // 0 running, 1 published, 2 failed
    std::thread publisher([&] {
      state = cache->publish(id, Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(10))) ? 1 : 2;
    });
    const bool finished = waitUntil([&] { return state.load() != 0; }, 3000);
    if (!finished) {
      const int fd = ::open(pathOf(id).c_str(), O_RDONLY | O_NONBLOCK); // unblock the stuck open(O_WRONLY)
      waitUntil([&] { return state.load() != 0; }, 3000);
      if (fd >= 0) {
        ::close(fd);
      }
    }
    publisher.join();
    CPPUNIT_ASSERT_MESSAGE("publish must replace a FIFO, not open it", finished);
    CPPUNIT_ASSERT_EQUAL(1, state.load());
    CPPUNIT_ASSERT(fs::is_regular_file(pathOf(id)));
  }

  void testStaleHitIsTouched() {
    FakeClock clock;
    auto cache = openCache(cacheOptions(m_dir->path(), std::uint64_t{1} << 30, &clock));
    const std::string id = makeId(5);
    CPPUNIT_ASSERT(cache->publish(id, Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(10))));
    setMtime(pathOf(id), clock.now() - hours{25});
    CPPUNIT_ASSERT(cache->lookup(id, Preset::Thumb, OutputFormat::Jpeg).has_value());
    CPPUNIT_ASSERT(secondsBetween(mtimeOf(pathOf(id)), clock.now()) < 2.0);
  }

  void testRecentHitIsNotTouched() {
    FakeClock clock;
    auto cache = openCache(cacheOptions(m_dir->path(), std::uint64_t{1} << 30, &clock));
    const std::string id = makeId(6);
    CPPUNIT_ASSERT(cache->publish(id, Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(10))));
    const SysTime old = clock.now() - hours{23} - minutes{50};
    setMtime(pathOf(id), old);
    CPPUNIT_ASSERT(cache->lookup(id, Preset::Thumb, OutputFormat::Jpeg).has_value());
    CPPUNIT_ASSERT(secondsBetween(mtimeOf(pathOf(id)), old) < 0.001);
    clock.advance(seconds{1});
    CPPUNIT_ASSERT(cache->lookup(id, Preset::Thumb, OutputFormat::Jpeg).has_value());
    CPPUNIT_ASSERT(secondsBetween(mtimeOf(pathOf(id)), old) < 0.001);
  }

  void testTouchThresholdFollowsTheClock() {
    FakeClock clock;
    auto cache = openCache(cacheOptions(m_dir->path(), std::uint64_t{1} << 30, &clock));
    const std::string id = makeId(7);
    CPPUNIT_ASSERT(cache->publish(id, Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(10))));
    const SysTime before = mtimeOf(pathOf(id));
    clock.advance(hours{23});
    CPPUNIT_ASSERT(cache->lookup(id, Preset::Thumb, OutputFormat::Jpeg).has_value());
    CPPUNIT_ASSERT(secondsBetween(mtimeOf(pathOf(id)), before) < 0.001);
    clock.advance(hours{2}); // now 25 h after publication
    CPPUNIT_ASSERT(cache->lookup(id, Preset::Thumb, OutputFormat::Jpeg).has_value());
    CPPUNIT_ASSERT(secondsBetween(mtimeOf(pathOf(id)), clock.now()) < 2.0);
  }

  void testTouchedFileIsNotTouchedAgainWithinADay() {
    FakeClock clock;
    auto cache = openCache(cacheOptions(m_dir->path(), std::uint64_t{1} << 30, &clock));
    const std::string id = makeId(8);
    CPPUNIT_ASSERT(cache->publish(id, Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(10))));
    clock.advance(hours{30});
    cache->lookup(id, Preset::Thumb, OutputFormat::Jpeg);
    const SysTime touched = mtimeOf(pathOf(id));
    clock.advance(hours{5});
    cache->lookup(id, Preset::Thumb, OutputFormat::Jpeg);
    CPPUNIT_ASSERT(secondsBetween(mtimeOf(pathOf(id)), touched) < 0.001);
    clock.advance(hours{20}); // 25 h after the first refresh
    cache->lookup(id, Preset::Thumb, OutputFormat::Jpeg);
    CPPUNIT_ASSERT(secondsBetween(mtimeOf(pathOf(id)), clock.now()) < 2.0);
  }

  void publishAllSix(DerivativeCache& cache, const std::string& id) {
    for (auto p : {Preset::Thumb, Preset::Preview, Preset::Full}) {
      for (auto f : {OutputFormat::Jpeg, OutputFormat::Png}) {
        CPPUNIT_ASSERT(cache.publish(id, p, f, view(patternBytes(100))));
      }
    }
  }

  void testPurgeRemovesAllSixPathsOnly() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    const std::string id = makeId(9);
    std::string neighbour = id;
    neighbour[63] = neighbour[63] == '0' ? '1' : '0'; // same shard directory
    publishAllSix(*cache, id);
    publishAllSix(*cache, makeId(10));
    CPPUNIT_ASSERT(cache->publish(neighbour, Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(20))));
    cache->purge(id);
    for (auto p : {Preset::Thumb, Preset::Preview, Preset::Full}) {
      for (auto f : {OutputFormat::Jpeg, OutputFormat::Png}) {
        CPPUNIT_ASSERT(!existsNoFollow(cache->pathFor(id, p, f)));
        CPPUNIT_ASSERT(cache->lookup(makeId(10), p, f).has_value());
      }
    }
    CPPUNIT_ASSERT(cache->lookup(neighbour, Preset::Thumb, OutputFormat::Jpeg).has_value());
  }

  void testPurgeAdjustsAccounting() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    publishAllSix(*cache, makeId(11));
    publishAllSix(*cache, makeId(12));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1200}, cache->stats().bytes);
    cache->purge(makeId(11));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{600}, cache->stats().bytes);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{6}, cache->stats().files);
    cache->purge(makeId(12));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, cache->stats().bytes);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, cache->stats().files);
  }

  void testPurgeIsIdempotent() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    CPPUNIT_ASSERT(cache->publish(makeId(13), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(50))));
    cache->purge(makeId(13));
    cache->purge(makeId(13));
    cache->purge(makeId(14)); // never existed, shard directory missing
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, cache->stats().bytes);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, cache->stats().files);
    CPPUNIT_ASSERT(cache->publish(makeId(13), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(50)))); // reusable
  }

  void testPurgeRemovesWhateverIsThere() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    const std::string id = makeId(15);
    const fs::path outside = m_dir->path() / "outside.bin";
    writeFile(outside, patternBytes(8));
    fs::create_directories(pathOf(id).parent_path());
    fs::create_symlink(outside, pathOf(id));
    fs::create_directories(pathOf(id, "preview", "png"));
    cache->purge(id);
    CPPUNIT_ASSERT(!existsNoFollow(pathOf(id)));
    CPPUNIT_ASSERT(!existsNoFollow(pathOf(id, "preview", "png")));
    CPPUNIT_ASSERT_MESSAGE("a link is removed, never its target", fs::exists(outside));
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(CacheEntryTest);

} // namespace
