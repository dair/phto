#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <unistd.h>

#include <cerrno>
#include <string>

#include "CacheCommon.h"

// TC-U06: failed write / sync / rename returns false, removes the temp file and counts the failure; directory
// permission faults stand in for a full or read-only disk (permission faults are skipped as root).

namespace {

using namespace svc_test;

class CacheFaultTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(CacheFaultTest);
  CPPUNIT_TEST(testWriteErrorNoSpace);
  CPPUNIT_TEST(testPartialWriteThenError);
  CPPUNIT_TEST(testSyncError);
  CPPUNIT_TEST(testRenameError);
  CPPUNIT_TEST(testFailedOverwriteKeepsOldFile);
  CPPUNIT_TEST(testFailureDoesNotPoisonLaterPublish);
  CPPUNIT_TEST(testFailuresAreCounted);
  CPPUNIT_TEST(testReadOnlyShardDirectory);
  CPPUNIT_TEST(testReadOnlyTmpDirectory);
  CPPUNIT_TEST(testReadOnlyRevisionDirectory);
  CPPUNIT_TEST(testPermissionFaultThenRecovery);
  CPPUNIT_TEST_SUITE_END();

  ScopedDir* m_dir = nullptr;

  fs::path tmpDir() const {
    return cacheRoot(m_dir->path()) / "tmp";
  }

  void expectFailedPublishLeavesNothing(DerivativeCache& cache, const std::string& id) {
    const Bytes data = patternBytes(2048, 5);
    CPPUNIT_ASSERT(!cache.publish(id, Preset::Thumb, OutputFormat::Jpeg, view(data)));
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, entryCount(tmpDir()));
    CPPUNIT_ASSERT(!existsNoFollow(derivPath(m_dir->path(), id, "thumb", "jpg")));
    CPPUNIT_ASSERT(!cache.lookup(id, Preset::Thumb, OutputFormat::Jpeg).has_value());
  }

  /// An id that lands in the same shard directory as `id`.
  static std::string sameShard(const std::string& id) {
    std::string other = id;
    other[63] = other[63] == '0' ? '1' : '0';
    return other;
  }

