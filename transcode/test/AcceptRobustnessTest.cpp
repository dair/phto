// Accept is untrusted input (plan 0023 §5, §8.4): parsing must never throw or crash, and results must be sane.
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

bool is(const Outcome& got, const Outcome& expected) {
  return sameResult(got, expected);
}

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

class AcceptRobustnessTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(AcceptRobustnessTest);
  CPPUNIT_TEST(testQZeroSpellings);
  CPPUNIT_TEST(testQParameterCaseAndSpacing);
  CPPUNIT_TEST(testQAfterOtherParameters);
  CPPUNIT_TEST(testMediaTypeParametersAreIgnored);
  CPPUNIT_TEST(testMediaTypeIsCaseInsensitive);
  CPPUNIT_TEST(testWhitespaceAroundElements);
  CPPUNIT_TEST(testMalformedQKeepsNeighboursWorking);
  CPPUNIT_TEST(testMalformedQIsSane);
  CPPUNIT_TEST(testEmptyElementsAreSkipped);
  CPPUNIT_TEST(testTrailingAndLeadingCommas);
  CPPUNIT_TEST(testCommaOnlyAndEmptyHeadersAreSane);
  CPPUNIT_TEST(testDuplicateTypes);
  CPPUNIT_TEST(testConflictingDuplicatesAreSane);
  CPPUNIT_TEST(testMalformedMediaTypesAreSane);
  CPPUNIT_TEST_SUITE_END();

