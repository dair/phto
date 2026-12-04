#include <config/Config.h>
#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>

#include <cstdint>
#include <string>

#include "TranscodeConfigUtil.h"

// TC-U09: [transcode] and [auth].media_url_ttl_s - defaults, parsing, ranges, boundaries, types, diagnostics.

namespace {

using namespace tcfg_test;

struct RangeCase {
  const char* section;
  const char* key;
  std::int64_t lo;
  std::int64_t hi;
};

class TranscodeConfigParseTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(TranscodeConfigParseTest);
  CPPUNIT_TEST(testAbsentSectionGivesDocumentedDefaults);
  CPPUNIT_TEST(testEmptySectionGivesTheSameDefaults);
  CPPUNIT_TEST(testEveryKeyIsParsed);
  CPPUNIT_TEST(testSpecRangesAreExact);
  CPPUNIT_TEST(testAllRangeBoundaries);
  CPPUNIT_TEST(testOutOfRangeAndOverflowAreRejected);
  CPPUNIT_TEST(testWrongTypesAreRejected);
  CPPUNIT_TEST(testErrorsNameSectionAndKey);
  CPPUNIT_TEST(testMediaUrlTtlDefaultAndZero);
  CPPUNIT_TEST(testMediaUrlTtlBoundariesAndTypes);
  CPPUNIT_TEST(testDisabledSectionNeedsNoCacheDir);
  CPPUNIT_TEST(testLoadDoesNotTouchTheFilesystemForCacheDir);
  CPPUNIT_TEST(testOtherSectionsAreUnaffected);
  CPPUNIT_TEST_SUITE_END();

  Tree* m_tree = nullptr;

public:
  void setUp() override {
    m_tree = new Tree;
  }

  void tearDown() override {
    delete m_tree;
  }

