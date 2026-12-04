#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

#include "CacheCommon.h"

// TC-U06: byte/file accounting stays exact when publishes, overwrites and purges happen while a tree walk (the startup
// scan or an eviction walk) is paused after it has enumerated the files (plan 0023 §7.4). Oracle: the directory itself.

namespace {

using namespace svc_test;
using std::chrono::seconds;

/// Blocks the cache's walk thread at the `walked` seam until the test opens the gate.
class Gate {
public:
  void pass() {
    std::unique_lock lock{m_mutex};
    if (m_skip) {
      return;
    }
    m_reached = true;
    m_cv.notify_all();
    m_cv.wait(lock, [&] { return m_open; });
  }

  bool waitReached() {
    std::unique_lock lock{m_mutex};
    return m_cv.wait_for(lock, seconds{10}, [&] { return m_reached; });
  }

  void open() {
    {
      std::lock_guard lock{m_mutex};
      m_open = true;
    }
    m_cv.notify_all();
  }

  /// Let walks pass without blocking until rearm().
  void skip(bool on) {
    std::lock_guard lock{m_mutex};
    m_skip = on;
  }

  void rearm() {
    std::lock_guard lock{m_mutex};
    m_reached = false;
    m_open = false;
    m_skip = false;
  }

private:
  std::mutex m_mutex;
  std::condition_variable m_cv;
  bool m_reached = false;
  bool m_open = false;
  bool m_skip = false;
};

/// Joins on scope exit so a failed assertion never leaves a joinable thread behind (std::terminate).
struct JoinOnExit {
  std::thread& thread;
  Gate& a;
  Gate& b;

  ~JoinOnExit() {
    a.open();
    b.open();
    if (thread.joinable()) {
      thread.join();
    }
  }
};

class CacheScanRaceTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(CacheScanRaceTest);
  CPPUNIT_TEST(testStartupScanPausedWhilePublishingOverwritingAndPurging);
  CPPUNIT_TEST(testPublishBeforeTheWalkIsNotCountedTwice);
  CPPUNIT_TEST(testEvictionWalkPausedWhilePublishingOverwritingAndPurging);
  CPPUNIT_TEST(testEvictionOverCapWithAConcurrentPublishKeepsTotalsExact);
  CPPUNIT_TEST(testStartupScanPausedBeforeTheWalkCountsPublishedFilesOnce);
  CPPUNIT_TEST(testEvictionWalkPausedBeforeTheWalkCountsPublishedFilesOnce);
  CPPUNIT_TEST_SUITE_END();

  ScopedDir* m_dir = nullptr;
  Gate* m_gate = nullptr; ///< `walked`: after the walk enumerated, before the totals are reconciled
  Gate* m_pre = nullptr;  ///< `beforeWalk`: journal armed, nothing enumerated yet

  fs::path tree() const {
    return cacheRoot(m_dir->path()) / "r1";
  }

  fs::path pathOf(unsigned i) const {
    return derivPath(m_dir->path(), makeId(i), "thumb", "jpg");
  }

  void seed(unsigned i, std::size_t size) const {
    writeFile(pathOf(i), patternBytes(size, i));
  }

  void assertTotalsMatchDisk(const DerivativeCache& cache, const std::string& what) const {
    const auto s = cache.stats();
    CPPUNIT_ASSERT_EQUAL_MESSAGE(what + ": bytes", static_cast<std::uint64_t>(totalBytes(tree())), s.bytes);
    CPPUNIT_ASSERT_EQUAL_MESSAGE(what + ": files", static_cast<std::uint64_t>(regularFiles(tree()).size()), s.files);
  }

  DerivativeCache::Options gated(std::uint64_t maxBytes = std::uint64_t{1} << 30) const {
    auto o = cacheOptions(m_dir->path(), maxBytes);
    o.walked = [g = m_gate] {
      g->pass();
    };
    o.beforeWalk = [g = m_pre] {
      g->pass();
    };
    return o;
  }

public:
  void setUp() override {
    m_dir = new ScopedDir;
    m_gate = new Gate;
    m_pre = new Gate;
    m_pre->skip(true); // only the tests about "published, then seen by the walk" pause before the walk
  }

