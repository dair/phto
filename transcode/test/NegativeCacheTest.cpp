#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <transcode/NegativeCache.h>

#include <string>
#include <thread>
#include <vector>

#include "SvcUtil.h"

// TC-U08: negative cache - remembered Failed/TooLarge, expiry with an injected clock, key isolation, bounded LRU.

namespace {

using namespace svc_test;
using std::chrono::minutes;
using std::chrono::seconds;
using transcode::DerivativeKey;
using transcode::NegativeCache;
using transcode::OutputFormat;
using transcode::Preset;
using transcode::TranscodeStatus;

DerivativeKey key(unsigned n, Preset p = Preset::Thumb, OutputFormat f = OutputFormat::Jpeg) {
  return {makeId(n), p, f};
}

class NegativeCacheTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(NegativeCacheTest);
  CPPUNIT_TEST(testRemembersFailedWithMessage);
  CPPUNIT_TEST(testRemembersTooLarge);
  CPPUNIT_TEST(testUnknownKeyIsAMiss);
  CPPUNIT_TEST(testEntryLivesForTheTtl);
  CPPUNIT_TEST(testExpiredEntryIsGoneAndForgotten);
  CPPUNIT_TEST(testLookupDoesNotExtendTheExpiry);
  CPPUNIT_TEST(testPutRenewsTheExpiry);
  CPPUNIT_TEST(testPutReplacesStatusAndMessage);
  CPPUNIT_TEST(testKeysAreIsolated);
  CPPUNIT_TEST(testCapacityIsBoundedLeastRecentlyUsed);
  CPPUNIT_TEST(testLookupRefreshesRecency);
  CPPUNIT_TEST(testDefaultCapacityOf4096);
  CPPUNIT_TEST(testEraseIdRemovesAllKeysOfTheId);
  CPPUNIT_TEST(testEraseIdIsIdempotent);
  CPPUNIT_TEST(testConcurrentUseKeepsTheBound);
  CPPUNIT_TEST_SUITE_END();

  FakeClock* m_clock = nullptr;

  NegativeCache make(std::size_t capacity = 4096) {
    return NegativeCache{capacity, minutes{10}, m_clock->fn()};
  }

public:
  void setUp() override {
    m_clock = new FakeClock;
  }

  void tearDown() override {
    delete m_clock;
  }

  void testRemembersFailedWithMessage() {
    auto nc = make();
    nc.put(key(1), TranscodeStatus::Failed, "corrupt jpeg");
    const auto e = nc.get(key(1));
    CPPUNIT_ASSERT(e.has_value());
    CPPUNIT_ASSERT(e->status == TranscodeStatus::Failed);
    CPPUNIT_ASSERT_EQUAL(std::string("corrupt jpeg"), e->message);
  }

  void testRemembersTooLarge() {
    auto nc = make();
    nc.put(key(2), TranscodeStatus::TooLarge, "over the pixel cap");
    const auto e = nc.get(key(2));
    CPPUNIT_ASSERT(e.has_value() && e->status == TranscodeStatus::TooLarge);
  }

