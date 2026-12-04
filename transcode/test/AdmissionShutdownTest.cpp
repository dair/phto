#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>

#include <memory>
#include <thread>
#include <vector>

#include "AdmissionTestUtil.h"

// TC-U07: shutdown wakeup, and concurrent stress with slot / budget invariants and no leaks on any path.

namespace {

using namespace svc_test;
using std::chrono::milliseconds;
using std::chrono::seconds;

Admission::Clock::time_point far() {
  return Admission::Clock::now() + seconds{30};
}

class AdmissionShutdownTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(AdmissionShutdownTest);
  CPPUNIT_TEST(testShutdownWakesAllWaitersWithShuttingDown);
  CPPUNIT_TEST(testRequestsAfterShutdownAreRefused);
  CPPUNIT_TEST(testHeldTicketsStayValidAndReleaseCleanly);
  CPPUNIT_TEST(testShutdownIsIdempotentAndHarmlessWhenIdle);
  CPPUNIT_TEST(testGaugesAreZeroAfterShutdownDrains);
  CPPUNIT_TEST(testFailurePathsLeakNothing);
  CPPUNIT_TEST(testStressKeepsInvariants);
  CPPUNIT_TEST(testStressWithShutdownTerminatesAndBalances);
  CPPUNIT_TEST_SUITE_END();

public:
  void testShutdownWakesAllWaitersWithShuttingDown() {
    Admission adm{admissionOptions(1, 100, 4)};
    auto holder = adm.acquire(10, far());
    std::atomic<int> seq{0};
    std::vector<std::unique_ptr<AsyncAcquire>> w;
    for (int i = 0; i < 3; ++i) {
      w.push_back(std::make_unique<AsyncAcquire>(adm, 10, seconds{30}, seq));
      CPPUNIT_ASSERT(waitWaiting(adm, i + 1));
    }
    const auto begin = std::chrono::steady_clock::now();
    adm.beginShutdown();
    for (auto& x : w) {
      x->join();
      CPPUNIT_ASSERT(x->status() == AdmissionStatus::ShuttingDown);
    }
    CPPUNIT_ASSERT_MESSAGE(
      "woken at once, not at the 30 s deadline", std::chrono::steady_clock::now() - begin < seconds{2}
    );
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.waiting());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, adm.running());
  }

  void testRequestsAfterShutdownAreRefused() {
    Admission adm{admissionOptions(4, 1000, 4)};
    adm.beginShutdown();
    auto a = adm.acquire(10, far());
    auto b = adm.tryAcquire(10);
    CPPUNIT_ASSERT(a.status == AdmissionStatus::ShuttingDown && !a.ticket);
    CPPUNIT_ASSERT(b.status == AdmissionStatus::ShuttingDown && !b.ticket);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.running());
  }

  void testHeldTicketsStayValidAndReleaseCleanly() {
    Admission adm{admissionOptions(2, 100, 2)};
    auto a = adm.acquire(40, far());
    adm.beginShutdown();
    CPPUNIT_ASSERT(static_cast<bool>(a.ticket));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, adm.running());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{40}, adm.reservedBytes());
    a.ticket.release();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.running());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.reservedBytes());
  }

  void testShutdownIsIdempotentAndHarmlessWhenIdle() {
    Admission adm{admissionOptions(1, 100, 1)};
    adm.beginShutdown();
    adm.beginShutdown();
    CPPUNIT_ASSERT(adm.tryAcquire(1).status == AdmissionStatus::ShuttingDown);
  }

  void testGaugesAreZeroAfterShutdownDrains() {
    Admission adm{admissionOptions(1, 100, 2)};
    std::atomic<int> seq{0};
    {
      auto holder = adm.acquire(50, far());
      AsyncAcquire a{adm, 10, seconds{30}, seq};
      AsyncAcquire b{adm, 10, seconds{30}, seq};
      CPPUNIT_ASSERT(waitWaiting(adm, 2));
      adm.beginShutdown();
      a.join();
      b.join();
    }
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.running());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.waiting());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.reservedBytes());
  }

  void testFailurePathsLeakNothing() {
    Admission adm{admissionOptions(2, 100, 1)};
    {
      auto h1 = adm.acquire(10, far());
      auto h2 = adm.acquire(10, far());
      for (int i = 0; i < 300; ++i) {
        CPPUNIT_ASSERT(adm.acquire(1000, far()).status == AdmissionStatus::TooLarge);
        CPPUNIT_ASSERT(adm.tryAcquire(10).status == AdmissionStatus::Busy);
        CPPUNIT_ASSERT(adm.acquire(10, Admission::Clock::now() + milliseconds{1}).status == AdmissionStatus::Busy);
      }
      CPPUNIT_ASSERT_EQUAL(std::uint64_t{2}, adm.running());
      CPPUNIT_ASSERT_EQUAL(std::uint64_t{20}, adm.reservedBytes());
    }
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.running());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.reservedBytes());
    auto a = adm.tryAcquire(50);
    auto b = adm.tryAcquire(50);
    CPPUNIT_ASSERT(a.status == AdmissionStatus::Ok && b.status == AdmissionStatus::Ok); // both slots still there
  }

  void testStressKeepsInvariants() {
    Admission adm{admissionOptions(3, 100, 6)};
    std::atomic<int> inside{0}, maxInside{0}, violations{0}, granted{0};
    std::atomic<std::uint64_t> usedBytes{0};
    std::vector<std::thread> ts;
    for (int t = 0; t < 8; ++t) {
      ts.emplace_back([&, t] {
        for (int i = 0; i < 150; ++i) {
          const std::uint64_t bytes = 10 + static_cast<std::uint64_t>((t * 7 + i * 3) % 40);
          auto out = (i % 3 == 0) ? adm.tryAcquire(bytes) : adm.acquire(bytes, Admission::Clock::now() + seconds{5});
          if (out.status != AdmissionStatus::Ok) {
            continue;
          }
          const int now = ++inside;
          const auto bytesNow = usedBytes.fetch_add(bytes) + bytes;
          if (now > 3 || bytesNow > 100) {
            ++violations;
          }
          int seen = maxInside.load();
          while (now > seen && !maxInside.compare_exchange_weak(seen, now)) {}
          ++granted;
          std::this_thread::yield();
          --inside;
          usedBytes.fetch_sub(bytes);
        }
      });
    }
    for (auto& t : ts) {
      t.join();
    }
    CPPUNIT_ASSERT_EQUAL(0, violations.load());
    CPPUNIT_ASSERT(granted.load() > 100);
    CPPUNIT_ASSERT(maxInside.load() <= 3);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.running());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.waiting());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.reservedBytes());
  }

  void testStressWithShutdownTerminatesAndBalances() {
    Admission adm{admissionOptions(2, 100, 8)};
    std::vector<std::thread> ts;
    std::atomic<int> shuttingDown{0};
    for (int t = 0; t < 8; ++t) {
      ts.emplace_back([&] {
        for (int i = 0; i < 1000; ++i) {
          auto out = adm.acquire(30, Admission::Clock::now() + seconds{20});
          if (out.status == AdmissionStatus::ShuttingDown) {
            ++shuttingDown;
            return;
          }
          std::this_thread::sleep_for(std::chrono::microseconds{200});
        }
      });
    }
    std::this_thread::sleep_for(milliseconds{40});
    adm.beginShutdown();
    const auto begin = std::chrono::steady_clock::now();
    for (auto& t : ts) {
      t.join();
    }
    CPPUNIT_ASSERT(std::chrono::steady_clock::now() - begin < seconds{5});
    CPPUNIT_ASSERT_EQUAL(8, shuttingDown.load());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.running());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.waiting());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.reservedBytes());
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(AdmissionShutdownTest);

} // namespace