public:
  void testQZeroSpellings() {
    // Each of these excludes image/jpeg; image/png makes the JPEG source need a PNG derivative.
    for (const char* jpeg :
         {"image/jpeg;q=0",
          "image/jpeg;q=0.0",
          "image/jpeg;q=0.00",
          "image/jpeg;q=0.000",
          "image/jpeg; q=0",
          "image/jpeg ;q=0",
          "image/jpeg ; q=0",
          "image/jpeg;Q=0"}) {
      std::string accept = std::string(jpeg) + ", image/png";
      Outcome got = run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{accept});
      CPPUNIT_ASSERT_MESSAGE(accept + ": got " + describe(got), is(got, expectDerivative(Size::Full, Fmt::Png)));
    }
  }

  void testQParameterCaseAndSpacing() {
    for (const char* accept :
         {"image/jpeg;q=0.5",
          "image/jpeg; q=0.5",
          "image/jpeg ;q=0.5",
          "image/jpeg;Q=0.5",
          "image/jpeg ; Q=0.5",
          "image/jpeg;\tq=0.5",
          "image/jpeg;  q=0.5  "}) {
      Outcome got = run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{accept});
      CPPUNIT_ASSERT_MESSAGE(std::string(accept) + ": got " + describe(got), is(got, expectOriginal()));
    }
  }

  void testQAfterOtherParameters() {
    Outcome excluded = run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{"image/jpeg;level=1;q=0, image/png"});
    CPPUNIT_ASSERT_MESSAGE(describe(excluded), is(excluded, expectDerivative(Size::Full, Fmt::Png)));
    Outcome accepted = run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{"image/jpeg;level=1;q=0.4;ext=x"});
    CPPUNIT_ASSERT_MESSAGE(describe(accepted), is(accepted, expectOriginal()));
  }

  void testMediaTypeParametersAreIgnored() {
    Outcome got = run(Src::Png, Size::Full, Fmt::Auto, Accept{"image/png;profile=\"x\""});
    CPPUNIT_ASSERT_MESSAGE(describe(got), is(got, expectOriginal()));
    Outcome heic = run(Src::Heic, Size::Full, Fmt::Auto, Accept{"image/heic;foo=bar"});
    CPPUNIT_ASSERT_MESSAGE(describe(heic), is(heic, expectOriginal()));
  }

  void testMediaTypeIsCaseInsensitive() {
    for (const char* accept : {"IMAGE/JPEG", "Image/Jpeg", "image/JPEG", "iMaGe/jPeG"}) {
      Outcome got = run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{accept});
      CPPUNIT_ASSERT_MESSAGE(accept, is(got, expectOriginal()));
    }
    for (const char* accept : {"IMAGE/HEIC", "Image/Heic", "IMAGE/heic"}) {
      Outcome got = run(Src::Heic, Size::Full, Fmt::Auto, Accept{accept});
      CPPUNIT_ASSERT_MESSAGE(accept, is(got, expectOriginal()));
    }
    for (const char* accept : {"IMAGE/*", "Image/*", "*/*"}) {
      Outcome got = run(Src::Heic, Size::Full, Fmt::Auto, Accept{accept});
      CPPUNIT_ASSERT_MESSAGE(accept, is(got, expectDerivative(Size::Full, Fmt::Jpeg)));
    }
    Outcome excluded = run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{"IMAGE/JPEG;Q=0, IMAGE/PNG"});
    CPPUNIT_ASSERT_MESSAGE(describe(excluded), is(excluded, expectDerivative(Size::Full, Fmt::Png)));
  }

  void testWhitespaceAroundElements() {
    for (const char* accept :
         {"  image/jpeg  ",
          "\timage/jpeg\t",
          " image/png ,  image/jpeg ",
          "image/png,image/jpeg",
          "image/png ,\timage/jpeg"}) {
      Outcome got = run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{accept});
      CPPUNIT_ASSERT_MESSAGE(std::string("'") + accept + "': " + describe(got), is(got, expectOriginal()));
    }
  }

  void testMalformedQKeepsNeighboursWorking() {
    // Whatever happens to the malformed element, the well-formed image/png survives.
    for (const char* bad :
         {"image/jpeg;q=abc",
          "image/jpeg;q=",
          "image/jpeg;q=-1",
          "image/jpeg;q=1.5",
          "image/jpeg;q=2",
          "image/jpeg;q=0.5.5",
          "image/jpeg;q=1e0",
          "image/jpeg;q=NaN",
          "image/jpeg;q=;;",
          "image/jpeg;q",
          "image/jpeg;q==0",
          "image/jpeg;q=0x1",
          "image/jpeg;q=+1",
          "image/jpeg;q= "}) {
      std::string accept = std::string(bad) + ", image/png";
      Outcome got = run(Src::Png, Size::Thumb, Fmt::Auto, Accept{accept});
      CPPUNIT_ASSERT_MESSAGE(accept + ": got " + describe(got), is(got, expectDerivative(Size::Thumb, Fmt::Png)));
      // And a trailing well-formed png also survives.
      std::string accept2 = "image/png, " + std::string(bad);
      Outcome got2 = run(Src::Png, Size::Thumb, Fmt::Auto, Accept{accept2});
      CPPUNIT_ASSERT_MESSAGE(accept2 + ": got " + describe(got2), is(got2, expectDerivative(Size::Thumb, Fmt::Png)));
    }
  }

  void testMalformedQIsSane() {
    // Ruling 4 pins the exact semantics in AcceptNegotiationTest; here only legality over many shapes.
    for (const char* accept :
         {"image/jpeg;q=abc",
          "image/jpeg;q=",
          "image/jpeg;q=-1",
          "image/jpeg;q=1.5",
          "image/jpeg;q=99999999999999999999",
          "image/jpeg;q=0.0001",
          "image/jpeg;q=.5",
          "image/jpeg;q=0.",
          "image/jpeg;q=1.",
          "image/jpeg;q=\"0\"",
          "image/jpeg;q=0;q=1",
          "image/jpeg;q=1;q=0",
          "*/*;q=abc",
          "image/*;q=-0"}) {
      expectSaneEverywhere(accept);
    }
  }

  void testEmptyElementsAreSkipped() {
    for (const char* accept : {
           "image/png,,image/jpeg", "image/png, ,image/jpeg", "image/png,\t,\t,image/jpeg", "image/png,,,,,image/jpeg"
         }) {
      Outcome got = run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{accept});
      CPPUNIT_ASSERT_MESSAGE(accept, is(got, expectOriginal()));
    }
  }

  void testTrailingAndLeadingCommas() {
    for (const char* accept :
         {"image/jpeg,", "image/jpeg,,", "image/jpeg, ", ",image/jpeg", ", image/jpeg", ",,image/jpeg,,"}) {
      Outcome got = run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{accept});
      CPPUNIT_ASSERT_MESSAGE(std::string("'") + accept + "': " + describe(got), is(got, expectOriginal()));
    }
    Outcome heic = run(Src::Heic, Size::Full, Fmt::Auto, Accept{"image/heic,"});
    CPPUNIT_ASSERT_MESSAGE(describe(heic), is(heic, expectOriginal()));
  }

  void testCommaOnlyAndEmptyHeadersAreSane() {
    // Spec is silent: a present-but-empty Accept could mean "*/*" or "nothing". Only require a legal outcome.
    for (const char* accept : {"", " ", "\t", ",", ",,,", " , , ", ";", ";q=0", ",;q=1,"}) {
      expectSaneEverywhere(accept);
    }
  }

  void testDuplicateTypes() {
    for (const char* accept :
         {"image/jpeg, image/jpeg",
          "image/jpeg;q=0.5, image/jpeg;q=0.9",
          "image/jpeg, IMAGE/JPEG",
          "image/jpeg, image/jpeg, image/jpeg, image/jpeg"}) {
      Outcome got = run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{accept});
      CPPUNIT_ASSERT_MESSAGE(accept, is(got, expectOriginal()));
    }
    Outcome heic = run(Src::Heic, Size::Full, Fmt::Auto, Accept{"image/heic, image/heic"});
    CPPUNIT_ASSERT_MESSAGE(describe(heic), is(heic, expectOriginal()));
    Outcome zeroTwice = run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{"image/jpeg;q=0, image/jpeg;q=0, image/png"});
    CPPUNIT_ASSERT_MESSAGE(describe(zeroTwice), is(zeroTwice, expectDerivative(Size::Full, Fmt::Png)));
  }

  void testConflictingDuplicatesAreSane() {
    // Spec is silent on which duplicate wins. Only require a legal outcome.
    for (const char* accept :
         {"image/jpeg;q=0, image/jpeg",
          "image/jpeg, image/jpeg;q=0",
          "image/png;q=0, image/png;q=1",
          "image/jpeg;q=0, IMAGE/JPEG;q=1",
          "*/*;q=0, */*"}) {
      expectSaneEverywhere(accept);
    }
  }

  void testMalformedMediaTypesAreSane() {
    for (const char* accept :
         {"image",
          "image/",
          "/jpeg",
          "/",
          "//",
          "image//jpeg",
          "image/jpeg/extra",
          "*",
          "*/",
          "/*",
          "image/*/*",
          "*/jpeg",
          "image/j peg",
          "image /jpeg",
          "image/ jpeg",
          "=",
          "q=0",
          "image/jpeg;",
          "image/jpeg;;;",
          ";;;",
          "image/jpeg;=",
          "image/jpeg;=0",
          "image/;q=0",
          "image/*;q",
          "image/\"jpeg\"",
          "image/jpeg\r\nX-Injected: 1",
          "image/jpeg\n",
          "(image/jpeg)",
          "image/jpeg, image",
          "image, image/png"}) {
      expectSaneEverywhere(accept);
    }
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

CPPUNIT_TEST_SUITE_REGISTRATION(AcceptRobustnessTest);
