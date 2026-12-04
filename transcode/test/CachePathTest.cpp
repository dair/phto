#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>

#include <functional>
#include <set>
#include <string>

#include "CacheCommon.h"

// TC-U06: cache key, revision and the six paths (plan 0023 §7.2); id validation (binding decision 1).

namespace {

using namespace svc_test;
using transcode::CodecErrorCode;
using transcode::CodecException;

class CachePathTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(CachePathTest);
  CPPUNIT_TEST(testValidIdAccepts64LowerHex);
  CPPUNIT_TEST(testValidIdRejectsMalformed);
  CPPUNIT_TEST(testPresetNames);
  CPPUNIT_TEST(testRevisionIsR1);
  CPPUNIT_TEST(testPathLayout);
  CPPUNIT_TEST(testSixKeysGiveSixDistinctPaths);
  CPPUNIT_TEST(testConstructorCreatesTree);
  CPPUNIT_TEST(testInvalidIdIsInvalidArgumentEverywhere);
  CPPUNIT_TEST(testTraversalIdNeverReachesFilesystem);
  CPPUNIT_TEST(testLookupMissOnEmptyCache);
  CPPUNIT_TEST(testLookupIsPerKey);
  CPPUNIT_TEST_SUITE_END();

  ScopedDir* m_dir = nullptr;

  static void expectInvalid(const std::function<void()>& fn, const char* what) {
    try {
      fn();
    } catch (const CodecException& e) {
      CPPUNIT_ASSERT_MESSAGE(what, e.code() == CodecErrorCode::InvalidArgument);
      return;
    }
    CPPUNIT_FAIL(std::string("no CodecException for ") + what);
  }

public:
  void setUp() override {
    m_dir = new ScopedDir;
  }

  void tearDown() override {
    delete m_dir;
  }

  void testValidIdAccepts64LowerHex() {
    CPPUNIT_ASSERT(DerivativeCache::validId(std::string(64, '0')));
    CPPUNIT_ASSERT(DerivativeCache::validId(std::string(64, 'f')));
    CPPUNIT_ASSERT(DerivativeCache::validId("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"));
    CPPUNIT_ASSERT(DerivativeCache::validId(makeId(7)));
  }

  void testValidIdRejectsMalformed() {
    const std::string good = makeId(1);
    CPPUNIT_ASSERT(!DerivativeCache::validId(""));
    CPPUNIT_ASSERT(!DerivativeCache::validId(good.substr(0, 63)));
    CPPUNIT_ASSERT(!DerivativeCache::validId(good + "0"));
    CPPUNIT_ASSERT(!DerivativeCache::validId(std::string(64, 'A')));
    std::string upper = good;
    upper[10] = 'F';
    CPPUNIT_ASSERT(!DerivativeCache::validId(upper));
    std::string nonHex = good;
    nonHex[63] = 'g';
    CPPUNIT_ASSERT(!DerivativeCache::validId(nonHex));
    std::string slash = good;
    slash[5] = '/';
    CPPUNIT_ASSERT(!DerivativeCache::validId(slash));
    std::string nul = good;
    nul[20] = '\0';
    CPPUNIT_ASSERT(!DerivativeCache::validId(nul));
    CPPUNIT_ASSERT(!DerivativeCache::validId(" " + good.substr(1)));
    CPPUNIT_ASSERT(!DerivativeCache::validId(good.substr(0, 63) + "\n"));
    CPPUNIT_ASSERT(!DerivativeCache::validId("../../" + good.substr(6)));
    CPPUNIT_ASSERT(!DerivativeCache::validId(std::string(63, 'a') + "\xc3"));
  }

  void testPresetNames() {
    CPPUNIT_ASSERT_EQUAL(std::string("thumb"), std::string(DerivativeCache::presetName(Preset::Thumb)));
    CPPUNIT_ASSERT_EQUAL(std::string("preview"), std::string(DerivativeCache::presetName(Preset::Preview)));
    CPPUNIT_ASSERT_EQUAL(std::string("full"), std::string(DerivativeCache::presetName(Preset::Full)));
  }

  void testRevisionIsR1() {
    CPPUNIT_ASSERT_EQUAL(std::string("r1"), std::string(DerivativeCache::PIPELINE_REVISION));
  }

