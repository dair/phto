#include <config/Config.h>
#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <sys/stat.h>
#include <unistd.h>

#include <fstream>
#include <string>

#include "TranscodeConfigUtil.h"

// TC-U09: validateTranscode - writable cache_dir outside every target root (canonical, both directions) and the
// worker-thread budget with the effective [server].threads.

namespace {

using namespace tcfg_test;

class TranscodeConfigValidateTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(TranscodeConfigValidateTest);
  CPPUNIT_TEST(testValidCacheDirIsAccepted);
  CPPUNIT_TEST(testMissingCacheDirIsRejected);
  CPPUNIT_TEST(testEmptyCacheDirIsRejected);
  CPPUNIT_TEST(testCacheDirThatIsAFileIsRejected);
  CPPUNIT_TEST(testUnwritableCacheDirIsRejected);
  CPPUNIT_TEST(testCacheDirInsideATargetRootIsRejected);
  CPPUNIT_TEST(testCacheDirEqualToATargetRootIsRejected);
  CPPUNIT_TEST(testCacheDirContainingATargetRootIsRejected);
  CPPUNIT_TEST(testEveryTargetIsChecked);
  CPPUNIT_TEST(testSymlinkAliasIntoATargetIsRejected);
  CPPUNIT_TEST(testSymlinkedTargetRootIsComparedByItsRealPath);
  CPPUNIT_TEST(testSymlinkToAnOutsideDirectoryIsAccepted);
  CPPUNIT_TEST(testDotDotPathsAreNormalised);
  CPPUNIT_TEST(testNamePrefixOfARootIsNotInsideIt);
  CPPUNIT_TEST(testErrorsAreUsefulAndNameTheOffender);
  CPPUNIT_TEST(testThreadBudgetIsStrict);
  CPPUNIT_TEST(testThreadBudgetAtTheLimits);
  CPPUNIT_TEST(testThreadsZeroMeansHardwareConcurrency);
  CPPUNIT_TEST(testExplicitThreadsIgnoreTheHardwareCount);
  CPPUNIT_TEST_SUITE_END();

  Tree* m_tree = nullptr;

public:
  void setUp() override {
    m_tree = new Tree;
  }

  void tearDown() override {
    delete m_tree;
  }

  bool rejects(const fs::path& cacheDir, unsigned threads = 64, std::string* what = nullptr) {
    return validateRejects(m_tree->enabled(cacheDir, threads), 64, what);
  }

  void testValidCacheDirIsAccepted() {
    CPPUNIT_ASSERT(!rejects(m_tree->cache()));
  }

  void testMissingCacheDirIsRejected() {
    CPPUNIT_ASSERT(rejects(m_tree->base() / "no-such-dir"));
  }

  void testEmptyCacheDirIsRejected() {
    auto cfg = m_tree->load("[transcode]\nenabled = true\n");
    CPPUNIT_ASSERT(validateRejects(cfg));
  }

  void testCacheDirThatIsAFileIsRejected() {
    std::ofstream(m_tree->base() / "a-file") << "x";
    CPPUNIT_ASSERT(rejects(m_tree->base() / "a-file"));
  }

  void testUnwritableCacheDirIsRejected() {
    if (geteuid() == 0) {
      return; // mode bits do not bind root
    }
    fs::permissions(m_tree->cache(), fs::perms::owner_read | fs::perms::owner_exec);
    CPPUNIT_ASSERT(rejects(m_tree->cache()));
    fs::permissions(m_tree->cache(), fs::perms::owner_all);
    CPPUNIT_ASSERT(!rejects(m_tree->cache()));
  }

  void testCacheDirInsideATargetRootIsRejected() {
    fs::create_directories(m_tree->root1() / "sub" / "deeper");
    CPPUNIT_ASSERT(rejects(m_tree->root1() / "sub"));
    CPPUNIT_ASSERT(rejects(m_tree->root1() / "sub" / "deeper"));
  }

  void testCacheDirEqualToATargetRootIsRejected() {
    CPPUNIT_ASSERT(rejects(m_tree->root1()));
    CPPUNIT_ASSERT(rejects(m_tree->root2()));
  }

  void testCacheDirContainingATargetRootIsRejected() {
    CPPUNIT_ASSERT(rejects(m_tree->base())); // the parent of both roots
  }

  void testEveryTargetIsChecked() {
    fs::create_directories(m_tree->root2() / "cache");
    CPPUNIT_ASSERT(rejects(m_tree->root2() / "cache")); // inside the second root, not only the first
  }

  void testSymlinkAliasIntoATargetIsRejected() {
    fs::create_directories(m_tree->root1() / "real");
    fs::create_directory_symlink(m_tree->root1() / "real", m_tree->base() / "alias");
    CPPUNIT_ASSERT(rejects(m_tree->base() / "alias")); // textually outside, canonically inside
    fs::create_directory_symlink(m_tree->root2(), m_tree->base() / "alias-to-root");
    CPPUNIT_ASSERT(rejects(m_tree->base() / "alias-to-root"));
  }

