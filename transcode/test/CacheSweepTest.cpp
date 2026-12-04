#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>

#include <string>

#include "CacheCommon.h"

// TC-U06: startup sweep of tmp/ and old revision trees, startup byte scan and byte accounting.

namespace {

using namespace svc_test;

class CacheSweepTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(CacheSweepTest);
  CPPUNIT_TEST(testStartupEmptiesTmp);
  CPPUNIT_TEST(testStartupDeletesOtherRevisionTrees);
  CPPUNIT_TEST(testStartupKeepsCurrentRevisionAndEverythingThatIsNotARevisionTree);
  CPPUNIT_TEST(testStartupScanInitialisesAccounting);
  CPPUNIT_TEST(testStartupCreatesMissingTmp);
  CPPUNIT_TEST(testRestartAgreesWithDisk);
  CPPUNIT_TEST(testAccountingTracksPublishAndOverwrite);
  CPPUNIT_TEST(testEvictRecomputesFromDisk);
  CPPUNIT_TEST(testStopIsIdempotentAndPrompt);
  CPPUNIT_TEST_SUITE_END();

  ScopedDir* m_dir = nullptr;

  fs::path root() const {
    return cacheRoot(m_dir->path());
  }

  void seedOldLayout() {
    writeFile(root() / "tmp" / "junk1", patternBytes(100));
    writeFile(root() / "tmp" / "junk2", patternBytes(5000));
    writeFile(root() / "tmp" / "sub" / "junk3", patternBytes(10));
    writeFile(root() / "r0" / "ab" / "old", patternBytes(10));
    writeFile(root() / "r2" / "cd" / "future", patternBytes(10));
    writeFile(root() / "r99" / "x", patternBytes(10));
    writeFile(root() / "r10" / "ef" / "tenth", patternBytes(10)); // a prefix match on "r1" must not keep it
  }

  void seedCurrent(unsigned count, std::size_t size) {
    for (unsigned i = 0; i < count; ++i) {
      const std::string id = makeId(i);
      writeFile(derivPath(m_dir->path(), id, "thumb", "jpg"), patternBytes(size, i));
    }
  }

public:
  void setUp() override {
    m_dir = new ScopedDir;
  }

  void tearDown() override {
    delete m_dir;
  }

  void testStartupEmptiesTmp() {
    seedOldLayout();
    auto cache = openCache(cacheOptions(m_dir->path()));
    CPPUNIT_ASSERT(fs::is_directory(root() / "tmp"));
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, entryCount(root() / "tmp"));
  }

  void testStartupDeletesOtherRevisionTrees() {
    seedOldLayout();
    auto cache = openCache(cacheOptions(m_dir->path()));
    CPPUNIT_ASSERT(!existsNoFollow(root() / "r0"));
    CPPUNIT_ASSERT(!existsNoFollow(root() / "r2"));
    CPPUNIT_ASSERT(!existsNoFollow(root() / "r10"));
    CPPUNIT_ASSERT(!existsNoFollow(root() / "r99"));
  }

  void testStartupKeepsCurrentRevisionAndEverythingThatIsNotARevisionTree() {
    // Only real directories named r<digits> other than r1 are old revision trees (team-lead ruling, 0023 §7.4).
    seedCurrent(3, 100);
    writeFile(root() / "r7", patternBytes(7)); // a file named like a revision
    writeFile(root() / "readme", patternBytes(7));
    writeFile(root() / "restore" / "x", patternBytes(7));
    writeFile(root() / "rx" / "x", patternBytes(7));
    writeFile(root() / "r" / "x", patternBytes(7));
    writeFile(root() / "r1x" / "x", patternBytes(7));
    writeFile(root() / "notes" / "keep.txt", patternBytes(7));
    writeFile(m_dir->path() / "elsewhere" / "precious", patternBytes(9));
    fs::create_directory_symlink(m_dir->path() / "elsewhere", root() / "r3"); // a symlink is never followed or removed
    auto cache = openCache(cacheOptions(m_dir->path()));
    CPPUNIT_ASSERT_EQUAL(std::size_t{3}, regularFiles(root() / "r1").size());
    CPPUNIT_ASSERT(cache->lookup(makeId(1), Preset::Thumb, OutputFormat::Jpeg).has_value());
    for (const char* kept : {"r7", "readme", "restore/x", "rx/x", "r/x", "r1x/x", "notes/keep.txt"}) {
      CPPUNIT_ASSERT_MESSAGE(kept, fs::exists(root() / kept));
    }
    CPPUNIT_ASSERT(fs::is_symlink(root() / "r3"));
    CPPUNIT_ASSERT(fs::exists(m_dir->path() / "elsewhere" / "precious"));
  }

  void testStartupScanInitialisesAccounting() {
    seedCurrent(5, 120);
    auto cache = openCache(cacheOptions(m_dir->path()));
    const auto st = cache->stats();
    CPPUNIT_ASSERT(st.scanned);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{600}, st.bytes);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{5}, st.files);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, st.evictions);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, st.writeFailures);
  }

  void testStartupCreatesMissingTmp() {
    fs::create_directories(root() / "r1");
    auto cache = openCache(cacheOptions(m_dir->path()));
    CPPUNIT_ASSERT(fs::is_directory(root() / "tmp"));
    CPPUNIT_ASSERT(cache->publish(makeId(1), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(10))));
  }

  void testRestartAgreesWithDisk() {
    {
      auto cache = openCache(cacheOptions(m_dir->path()));
      for (unsigned i = 0; i < 4; ++i) {
        CPPUNIT_ASSERT(cache->publish(makeId(i), Preset::Preview, OutputFormat::Png, view(patternBytes(50 + i))));
      }
      CPPUNIT_ASSERT(cache->stop(std::chrono::steady_clock::now() + std::chrono::seconds{5}));
    }
    auto again = openCache(cacheOptions(m_dir->path()));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{4}, again->stats().files);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{50 + 51 + 52 + 53}, again->stats().bytes);
  }

  void testAccountingTracksPublishAndOverwrite() {
    seedCurrent(2, 100);
    auto cache = openCache(cacheOptions(m_dir->path()));
    CPPUNIT_ASSERT(cache->publish(makeId(50), Preset::Full, OutputFormat::Jpeg, view(patternBytes(70))));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{270}, cache->stats().bytes);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{3}, cache->stats().files);
    // overwrite a file that existed at startup: 100 -> 30
    CPPUNIT_ASSERT(cache->publish(makeId(0), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(30))));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{200}, cache->stats().bytes);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{3}, cache->stats().files);
  }

  void testEvictRecomputesFromDisk() {
    seedCurrent(4, 100);
    auto cache = openCache(cacheOptions(m_dir->path()));
    fs::remove(derivPath(m_dir->path(), makeId(0), "thumb", "jpg")); // removed behind the cache's back
    writeFile(derivPath(m_dir->path(), makeId(77), "thumb", "jpg"), patternBytes(333));
    cache->evict(); // under the cap: only the totals are recomputed
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{3 * 100 + 333}, cache->stats().bytes);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{4}, cache->stats().files);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, cache->stats().evictions);
  }

  void testStopIsIdempotentAndPrompt() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    const auto begin = std::chrono::steady_clock::now();
    CPPUNIT_ASSERT(cache->stop(begin + std::chrono::seconds{5}));
    CPPUNIT_ASSERT(cache->stop(begin + std::chrono::seconds{5}));
    CPPUNIT_ASSERT(std::chrono::steady_clock::now() - begin < std::chrono::seconds{2});
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(CacheSweepTest);

} // namespace