public:
  void setUp() override {
    m_dir = new ScopedDir;
  }

  void tearDown() override {
    delete m_dir;
  }

  void testWriteErrorNoSpace() {
    auto o = cacheOptions(m_dir->path());
    o.write = [](int, const void*, size_t) {
      errno = ENOSPC;
      return ssize_t{-1};
    };
    auto cache = openCache(o);
    expectFailedPublishLeavesNothing(*cache, makeId(1));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, cache->stats().writeFailures);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, cache->stats().bytes);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, cache->stats().files);
  }

  void testPartialWriteThenError() {
    auto o = cacheOptions(m_dir->path());
    int calls = 0;
    o.write = [&calls](int fd, const void* d, size_t n) -> ssize_t {
      if (++calls == 1) {
        return ::write(fd, d, n / 2); // some bytes reach the temp file ...
      }
      errno = ENOSPC; // ... then the disk is full
      return -1;
    };
    auto cache = openCache(o);
    expectFailedPublishLeavesNothing(*cache, makeId(2));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, cache->stats().writeFailures);
  }

  void testSyncError() {
    auto o = cacheOptions(m_dir->path());
    o.sync = [](int) {
      errno = EIO;
      return -1;
    };
    auto cache = openCache(o);
    expectFailedPublishLeavesNothing(*cache, makeId(3));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, cache->stats().writeFailures);
  }

  void testRenameError() {
    auto o = cacheOptions(m_dir->path());
    o.rename = [](const char*, const char*) {
      errno = EXDEV;
      return -1;
    };
    auto cache = openCache(o);
    expectFailedPublishLeavesNothing(*cache, makeId(4));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, cache->stats().writeFailures);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, cache->stats().files);
  }

  void testFailedOverwriteKeepsOldFile() {
    auto o = cacheOptions(m_dir->path());
    bool failRename = false;
    o.rename = [&failRename](const char* f, const char* t) {
      if (failRename) {
        errno = EACCES;
        return -1;
      }
      return ::rename(f, t);
    };
    auto cache = openCache(o);
    const std::string id = makeId(5);
    const Bytes good = patternBytes(300, 1);
    CPPUNIT_ASSERT(cache->publish(id, Preset::Thumb, OutputFormat::Jpeg, view(good)));
    failRename = true;
    CPPUNIT_ASSERT(!cache->publish(id, Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(900, 2))));
    CPPUNIT_ASSERT(readFile(derivPath(m_dir->path(), id, "thumb", "jpg")) == good);
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, entryCount(tmpDir()));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{300}, cache->stats().bytes);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, cache->stats().files);
  }

  void testFailureDoesNotPoisonLaterPublish() {
    auto o = cacheOptions(m_dir->path());
    bool fail = true;
    o.sync = [&fail](int fd) {
      if (fail) {
        errno = EIO;
        return -1;
      }
      return ::fdatasync(fd);
    };
    auto cache = openCache(o);
    const std::string id = makeId(6);
    CPPUNIT_ASSERT(!cache->publish(id, Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(100))));
    fail = false;
    CPPUNIT_ASSERT(cache->publish(id, Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(100))));
    CPPUNIT_ASSERT(cache->lookup(id, Preset::Thumb, OutputFormat::Jpeg).has_value());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, cache->stats().writeFailures);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{100}, cache->stats().bytes);
  }

  void testFailuresAreCounted() {
    auto o = cacheOptions(m_dir->path());
    int mode = 0;
    o.write = [&mode](int fd, const void* d, size_t n) -> ssize_t {
      if (mode == 1) {
        errno = ENOSPC;
        return -1;
      }
      return ::write(fd, d, n);
    };
    o.sync = [&mode](int fd) {
      if (mode == 2) {
        errno = EIO;
        return -1;
      }
      return ::fdatasync(fd);
    };
    o.rename = [&mode](const char* f, const char* t) {
      if (mode == 3) {
        errno = EACCES;
        return -1;
      }
      return ::rename(f, t);
    };
    auto cache = openCache(o);
    for (mode = 1; mode <= 3; ++mode) {
      CPPUNIT_ASSERT(!cache->publish(makeId(7), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(10))));
    }
    mode = 0;
    CPPUNIT_ASSERT(cache->publish(makeId(7), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(10))));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{3}, cache->stats().writeFailures);
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, entryCount(tmpDir()));
  }

  void testReadOnlyShardDirectory() {
    if (runningAsRoot()) {
      return; // mode bits do not bind root
    }
    auto cache = openCache(cacheOptions(m_dir->path()));
    const std::string id = makeId(8);
    CPPUNIT_ASSERT(cache->publish(id, Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(10))));
    const fs::path shard = cacheRoot(m_dir->path()) / "r1" / id.substr(0, 2);
    fs::permissions(shard, fs::perms::owner_read | fs::perms::owner_exec);
    expectFailedPublishLeavesNothing(*cache, sameShard(id));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, cache->stats().writeFailures);
    CPPUNIT_ASSERT(cache->lookup(id, Preset::Thumb, OutputFormat::Jpeg).has_value()); // the old file still serves
  }

  void testReadOnlyTmpDirectory() {
    if (runningAsRoot()) {
      return;
    }
    auto cache = openCache(cacheOptions(m_dir->path()));
    fs::permissions(tmpDir(), fs::perms::owner_read | fs::perms::owner_exec);
    expectFailedPublishLeavesNothing(*cache, makeId(9));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, cache->stats().writeFailures);
    fs::permissions(tmpDir(), fs::perms::none); // "no space to create the temp file at all"
    CPPUNIT_ASSERT(!cache->publish(makeId(10), Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(10))));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{2}, cache->stats().writeFailures);
  }

  void testReadOnlyRevisionDirectory() {
    if (runningAsRoot()) {
      return;
    }
    auto cache = openCache(cacheOptions(m_dir->path()));
    fs::permissions(cacheRoot(m_dir->path()) / "r1", fs::perms::owner_read | fs::perms::owner_exec);
    expectFailedPublishLeavesNothing(*cache, makeId(11)); // the shard directory cannot be created
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, cache->stats().writeFailures);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, cache->stats().files);
  }

  void testPermissionFaultThenRecovery() {
    if (runningAsRoot()) {
      return;
    }
    auto cache = openCache(cacheOptions(m_dir->path()));
    fs::permissions(tmpDir(), fs::perms::owner_read | fs::perms::owner_exec);
    const std::string id = makeId(12);
    CPPUNIT_ASSERT(!cache->publish(id, Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(77))));
    fs::permissions(tmpDir(), fs::perms::owner_all);
    CPPUNIT_ASSERT(cache->publish(id, Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(77))));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{77}, cache->stats().bytes);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, cache->stats().writeFailures);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(CacheFaultTest);

} // namespace
