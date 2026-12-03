// Team-lead rulings for plan 0023 step 1 (Accept semantics): specificity, first duplicate wins, HEIC family, dropped
// malformed elements.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <string>

#include "Support.h"

using namespace transcode_test;

namespace {

bool is(const Outcome& got, const Outcome& expected) {
  return sameResult(got, expected);
}

std::string msg(const std::string& what, const Outcome& got) {
  return what + ": got " + describe(got);
}

} // namespace

class AcceptRulingsTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(AcceptRulingsTest);
  CPPUNIT_TEST(testFirstOfEquallySpecificDuplicatesWins);
  CPPUNIT_TEST(testHeifAndHeicAcceptsAreInterchangeable);
  CPPUNIT_TEST(testSafariStyleExplicitHeicBeforeImageWildcard);
  CPPUNIT_TEST(testMalformedElementsAreDroppedIndividually);
  CPPUNIT_TEST(testNoValidElementMeansAbsent);
  CPPUNIT_TEST(testQZeroOnSpecificTypeBeatsWildcard);
  CPPUNIT_TEST(testQZeroOnWildcardDoesNotExcludeExplicitTypes);
  CPPUNIT_TEST_SUITE_END();

public:
  void testFirstOfEquallySpecificDuplicatesWins() {
    // Ruling 5.
    Outcome excluded = run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{"image/jpeg;q=0, image/jpeg"});
    CPPUNIT_ASSERT_MESSAGE(msg("q=0 first", excluded), is(excluded, expectError(406)));
    Outcome allowed = run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{"image/jpeg, image/jpeg;q=0"});
    CPPUNIT_ASSERT_MESSAGE(msg("q=0 second", allowed), is(allowed, expectOriginal()));
    Outcome png = run(Src::Png, Size::Thumb, Fmt::Auto, Accept{"image/png;q=0, image/png, image/jpeg"});
    CPPUNIT_ASSERT_MESSAGE(msg("png q=0 first", png), is(png, expectDerivative(Size::Thumb, Fmt::Jpeg)));
    Outcome wild = run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{"image/*;q=0, image/*, image/png"});
    CPPUNIT_ASSERT_MESSAGE(msg("wildcard dup", wild), is(wild, expectDerivative(Size::Full, Fmt::Png)));
    Outcome caseDup = run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{"IMAGE/JPEG;q=0, image/jpeg, image/png"});
    CPPUNIT_ASSERT_MESSAGE(msg("case dup", caseDup), is(caseDup, expectDerivative(Size::Full, Fmt::Png)));
  }

  void testHeifAndHeicAcceptsAreInterchangeable() {
    // Ruling 6: one family; wildcards still never select it.
    for (Src s : {Src::Heic, Src::Heif}) {
      for (const char* accept :
           {"image/heic", "image/heif", "image/heic;q=0, image/heif", "image/heif;q=0.2, image/jpeg"}) {
        Outcome got = run(s, Size::Full, Fmt::Auto, Accept{accept});
        CPPUNIT_ASSERT_MESSAGE(std::string(name(s)) + " '" + accept + "': " + describe(got), is(got, expectOriginal()));
      }
      Outcome none = run(s, Size::Full, Fmt::Auto, Accept{"image/heic;q=0, image/heif;q=0, image/jpeg"});
      CPPUNIT_ASSERT_MESSAGE(msg("both excluded", none), is(none, expectDerivative(Size::Full, Fmt::Jpeg)));
      Outcome wild = run(s, Size::Full, Fmt::Auto, Accept{"image/*, */*"});
      CPPUNIT_ASSERT_MESSAGE(msg("wildcards", wild), is(wild, expectDerivative(Size::Full, Fmt::Jpeg)));
    }
  }

  void testSafariStyleExplicitHeicBeforeImageWildcard() {
    const Accept accept{"image/heic, image/*;q=0.8"};
    CPPUNIT_ASSERT(is(run(Src::Heic, Size::Full, Fmt::Auto, accept), expectOriginal()));
    CPPUNIT_ASSERT(is(run(Src::Heif, Size::Full, Fmt::Auto, accept), expectOriginal()));
    CPPUNIT_ASSERT(is(run(Src::Heic, Size::Thumb, Fmt::Auto, accept), expectDerivative(Size::Thumb, Fmt::Jpeg)));
  }

  void testMalformedElementsAreDroppedIndividually() {
    // Ruling 4: a bad q drops that element only; siblings count. Dropped jpeg => only png acceptable.
    for (const char* bad :
         {"image/jpeg;q=abc",
          "image/jpeg;q=1.5",
          "image/jpeg;q=-1",
          "image/jpeg;q=1.0001",
          "image/jpeg;q=0.0001",
          "image/jpeg;q=0.1234"}) {
      std::string accept = std::string(bad) + ", image/png";
      Outcome jpeg = run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{accept});
      CPPUNIT_ASSERT_MESSAGE(accept + ": " + describe(jpeg), is(jpeg, expectDerivative(Size::Full, Fmt::Png)));
      Outcome png = run(Src::Png, Size::Full, Fmt::Auto, Accept{accept});
      CPPUNIT_ASSERT_MESSAGE(accept + ": " + describe(png), is(png, expectOriginal()));
    }
    // A malformed q=0 look-alike does not exclude anything else.
    Outcome heic = run(Src::Heic, Size::Full, Fmt::Auto, Accept{"image/jpeg;q=abc, image/heic"});
    CPPUNIT_ASSERT_MESSAGE(describe(heic), is(heic, expectOriginal()));
    // Empty elements are skipped.
    Outcome empty = run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{",,image/jpeg,,"});
    CPPUNIT_ASSERT_MESSAGE(describe(empty), is(empty, expectOriginal()));
  }

  void testNoValidElementMeansAbsent() {
    // Ruling 4: empty / whitespace / all-garbage headers behave like `*/*`.
    for (const char* accept :
         {"",
          " ",
          "\t",
          ",",
          ",,,",
          " , , ",
          ";",
          ";q=0",
          "garbage",
          "image/jpeg;q=abc",
          "q=0",
          "///",
          "image/jpeg;q=2, image/png;q=-1"}) {
      for (Src s : {Src::Jpeg, Src::Png, Src::Heic, Src::Nef}) {
        for (Size sz : {Size::Thumb, Size::Preview, Size::Full}) {
          Outcome got = run(s, sz, Fmt::Auto, Accept{accept});
          Outcome absent = run(s, sz, Fmt::Auto);
          CPPUNIT_ASSERT_MESSAGE(
            std::string("'") + accept + "' " + name(s) + " " + name(sz) + ": " + describe(got) + " vs absent " +
              describe(absent),
            is(got, absent)
          );
        }
      }
    }
  }

  void testQZeroOnSpecificTypeBeatsWildcard() {
    for (const char* accept : {"image/jpeg;q=0, image/*", "image/*, image/jpeg;q=0", "image/jpeg;q=0, */*"}) {
      CPPUNIT_ASSERT_MESSAGE(
        accept, is(run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{accept}), expectDerivative(Size::Full, Fmt::Png))
      );
      CPPUNIT_ASSERT_MESSAGE(
        accept, is(run(Src::Heic, Size::Thumb, Fmt::Auto, Accept{accept}), expectDerivative(Size::Thumb, Fmt::Png))
      );
    }
    for (const char* accept : {"image/png;q=0, image/*", "*/*, image/png;q=0"}) {
      CPPUNIT_ASSERT_MESSAGE(
        accept, is(run(Src::Png, Size::Full, Fmt::Auto, Accept{accept}), expectDerivative(Size::Full, Fmt::Jpeg))
      );
    }
  }

  void testQZeroOnWildcardDoesNotExcludeExplicitTypes() {
    for (const char* accept : {"image/jpeg, image/*;q=0", "image/*;q=0, image/jpeg", "image/jpeg, */*;q=0"}) {
      CPPUNIT_ASSERT_MESSAGE(accept, is(run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{accept}), expectOriginal()));
      CPPUNIT_ASSERT_MESSAGE(
        accept, is(run(Src::Png, Size::Thumb, Fmt::Auto, Accept{accept}), expectDerivative(Size::Thumb, Fmt::Jpeg))
      );
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(AcceptRulingsTest);