  void testUnknownKeyIsAMiss() {
    auto nc = make();
    CPPUNIT_ASSERT(!nc.get(key(3)).has_value());
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, nc.size());
  }

  void testEntryLivesForTheTtl() {
    auto nc = make();
    nc.put(key(4), TranscodeStatus::Failed, "x");
    m_clock->advance(minutes{9} + seconds{59});
    CPPUNIT_ASSERT(nc.get(key(4)).has_value());
  }

  void testExpiredEntryIsGoneAndForgotten() {
    auto nc = make();
    nc.put(key(5), TranscodeStatus::Failed, "x");
    m_clock->advance(minutes{10} + seconds{1});
    CPPUNIT_ASSERT(!nc.get(key(5)).has_value());
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, nc.size());
  }

  void testLookupDoesNotExtendTheExpiry() {
    auto nc = make();
    nc.put(key(6), TranscodeStatus::Failed, "x");
    for (int i = 0; i < 9; ++i) {
      m_clock->advance(minutes{1});
      CPPUNIT_ASSERT(nc.get(key(6)).has_value());
    }
    m_clock->advance(minutes{1} + seconds{1}); // 10 min 1 s after the insert
    CPPUNIT_ASSERT(!nc.get(key(6)).has_value());
  }

  void testPutRenewsTheExpiry() {
    auto nc = make();
    nc.put(key(7), TranscodeStatus::Failed, "x");
    m_clock->advance(minutes{8});
    nc.put(key(7), TranscodeStatus::Failed, "again");
    m_clock->advance(minutes{8}); // 16 min after the first insert, 8 after the second
    CPPUNIT_ASSERT(nc.get(key(7)).has_value());
    CPPUNIT_ASSERT_EQUAL(std::size_t{1}, nc.size());
  }

  void testPutReplacesStatusAndMessage() {
    auto nc = make();
    nc.put(key(8), TranscodeStatus::Failed, "first");
    nc.put(key(8), TranscodeStatus::TooLarge, "second");
    const auto e = nc.get(key(8));
    CPPUNIT_ASSERT(e && e->status == TranscodeStatus::TooLarge && e->message == "second");
  }

  void testKeysAreIsolated() {
    auto nc = make();
    nc.put(key(9, Preset::Thumb, OutputFormat::Jpeg), TranscodeStatus::Failed, "x");
    CPPUNIT_ASSERT(!nc.get(key(9, Preset::Preview, OutputFormat::Jpeg)));
    CPPUNIT_ASSERT(!nc.get(key(9, Preset::Full, OutputFormat::Jpeg)));
    CPPUNIT_ASSERT(!nc.get(key(9, Preset::Thumb, OutputFormat::Png)));
    CPPUNIT_ASSERT(!nc.get(key(10, Preset::Thumb, OutputFormat::Jpeg)));
    CPPUNIT_ASSERT(nc.get(key(9, Preset::Thumb, OutputFormat::Jpeg)));
  }

  void testCapacityIsBoundedLeastRecentlyUsed() {
    auto nc = make(3);
    for (unsigned i = 1; i <= 4; ++i) {
      nc.put(key(i), TranscodeStatus::Failed, "x");
    }
    CPPUNIT_ASSERT_EQUAL(std::size_t{3}, nc.size());
    CPPUNIT_ASSERT(!nc.get(key(1)));
    CPPUNIT_ASSERT(nc.get(key(2)) && nc.get(key(3)) && nc.get(key(4)));
  }

  void testLookupRefreshesRecency() {
    auto nc = make(3);
    nc.put(key(1), TranscodeStatus::Failed, "x");
    nc.put(key(2), TranscodeStatus::Failed, "x");
    nc.put(key(3), TranscodeStatus::Failed, "x");
    CPPUNIT_ASSERT(nc.get(key(1))); // 1 is now the most recent, 2 the least
    nc.put(key(4), TranscodeStatus::Failed, "x");
    CPPUNIT_ASSERT(nc.get(key(1)));
    CPPUNIT_ASSERT(!nc.get(key(2)));
    CPPUNIT_ASSERT(nc.get(key(3)) && nc.get(key(4)));
  }

  void testDefaultCapacityOf4096() {
    NegativeCache nc{4096, minutes{10}, m_clock->fn()};
    for (unsigned i = 0; i < 5000; ++i) {
      nc.put(key(i), TranscodeStatus::Failed, "x");
    }
    CPPUNIT_ASSERT_EQUAL(std::size_t{4096}, nc.size());
    CPPUNIT_ASSERT(!nc.get(key(0)));
    CPPUNIT_ASSERT(!nc.get(key(903)));
    CPPUNIT_ASSERT(nc.get(key(904)));
    CPPUNIT_ASSERT(nc.get(key(4999)));
  }

  void testEraseIdRemovesAllKeysOfTheId() {
    auto nc = make();
    for (auto p : {Preset::Thumb, Preset::Preview, Preset::Full}) {
      for (auto f : {OutputFormat::Jpeg, OutputFormat::Png}) {
        nc.put(key(1, p, f), TranscodeStatus::Failed, "x");
        nc.put(key(2, p, f), TranscodeStatus::TooLarge, "y");
      }
    }
    CPPUNIT_ASSERT_EQUAL(std::size_t{12}, nc.size());
    nc.eraseId(makeId(1));
    CPPUNIT_ASSERT_EQUAL(std::size_t{6}, nc.size());
    CPPUNIT_ASSERT(!nc.get(key(1, Preset::Full, OutputFormat::Png)));
    CPPUNIT_ASSERT(!nc.get(key(1)));
    CPPUNIT_ASSERT(nc.get(key(2, Preset::Full, OutputFormat::Png)));
  }

  void testEraseIdIsIdempotent() {
    auto nc = make();
    nc.eraseId(makeId(5));
    nc.put(key(5), TranscodeStatus::Failed, "x");
    nc.eraseId(makeId(5));
    nc.eraseId(makeId(5));
    CPPUNIT_ASSERT_EQUAL(std::size_t{0}, nc.size());
  }

  void testConcurrentUseKeepsTheBound() {
    auto nc = make(64);
    std::vector<std::thread> ts;
    for (unsigned t = 0; t < 4; ++t) {
      ts.emplace_back([&, t] {
        for (unsigned i = 0; i < 500; ++i) {
          nc.put(key(t * 1000 + i), TranscodeStatus::Failed, "x");
          nc.get(key(t * 1000 + i / 2));
          if (i % 50 == 0) {
            nc.eraseId(makeId(t * 1000 + i));
          }
        }
      });
    }
    for (auto& t : ts) {
      t.join();
    }
    CPPUNIT_ASSERT(nc.size() <= 64);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(NegativeCacheTest);

} // namespace
