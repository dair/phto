// auth_media_url_tests — MediaUrlBucketTest: bucket math, URL stability within a bucket, minimum validity, short TTLs
// (plan 0023 §6/§16.1, plan 0027 §6). Time is injected through the `now` argument; nothing sleeps or reads a clock.
// The oracle is independent of the implementation (Python-computed HMAC vectors, arithmetic from the spec text).
// Result codes in int assertions: Ok = 0, Expired = 1, Invalid = 2.

#include <auth/MediaUrlSigner.h>
#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

#include "MediaUrlTestSupport.h"

using auth::MediaUrlSigner;
using namespace media_url_test;

class MediaUrlBucketTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(MediaUrlBucketTest);
  CPPUNIT_TEST(testBucketMath);
  CPPUNIT_TEST(testUrlIsStableWithinABucket);
  CPPUNIT_TEST(testNewBucketNewUrl);
  CPPUNIT_TEST(testMinimumValidityIsTtlMinusBucket);
  CPPUNIT_TEST(testMaximumValidityIsTtl);
  CPPUNIT_TEST(testShortTtlFourSeconds);
  CPPUNIT_TEST(testShortTtlOneSecond);
  CPPUNIT_TEST(testShortTtlBelowFourFloorsBucketAtOneSecond);
  CPPUNIT_TEST(testBucketTwoSeconds);
  CPPUNIT_TEST(testLongTtlCapsBucketAtSixHours);
  CPPUNIT_TEST_SUITE_END();

