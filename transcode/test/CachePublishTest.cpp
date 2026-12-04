#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>

#include "CacheCommon.h"

// TC-U06: atomic publication, mode 0640, same-filesystem temp path, content and accounting (plan 0023 §7.3).

namespace {

using namespace svc_test;

class CachePublishTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(CachePublishTest);
  CPPUNIT_TEST(testPublishThenLookupReturnsExactBytes);
  CPPUNIT_TEST(testPublishedFileModeIs0640);
  CPPUNIT_TEST(testModeIs0640UnderPermissiveAndTypicalUmask);
  CPPUNIT_TEST(testTempFileIsInTmpOnSameFilesystem);
  CPPUNIT_TEST(testWriteSyncRenameOrder);
  CPPUNIT_TEST(testDestinationInvisibleWhileWriting);
  CPPUNIT_TEST(testNoTempLeftAfterSuccess);
  CPPUNIT_TEST(testShortWritesAreCompleted);
  CPPUNIT_TEST(testOverwriteReplacesContentAndAccounting);
  CPPUNIT_TEST(testAccountingAcrossPublishes);
  CPPUNIT_TEST(testShardDirectoryCreatedOnDemand);
  CPPUNIT_TEST(testConcurrentReadersNeverSeePartialFile);
  CPPUNIT_TEST(testConcurrentPublishersSameKeyKeepAccountingExact);
  CPPUNIT_TEST(testConcurrentPublishersDistinctKeys);
  CPPUNIT_TEST_SUITE_END();

  ScopedDir* m_dir = nullptr;

public:
  void setUp() override {
    m_dir = new ScopedDir;
  }

  void tearDown() override {
    delete m_dir;
  }

