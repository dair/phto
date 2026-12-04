// auth_media_url_tests — MediaUrlSignerTest: signing, known vectors and secret rotation
// (plan 0023 §6/§16.1, plan 0027 §6). Time is injected through the `now` argument; nothing sleeps or reads a clock.
// The oracle is independent of the implementation (Python-computed HMAC vectors, arithmetic from the spec text).
// Result codes in int assertions: Ok = 0, Expired = 1, Invalid = 2.

#include <auth/MediaUrlSigner.h>
#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>
#include <cppunit/ui/text/TestRunner.h>

#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

#include "MediaUrlTestSupport.h"

using auth::MediaUrlSigner;
using namespace media_url_test;

namespace {

struct Vector {
  std::string_view secret;
  const std::string* id;
  std::string_view login;
  uint64_t exp;
  uint64_t generation;
  std::string_view tag;
  std::string_view sig;
};

const Vector KNOWN_VECTORS[] = {
  {SECRET, &ID1, "alice", 1700064000, 1700000000, "0123456789abcdef", "803SpXfIvJq994-IERTLpw"},
  {SECRET, &ID1, "alice", 1700064001, 1700000000, "0123456789abcdef", "mCWxHSqUJwv0nD-XjQ2xjQ"},
  {SECRET, &ID2, "zed@home.lan", 1700000100, 0, "fedcba9876543210", "23zmHVpVtsqdB925s_2CVg"},
  {SECRET, &ID1, "A.b_c-9", 1, U64_MAX, "00ff00ff00ff00ff", "DJynAv_pUIQ9B3CyK5PtNA"},
  {OTHER_SECRET, &ID1, "alice", 1700064000, 1700000000, "0123456789abcdef", "Yjl5o4EHnlgmoQBAjXBveQ"},
  {SECRET, &ID1, "", 1700064000, 1700000000, "", "6W3B7QDR5vpSvke8utV6-w"},
};

} // namespace

class MediaUrlSignerTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(MediaUrlSignerTest);
  CPPUNIT_TEST(testRoundTrip);
  CPPUNIT_TEST(testSignatureShapeIsBase64UrlWithoutPadding);
  CPPUNIT_TEST(testSigningIsDeterministic);
  CPPUNIT_TEST(testKnownVectors);
  CPPUNIT_TEST(testKnownVectorFromSign);
  CPPUNIT_TEST(testKnownVectorShortTtl);
  CPPUNIT_TEST(testKeyIsIndependentOfTtl);
  CPPUNIT_TEST(testDifferentSecretRejected);
  CPPUNIT_TEST(testSecretOffByOneCharacterRejected);
  CPPUNIT_TEST(testEmptyFieldsRoundTrip);
  CPPUNIT_TEST_SUITE_END();

