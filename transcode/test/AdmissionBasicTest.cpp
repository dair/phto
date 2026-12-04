#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>

#include <vector>

#include "AdmissionTestUtil.h"

// TC-U07: slots plus memory budget, oversize requests, RAII tickets (plan 0023 §8.1-8.3).

namespace {

using namespace svc_test;
using std::chrono::milliseconds;
using std::chrono::seconds;

Admission::Clock::time_point far() {
  return Admission::Clock::now() + seconds{30};
}

class AdmissionBasicTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(AdmissionBasicTest);
  CPPUNIT_TEST(testStartsEmpty);
  CPPUNIT_TEST(testSlotsLimitConcurrency);
  CPPUNIT_TEST(testMemoryBudgetLimitsConcurrency);
  CPPUNIT_TEST(testRequestOfTheWholeBudgetIsAllowedWhenIdle);
  CPPUNIT_TEST(testOversizeRequestIsTooLargeImmediately);
  CPPUNIT_TEST(testOversizeIsTooLargeEvenWhenSaturated);
  CPPUNIT_TEST(testOversizeTryAcquireIsTooLarge);
  CPPUNIT_TEST(testZeroByteRequestStillTakesASlot);
  CPPUNIT_TEST(testDestructorReleases);
  CPPUNIT_TEST(testReleaseIsIdempotent);
  CPPUNIT_TEST(testMoveTransfersOwnership);
  CPPUNIT_TEST(testMoveAssignReleasesPreviousTicket);
  CPPUNIT_TEST(testRefusedOutcomeHoldsNoTicket);
  CPPUNIT_TEST(testGrantWithExpiredDeadlineWhenFree);
  CPPUNIT_TEST(testNoLeakOverManyCycles);
  CPPUNIT_TEST_SUITE_END();

public:
  void testStartsEmpty() {
    Admission adm{admissionOptions(2, 1000, 3)};
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.running());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.waiting());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.reservedBytes());
  }

  void testSlotsLimitConcurrency() {
    Admission adm{admissionOptions(2, 1'000'000, 0)};
    auto a = adm.tryAcquire(10);
    auto b = adm.tryAcquire(10);
    CPPUNIT_ASSERT(a.status == AdmissionStatus::Ok && b.status == AdmissionStatus::Ok);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{2}, adm.running());
    CPPUNIT_ASSERT(adm.tryAcquire(10).status == AdmissionStatus::Busy);
    CPPUNIT_ASSERT(adm.acquire(10, far()).status == AdmissionStatus::Busy); // maxWaiting 0: no queueing
    a.ticket.release();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, adm.running());
    auto c = adm.tryAcquire(10);
    CPPUNIT_ASSERT(c.status == AdmissionStatus::Ok);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{2}, adm.running());
  }

  void testMemoryBudgetLimitsConcurrency() {
    Admission adm{admissionOptions(10, 100, 0)};
    auto a = adm.tryAcquire(60);
    CPPUNIT_ASSERT(a.status == AdmissionStatus::Ok);
    CPPUNIT_ASSERT(adm.tryAcquire(50).status == AdmissionStatus::Busy);
    auto b = adm.tryAcquire(40);
    CPPUNIT_ASSERT(b.status == AdmissionStatus::Ok);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{100}, adm.reservedBytes());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{2}, adm.running());
    CPPUNIT_ASSERT(adm.tryAcquire(1).status == AdmissionStatus::Busy);
    b.ticket.release();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{60}, adm.reservedBytes());
    CPPUNIT_ASSERT(adm.tryAcquire(40).status == AdmissionStatus::Ok);
  }

  void testRequestOfTheWholeBudgetIsAllowedWhenIdle() {
    Admission adm{admissionOptions(2, 100, 0)};
    auto a = adm.acquire(100, far());
    CPPUNIT_ASSERT(a.status == AdmissionStatus::Ok);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{100}, adm.reservedBytes());
    CPPUNIT_ASSERT(adm.tryAcquire(1).status == AdmissionStatus::Busy);
  }

  void testOversizeRequestIsTooLargeImmediately() {
    Admission adm{admissionOptions(2, 100, 4)};
    const auto begin = std::chrono::steady_clock::now();
    auto out = adm.acquire(101, far());
    CPPUNIT_ASSERT(out.status == AdmissionStatus::TooLarge);
    CPPUNIT_ASSERT(std::chrono::steady_clock::now() - begin < milliseconds{200});
    CPPUNIT_ASSERT(!out.ticket);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.running());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.waiting());
  }

  void testOversizeIsTooLargeEvenWhenSaturated() {
    Admission adm{admissionOptions(1, 100, 1)};
    auto holder = adm.acquire(10, far());
    std::atomic<int> seq{0};
    AsyncAcquire waiter{adm, 10, seconds{10}, seq};
    CPPUNIT_ASSERT(waitWaiting(adm, 1)); // slots busy and the queue is full
    CPPUNIT_ASSERT(adm.acquire(101, far()).status == AdmissionStatus::TooLarge);
    CPPUNIT_ASSERT(adm.acquire(11, far()).status == AdmissionStatus::Busy); // contrast: a fitting request is Busy
    holder.ticket.release();
    waiter.join();
    CPPUNIT_ASSERT(waiter.status() == AdmissionStatus::Ok);
  }

  void testOversizeTryAcquireIsTooLarge() {
    Admission adm{admissionOptions(2, 100, 4)};
    CPPUNIT_ASSERT(adm.tryAcquire(101).status == AdmissionStatus::TooLarge);
    CPPUNIT_ASSERT(adm.tryAcquire(1ULL << 62).status == AdmissionStatus::TooLarge);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.running());
  }

  void testZeroByteRequestStillTakesASlot() {
    Admission adm{admissionOptions(1, 100, 0)};
    auto a = adm.acquire(0, far());
    CPPUNIT_ASSERT(a.status == AdmissionStatus::Ok);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, adm.running());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.reservedBytes());
    CPPUNIT_ASSERT(adm.tryAcquire(0).status == AdmissionStatus::Busy);
  }

  void testDestructorReleases() {
    Admission adm{admissionOptions(1, 100, 0)};
    {
      auto a = adm.acquire(70, far());
      CPPUNIT_ASSERT(static_cast<bool>(a.ticket));
      CPPUNIT_ASSERT_EQUAL(std::uint64_t{70}, a.ticket.bytes());
      CPPUNIT_ASSERT_EQUAL(std::uint64_t{70}, adm.reservedBytes());
    }
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.running());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.reservedBytes());
    CPPUNIT_ASSERT(adm.tryAcquire(100).status == AdmissionStatus::Ok);
  }

  void testReleaseIsIdempotent() {
    Admission adm{admissionOptions(2, 100, 0)};
    auto a = adm.acquire(30, far());
    auto b = adm.acquire(30, far());
    a.ticket.release();
    a.ticket.release();
    CPPUNIT_ASSERT(!a.ticket);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, adm.running());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{30}, adm.reservedBytes());
  }

  void testMoveTransfersOwnership() {
    Admission adm{admissionOptions(2, 100, 0)};
    auto a = adm.acquire(30, far());
    Admission::Ticket moved{std::move(a.ticket)};
    CPPUNIT_ASSERT(!a.ticket);
    CPPUNIT_ASSERT(static_cast<bool>(moved));
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, adm.running());
    a.ticket.release(); // the moved-from ticket must not release anything
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, adm.running());
    moved.release();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.running());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.reservedBytes());
  }

  void testMoveAssignReleasesPreviousTicket() {
    Admission adm{admissionOptions(3, 100, 0)};
    auto a = adm.acquire(10, far());
    auto b = adm.acquire(20, far());
    a.ticket = std::move(b.ticket);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, adm.running());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{20}, adm.reservedBytes());
  }

  void testRefusedOutcomeHoldsNoTicket() {
    Admission adm{admissionOptions(1, 100, 0)};
    auto a = adm.acquire(10, far());
    auto busy = adm.acquire(10, far());
    CPPUNIT_ASSERT(busy.status == AdmissionStatus::Busy);
    CPPUNIT_ASSERT(!busy.ticket);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, busy.ticket.bytes());
  }

  void testGrantWithExpiredDeadlineWhenFree() {
    Admission adm{admissionOptions(1, 100, 0)};
    auto a = adm.acquire(10, Admission::Clock::now() - seconds{1});
    CPPUNIT_ASSERT(a.status == AdmissionStatus::Ok); // free resources are granted at once, deadline or not
  }

  void testNoLeakOverManyCycles() {
    Admission adm{admissionOptions(2, 100, 0)};
    for (int i = 0; i < 5000; ++i) {
      auto a = adm.acquire(40, far());
      auto b = adm.tryAcquire(40);
      auto c = adm.tryAcquire(40);      // refused: memory
      auto d = adm.acquire(500, far()); // refused: too large
      CPPUNIT_ASSERT(a.status == AdmissionStatus::Ok && b.status == AdmissionStatus::Ok);
      CPPUNIT_ASSERT(c.status == AdmissionStatus::Busy && d.status == AdmissionStatus::TooLarge);
      if (i % 2 == 0) {
        b.ticket.release();
      }
    }
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.running());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.reservedBytes());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.waiting());
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(AdmissionBasicTest);

} // namespace