  void testPublishThenLookupReturnsExactBytes() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    const std::string id = makeId(1);
    const Bytes data = patternBytes(4096, 1);
    CPPUNIT_ASSERT(cache->publish(id, Preset::Preview, OutputFormat::Png, view(data)));
    const auto hit = cache->lookup(id, Preset::Preview, OutputFormat::Png);
    CPPUNIT_ASSERT(hit.has_value());
    CPPUNIT_ASSERT_EQUAL(derivPath(m_dir->path(), id, "preview", "png").string(), hit->string());
    CPPUNIT_ASSERT(readFile(*hit) == data);
  }

  void testPublishedFileModeIs0640() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    const std::string id = makeId(2);
    CPPUNIT_ASSERT(cache->publish(id, Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(100))));
    CPPUNIT_ASSERT_EQUAL(0640u, modeOf(derivPath(m_dir->path(), id, "thumb", "jpg")));
  }

  void testModeIs0640UnderPermissiveAndTypicalUmask() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    const mode_t old = umask(0); // a missing explicit mode would show up as 0666
    const bool first = cache->publish(makeId(3), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(50)));
    umask(022);
    const bool second = cache->publish(makeId(4), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(50)));
    umask(old);
    CPPUNIT_ASSERT(first && second);
    CPPUNIT_ASSERT_EQUAL(0640u, modeOf(derivPath(m_dir->path(), makeId(3), "thumb", "jpg")));
    CPPUNIT_ASSERT_EQUAL(0640u, modeOf(derivPath(m_dir->path(), makeId(4), "thumb", "jpg")));
  }

  void testTempFileIsInTmpOnSameFilesystem() {
    auto o = cacheOptions(m_dir->path());
    std::vector<std::pair<std::string, std::string>> renames;
    o.rename = [&](const char* from, const char* to) {
      renames.emplace_back(from, to);
      return ::rename(from, to);
    };
    auto cache = openCache(o);
    const std::string id = makeId(5);
    CPPUNIT_ASSERT(cache->publish(id, Preset::Full, OutputFormat::Jpeg, view(patternBytes(64))));
    CPPUNIT_ASSERT_EQUAL(std::size_t{1}, renames.size());
    const fs::path from = renames[0].first;
    const fs::path to = renames[0].second;
    CPPUNIT_ASSERT_EQUAL((cacheRoot(m_dir->path()) / "tmp").string(), from.parent_path().string());
    CPPUNIT_ASSERT_EQUAL(derivPath(m_dir->path(), id, "full", "jpg").string(), to.string());
    struct stat a{}, b{};
    CPPUNIT_ASSERT_EQUAL(0, stat(from.parent_path().c_str(), &a));
    CPPUNIT_ASSERT_EQUAL(0, stat(to.parent_path().c_str(), &b));
    CPPUNIT_ASSERT_EQUAL(static_cast<unsigned long>(a.st_dev), static_cast<unsigned long>(b.st_dev));
  }

  void testWriteSyncRenameOrder() {
    auto o = cacheOptions(m_dir->path());
    std::vector<std::string> events;
    std::mutex mu;
    o.write = [&](int fd, const void* d, size_t n) {
      std::lock_guard lk{mu};
      events.push_back("write");
      return ::write(fd, d, n);
    };
    o.sync = [&](int fd) {
      std::lock_guard lk{mu};
      events.push_back("sync");
      return ::fdatasync(fd);
    };
    o.rename = [&](const char* f, const char* t) {
      std::lock_guard lk{mu};
      events.push_back("rename");
      return ::rename(f, t);
    };
    auto cache = openCache(o);
    CPPUNIT_ASSERT(cache->publish(makeId(6), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(1000))));
    CPPUNIT_ASSERT(events.size() >= 3);
    CPPUNIT_ASSERT_EQUAL(std::string("write"), events.front());
    CPPUNIT_ASSERT_EQUAL(std::string("rename"), events.back());
    CPPUNIT_ASSERT_EQUAL(std::string("sync"), events[events.size() - 2]);
    CPPUNIT_ASSERT_EQUAL(1L, std::count(events.begin(), events.end(), "sync"));
    CPPUNIT_ASSERT_EQUAL(1L, std::count(events.begin(), events.end(), "rename"));
  }

  void testDestinationInvisibleWhileWriting() {
    auto o = cacheOptions(m_dir->path());
    const std::string id = makeId(7);
    const fs::path dest = derivPath(m_dir->path(), id, "thumb", "jpg");
    const fs::path tmp = cacheRoot(m_dir->path()) / "tmp";
    int seenAtWrite = 0, seenAtSync = 0, tmpAtWrite = -1;
    o.write = [&](int fd, const void* d, size_t n) {
      seenAtWrite += existsNoFollow(dest) ? 1 : 0;
      tmpAtWrite = static_cast<int>(entryCount(tmp));
      return ::write(fd, d, n);
    };
    o.sync = [&](int fd) {
      seenAtSync += existsNoFollow(dest) ? 1 : 0;
      return ::fdatasync(fd);
    };
    auto cache = openCache(o);
    CPPUNIT_ASSERT(cache->publish(id, Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(1000))));
    CPPUNIT_ASSERT_EQUAL(0, seenAtWrite);
    CPPUNIT_ASSERT_EQUAL(0, seenAtSync);
    CPPUNIT_ASSERT_EQUAL(1, tmpAtWrite); // the in-progress bytes live in tmp/ only
    CPPUNIT_ASSERT(existsNoFollow(dest));
  }

  void testNoTempLeftAfterSuccess() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    for (unsigned i = 0; i < 5; ++i) {
      CPPUNIT_ASSERT(cache->publish(makeId(10 + i), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(300, i))));
    }
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, entryCount(cacheRoot(m_dir->path()) / "tmp"));
  }

  void testShortWritesAreCompleted() {
    auto o = cacheOptions(m_dir->path());
    o.write = [](int fd, const void* d, size_t n) {
      return ::write(fd, d, std::min<size_t>(n, 7));
    };
    auto cache = openCache(o);
    const Bytes data = patternBytes(1000, 9);
    CPPUNIT_ASSERT(cache->publish(makeId(20), Preset::Thumb, OutputFormat::Jpeg, view(data)));
    CPPUNIT_ASSERT(readFile(derivPath(m_dir->path(), makeId(20), "thumb", "jpg")) == data);
  }

  void testOverwriteReplacesContentAndAccounting() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    const std::string id = makeId(21);
    CPPUNIT_ASSERT(cache->publish(id, Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(500, 1))));
    CPPUNIT_ASSERT(cache->publish(id, Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(200, 2))));
    CPPUNIT_ASSERT(readFile(derivPath(m_dir->path(), id, "thumb", "jpg")) == patternBytes(200, 2));
    const auto st = cache->stats();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{200}, st.bytes);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, st.files);
  }

  void testAccountingAcrossPublishes() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    std::uint64_t sum = 0;
    for (unsigned i = 0; i < 6; ++i) {
      const std::size_t n = 100 + 37 * i;
      sum += n;
      CPPUNIT_ASSERT(cache->publish(makeId(30 + i), Preset::Preview, OutputFormat::Jpeg, view(patternBytes(n, i))));
    }
    CPPUNIT_ASSERT_EQUAL(sum, cache->stats().bytes);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{6}, cache->stats().files);
    CPPUNIT_ASSERT_EQUAL(sum, static_cast<std::uint64_t>(totalBytes(cacheRoot(m_dir->path()) / "r1")));
    CPPUNIT_ASSERT(cache->stats().scanned);
  }

  void testShardDirectoryCreatedOnDemand() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    const std::string id = makeId(40);
    CPPUNIT_ASSERT(!fs::exists(cacheRoot(m_dir->path()) / "r1" / id.substr(0, 2)));
    CPPUNIT_ASSERT(cache->publish(id, Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(10))));
    CPPUNIT_ASSERT(fs::is_directory(cacheRoot(m_dir->path()) / "r1" / id.substr(0, 2)));
  }

  void testConcurrentReadersNeverSeePartialFile() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    const std::string id = makeId(50);
    const Bytes a = patternBytes(200'000, 1);
    const Bytes b = patternBytes(300'000, 2);
    std::atomic<bool> stop{false};
    std::atomic<int> bad{0}, reads{0};
    std::vector<std::thread> readers;
    for (int t = 0; t < 3; ++t) {
      readers.emplace_back([&] {
        while (!stop.load()) {
          const auto hit = cache->lookup(id, Preset::Full, OutputFormat::Jpeg);
          if (!hit) {
            continue;
          }
          const Bytes got = readFile(*hit);
          ++reads;
          if (got != a && got != b) {
            ++bad;
          }
        }
      });
    }
    // Keep publishing until the readers have really read (a reader thread may start late on a loaded host): at least
    // 40 publishes, and at least 30 completed reads, bounded by a generous deadline.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{30};
    for (int i = 0; i < 40 || (reads.load() < 30 && std::chrono::steady_clock::now() < deadline); ++i) {
      CPPUNIT_ASSERT(cache->publish(id, Preset::Full, OutputFormat::Jpeg, view(i % 2 == 0 ? a : b)));
    }
    stop = true;
    for (auto& r : readers) {
      r.join();
    }
    CPPUNIT_ASSERT_EQUAL(0, bad.load());
    CPPUNIT_ASSERT(reads.load() > 0);
  }

  void testConcurrentPublishersSameKeyKeepAccountingExact() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    const std::string id = makeId(60);
    std::vector<std::thread> ts;
    for (unsigned t = 0; t < 4; ++t) {
      ts.emplace_back([&, t] {
        for (int i = 0; i < 10; ++i) {
          cache->publish(id, Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(1000 + 100 * t, t)));
        }
      });
    }
    for (auto& t : ts) {
      t.join();
    }
    const fs::path p = derivPath(m_dir->path(), id, "thumb", "jpg");
    const Bytes got = readFile(p);
    bool matches = false;
    for (unsigned t = 0; t < 4; ++t) {
      matches = matches || got == patternBytes(1000 + 100 * t, t);
    }
    CPPUNIT_ASSERT_MESSAGE("final content is one complete payload", matches);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, cache->stats().files);
    CPPUNIT_ASSERT_EQUAL(static_cast<std::uint64_t>(got.size()), cache->stats().bytes);
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, entryCount(cacheRoot(m_dir->path()) / "tmp"));
  }

  void testConcurrentPublishersDistinctKeys() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    std::atomic<int> failures{0};
    std::vector<std::thread> ts;
    for (unsigned t = 0; t < 8; ++t) {
      ts.emplace_back([&, t] {
        for (unsigned i = 0; i < 10; ++i) {
          if (!cache->publish(makeId(100 + t * 10 + i), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(64, i)))) {
            ++failures;
          }
        }
      });
    }
    for (auto& t : ts) {
      t.join();
    }
    CPPUNIT_ASSERT_EQUAL(0, failures.load());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{80}, cache->stats().files);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{80 * 64}, cache->stats().bytes);
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, entryCount(cacheRoot(m_dir->path()) / "tmp"));
    CPPUNIT_ASSERT_EQUAL(std::size_t{80}, regularFiles(cacheRoot(m_dir->path()) / "r1").size());
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(CachePublishTest);

} // namespace