public:
  void testRoundTrip() {
    const MediaUrlSigner signer{SECRET, DAY};
    const auto s = subject();
    const auto signed1 = signer.sign(s, NOW);
    CPPUNIT_ASSERT(signed1.has_value());
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Ok), int(signer.verify(s, signed1->exp, signed1->sig, NOW)));
  }

  void testSignatureShapeIsBase64UrlWithoutPadding() {
    const MediaUrlSigner signer{SECRET, DAY};
    for (uint64_t gen = 0; gen < 300; ++gen) {
      auto s = subject();
      s.generation = gen * 7919;
      const auto r = signer.sign(s, NOW + gen);
      CPPUNIT_ASSERT(r.has_value());
      CPPUNIT_ASSERT_EQUAL(size_t{22}, r->sig.size());
      CPPUNIT_ASSERT_EQUAL(MediaUrlSigner::SIG_CHARS, r->sig.size());
      for (const char c : r->sig) {
        CPPUNIT_ASSERT_MESSAGE("non base64url character in " + r->sig, isBase64UrlChar(c));
      }
      // 16 bytes = 128 bits: the 22nd character carries 2 data bits and 4 zero padding bits
      CPPUNIT_ASSERT_MESSAGE(
        "last character has non-zero padding bits: " + r->sig,
        std::string_view{"AQgw"}.find(r->sig.back()) != std::string_view::npos
      );
    }
  }

  void testSigningIsDeterministic() {
    const MediaUrlSigner a{SECRET, DAY};
    const MediaUrlSigner b{SECRET, DAY};
    const auto x = a.sign(subject(), NOW);
    const auto y = b.sign(subject(), NOW);
    CPPUNIT_ASSERT(x && y);
    CPPUNIT_ASSERT_EQUAL(x->exp, y->exp);
    CPPUNIT_ASSERT_EQUAL(x->sig, y->sig);
  }

  void testKnownVectors() {
    // Each vector is verified through verify(): a window around `exp` that contains now = exp - 100.
    for (const auto& v : KNOWN_VECTORS) {
      const MediaUrlSigner signer{v.secret, DAY};
      MediaUrlSigner::Subject s{*v.id, v.login, v.generation, v.tag};
      const uint64_t now = v.exp > 100 ? v.exp - 100 : 0;
      CPPUNIT_ASSERT_EQUAL_MESSAGE(
        std::string{"vector for login ["} + std::string{v.login} + "]",
        int(MediaUrlSigner::Result::Ok),
        int(signer.verify(s, v.exp, v.sig, now))
      );
    }
  }

  void testKnownVectorFromSign() {
    // ttl 86400 → bucket 21600; now 1700000123 → floor(now/21600)*21600 + 86400 = 1700071200
    const MediaUrlSigner signer{SECRET, DAY};
    const auto r = signer.sign(subject(), NOW);
    CPPUNIT_ASSERT(r.has_value());
    CPPUNIT_ASSERT_EQUAL(uint64_t{1700071200}, r->exp);
    CPPUNIT_ASSERT_EQUAL(std::string{"qYVTGDUckBpFkcmU--HYWg"}, r->sig);
  }

  void testKnownVectorShortTtl() {
    const MediaUrlSigner signer{SECRET, 4};
    MediaUrlSigner::Subject s{ID1, "alice", 5, "abcd"};
    const auto r = signer.sign(s, NOW);
    CPPUNIT_ASSERT(r.has_value());
    CPPUNIT_ASSERT_EQUAL(uint64_t{NOW + 4}, r->exp);
    CPPUNIT_ASSERT_EQUAL(std::string{"87Hoydl5HgapmZfNN2R-8Q"}, r->sig);
  }

  void testKeyIsIndependentOfTtl() {
    // The MAC does not include the ttl: a URL minted under ttl 864000 verifies under ttl 86400 except for the window.
    const MediaUrlSigner longTtl{SECRET, 864000};
    const MediaUrlSigner shortTtl{SECRET, DAY};
    const auto r = shortTtl.sign(subject(), NOW);
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Ok), int(longTtl.verify(subject(), r->exp, r->sig, NOW)));
  }

  void testDifferentSecretRejected() {
    const MediaUrlSigner signer{SECRET, DAY};
    const MediaUrlSigner rotated{OTHER_SECRET, DAY};
    const auto r = signer.sign(subject(), NOW);
    const auto r2 = rotated.sign(subject(), NOW);
    CPPUNIT_ASSERT_EQUAL(r->exp, r2->exp);
    CPPUNIT_ASSERT(r->sig != r2->sig);
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Invalid), int(rotated.verify(subject(), r->exp, r->sig, NOW)));
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Invalid), int(signer.verify(subject(), r2->exp, r2->sig, NOW)));
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Ok), int(rotated.verify(subject(), r2->exp, r2->sig, NOW)));
  }

  void testSecretOffByOneCharacterRejected() {
    const MediaUrlSigner signer{SECRET, DAY};
    const auto r = signer.sign(subject(), NOW);
    for (const std::string& other :
         {std::string{SECRET.substr(0, SECRET.size() - 1)},
          std::string{SECRET} + "!",
          std::string{"X"} + std::string{SECRET.substr(1)}}) {
      const MediaUrlSigner rotated{other, DAY};
      CPPUNIT_ASSERT_EQUAL_MESSAGE(
        "secret [" + other + "]",
        int(MediaUrlSigner::Result::Invalid),
        int(rotated.verify(subject(), r->exp, r->sig, NOW))
      );
    }
  }

  void testEmptyFieldsRoundTrip() {
    const MediaUrlSigner signer{SECRET, DAY};
    MediaUrlSigner::Subject s{ID1, "", 0, ""};
    const auto r = signer.sign(s, NOW);
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Ok), int(signer.verify(s, r->exp, r->sig, NOW)));
    CPPUNIT_ASSERT(r->sig != signer.sign(subject(), NOW)->sig);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(MediaUrlSignerTest);

int main() {
  CppUnit::TextUi::TestRunner runner;
  CppUnit::TestFactoryRegistry& reg = CppUnit::TestFactoryRegistry::getRegistry();
  runner.addTest(reg.makeTest());
  return runner.run() ? 0 : 1;
}
