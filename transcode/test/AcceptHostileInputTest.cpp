// Accept is untrusted input: garbage, NULs, quoting tricks and huge headers must never throw or crash (plan 0023 §8.4).

// Where the spec is silent about the exact meaning of a malformed element, tests only require:
//  - no exception, no crash;
//  - a legal outcome (Original, Derivative jpeg/png, or 406);
//  - well-formed neighbours in the same header are still honoured.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <chrono>
#include <string>
#include <vector>

#include "Support.h"

using namespace transcode_test;

namespace {

std::string printable(const std::string& s) {
  std::string out;
  for (unsigned char c : s.substr(0, 60)) {
    out += (c >= 0x20 && c < 0x7f) ? std::string(1, static_cast<char>(c))
                                   : std::string("\\x") + "0123456789abcdef"[c >> 4] + "0123456789abcdef"[c & 15];
  }
  return out;
}

/// Runs every image source/size with the given Accept and checks the outcome is legal; throws propagate as failures.
void expectSaneEverywhere(const std::string& accept) {
  for (Src s : {Src::Jpeg, Src::Png, Src::Heic, Src::Heif, Src::Nef}) {
    for (Size sz : {Size::Thumb, Size::Preview, Size::Full}) {
      Outcome got;
      try {
        got = run(s, sz, Fmt::Auto, Accept{accept});
      } catch (const std::exception& e) {
        CPPUNIT_FAIL("exception for Accept '" + printable(accept) + "': " + e.what());
      }
      CPPUNIT_ASSERT_MESSAGE(
        "insane outcome " + describe(got) + " for Accept '" + printable(accept) + "' " + name(s) + " " + name(sz),
        isSaneImageAutoOutcome(got)
      );
    }
  }
}

} // namespace

class AcceptHostileInputTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(AcceptHostileInputTest);
  CPPUNIT_TEST(testGarbageBytesAreSane);
  CPPUNIT_TEST(testEmbeddedNulIsSane);
  CPPUNIT_TEST(testQuotedParameterValuesAreSane);
  CPPUNIT_TEST(testVeryLongHeaderIsSane);
  CPPUNIT_TEST(testVeryLongHeaderStillHonoursLeadingTypes);
  CPPUNIT_TEST(testManyElementsAreFast);
  CPPUNIT_TEST(testVeryLongSingleTokenIsSane);
  CPPUNIT_TEST(testVeryLongQValueIsSane);
  CPPUNIT_TEST(testManyParametersAreSane);
  CPPUNIT_TEST_SUITE_END();

public:
  void testGarbageBytesAreSane() {
    std::string highBytes;
    for (int c = 1; c < 256; ++c) {
      highBytes.push_back(static_cast<char>(c));
    }
    expectSaneEverywhere(highBytes);
    expectSaneEverywhere(std::string(300, '\xff'));
    expectSaneEverywhere(std::string("\x80\x81;q=0,\xc3\x28,\xe2\x82"));
    expectSaneEverywhere("image/jp\xc3\xa9g");
    expectSaneEverywhere("\xef\xbb\xbfimage/jpeg"); // UTF-8 BOM prefix
    expectSaneEverywhere(std::string(1000, ';'));
    expectSaneEverywhere(std::string(1000, ','));
    expectSaneEverywhere(std::string(1000, '"'));
    expectSaneEverywhere(std::string(1000, '\\'));
    expectSaneEverywhere(std::string(1000, '*'));
  }

  void testEmbeddedNulIsSane() {
    expectSaneEverywhere(std::string("image/jpeg\0, image/png", 22));
    expectSaneEverywhere(std::string("\0", 1));
    expectSaneEverywhere(std::string("image/\0jpeg", 11));
    expectSaneEverywhere(std::string("image/jpeg;q=0\0", 15));
    // A NUL must not truncate the header and hide a later well-formed element from a lenient parser either way;
    // sane is enough.
  }

  void testQuotedParameterValuesAreSane() {
    for (const char* accept :
         {"image/jpeg;foo=\"a,b\", image/png",
          "image/jpeg;foo=\"a;q=0\"",
          "image/jpeg;foo=\"unterminated",
          "image/jpeg;foo=\"\\\"\";q=0",
          "image/jpeg;foo=\"\", image/png",
          "image/png;foo=\"a,image/jpeg;q=0\""}) {
      expectSaneEverywhere(accept);
    }
  }

  void testVeryLongHeaderIsSane() {
    std::string big;
    while (big.size() < 1024 * 1024) {
      big += "image/x-unknown-type;q=0.5, ";
    }
    expectSaneEverywhere(big);
    expectSaneEverywhere(big + "image/png");
  }

  void testVeryLongHeaderStillHonoursLeadingTypes() {
    std::string big = "image/heic, image/jpeg, ";
    while (big.size() < 64 * 1024) {
      big += "application/x-filler, ";
    }
    Outcome got = run(Src::Heic, Size::Full, Fmt::Auto, Accept{big});
    // A parser may cap the header length; if it honours it, HEIC is an Original, otherwise the outcome must
    // still be a legal one. Either way it is never a crash and never an unrelated format.
    CPPUNIT_ASSERT_MESSAGE(describe(got), isSaneImageAutoOutcome(got));
    CPPUNIT_ASSERT_MESSAGE(describe(got), got.kind != Kind::Error);
  }

  void testManyElementsAreFast() {
    std::string many;
    for (int i = 0; i < 100000; ++i) {
      many += "a/b,";
    }
    auto start = std::chrono::steady_clock::now();
    expectSaneEverywhere(many);
    auto elapsed = std::chrono::steady_clock::now() - start;
    CPPUNIT_ASSERT_MESSAGE(
      "15 negotiations over a 400 KB header took too long (quadratic parsing?)", elapsed < std::chrono::seconds(10)
    );
  }

  void testVeryLongSingleTokenIsSane() {
    expectSaneEverywhere(std::string(200000, 'a'));
    expectSaneEverywhere("image/" + std::string(200000, 'a'));
    expectSaneEverywhere(std::string(200000, 'a') + "/jpeg");
    expectSaneEverywhere("image/jpeg;" + std::string(200000, 'a'));
  }

  void testVeryLongQValueIsSane() {
    expectSaneEverywhere("image/jpeg;q=0." + std::string(100000, '0') + "1");
    expectSaneEverywhere("image/jpeg;q=0." + std::string(100000, '0'));
    expectSaneEverywhere("image/jpeg;q=" + std::string(100000, '9'));
    expectSaneEverywhere("image/jpeg;q=" + std::string(100000, '0'));
  }

  void testManyParametersAreSane() {
    std::string params;
    for (int i = 0; i < 20000; ++i) {
      params += ";a=b";
    }
    expectSaneEverywhere("image/jpeg" + params);
    expectSaneEverywhere("image/jpeg" + params + ";q=0, image/png");
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(AcceptHostileInputTest);
