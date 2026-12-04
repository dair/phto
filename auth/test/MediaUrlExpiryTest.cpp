// auth_media_url_tests — MediaUrlExpiryTest: expiry window (strict now < exp), future bound, overflow, disabled signer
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

class MediaUrlExpiryTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(MediaUrlExpiryTest);
  CPPUNIT_TEST(testExpiryIsStrict);
  CPPUNIT_TEST(testFutureBoundIsInclusive);
  CPPUNIT_TEST(testAuthenticButOutsideWindowIsExpiredNotInvalid);
  CPPUNIT_TEST(testTamperedAndExpiredIsInvalid);
  CPPUNIT_TEST(testFutureExpBoundAcrossTtls);
  CPPUNIT_TEST(testHugeExpDoesNotOverflow);
  CPPUNIT_TEST(testClockAtZeroAndAtMax);
  CPPUNIT_TEST(testZeroTtlDisables);
  CPPUNIT_TEST(testAccessors);
  CPPUNIT_TEST_SUITE_END();

public:
  void testExpiryIsStrict() {
    const MediaUrlSigner signer{SECRET, DAY};
    const auto r = signer.sign(subject(), NOW);
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Ok), int(signer.verify(subject(), r->exp, r->sig, r->exp - 1)));
    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "now == exp is expired (strict now < exp)",
      int(MediaUrlSigner::Result::Expired),
      int(signer.verify(subject(), r->exp, r->sig, r->exp))
    );
    CPPUNIT_ASSERT_EQUAL(
      int(MediaUrlSigner::Result::Expired), int(signer.verify(subject(), r->exp, r->sig, r->exp + 1))
    );
    CPPUNIT_ASSERT_EQUAL(
      int(MediaUrlSigner::Result::Expired), int(signer.verify(subject(), r->exp, r->sig, r->exp + 100000))
    );
  }

  void testFutureBoundIsInclusive() {
    // valid iff exp <= now + ttl + bucket
    const MediaUrlSigner signer{SECRET, DAY};
    const auto r = signer.sign(subject(), NOW);
    const uint64_t edge = r->exp - (DAY + BUCKET); // now at which exp == now + ttl + bucket
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Ok), int(signer.verify(subject(), r->exp, r->sig, edge)));
    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "one second earlier the exp lies beyond now + ttl + bucket",
      int(MediaUrlSigner::Result::Expired),
      int(signer.verify(subject(), r->exp, r->sig, edge - 1))
    );
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Ok), int(signer.verify(subject(), r->exp, r->sig, edge + 1)));
  }

  void testAuthenticButOutsideWindowIsExpiredNotInvalid() {
    const MediaUrlSigner signer{SECRET, DAY};
    const auto r = signer.sign(subject(), NOW);
    CPPUNIT_ASSERT_EQUAL(
      int(MediaUrlSigner::Result::Expired), int(signer.verify(subject(), r->exp, r->sig, r->exp + 1))
    );
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Expired), int(signer.verify(subject(), r->exp, r->sig, 0)));
  }

  void testTamperedAndExpiredIsInvalid() {
    // the signature is checked first: an unauthentic URL never learns whether it was also expired
    const MediaUrlSigner signer{SECRET, DAY};
    const auto r = signer.sign(subject(), NOW);
    std::string bad = r->sig;
    bad[0] = flipMsb(bad[0]);
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Invalid), int(signer.verify(subject(), r->exp, bad, r->exp + 5)));
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Invalid), int(signer.verify(subject(), r->exp, bad, 0)));
  }

  void testFutureExpBoundAcrossTtls() {
    const MediaUrlSigner longTtl{SECRET, 864000};
    const MediaUrlSigner shortTtl{SECRET, DAY};
    const auto r = longTtl.sign(subject(), NOW);
    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "authentic but exp lies beyond now + ttl + bucket of the stricter daemon",
      int(MediaUrlSigner::Result::Expired),
      int(shortTtl.verify(subject(), r->exp, r->sig, NOW))
    );
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Ok), int(longTtl.verify(subject(), r->exp, r->sig, NOW)));
    // signed "in the future" by a skewed clock, verified now
    const auto skewed = shortTtl.sign(subject(), NOW + 10 * DAY);
    CPPUNIT_ASSERT_EQUAL(
      int(MediaUrlSigner::Result::Expired), int(shortTtl.verify(subject(), skewed->exp, skewed->sig, NOW))
    );
  }

  void testHugeExpDoesNotOverflow() {
    const MediaUrlSigner signer{SECRET, DAY};
    for (const uint64_t exp : {U64_MAX, U64_MAX - 1, U64_MAX - DAY, uint64_t{1} << 63, uint64_t{1} << 62}) {
      // wrong signature: Invalid; and in no case Ok
      CPPUNIT_ASSERT_EQUAL(
        int(MediaUrlSigner::Result::Invalid), int(signer.verify(subject(), exp, "AAAAAAAAAAAAAAAAAAAAAA", NOW))
      );
    }
    // a genuinely signed far-future exp (signer clock at the top of the range, the sum wraps harmlessly) is never Ok
    // now
    const auto r = signer.sign(subject(), uint64_t{1} << 62);
    CPPUNIT_ASSERT(r.has_value());
    CPPUNIT_ASSERT(signer.verify(subject(), r->exp, r->sig, NOW) != MediaUrlSigner::Result::Ok);
  }

  void testClockAtZeroAndAtMax() {
    const MediaUrlSigner signer{SECRET, DAY};
    const auto r = signer.sign(subject(), NOW);
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Expired), int(signer.verify(subject(), r->exp, r->sig, 0)));
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Expired), int(signer.verify(subject(), r->exp, r->sig, U64_MAX)));
    CPPUNIT_ASSERT_EQUAL(
      int(MediaUrlSigner::Result::Expired), int(signer.verify(subject(), r->exp, r->sig, U64_MAX - 1))
    );
  }

  void testZeroTtlDisables() {
    const MediaUrlSigner enabled{SECRET, DAY};
    const MediaUrlSigner disabled{SECRET, 0};
    CPPUNIT_ASSERT(enabled.enabled());
    CPPUNIT_ASSERT(!disabled.enabled());
    CPPUNIT_ASSERT(!disabled.sign(subject(), NOW).has_value());
    const auto r = enabled.sign(subject(), NOW);
    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      "a stale URL from an enabled signer with the same secret is Invalid, not Ok",
      int(MediaUrlSigner::Result::Invalid),
      int(disabled.verify(subject(), r->exp, r->sig, NOW))
    );
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Invalid), int(disabled.verify(subject(), r->exp, "", NOW)));
    CPPUNIT_ASSERT_EQUAL(
      int(MediaUrlSigner::Result::Invalid), int(disabled.verify(subject(), 0, "AAAAAAAAAAAAAAAAAAAAAA", 0))
    );
  }

  void testAccessors() {
    const MediaUrlSigner signer{SECRET, 3600};
    CPPUNIT_ASSERT_EQUAL(uint32_t{3600}, signer.ttlSeconds());
    CPPUNIT_ASSERT_EQUAL(uint32_t{900}, signer.bucketSeconds());
    CPPUNIT_ASSERT_EQUAL(size_t{22}, MediaUrlSigner::SIG_CHARS);
    CPPUNIT_ASSERT_EQUAL(uint32_t{21600}, MediaUrlSigner::MAX_BUCKET_SECONDS);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(MediaUrlExpiryTest);