public:
  void testBucketMath() {
    struct Row {
      uint32_t ttl;
      uint32_t bucket;
    };

    const Row rows[] = {
      {1, 1},
      {2, 1},
      {3, 1},
      {4, 1},
      {5, 1},
      {7, 1},
      {8, 2},
      {400, 100},
      {3600, 900},
      {43200, 10800},
      {86399, 21599},
      {86400, 21600},
      {86404, 21600},
      {100000, 21600},
      {864000, 21600},
      {std::numeric_limits<uint32_t>::max(), 21600},
    };
    for (const auto& row : rows) {
      const MediaUrlSigner signer{SECRET, row.ttl};
      CPPUNIT_ASSERT_EQUAL_MESSAGE("ttl " + std::to_string(row.ttl), row.bucket, signer.bucketSeconds());
      CPPUNIT_ASSERT_EQUAL(row.ttl, signer.ttlSeconds());
    }
  }

  void testUrlIsStableWithinABucket() {
    const MediaUrlSigner signer{SECRET, DAY};
    const auto first = signer.sign(subject(), BUCKET_START);
    for (const uint64_t offset :
         {uint64_t{1}, uint64_t{2}, uint64_t{59}, uint64_t{3600}, uint64_t{10799}, uint64_t{21598}, BUCKET - 1}) {
      const auto again = signer.sign(subject(), BUCKET_START + offset);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("offset " + std::to_string(offset), first->exp, again->exp);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("offset " + std::to_string(offset), first->sig, again->sig);
    }
    CPPUNIT_ASSERT_EQUAL(BUCKET_START + DAY, first->exp);
  }

  void testNewBucketNewUrl() {
    const MediaUrlSigner signer{SECRET, DAY};
    const auto last = signer.sign(subject(), BUCKET_START + BUCKET - 1);
    const auto next = signer.sign(subject(), BUCKET_START + BUCKET);
    CPPUNIT_ASSERT_EQUAL(last->exp + BUCKET, next->exp);
    CPPUNIT_ASSERT(last->sig != next->sig);
    // and the bucket before
    const auto before = signer.sign(subject(), BUCKET_START - 1);
    CPPUNIT_ASSERT_EQUAL(last->exp - BUCKET, before->exp);
    CPPUNIT_ASSERT(before->sig != last->sig);
  }

  void testMinimumValidityIsTtlMinusBucket() {
    // a URL minted at ANY second of a bucket stays valid for at least ttl - bucket more seconds
    const MediaUrlSigner signer{SECRET, DAY};
    for (uint64_t offset = 0; offset < BUCKET; offset += 61) {
      const uint64_t now = BUCKET_START + offset;
      const auto r = signer.sign(subject(), now);
      CPPUNIT_ASSERT_MESSAGE("lives at least ttl - bucket", r->exp - now >= DAY - BUCKET);
      CPPUNIT_ASSERT_EQUAL(
        int(MediaUrlSigner::Result::Ok), int(signer.verify(subject(), r->exp, r->sig, now + DAY - BUCKET - 1))
      );
      CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Ok), int(signer.verify(subject(), r->exp, r->sig, now)));
    }
    const uint64_t lastSecond = BUCKET_START + BUCKET - 1;
    const auto worst = signer.sign(subject(), lastSecond);
    CPPUNIT_ASSERT_EQUAL(DAY - BUCKET + 1, worst->exp - lastSecond);
    CPPUNIT_ASSERT_EQUAL(
      int(MediaUrlSigner::Result::Ok), int(signer.verify(subject(), worst->exp, worst->sig, worst->exp - 1))
    );
    CPPUNIT_ASSERT_EQUAL(
      int(MediaUrlSigner::Result::Expired), int(signer.verify(subject(), worst->exp, worst->sig, worst->exp))
    );
  }

  void testMaximumValidityIsTtl() {
    const MediaUrlSigner signer{SECRET, DAY};
    const auto r = signer.sign(subject(), BUCKET_START);
    CPPUNIT_ASSERT_EQUAL(DAY, r->exp - BUCKET_START);
  }

  void testShortTtlFourSeconds() {
    // ttl 4 → bucket 1 s: exp = floor(now) + 4; minted at t it is valid for t..t+3
    const MediaUrlSigner signer{SECRET, 4};
    CPPUNIT_ASSERT_EQUAL(uint32_t{1}, signer.bucketSeconds());
    const auto r = signer.sign(subject(), 1000);
    CPPUNIT_ASSERT_EQUAL(uint64_t{1004}, r->exp);
    for (uint64_t now = 1000; now <= 1003; ++now) {
      CPPUNIT_ASSERT_EQUAL_MESSAGE(
        "now " + std::to_string(now),
        int(MediaUrlSigner::Result::Ok),
        int(signer.verify(subject(), r->exp, r->sig, now))
      );
    }
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Expired), int(signer.verify(subject(), r->exp, r->sig, 1004)));
    // a different second gives a different URL (1 s buckets)
    const auto next = signer.sign(subject(), 1001);
    CPPUNIT_ASSERT_EQUAL(uint64_t{1005}, next->exp);
    CPPUNIT_ASSERT(next->sig != r->sig);
    // window: exp <= now + 4 + 1
    const auto far = signer.sign(subject(), 1005);
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Ok), int(signer.verify(subject(), far->exp, far->sig, 1004)));
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Expired), int(signer.verify(subject(), far->exp, far->sig, 1003)));
  }

  void testShortTtlOneSecond() {
    const MediaUrlSigner signer{SECRET, 1};
    const auto r = signer.sign(subject(), 5000);
    CPPUNIT_ASSERT_EQUAL(uint64_t{5001}, r->exp);
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Ok), int(signer.verify(subject(), r->exp, r->sig, 5000)));
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Expired), int(signer.verify(subject(), r->exp, r->sig, 5001)));
  }

  void testShortTtlBelowFourFloorsBucketAtOneSecond() {
    for (const uint32_t ttl : {1u, 2u, 3u}) {
      const MediaUrlSigner signer{SECRET, ttl};
      CPPUNIT_ASSERT_EQUAL_MESSAGE("ttl " + std::to_string(ttl), uint32_t{1}, signer.bucketSeconds());
      const auto r = signer.sign(subject(), 7777);
      CPPUNIT_ASSERT_EQUAL(uint64_t{7777} + ttl, r->exp);
    }
  }

  void testBucketTwoSeconds() {
    const MediaUrlSigner signer{SECRET, 8};
    CPPUNIT_ASSERT_EQUAL(uint32_t{2}, signer.bucketSeconds());
    const auto a = signer.sign(subject(), 1000);
    const auto b = signer.sign(subject(), 1001);
    const auto c = signer.sign(subject(), 1002);
    CPPUNIT_ASSERT_EQUAL(uint64_t{1008}, a->exp);
    CPPUNIT_ASSERT_EQUAL(a->exp, b->exp);
    CPPUNIT_ASSERT_EQUAL(a->sig, b->sig);
    CPPUNIT_ASSERT_EQUAL(uint64_t{1010}, c->exp);
    CPPUNIT_ASSERT(c->sig != a->sig);
    // minimum life ttl - bucket = 6 (+1)
    CPPUNIT_ASSERT_EQUAL(uint64_t{7}, b->exp - 1001);
  }

  void testLongTtlCapsBucketAtSixHours() {
    const MediaUrlSigner signer{SECRET, 864000};
    CPPUNIT_ASSERT_EQUAL(uint32_t{21600}, signer.bucketSeconds());
    const auto r = signer.sign(subject(), BUCKET_START);
    CPPUNIT_ASSERT_EQUAL(BUCKET_START + 864000, r->exp);
    const auto same = signer.sign(subject(), BUCKET_START + 21599);
    CPPUNIT_ASSERT_EQUAL(r->sig, same->sig);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(MediaUrlBucketTest);