  void testSymlinkedTargetRootIsComparedByItsRealPath() {
    // The root is configured through a symlink; the cache lies in the real directory it points to.
    fs::create_directories(m_tree->base() / "real-root" / "cache");
    const fs::path link = m_tree->base() / "link-root";
    fs::create_directory_symlink(m_tree->base() / "real-root", link);
    const std::string toml = "[[targets]]\nroot = \"" + link.string() + "\"\ndatabase = \"" +
                             (m_tree->base() / "c.db").string() +
                             "\"\n[server]\nthreads = 64\n[transcode]\nenabled = true\n"
                             "cache_dir = \"" +
                             (m_tree->base() / "real-root" / "cache").string() + "\"\n";
    std::ofstream(m_tree->base() / "c.toml") << toml;
    const auto cfg = config::loadConfig(m_tree->base() / "c.toml");
    CPPUNIT_ASSERT(validateRejects(cfg));
  }

  void testSymlinkToAnOutsideDirectoryIsAccepted() {
    fs::create_directory_symlink(m_tree->cache(), m_tree->base() / "cache-link");
    CPPUNIT_ASSERT(!rejects(m_tree->base() / "cache-link"));
  }

  void testDotDotPathsAreNormalised() {
    fs::create_directories(m_tree->root1() / "sub");
    CPPUNIT_ASSERT(!rejects(m_tree->root1() / ".." / "cache"));        // leaves the root again: fine
    CPPUNIT_ASSERT(rejects(m_tree->cache() / ".." / "root1" / "sub")); // looks outside, is inside
    CPPUNIT_ASSERT(rejects(m_tree->cache() / ".." / "root2"));
  }

  void testNamePrefixOfARootIsNotInsideIt() {
    fs::create_directories(m_tree->base() / "root1-cache");
    fs::create_directories(m_tree->base() / "root10");
    CPPUNIT_ASSERT(!rejects(m_tree->base() / "root1-cache"));
    CPPUNIT_ASSERT(!rejects(m_tree->base() / "root10"));
  }

  void testErrorsAreUsefulAndNameTheOffender() {
    std::string what;
    CPPUNIT_ASSERT(rejects(m_tree->base() / "no-such-dir", 64, &what));
    CPPUNIT_ASSERT(what.find("transcode") != std::string::npos);
    CPPUNIT_ASSERT(what.find("cache_dir") != std::string::npos);
    CPPUNIT_ASSERT(what.find("no-such-dir") != std::string::npos);
    fs::create_directories(m_tree->root1() / "sub");
    CPPUNIT_ASSERT(rejects(m_tree->root1() / "sub", 64, &what));
    CPPUNIT_ASSERT(what.find("cache_dir") != std::string::npos);
    CPPUNIT_ASSERT(what.find("root1") != std::string::npos);
    CPPUNIT_ASSERT(rejects(m_tree->cache(), 4, &what)); // 2 + 4 >= 4
    CPPUNIT_ASSERT(what.find("threads") != std::string::npos);
  }

  void testThreadBudgetIsStrict() {
    // defaults: max_concurrent 2 + max_waiting 4 = 6 must be < threads
    CPPUNIT_ASSERT(rejects(m_tree->cache(), 5));
    CPPUNIT_ASSERT(rejects(m_tree->cache(), 6));
    CPPUNIT_ASSERT(!rejects(m_tree->cache(), 7));
    CPPUNIT_ASSERT(!rejects(m_tree->cache(), 100));
  }

  void testThreadBudgetAtTheLimits() {
    const auto cfgFor = [&](unsigned threads, const std::string& limits) {
      return m_tree->load(
        "[server]\nthreads = " + std::to_string(threads) +
        "\n[transcode]\nenabled = true\n"
        "cache_dir = \"" +
        m_tree->cache().string() + "\"\n" + limits
      );
    };
    CPPUNIT_ASSERT(!validateRejects(cfgFor(2, "max_concurrent = 1\nmax_waiting = 0\n")));
    CPPUNIT_ASSERT(validateRejects(cfgFor(1, "max_concurrent = 1\nmax_waiting = 0\n")));
    CPPUNIT_ASSERT(validateRejects(cfgFor(320, "max_concurrent = 64\nmax_waiting = 256\n")));
    CPPUNIT_ASSERT(!validateRejects(cfgFor(321, "max_concurrent = 64\nmax_waiting = 256\n")));
  }

  void testThreadsZeroMeansHardwareConcurrency() {
    const auto cfg = m_tree->load("[transcode]\nenabled = true\ncache_dir = \"" + m_tree->cache().string() + "\"\n");
    CPPUNIT_ASSERT_EQUAL(std::uint32_t{0}, cfg.server.threads);
    CPPUNIT_ASSERT(validateRejects(cfg, 6)); // effective workers 6: 6 >= 6
    CPPUNIT_ASSERT(validateRejects(cfg, 2));
    CPPUNIT_ASSERT(!validateRejects(cfg, 7)); // effective workers 7
    CPPUNIT_ASSERT(!validateRejects(cfg, 64));
  }

  void testExplicitThreadsIgnoreTheHardwareCount() {
    const auto cfg = m_tree->enabled(m_tree->cache(), 16);
    CPPUNIT_ASSERT(!validateRejects(cfg, 1)); // a 1-core host does not matter when threads = 16 is configured
    const auto small = m_tree->enabled(m_tree->cache(), 6);
    CPPUNIT_ASSERT(validateRejects(small, 128)); // nor does a 128-core host rescue threads = 6
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(TranscodeConfigValidateTest);

} // namespace