  void testPathLayout() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    const std::string id = makeId(3);
    CPPUNIT_ASSERT_EQUAL(
      derivPath(m_dir->path(), id, "thumb", "jpg").string(),
      cache->pathFor(id, Preset::Thumb, OutputFormat::Jpeg).string()
    );
    CPPUNIT_ASSERT_EQUAL(
      derivPath(m_dir->path(), id, "preview", "png").string(),
      cache->pathFor(id, Preset::Preview, OutputFormat::Png).string()
    );
    CPPUNIT_ASSERT_EQUAL(
      derivPath(m_dir->path(), id, "full", "jpg").string(),
      cache->pathFor(id, Preset::Full, OutputFormat::Jpeg).string()
    );
  }

  void testSixKeysGiveSixDistinctPaths() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    std::set<std::string> paths;
    for (auto p : {Preset::Thumb, Preset::Preview, Preset::Full}) {
      for (auto f : {OutputFormat::Jpeg, OutputFormat::Png}) {
        paths.insert(cache->pathFor(makeId(4), p, f).string());
      }
    }
    CPPUNIT_ASSERT_EQUAL(std::size_t{6}, paths.size());
    paths.insert(cache->pathFor(makeId(5), Preset::Thumb, OutputFormat::Jpeg).string());
    CPPUNIT_ASSERT_EQUAL(std::size_t{7}, paths.size());
  }

  void testConstructorCreatesTree() {
    CPPUNIT_ASSERT(!fs::exists(cacheRoot(m_dir->path())));
    auto cache = openCache(cacheOptions(m_dir->path()));
    CPPUNIT_ASSERT(fs::is_directory(cacheRoot(m_dir->path())));
    CPPUNIT_ASSERT(fs::is_directory(cacheRoot(m_dir->path()) / "r1"));
    CPPUNIT_ASSERT(fs::is_directory(cacheRoot(m_dir->path()) / "tmp"));
  }

  void testInvalidIdIsInvalidArgumentEverywhere() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    const Bytes data = patternBytes(10);
    for (const std::string& bad : {std::string("short"), std::string(64, 'Z'), std::string(65, 'a')}) {
      expectInvalid([&] { cache->pathFor(bad, Preset::Thumb, OutputFormat::Jpeg); }, "pathFor");
      expectInvalid([&] { cache->lookup(bad, Preset::Thumb, OutputFormat::Jpeg); }, "lookup");
      expectInvalid([&] { cache->publish(bad, Preset::Thumb, OutputFormat::Jpeg, view(data)); }, "publish");
    }
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, regularFiles(cacheRoot(m_dir->path())).size());
  }

  void testTraversalIdNeverReachesFilesystem() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    writeFile(m_dir->path() / "victim.thumb.jpg", patternBytes(5));
    const std::string evil = "../../victim";
    try {
      cache->publish(evil, Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(9)));
    } catch (const CodecException&) {}
    try {
      cache->purge(evil);
    } catch (const CodecException&) {}
    CPPUNIT_ASSERT_EQUAL(std::size_t{1}, regularFiles(m_dir->path()).size()); // only the victim, nothing created
    CPPUNIT_ASSERT(fs::exists(m_dir->path() / "victim.thumb.jpg"));
    CPPUNIT_ASSERT_EQUAL(std::uintmax_t{5}, sizeOf(m_dir->path() / "victim.thumb.jpg"));
  }

  void testLookupMissOnEmptyCache() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    CPPUNIT_ASSERT(!cache->lookup(makeId(1), Preset::Thumb, OutputFormat::Jpeg).has_value());
  }

  void testLookupIsPerKey() {
    auto cache = openCache(cacheOptions(m_dir->path()));
    const std::string id = makeId(2);
    CPPUNIT_ASSERT(cache->publish(id, Preset::Thumb, OutputFormat::Jpeg, view(patternBytes(40))));
    CPPUNIT_ASSERT(cache->lookup(id, Preset::Thumb, OutputFormat::Jpeg).has_value());
    CPPUNIT_ASSERT(!cache->lookup(id, Preset::Thumb, OutputFormat::Png).has_value());
    CPPUNIT_ASSERT(!cache->lookup(id, Preset::Preview, OutputFormat::Jpeg).has_value());
    CPPUNIT_ASSERT(!cache->lookup(id, Preset::Full, OutputFormat::Jpeg).has_value());
    CPPUNIT_ASSERT(!cache->lookup(makeId(3), Preset::Thumb, OutputFormat::Jpeg).has_value());
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(CachePathTest);

} // namespace