  static void expectDefaults(const config::AppConfig& cfg) {
    const auto& t = cfg.transcode;
    CPPUNIT_ASSERT(!t.enabled);
    CPPUNIT_ASSERT(t.cacheDir.empty());
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{20480}, t.cacheMaxMb);
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{2}, t.maxConcurrent);
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{4}, t.maxWaiting);
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{10000}, t.waitTimeoutMs);
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{30000}, t.jobTimeoutMs);
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{1024}, t.maxMemoryMb);
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{100}, t.maxSourceMegapixels);
    CPPUNIT_ASSERT(t.eagerThumbnails);
  }

  void testAbsentSectionGivesDocumentedDefaults() {
    expectDefaults(m_tree->load());
  }

  void testEmptySectionGivesTheSameDefaults() {
    expectDefaults(m_tree->load("[transcode]\n"));
  }

  void testEveryKeyIsParsed() {
    const auto cfg = m_tree->load(
      "[transcode]\nenabled = true\ncache_dir = \"/var/cache/phto\"\n"
      "cache_max_mb = 512\nmax_concurrent = 3\nmax_waiting = 7\nwait_timeout_ms = 1500\n"
      "job_timeout_ms = 9000\nmax_memory_mb = 256\nmax_source_megapixels = 50\n"
      "eager_thumbnails = false\n"
    );
    const auto& t = cfg.transcode;
    CPPUNIT_ASSERT(t.enabled);
    CPPUNIT_ASSERT_EQUAL(std::string("/var/cache/phto"), t.cacheDir.string());
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{512}, t.cacheMaxMb);
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{3}, t.maxConcurrent);
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{7}, t.maxWaiting);
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{1500}, t.waitTimeoutMs);
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{9000}, t.jobTimeoutMs);
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{256}, t.maxMemoryMb);
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{50}, t.maxSourceMegapixels);
    CPPUNIT_ASSERT(!t.eagerThumbnails);
  }

  void testSpecRangesAreExact() {
    // plan 0023 §10: max_concurrent 1..64, max_waiting 0..256
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{1}, m_tree->load("[transcode]\nmax_concurrent = 1\n").transcode.maxConcurrent);
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{64}, m_tree->load("[transcode]\nmax_concurrent = 64\n").transcode.maxConcurrent);
    CPPUNIT_ASSERT(loadRejects(*m_tree, "[transcode]\nmax_concurrent = 0\n"));
    CPPUNIT_ASSERT(loadRejects(*m_tree, "[transcode]\nmax_concurrent = 65\n"));
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{0}, m_tree->load("[transcode]\nmax_waiting = 0\n").transcode.maxWaiting);
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{256}, m_tree->load("[transcode]\nmax_waiting = 256\n").transcode.maxWaiting);
    CPPUNIT_ASSERT(loadRejects(*m_tree, "[transcode]\nmax_waiting = 257\n"));
    CPPUNIT_ASSERT(loadRejects(*m_tree, "[transcode]\nmax_waiting = -1\n"));
  }

  void testAllRangeBoundaries() {
    const RangeCase cases[] = {
      {"transcode", "cache_max_mb", 1, 16777216},
      {"transcode", "wait_timeout_ms", 1, 600000},
      {"transcode", "job_timeout_ms", 1, 3600000},
      {"transcode", "max_memory_mb", 1, 1048576},
      {"transcode", "max_source_megapixels", 1, 10000}
    };
    for (const auto& c : cases) {
      const auto at = [&](std::int64_t v) {
        return std::string("[") + c.section + "]\n" + c.key + " = " + std::to_string(v) + "\n";
      };
      CPPUNIT_ASSERT_MESSAGE(c.key, !loadRejects(*m_tree, at(c.lo)));
      CPPUNIT_ASSERT_MESSAGE(c.key, !loadRejects(*m_tree, at(c.hi)));
      CPPUNIT_ASSERT_MESSAGE(c.key, loadRejects(*m_tree, at(c.lo - 1)));
      CPPUNIT_ASSERT_MESSAGE(c.key, loadRejects(*m_tree, at(c.hi + 1)));
    }
  }

  void testOutOfRangeAndOverflowAreRejected() {
    for (const char* key :
         {"cache_max_mb",
          "max_concurrent",
          "max_waiting",
          "wait_timeout_ms",
          "job_timeout_ms",
          "max_memory_mb",
          "max_source_megapixels"}) {
      for (const char* bad : {"-1", "4294967296", "4294967297", "9223372036854775807"}) {
        CPPUNIT_ASSERT_MESSAGE(
          std::string(key) + " = " + bad, loadRejects(*m_tree, std::string("[transcode]\n") + key + " = " + bad + "\n")
        );
      }
    }
    CPPUNIT_ASSERT(loadRejects(*m_tree, "[transcode]\nwait_timeout_ms = 0\n"));
    CPPUNIT_ASSERT(loadRejects(*m_tree, "[transcode]\njob_timeout_ms = 0\n"));
    CPPUNIT_ASSERT(loadRejects(*m_tree, "[transcode]\nmax_memory_mb = 0\n"));
    CPPUNIT_ASSERT(loadRejects(*m_tree, "[transcode]\nmax_source_megapixels = 0\n"));
    CPPUNIT_ASSERT(loadRejects(*m_tree, "[transcode]\ncache_max_mb = 0\n"));
  }

  void testWrongTypesAreRejected() {
    for (const char* key :
         {"cache_max_mb",
          "max_concurrent",
          "max_waiting",
          "wait_timeout_ms",
          "job_timeout_ms",
          "max_memory_mb",
          "max_source_megapixels"}) {
      for (const char* bad : {"\"2\"", "2.5", "true", "[2]"}) {
        CPPUNIT_ASSERT_MESSAGE(
          std::string(key) + " = " + bad, loadRejects(*m_tree, std::string("[transcode]\n") + key + " = " + bad + "\n")
        );
      }
    }
    for (const char* key : {"enabled", "eager_thumbnails"}) {
      for (const char* bad : {"\"yes\"", "1", "0", "\"true\""}) {
        CPPUNIT_ASSERT_MESSAGE(
          std::string(key) + " = " + bad, loadRejects(*m_tree, std::string("[transcode]\n") + key + " = " + bad + "\n")
        );
      }
    }
    for (const char* bad : {"5", "true", "[\"a\"]"}) {
      CPPUNIT_ASSERT_MESSAGE(
        std::string("cache_dir = ") + bad, loadRejects(*m_tree, std::string("[transcode]\ncache_dir = ") + bad + "\n")
      );
    }
  }

  void testErrorsNameSectionAndKey() {
    std::string what;
    CPPUNIT_ASSERT(loadRejects(*m_tree, "[transcode]\nmax_concurrent = 99\n", &what));
    CPPUNIT_ASSERT(what.find("transcode") != std::string::npos);
    CPPUNIT_ASSERT(what.find("max_concurrent") != std::string::npos);
    CPPUNIT_ASSERT(what.find("99") != std::string::npos);
    CPPUNIT_ASSERT(loadRejects(*m_tree, "[transcode]\nenabled = \"yes\"\n", &what));
    CPPUNIT_ASSERT(what.find("enabled") != std::string::npos);
    CPPUNIT_ASSERT(loadRejects(*m_tree, "[auth]\nmedia_url_ttl_s = -5\n", &what));
    CPPUNIT_ASSERT(what.find("media_url_ttl_s") != std::string::npos);
  }

  void testMediaUrlTtlDefaultAndZero() {
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{86400}, m_tree->load().auth.mediaUrlTtlSeconds);
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{86400}, m_tree->load("[auth]\n").auth.mediaUrlTtlSeconds);
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{0}, m_tree->load("[auth]\nmedia_url_ttl_s = 0\n").auth.mediaUrlTtlSeconds);
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{3600}, m_tree->load("[auth]\nmedia_url_ttl_s = 3600\n").auth.mediaUrlTtlSeconds);
  }

  void testMediaUrlTtlBoundariesAndTypes() {
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{1}, m_tree->load("[auth]\nmedia_url_ttl_s = 1\n").auth.mediaUrlTtlSeconds);
    CPPUNIT_ASSERT_EQUAL(
      std::uint32_t{31536000}, m_tree->load("[auth]\nmedia_url_ttl_s = 31536000\n").auth.mediaUrlTtlSeconds
    );
    CPPUNIT_ASSERT(loadRejects(*m_tree, "[auth]\nmedia_url_ttl_s = 31536001\n"));
    CPPUNIT_ASSERT(loadRejects(*m_tree, "[auth]\nmedia_url_ttl_s = -1\n"));
    CPPUNIT_ASSERT(loadRejects(*m_tree, "[auth]\nmedia_url_ttl_s = 4294967296\n"));
    CPPUNIT_ASSERT(loadRejects(*m_tree, "[auth]\nmedia_url_ttl_s = \"3600\"\n"));
    CPPUNIT_ASSERT(loadRejects(*m_tree, "[auth]\nmedia_url_ttl_s = 1.5\n"));
    CPPUNIT_ASSERT(loadRejects(*m_tree, "[auth]\nmedia_url_ttl_s = true\n"));
  }

  void testDisabledSectionNeedsNoCacheDir() {
    CPPUNIT_ASSERT(!startupRejects(*m_tree, ""));
    CPPUNIT_ASSERT(!startupRejects(*m_tree, "[transcode]\nenabled = false\n"));
    CPPUNIT_ASSERT(!startupRejects(
      *m_tree,
      "[transcode]\nenabled = false\nmax_concurrent = 64\nmax_waiting = 256\n",
      2
    )); // the thread budget is irrelevant while disabled
    CPPUNIT_ASSERT(!startupRejects(*m_tree, "[transcode]\nenabled = false\ncache_dir = \"/does/not/exist\"\n"));
    CPPUNIT_ASSERT(!startupRejects(*m_tree, "[transcode]\ncache_dir = \"/does/not/exist\"\n")); // enabled defaults off
  }

  void testLoadDoesNotTouchTheFilesystemForCacheDir() {
    // Offline tools (imagestore, imageradmin) only call loadConfig: a cache_dir they cannot see is not their problem.
    const auto cfg = m_tree->load("[transcode]\nenabled = true\ncache_dir = \"/nonexistent/owned/by/someone/else\"\n");
    CPPUNIT_ASSERT(cfg.transcode.enabled);
    CPPUNIT_ASSERT_EQUAL(std::string("/nonexistent/owned/by/someone/else"), cfg.transcode.cacheDir.string());
  }

  void testOtherSectionsAreUnaffected() {
    const auto cfg = m_tree->load(
      "[server]\nport = 9000\nthreads = 12\n[auth]\ntoken_ttl_seconds = 100\n"
      "[transcode]\nmax_waiting = 1\n"
    );
    CPPUNIT_ASSERT_EQUAL(std::uint16_t{9000}, cfg.server.port);
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{12}, cfg.server.threads);
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{100}, cfg.auth.tokenTtlSeconds);
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{1}, cfg.transcode.maxWaiting);
    CPPUNIT_ASSERT_EQUAL(std::size_t{2}, cfg.targets.size());
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(TranscodeConfigParseTest);

} // namespace
