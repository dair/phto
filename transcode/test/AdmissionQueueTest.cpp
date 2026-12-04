#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>

#include <memory>
#include <vector>

#include "AdmissionTestUtil.h"

// TC-U07: FIFO wait queue, max_waiting, wait timeout and the background (tryAcquire) priority rule.

namespace {

using namespace svc_test;
using std::chrono::milliseconds;
using std::chrono::seconds;

Admission::Clock::time_point far() {
  return Admission::Clock::now() + seconds{30};
}

class AdmissionQueueTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(AdmissionQueueTest);
  CPPUNIT_TEST(testWaitersAreServedInArrivalOrder);
  CPPUNIT_TEST(testOrderHoldsOverManyRounds);
  CPPUNIT_TEST(testSmallLaterRequestNeverPassesAnEarlierBigOne);
  CPPUNIT_TEST(testWaiterIsGrantedWhenMemoryFrees);
  CPPUNIT_TEST(testZeroWaitersMeansBusyAtOnce);
  CPPUNIT_TEST(testFullQueueIsBusyAtOnce);
  CPPUNIT_TEST(testWaitTimeoutIsBusy);
  CPPUNIT_TEST(testTimeoutReleasesNothingAndLeaksNothing);
  CPPUNIT_TEST(testExpiredDeadlineWhenBlockedIsBusyQuickly);
  CPPUNIT_TEST(testTimedOutHeadDoesNotBlockTheQueue);
  CPPUNIT_TEST(testWaitingGaugeTracksQueue);
  CPPUNIT_TEST(testTryAcquireSucceedsWhenNobodyWaits);
  CPPUNIT_TEST(testTryAcquireYieldsToAWaiter);
  CPPUNIT_TEST(testTryAcquireWorksAgainAfterWaiterIsServed);
  CPPUNIT_TEST_SUITE_END();

public:
  void testWaitersAreServedInArrivalOrder() {
    Admission adm{admissionOptions(1, 1000, 4)};
    auto holder = adm.acquire(10, far());
    std::atomic<int> seq{0};
    std::vector<std::unique_ptr<AsyncAcquire>> w;
    for (int i = 0; i < 4; ++i) {
      w.push_back(std::make_unique<AsyncAcquire>(adm, 10, seconds{20}, seq));
      CPPUNIT_ASSERT(waitWaiting(adm, i + 1)); // arrival order is fixed before the next one starts
    }
    holder.ticket.release();
    for (auto& x : w) {
      x->join();
    }
    for (int i = 0; i < 4; ++i) {
      CPPUNIT_ASSERT(w[i]->status() == AdmissionStatus::Ok);
      CPPUNIT_ASSERT_EQUAL(i, w[i]->order());
    }
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.running());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.waiting());
  }

  void testOrderHoldsOverManyRounds() {
    for (int round = 0; round < 20; ++round) {
      Admission adm{admissionOptions(1, 1000, 3)};
      auto holder = adm.acquire(10, far());
      std::atomic<int> seq{0};
      std::vector<std::unique_ptr<AsyncAcquire>> w;
      for (int i = 0; i < 3; ++i) {
        w.push_back(std::make_unique<AsyncAcquire>(adm, 10, seconds{20}, seq));
        CPPUNIT_ASSERT(waitWaiting(adm, i + 1));
      }
      holder.ticket.release();
      for (int i = 0; i < 3; ++i) {
        w[i]->join();
        CPPUNIT_ASSERT_EQUAL(i, w[i]->order());
      }
    }
  }

  void testSmallLaterRequestNeverPassesAnEarlierBigOne() {
    Admission adm{admissionOptions(3, 100, 4)};
    auto holder = adm.acquire(60, far());
    std::atomic<int> seq{0};
    AsyncAcquire big{adm, 80, seconds{20}, seq, true}; // cannot fit next to the holder
    CPPUNIT_ASSERT(waitWaiting(adm, 1));
    AsyncAcquire small{adm, 10, seconds{20}, seq, true}; // would fit, but arrived later
    CPPUNIT_ASSERT(waitWaiting(adm, 2));
    std::this_thread::sleep_for(milliseconds{60});
    CPPUNIT_ASSERT(!small.done());
    CPPUNIT_ASSERT(!big.done());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, adm.running());
    holder.ticket.release();
    CPPUNIT_ASSERT(waitUntil([&] { return big.done(); }));
    CPPUNIT_ASSERT_EQUAL(0, big.order());
    big.release();
    small.release();
    small.join();
    CPPUNIT_ASSERT_EQUAL(1, small.order());
    CPPUNIT_ASSERT(small.status() == AdmissionStatus::Ok && big.status() == AdmissionStatus::Ok);
  }

  void testWaiterIsGrantedWhenMemoryFrees() {
    Admission adm{admissionOptions(5, 100, 2)};
    auto holder = adm.acquire(60, far());
    std::atomic<int> seq{0};
    AsyncAcquire w{adm, 60, seconds{20}, seq, true};
    CPPUNIT_ASSERT(waitWaiting(adm, 1));
    std::this_thread::sleep_for(milliseconds{40});
    CPPUNIT_ASSERT(!w.done()); // free slots are not enough
    holder.ticket.release();
    CPPUNIT_ASSERT(waitUntil([&] { return w.done(); }));
    CPPUNIT_ASSERT(w.status() == AdmissionStatus::Ok);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{60}, adm.reservedBytes());
    w.release();
  }

  void testZeroWaitersMeansBusyAtOnce() {
    Admission adm{admissionOptions(1, 100, 0)};
    auto holder = adm.acquire(10, far());
    const auto begin = std::chrono::steady_clock::now();
    auto out = adm.acquire(10, far());
    CPPUNIT_ASSERT(out.status == AdmissionStatus::Busy);
    CPPUNIT_ASSERT(std::chrono::steady_clock::now() - begin < milliseconds{200});
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.waiting());
  }

  void testFullQueueIsBusyAtOnce() {
    Admission adm{admissionOptions(1, 100, 2)};
    auto holder = adm.acquire(10, far());
    std::atomic<int> seq{0};
    AsyncAcquire a{adm, 10, seconds{20}, seq};
    CPPUNIT_ASSERT(waitWaiting(adm, 1));
    AsyncAcquire b{adm, 10, seconds{20}, seq};
    CPPUNIT_ASSERT(waitWaiting(adm, 2));
    const auto begin = std::chrono::steady_clock::now();
    CPPUNIT_ASSERT(adm.acquire(10, far()).status == AdmissionStatus::Busy);
    CPPUNIT_ASSERT(std::chrono::steady_clock::now() - begin < milliseconds{200});
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{2}, adm.waiting());
    holder.ticket.release();
    a.join();
    b.join();
    CPPUNIT_ASSERT(a.status() == AdmissionStatus::Ok && b.status() == AdmissionStatus::Ok);
  }

  void testWaitTimeoutIsBusy() {
    Admission adm{admissionOptions(1, 100, 2)};
    auto holder = adm.acquire(10, far());
    const auto begin = std::chrono::steady_clock::now();
    auto out = adm.acquire(10, begin + milliseconds{80});
    const auto took = std::chrono::steady_clock::now() - begin;
    CPPUNIT_ASSERT(out.status == AdmissionStatus::Busy);
    CPPUNIT_ASSERT(took >= milliseconds{70});
    CPPUNIT_ASSERT(took < seconds{3});
  }

  void testTimeoutReleasesNothingAndLeaksNothing() {
    Admission adm{admissionOptions(2, 100, 2)};
    auto h1 = adm.acquire(10, far());
    auto h2 = adm.acquire(10, far());
    for (int i = 0; i < 25; ++i) {
      CPPUNIT_ASSERT(adm.acquire(10, Admission::Clock::now() + milliseconds{2}).status == AdmissionStatus::Busy);
    }
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.waiting());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{2}, adm.running());
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{20}, adm.reservedBytes());
    h1.ticket.release();
    h2.ticket.release();
    CPPUNIT_ASSERT(adm.tryAcquire(10).status == AdmissionStatus::Ok);
    CPPUNIT_ASSERT(adm.tryAcquire(10).status == AdmissionStatus::Ok);
  }

  void testExpiredDeadlineWhenBlockedIsBusyQuickly() {
    Admission adm{admissionOptions(1, 100, 2)};
    auto holder = adm.acquire(10, far());
    const auto begin = std::chrono::steady_clock::now();
    CPPUNIT_ASSERT(adm.acquire(10, begin - seconds{1}).status == AdmissionStatus::Busy);
    CPPUNIT_ASSERT(std::chrono::steady_clock::now() - begin < milliseconds{500});
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.waiting());
  }

  void testTimedOutHeadDoesNotBlockTheQueue() {
    Admission adm{admissionOptions(1, 100, 3)};
    auto holder = adm.acquire(10, far());
    std::atomic<int> seq{0};
    AsyncAcquire shortWait{adm, 10, milliseconds{60}, seq};
    CPPUNIT_ASSERT(waitWaiting(adm, 1));
    AsyncAcquire longWait{adm, 10, seconds{20}, seq};
    CPPUNIT_ASSERT(waitWaiting(adm, 2));
    shortWait.join();
    CPPUNIT_ASSERT(shortWait.status() == AdmissionStatus::Busy);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{1}, adm.waiting());
    holder.ticket.release();
    longWait.join();
    CPPUNIT_ASSERT(longWait.status() == AdmissionStatus::Ok);
  }

  void testWaitingGaugeTracksQueue() {
    Admission adm{admissionOptions(1, 100, 3)};
    auto holder = adm.acquire(10, far());
    std::atomic<int> seq{0};
    AsyncAcquire a{adm, 10, seconds{20}, seq};
    AsyncAcquire b{adm, 10, seconds{20}, seq};
    CPPUNIT_ASSERT(waitWaiting(adm, 2));
    holder.ticket.release();
    CPPUNIT_ASSERT(waitWaiting(adm, 0));
    a.join();
    b.join();
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{0}, adm.running());
  }

  void testTryAcquireSucceedsWhenNobodyWaits() {
    Admission adm{admissionOptions(2, 100, 2)};
    auto a = adm.tryAcquire(30);
    CPPUNIT_ASSERT(a.status == AdmissionStatus::Ok);
    CPPUNIT_ASSERT_EQUAL(std::uint64_t{30}, adm.reservedBytes());
  }

  void testTryAcquireYieldsToAWaiter() {
    Admission adm{admissionOptions(2, 100, 2)};
    auto holder = adm.acquire(60, far()); // one slot and 40 bytes remain
    std::atomic<int> seq{0};
    AsyncAcquire interactive{adm, 80, seconds{20}, seq, true}; // blocked on memory
    CPPUNIT_ASSERT(waitWaiting(adm, 1));
    auto eager = adm.tryAcquire(10); // slot and memory are both free ...
    CPPUNIT_ASSERT_MESSAGE(
      "... but a request is waiting, so the background request yields", eager.status == AdmissionStatus::Busy
    );
    CPPUNIT_ASSERT(!eager.ticket);
    holder.ticket.release();
    CPPUNIT_ASSERT(waitUntil([&] { return interactive.done(); }));
    interactive.release();
  }

  void testTryAcquireWorksAgainAfterWaiterIsServed() {
    Admission adm{admissionOptions(2, 100, 2)};
    auto holder = adm.acquire(60, far());
    std::atomic<int> seq{0};
    AsyncAcquire interactive{adm, 80, milliseconds{50}, seq}; // times out
    CPPUNIT_ASSERT(waitWaiting(adm, 1));
    interactive.join();
    CPPUNIT_ASSERT(interactive.status() == AdmissionStatus::Busy);
    CPPUNIT_ASSERT(adm.tryAcquire(10).status == AdmissionStatus::Ok);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(AdmissionQueueTest);

} // namespace
