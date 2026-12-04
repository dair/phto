#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>

#include <algorithm>
#include <set>
#include <string>

#include "CacheCommon.h"

// TC-U06: eviction (oldest mtime first, down to 90 % of the cap), deferred scan, periodic walk, recency refresh.

namespace {

using namespace svc_test;
using std::chrono::seconds;

class CacheEvictTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(CacheEvictTest);
  CPPUNIT_TEST(testStartupEvictsOldestDownToNinetyPercent);
  CPPUNIT_TEST(testAtExactlyTheCapNothingIsEvicted);
  CPPUNIT_TEST(testUnderTheCapNothingIsEvicted);
  CPPUNIT_TEST(testPublishCrossingTheCapTriggersEviction);
  CPPUNIT_TEST(testSynchronousEvictFromDisk);
  CPPUNIT_TEST(testPeriodicWalkEvictsWithoutAnyPublish);
  CPPUNIT_TEST(testRefreshedHitSurvivesEviction);
  CPPUNIT_TEST(testEvictedFileIsAMiss);
  CPPUNIT_TEST_SUITE_END();

  ScopedDir* m_dir = nullptr;
  SysTime m_base;

  fs::path root() const {
    return cacheRoot(m_dir->path());
  }

  fs::path file(unsigned i) const {
    return derivPath(m_dir->path(), makeId(i), "thumb", "jpg");
  }

  /// `count` files of `size` bytes; file i has mtime base + i minutes (0 = oldest).
  void seed(unsigned count, std::size_t size) {
    for (unsigned i = 0; i < count; ++i) {
      writeFile(file(i), patternBytes(size, i));
      setMtime(file(i), m_base + std::chrono::minutes{i});
    }
  }

public:
  void setUp() override {
    m_dir = new ScopedDir;
    m_base = std::chrono::system_clock::now() - std::chrono::hours{2};
  }

  void tearDown() override {
    delete m_dir;
  }

  void testStartupEvictsOldestDownToNinetyPercent() {
    seed(20, 100); // 2000 bytes, cap 1000
    auto cache = openCache(cacheOptions(m_dir->path(), 1000));
    CPPUNIT_ASSERT(cache->waitIdle(std::chrono::steady_clock::now() + seconds{10}));
    const auto st = cache->stats();
    CPPUNIT_ASSERT_MESSAGE("down to 90 % of the cap (900), not to 100 %", st.bytes <= 900);
    CPPUNIT_ASSERT_MESSAGE("no more than one file too many evicted", st.bytes >= 800);
    CPPUNIT_ASSERT_EQUAL(st.bytes, static_cast<std::uint64_t>(totalBytes(root() / "r1")));
    CPPUNIT_ASSERT_EQUAL(st.files * 100, st.bytes);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{20} - st.files, st.evictions);
    // the oldest went first: everything that is left is newer than everything that was removed
    unsigned oldestKept = 20, newestRemoved = 0;
    for (unsigned i = 0; i < 20; ++i) {
      if (fs::exists(file(i))) {
        oldestKept = std::min(oldestKept, i);
      } else {
        newestRemoved = std::max(newestRemoved, i);
      }
    }
    CPPUNIT_ASSERT(newestRemoved < oldestKept);
    CPPUNIT_ASSERT(fs::exists(file(19)));
  }

  void testAtExactlyTheCapNothingIsEvicted() {
    seed(10, 100); // exactly 1000
    auto cache = openCache(cacheOptions(m_dir->path(), 1000));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1000}, cache->stats().bytes);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{10}, cache->stats().files);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, cache->stats().evictions);
  }

  void testUnderTheCapNothingIsEvicted() {
    seed(5, 100);
    auto cache = openCache(cacheOptions(m_dir->path(), 1000));
    CPPUNIT_ASSERT_EQUAL(std::size_t{5}, regularFiles(root() / "r1").size());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, cache->stats().evictions);
  }

  void testPublishCrossingTheCapTriggersEviction() {
    seed(10, 100); // exactly at the cap after the scan
    auto cache = openCache(cacheOptions(m_dir->path(), 1000));
    CPPUNIT_ASSERT(cache->publish(makeId(500), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(100, 9))));
    CPPUNIT_ASSERT(cache->waitIdle(std::chrono::steady_clock::now() + seconds{10}));
    const auto st = cache->stats();
    CPPUNIT_ASSERT(st.bytes <= 900);
    CPPUNIT_ASSERT(st.evictions >= 2);
    CPPUNIT_ASSERT_MESSAGE(
      "the freshly published file is the newest and stays",
      cache->lookup(makeId(500), Preset::Thumb, OutputFormat::Jpeg).has_value()
    );
    CPPUNIT_ASSERT_MESSAGE("the oldest is gone", !fs::exists(file(0)));
    CPPUNIT_ASSERT_EQUAL(st.bytes, static_cast<std::uint64_t>(totalBytes(root() / "r1")));
  }

  void testSynchronousEvictFromDisk() {
    auto cache = openCache(cacheOptions(m_dir->path(), 1000));
    seed(15, 100); // appears behind the cache's back: accounting does not know, the walk recomputes it
    cache->evict();
    CPPUNIT_ASSERT(cache->stats().bytes <= 900);
    CPPUNIT_ASSERT_EQUAL(cache->stats().bytes, static_cast<std::uint64_t>(totalBytes(root() / "r1")));
    CPPUNIT_ASSERT(!fs::exists(file(0)));
    CPPUNIT_ASSERT(fs::exists(file(14)));
  }

  void testPeriodicWalkEvictsWithoutAnyPublish() {
    auto o = cacheOptions(m_dir->path(), 1000);
    o.sweepInterval = std::chrono::milliseconds{30};
    auto cache = openCache(o);
    seed(15, 100);
    CPPUNIT_ASSERT_MESSAGE("the timer-driven walk trims the tree", waitUntil([&] {
                             return totalBytes(root() / "r1") <= 900;
                           }));
    CPPUNIT_ASSERT(fs::exists(file(14)));
    CPPUNIT_ASSERT(cache->waitIdle(std::chrono::steady_clock::now() + seconds{10}));
    CPPUNIT_ASSERT(cache->stats().evictions >= 6);
  }

  void testRefreshedHitSurvivesEviction() {
    FakeClock clock{std::chrono::system_clock::now()};
    // all files are stale relative to the fake clock: file 0 is the oldest by mtime
    clock.set(m_base + std::chrono::hours{48});
    seed(10, 100);
    auto cache = openCache(cacheOptions(m_dir->path(), 1000, &clock));
    CPPUNIT_ASSERT(cache->lookup(makeId(0), Preset::Thumb, OutputFormat::Jpeg).has_value()); // older than 24 h: touched
    CPPUNIT_ASSERT(cache->publish(makeId(500), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(100, 9))));
    cache->evict();
    CPPUNIT_ASSERT_MESSAGE("a refreshed hit counts as recently used", fs::exists(file(0)));
    CPPUNIT_ASSERT_MESSAGE("the next-oldest untouched file goes instead", !fs::exists(file(1)));
  }

  void testEvictedFileIsAMiss() {
    seed(20, 100);
    auto cache = openCache(cacheOptions(m_dir->path(), 1000));
    CPPUNIT_ASSERT(!cache->lookup(makeId(0), Preset::Thumb, OutputFormat::Jpeg).has_value());
    CPPUNIT_ASSERT(cache->lookup(makeId(19), Preset::Thumb, OutputFormat::Jpeg).has_value());
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(CacheEvictTest);

} // namespace
