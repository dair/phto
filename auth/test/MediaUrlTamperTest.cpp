// auth_media_url_tests — MediaUrlTamperTest: every signed field is bound, malformed and non-canonical signatures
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

class MediaUrlTamperTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(MediaUrlTamperTest);
  CPPUNIT_TEST(testTamperId);
  CPPUNIT_TEST(testTamperLogin);
  CPPUNIT_TEST(testTamperExp);
  CPPUNIT_TEST(testTamperGeneration);
  CPPUNIT_TEST(testTamperCredentialTag);
  CPPUNIT_TEST(testTamperEveryCharacterOfSig);
  CPPUNIT_TEST(testNonCanonicalLastCharacterRejected);
  CPPUNIT_TEST(testFieldsAreNotInterchangeable);
  CPPUNIT_TEST(testMalformedSignatures);
  CPPUNIT_TEST(testSignatureFromAnotherSubjectRejected);
  CPPUNIT_TEST(testNewlineInAFieldIsRejected);
  CPPUNIT_TEST_SUITE_END();

public:
  void testTamperId() {
    const MediaUrlSigner signer{SECRET, DAY};
    const auto r = signer.sign(subject(), NOW);
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Invalid), int(signer.verify(subject(ID2), r->exp, r->sig, NOW)));
    std::string oneNibble = ID1;
    oneNibble.back() = oneNibble.back() == 'f' ? 'e' : 'f';
    CPPUNIT_ASSERT_EQUAL(
      int(MediaUrlSigner::Result::Invalid), int(signer.verify(subject(oneNibble), r->exp, r->sig, NOW))
    );
  }

  void testTamperLogin() {
    const MediaUrlSigner signer{SECRET, DAY};
    const auto r = signer.sign(subject(), NOW);
    for (const std::string_view other : {"bob", "alic", "alice ", "Alice", "ALICE", "alice@", "", "alicf"}) {
      CPPUNIT_ASSERT_EQUAL_MESSAGE(
        std::string{"login ["} + std::string{other} + "]",
        int(MediaUrlSigner::Result::Invalid),
        int(signer.verify(subject({}, other), r->exp, r->sig, NOW))
      );
    }
  }

  void testTamperExp() {
    const MediaUrlSigner signer{SECRET, DAY};
    const auto r = signer.sign(subject(), NOW);
    for (const uint64_t exp : {r->exp - 1, r->exp + 1, r->exp + BUCKET, r->exp - BUCKET, uint64_t{0}, r->exp ^ 1}) {
      CPPUNIT_ASSERT_EQUAL_MESSAGE(
        "exp " + std::to_string(exp),
        int(MediaUrlSigner::Result::Invalid),
        int(signer.verify(subject(), exp, r->sig, NOW))
      );
    }
  }

  void testTamperGeneration() {
    const MediaUrlSigner signer{SECRET, DAY};
    const auto r = signer.sign(subject(), NOW);
    for (const uint64_t gen : {uint64_t{1700000001}, uint64_t{1699999999}, uint64_t{0}, U64_MAX}) {
      auto s = subject();
      s.generation = gen;
      CPPUNIT_ASSERT_EQUAL_MESSAGE(
        "generation " + std::to_string(gen),
        int(MediaUrlSigner::Result::Invalid),
        int(signer.verify(s, r->exp, r->sig, NOW))
      );
    }
  }

  void testTamperCredentialTag() {
    const MediaUrlSigner signer{SECRET, DAY};
    const auto r = signer.sign(subject(), NOW);
    for (const std::string_view tag :
         {"0123456789abcdee", "1123456789abcdef", "0123456789abcde", "0123456789abcdef0", ""}) {
      auto s = subject();
      s.credentialTag = tag;
      CPPUNIT_ASSERT_EQUAL_MESSAGE(
        "tag [" + std::string{tag} + "]",
        int(MediaUrlSigner::Result::Invalid),
        int(signer.verify(s, r->exp, r->sig, NOW))
      );
    }
  }

  void testTamperEveryCharacterOfSig() {
    const MediaUrlSigner signer{SECRET, DAY};
    const auto r = signer.sign(subject(), NOW);
    CPPUNIT_ASSERT_EQUAL(size_t{22}, r->sig.size());
    for (size_t i = 0; i < r->sig.size(); ++i) {
      std::string bad = r->sig;
      bad[i] = flipMsb(bad[i]);
      CPPUNIT_ASSERT_MESSAGE("flip changed nothing", bad != r->sig);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(
        "flipped sig character " + std::to_string(i),
        int(MediaUrlSigner::Result::Invalid),
        int(signer.verify(subject(), r->exp, bad, NOW))
      );
    }
  }

  void testNonCanonicalLastCharacterRejected() {
    // The 22nd character encodes 2 data bits + 4 padding bits. A text that decodes to the same 16 bytes but differs
    // in the padding bits is a different string; the signer compares the encoded text, so it is rejected.
    const MediaUrlSigner signer{SECRET, DAY};
    const auto r = signer.sign(subject(), NOW);
    std::string alt = r->sig;
    alt.back() = ALPHABET[ALPHABET.find(alt.back()) + 1]; // the 4 zero padding bits become 0001: same 16 bytes
    CPPUNIT_ASSERT(alt != r->sig);
    CPPUNIT_ASSERT(isBase64UrlChar(alt.back()));
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Invalid), int(signer.verify(subject(), r->exp, alt, NOW)));
  }

  void testFieldsAreNotInterchangeable() {
    // id and login swapped: the separator keeps field boundaries
    const MediaUrlSigner signer{SECRET, DAY};
    MediaUrlSigner::Subject a{"aa", "bb", 1, "t"};
    MediaUrlSigner::Subject b{"bb", "aa", 1, "t"};
    const auto ra = signer.sign(a, NOW);
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Invalid), int(signer.verify(b, ra->exp, ra->sig, NOW)));
    // generation and tag moved across the boundary: "1" + "23" vs "12" + "3"
    MediaUrlSigner::Subject c{ID1, "alice", 1, "23"};
    MediaUrlSigner::Subject d{ID1, "alice", 12, "3"};
    const auto rc = signer.sign(c, NOW);
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Invalid), int(signer.verify(d, rc->exp, rc->sig, NOW)));
    // login/exp boundary: "alice" + exp vs "alice1" + shorter exp can not collide
    MediaUrlSigner::Subject e{ID1, "alice1", 1, "t"};
    MediaUrlSigner::Subject f{ID1, "alice", 1, "t"};
    const auto re = signer.sign(e, NOW);
    CPPUNIT_ASSERT_EQUAL(int(MediaUrlSigner::Result::Invalid), int(signer.verify(f, re->exp, re->sig, NOW)));
  }

  void testMalformedSignatures() {
    const MediaUrlSigner signer{SECRET, DAY};
    const auto r = signer.sign(subject(), NOW);
    const std::string good = r->sig;
    auto rejected = [&](const std::string& sig, const std::string& what) {
      CPPUNIT_ASSERT_EQUAL_MESSAGE(
        what, int(MediaUrlSigner::Result::Invalid), int(signer.verify(subject(), r->exp, sig, NOW))
      );
    };
    rejected("", "empty");
    rejected(good.substr(0, 21), "21 chars");
    rejected(good.substr(0, 11), "first 8 bytes (11 chars)");
    rejected(good + "A", "23 chars");
    rejected(good + good, "44 chars");
    rejected(good.substr(0, 20) + "==", "padded");
    rejected(good + "==", "padded after the full text");
    rejected(good.substr(0, 21) + "+", "standard-alphabet '+'");
    rejected(good.substr(0, 21) + "/", "standard-alphabet '/'");
    rejected(std::string(22, 'A'), "all A");
    rejected(std::string(22, '0'), "all zero digits");
    rejected(std::string(22, '-'), "all dashes");
    rejected(" " + good.substr(0, 21), "leading space, same length");
    rejected(good.substr(0, 21) + " ", "trailing space, same length");
    rejected(good.substr(0, 21) + "\n", "trailing newline, same length");
    rejected(std::string(22, '\0'), "22 NUL bytes");
    std::string withNul = good;
    withNul[10] = '\0';
    rejected(withNul, "embedded NUL");
    std::string lowered = good;
    for (char& c : lowered) {
      c = (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : (c >= 'a' && c <= 'z') ? static_cast<char>(c - 32) : c;
    }
    rejected(lowered, "case-swapped");
    rejected("%41%41%41%41%41%41%41%41%41%41%41", "percent-encoded text");
    rejected(std::string(32, 'a'), "32 hex-looking chars");
    std::string highBit = good;
    highBit[3] = static_cast<char>(0xC3);
    rejected(highBit, "non-ASCII byte");
  }

  void testSignatureFromAnotherSubjectRejected() {
    const MediaUrlSigner signer{SECRET, DAY};
    const auto alice = signer.sign(subject({}, "alice"), NOW);
    const auto bob = signer.sign(subject({}, "bob"), NOW);
    const auto item2 = signer.sign(subject(ID2), NOW);
    CPPUNIT_ASSERT(alice->sig != bob->sig);
    CPPUNIT_ASSERT(alice->sig != item2->sig);
    CPPUNIT_ASSERT_EQUAL(
      int(MediaUrlSigner::Result::Invalid), int(signer.verify(subject({}, "alice"), alice->exp, bob->sig, NOW))
    );
    CPPUNIT_ASSERT_EQUAL(
      int(MediaUrlSigner::Result::Invalid), int(signer.verify(subject(), alice->exp, item2->sig, NOW))
    );
  }

  void testNewlineInAFieldIsRejected() {
    // sign() does not police fields, verify() refuses any field with '\n' so two field splits can not share a message
    const MediaUrlSigner signer{SECRET, DAY};
    for (int which = 0; which < 3; ++which) {
      auto s = subject();
      const std::string bad = "x\ny";
      if (which == 0) {
        s.id = bad;
      } else if (which == 1) {
        s.login = bad;
      } else {
        s.credentialTag = bad;
      }
      const auto r = signer.sign(s, NOW);
      CPPUNIT_ASSERT(r.has_value());
      CPPUNIT_ASSERT_EQUAL_MESSAGE(
        "field #" + std::to_string(which),
        int(MediaUrlSigner::Result::Invalid),
        int(signer.verify(s, r->exp, r->sig, NOW))
      );
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(MediaUrlTamperTest);