  void tearDown() override {
    m_gate->open();
    m_pre->open();
    delete m_gate;
    delete m_pre;
    delete m_dir;
  }

  void testStartupScanPausedWhilePublishingOverwritingAndPurging() {
    seed(1, 1000); // A
    seed(2, 2000); // B
    seed(3, 4000); // C
    DerivativeCache cache{gated()};
    CPPUNIT_ASSERT(m_gate->waitReached()); // the walk has enumerated A, B and C
    CPPUNIT_ASSERT(!cache.stats().scanned);

    CPPUNIT_ASSERT(cache.publish(makeId(4), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(8000, 4)))); // new D
    CPPUNIT_ASSERT(
      cache.publish(makeId(1), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(1500, 9)))
    );                                                                                                       // A bigger
    cache.purge(makeId(2));                                                                                  // B gone
    CPPUNIT_ASSERT(cache.publish(makeId(5), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(300, 5)))); // E ...
    cache.purge(makeId(5)); // ... removed
    CPPUNIT_ASSERT(!cache.stats().scanned);

    m_gate->open();
    CPPUNIT_ASSERT(cache.waitIdle(std::chrono::steady_clock::now() + seconds{10}));
    CPPUNIT_ASSERT(cache.stats().scanned);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1500 + 4000 + 8000}, cache.stats().bytes);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{3}, cache.stats().files);
    assertTotalsMatchDisk(cache, "after the paused scan");
  }

  void testPublishBeforeTheWalkIsNotCountedTwice() {
    // The file is published, then the walk sees it (the original double count); a purge afterwards must reach zero.
    seed(1, 1000);
    DerivativeCache cache{gated()};
    CPPUNIT_ASSERT(m_gate->waitReached());
    CPPUNIT_ASSERT(cache.publish(makeId(6), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(700, 6))));
    m_gate->open();
    CPPUNIT_ASSERT(cache.waitIdle(std::chrono::steady_clock::now() + seconds{10}));
    assertTotalsMatchDisk(cache, "published during the pause");
    cache.purge(makeId(6));
    cache.purge(makeId(1));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, cache.stats().files);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, cache.stats().bytes);
    assertTotalsMatchDisk(cache, "after purging everything");
  }

  void testEvictionWalkPausedWhilePublishingOverwritingAndPurging() {
    m_gate->skip(true); // the startup scan passes
    seed(1, 1000);
    seed(2, 2000);
    seed(3, 4000);
    DerivativeCache cache{gated()};
    CPPUNIT_ASSERT(cache.waitIdle(std::chrono::steady_clock::now() + seconds{10}));
    assertTotalsMatchDisk(cache, "after the startup scan");

    m_gate->rearm();
    std::thread walker{[&] { cache.evict(); }};
    JoinOnExit guard{walker, *m_gate, *m_pre};
    CPPUNIT_ASSERT(m_gate->waitReached()); // the eviction walk has enumerated A, B and C
    CPPUNIT_ASSERT(cache.publish(makeId(4), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(8000, 4))));
    CPPUNIT_ASSERT(cache.publish(makeId(1), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(1500, 9))));
    cache.purge(makeId(2));
    CPPUNIT_ASSERT(cache.publish(makeId(5), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(300, 5))));
    cache.purge(makeId(5));
    m_gate->open();
    walker.join();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1500 + 4000 + 8000}, cache.stats().bytes);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{3}, cache.stats().files);
    assertTotalsMatchDisk(cache, "after the paused eviction walk");
  }

  void testEvictionOverCapWithAConcurrentPublishKeepsTotalsExact() {
    // 10 x 500 B = 5000 B over a 3000 B cap; the walk is paused, a new file lands, then eviction runs on its snapshot.
    m_gate->skip(true);
    const auto base = std::chrono::system_clock::now() - std::chrono::hours{1};
    for (unsigned i = 0; i < 10; ++i) {
      seed(i + 10, 500);
      setMtime(pathOf(i + 10), base + std::chrono::seconds{i});
    }
    DerivativeCache cache{gated(3000)};
    CPPUNIT_ASSERT(cache.waitIdle(std::chrono::steady_clock::now() + seconds{20}));
    assertTotalsMatchDisk(cache, "after startup eviction");
    CPPUNIT_ASSERT(cache.stats().bytes <= 3000);

    // refill above the cap, pause the next walk, publish into the pause
    for (unsigned i = 0; i < 6; ++i) {
      seed(i + 30, 500);
      setMtime(pathOf(i + 30), base + std::chrono::seconds{100 + i});
    }
    m_gate->rearm();
    std::thread walker{[&] { cache.evict(); }};
    JoinOnExit guard{walker, *m_gate, *m_pre};
    CPPUNIT_ASSERT(m_gate->waitReached());
    CPPUNIT_ASSERT(cache.publish(makeId(50), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(400, 50))));
    // The oldest survivor (first eviction candidate in the snapshot) is replaced by a bigger file: the unlink must
    // subtract the size that is on disk now, not the size the walk saw.
    CPPUNIT_ASSERT(cache.publish(makeId(15), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(900, 15))));
    cache.purge(makeId(35));
    m_gate->open();
    walker.join();
    assertTotalsMatchDisk(cache, "after eviction with a concurrent publish and purge");
    CPPUNIT_ASSERT(cache.stats().evictions >= 1);
  }

  // The original double count: a file published (counted) while the scan has not read the directory yet is then also
  // found by the walk. Pausing BEFORE the enumeration produces exactly that interleaving.
  void testStartupScanPausedBeforeTheWalkCountsPublishedFilesOnce() {
    seed(1, 1000); // A
    seed(2, 2000); // B
    seed(3, 4000); // C
    m_pre->rearm();
    DerivativeCache cache{gated()};
    CPPUNIT_ASSERT(m_pre->waitReached());
    CPPUNIT_ASSERT(!cache.stats().scanned);
    CPPUNIT_ASSERT(cache.publish(makeId(4), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(8000, 4)))); // D, seen
    CPPUNIT_ASSERT(cache.publish(makeId(6), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(100, 6))));  // F, seen
    CPPUNIT_ASSERT(
      cache.publish(makeId(1), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(1500, 9)))
    );                      // A bigger
    cache.purge(makeId(2)); // B gone
    CPPUNIT_ASSERT(cache.publish(makeId(5), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(300, 5))));
    cache.purge(makeId(5)); // E created and removed
    m_gate->skip(true);
    m_pre->open();
    CPPUNIT_ASSERT(cache.waitIdle(std::chrono::steady_clock::now() + seconds{10}));
    CPPUNIT_ASSERT(cache.stats().scanned);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1500 + 4000 + 8000 + 100}, cache.stats().bytes);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{4}, cache.stats().files);
    assertTotalsMatchDisk(cache, "published before the walk, scan paused before it");
    cache.purge(makeId(4));
    cache.purge(makeId(6));
    cache.purge(makeId(1));
    cache.purge(makeId(3));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, cache.stats().files);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, cache.stats().bytes);
  }

  void testEvictionWalkPausedBeforeTheWalkCountsPublishedFilesOnce() {
    m_gate->skip(true);
    seed(1, 1000);
    seed(2, 2000);
    seed(3, 4000);
    DerivativeCache cache{gated()};
    CPPUNIT_ASSERT(cache.waitIdle(std::chrono::steady_clock::now() + seconds{10}));
    m_pre->rearm();
    std::thread walker{[&] { cache.evict(); }};
    JoinOnExit guard{walker, *m_gate, *m_pre};
    CPPUNIT_ASSERT(m_pre->waitReached());
    CPPUNIT_ASSERT(cache.publish(makeId(4), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(8000, 4))));
    CPPUNIT_ASSERT(cache.publish(makeId(6), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(100, 6))));
    CPPUNIT_ASSERT(cache.publish(makeId(1), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(1500, 9))));
    cache.purge(makeId(2));
    m_pre->open();
    walker.join();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1500 + 4000 + 8000 + 100}, cache.stats().bytes);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{4}, cache.stats().files);
    assertTotalsMatchDisk(cache, "eviction walk paused before it read the directory");
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(CacheScanRaceTest);

} // namespace
