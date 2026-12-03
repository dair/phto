// Plan 0023 §5.2: how an explicit Accept header resolves format=auto.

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

class AcceptNegotiationTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(AcceptNegotiationTest);
  CPPUNIT_TEST(testAbsentAcceptBehavesAsAnyType);
  CPPUNIT_TEST(testExplicitJpegOnlyMakesPngSourceUseJpeg);
  CPPUNIT_TEST(testExplicitPngOnlyMakesJpegSourceUsePng);
  CPPUNIT_TEST(testExplicitPngOnlyForJpegFullIsPngDerivative);
  CPPUNIT_TEST(testSourceMimeExplicitlyListedGivesOriginalAtFull);
  CPPUNIT_TEST(testExplicitHeicGivesOriginalHeicAtFull);
  CPPUNIT_TEST(testExplicitHeicDoesNotAffectThumbs);
  CPPUNIT_TEST(testExplicitHeicOnlyAcceptsNothingForThumbs);
  CPPUNIT_TEST(testExplicitNefMimeGivesOriginalNef);
  CPPUNIT_TEST(testHeicAcceptDoesNotApplyToOtherSources);
  CPPUNIT_TEST(testHeifSourceMatchesHeicMime);
  CPPUNIT_TEST(testWildcardsNeverSelectHeicOrNef);
  CPPUNIT_TEST(testWildcardsAcceptBothJpegAndPng);
  CPPUNIT_TEST(testImageWildcardWithQZeroExcludesEverything);
  CPPUNIT_TEST(testQZeroExcludesExplicitType);
  CPPUNIT_TEST(testQZeroOnHeicFallsBackToJpegDerivative);
  CPPUNIT_TEST(testPositiveQIsAcceptable);
  CPPUNIT_TEST(testQDoesNotRankAgainstSourcePreference);
  CPPUNIT_TEST(testOrderInHeaderDoesNotMatter);
  CPPUNIT_TEST(testNonImageTypesAreIgnored);
  CPPUNIT_TEST(testVideoWildcardDoesNotMakeImagesAcceptable);
  CPPUNIT_TEST(testPngSourceFallsBackToJpegWhenPngExcluded);
  CPPUNIT_TEST(testJpegSourceFallsBackToPngWhenJpegExcluded);
  CPPUNIT_TEST_SUITE_END();

public:
  void testAbsentAcceptBehavesAsAnyType() {
    for (Src s : {Src::Jpeg, Src::Png, Src::Heic, Src::Heif, Src::Nef}) {
      for (Size sz : {Size::Thumb, Size::Preview, Size::Full}) {
        CPPUNIT_ASSERT_MESSAGE(
          std::string(name(s)) + " " + name(sz), is(run(s, sz, Fmt::Auto), run(s, sz, Fmt::Auto, Accept{"*/*"}))
        );
      }
    }
  }

  void testExplicitJpegOnlyMakesPngSourceUseJpeg() {
    CPPUNIT_ASSERT(
      is(run(Src::Png, Size::Thumb, Fmt::Auto, Accept{"image/jpeg"}), expectDerivative(Size::Thumb, Fmt::Jpeg))
    );
    CPPUNIT_ASSERT(
      is(run(Src::Png, Size::Preview, Fmt::Auto, Accept{"image/jpeg"}), expectDerivative(Size::Preview, Fmt::Jpeg))
    );
    CPPUNIT_ASSERT(
      is(run(Src::Png, Size::Full, Fmt::Auto, Accept{"image/jpeg"}), expectDerivative(Size::Full, Fmt::Jpeg))
    );
  }

  void testExplicitPngOnlyMakesJpegSourceUsePng() {
    CPPUNIT_ASSERT(
      is(run(Src::Jpeg, Size::Thumb, Fmt::Auto, Accept{"image/png"}), expectDerivative(Size::Thumb, Fmt::Png))
    );
    CPPUNIT_ASSERT(
      is(run(Src::Heic, Size::Preview, Fmt::Auto, Accept{"image/png"}), expectDerivative(Size::Preview, Fmt::Png))
    );
    CPPUNIT_ASSERT(
      is(run(Src::Nef, Size::Thumb, Fmt::Auto, Accept{"image/png"}), expectDerivative(Size::Thumb, Fmt::Png))
    );
  }

  void testExplicitPngOnlyForJpegFullIsPngDerivative() {
    CPPUNIT_ASSERT(
      is(run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{"image/png"}), expectDerivative(Size::Full, Fmt::Png))
    );
    CPPUNIT_ASSERT(
      is(run(Src::Heic, Size::Full, Fmt::Auto, Accept{"image/png"}), expectDerivative(Size::Full, Fmt::Png))
    );
  }

  void testSourceMimeExplicitlyListedGivesOriginalAtFull() {
    CPPUNIT_ASSERT(is(run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{"image/jpeg"}), expectOriginal()));
    CPPUNIT_ASSERT(is(run(Src::Png, Size::Full, Fmt::Auto, Accept{"image/png"}), expectOriginal()));
    CPPUNIT_ASSERT(is(run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{"image/png, image/jpeg"}), expectOriginal()));
  }

  void testExplicitHeicGivesOriginalHeicAtFull() {
    for (const char* accept :
         {"image/heic",
          "image/heic, image/jpeg",
          "image/jpeg, image/heic",
          "image/heic;q=0.1",
          "image/heic, image/*;q=0.8",
          "IMAGE/HEIC"}) {
      Outcome got = run(Src::Heic, Size::Full, Fmt::Auto, Accept{accept});
      CPPUNIT_ASSERT_MESSAGE(msg(accept, got), is(got, expectOriginal()));
    }
  }

  void testExplicitHeicDoesNotAffectThumbs() {
    // size=thumb|preview always yields a derivative, even if the original format is acceptable.
    for (Size sz : {Size::Thumb, Size::Preview}) {
      Outcome got = run(Src::Heic, sz, Fmt::Auto, Accept{"image/heic, image/jpeg, image/png"});
      CPPUNIT_ASSERT_MESSAGE(msg("heic+jpeg", got), is(got, expectDerivative(sz, Fmt::Jpeg)));
    }
  }

  void testExplicitHeicOnlyAcceptsNothingForThumbs() {
    // A = {image/heic}: HEIC full -> Original; thumbs cannot be produced -> 406.
    Outcome full = run(Src::Heic, Size::Full, Fmt::Auto, Accept{"image/heic"});
    CPPUNIT_ASSERT_MESSAGE(msg("full", full), is(full, expectOriginal()));
    Outcome thumb = run(Src::Heic, Size::Thumb, Fmt::Auto, Accept{"image/heic"});
    CPPUNIT_ASSERT_MESSAGE(msg("thumb", thumb), is(thumb, expectError(406)));
    Outcome jpeg = run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{"image/heic"});
    CPPUNIT_ASSERT_MESSAGE(msg("jpeg full", jpeg), is(jpeg, expectError(406)));
  }

  void testExplicitNefMimeGivesOriginalNef() {
    Outcome got = run(Src::Nef, Size::Full, Fmt::Auto, Accept{"image/x-nikon-nef, image/jpeg"});
    CPPUNIT_ASSERT_MESSAGE(msg("nef", got), is(got, expectOriginal()));
  }

  void testHeicAcceptDoesNotApplyToOtherSources() {
    // Safari-like header: JPEG/PNG full are Originals via image/*, NEF still becomes a JPEG derivative.
    const Accept accept{"image/heic, image/*;q=0.8"};
    CPPUNIT_ASSERT(is(run(Src::Jpeg, Size::Full, Fmt::Auto, accept), expectOriginal()));
    CPPUNIT_ASSERT(is(run(Src::Png, Size::Full, Fmt::Auto, accept), expectOriginal()));
    CPPUNIT_ASSERT(is(run(Src::Nef, Size::Full, Fmt::Auto, accept), expectDerivative(Size::Full, Fmt::Jpeg)));
  }

  void testHeifSourceMatchesHeicMime() {
    // contentType() reports image/heic for both .heic and .heif.
    Outcome got = run(Src::Heif, Size::Full, Fmt::Auto, Accept{"image/heic"});
    CPPUNIT_ASSERT_MESSAGE(msg("heif", got), is(got, expectOriginal()));
  }

  void testWildcardsNeverSelectHeicOrNef() {
    for (const char* accept :
         {"*/*", "image/*", "image/*;q=1", "*/*;q=0.1", "image/*, */*", "image/*;q=0.8, */*;q=0.5"}) {
      for (Src s : {Src::Heic, Src::Heif, Src::Nef}) {
        Outcome got = run(s, Size::Full, Fmt::Auto, Accept{accept});
        CPPUNIT_ASSERT_MESSAGE(
          std::string(name(s)) + " '" + accept + "'", is(got, expectDerivative(Size::Full, Fmt::Jpeg))
        );
      }
    }
  }

  void testWildcardsAcceptBothJpegAndPng() {
    for (const char* accept : {"*/*", "image/*"}) {
      CPPUNIT_ASSERT(is(run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{accept}), expectOriginal()));
      CPPUNIT_ASSERT(is(run(Src::Png, Size::Full, Fmt::Auto, Accept{accept}), expectOriginal()));
    }
  }

  void testImageWildcardWithQZeroExcludesEverything() {
    for (const char* accept : {"image/*;q=0", "*/*;q=0", "image/*;q=0, */*;q=0", "image/*; q=0.0"}) {
      Outcome got = run(Src::Jpeg, Size::Thumb, Fmt::Auto, Accept{accept});
      CPPUNIT_ASSERT_MESSAGE(msg(accept, got), is(got, expectError(406)));
    }
  }

  void testQZeroExcludesExplicitType() {
    // JPEG excluded, PNG acceptable -> JPEG source needs a PNG derivative even at size=full.
    CPPUNIT_ASSERT(is(
      run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{"image/jpeg;q=0, image/png"}), expectDerivative(Size::Full, Fmt::Png)
    ));
    CPPUNIT_ASSERT(is(
      run(Src::Jpeg, Size::Thumb, Fmt::Auto, Accept{"image/jpeg;q=0, image/png"}),
      expectDerivative(Size::Thumb, Fmt::Png)
    ));
    // Both excluded, nothing else.
    CPPUNIT_ASSERT(is(run(Src::Png, Size::Full, Fmt::Auto, Accept{"image/jpeg;q=0, image/png;q=0"}), expectError(406)));
  }

  void testQZeroOnHeicFallsBackToJpegDerivative() {
    for (const char* accept : {"image/heic;q=0, */*", "image/heic;q=0, image/*", "image/heic;q=0, image/jpeg"}) {
      Outcome got = run(Src::Heic, Size::Full, Fmt::Auto, Accept{accept});
      CPPUNIT_ASSERT_MESSAGE(msg(accept, got), is(got, expectDerivative(Size::Full, Fmt::Jpeg)));
    }
    Outcome only = run(Src::Heic, Size::Full, Fmt::Auto, Accept{"image/heic;q=0"});
    CPPUNIT_ASSERT_MESSAGE(msg("heic;q=0 alone", only), is(only, expectError(406)));
  }

  void testPositiveQIsAcceptable() {
    for (const char* accept :
         {"image/jpeg;q=1",
          "image/jpeg;q=1.0",
          "image/jpeg;q=0.5",
          "image/jpeg;q=0.001",
          "image/jpeg;q=0.9",
          "image/jpeg; q=0.7",
          "image/jpeg;q=1.000"}) {
      Outcome got = run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{accept});
      CPPUNIT_ASSERT_MESSAGE(msg(accept, got), is(got, expectOriginal()));
    }
  }

  void testQDoesNotRankAgainstSourcePreference() {
    // §5.2: the preference order is source-driven; q only separates acceptable (>0) from excluded (0).
    Outcome got = run(Src::Png, Size::Thumb, Fmt::Auto, Accept{"image/png;q=0.1, image/jpeg;q=0.9"});
    CPPUNIT_ASSERT_MESSAGE(msg("png source", got), is(got, expectDerivative(Size::Thumb, Fmt::Png)));
    Outcome got2 = run(Src::Heic, Size::Thumb, Fmt::Auto, Accept{"image/png;q=1, image/jpeg;q=0.1"});
    CPPUNIT_ASSERT_MESSAGE(msg("heic source", got2), is(got2, expectDerivative(Size::Thumb, Fmt::Jpeg)));
  }

  void testOrderInHeaderDoesNotMatter() {
    for (Src s : {Src::Jpeg, Src::Png, Src::Heic}) {
      for (Size sz : {Size::Thumb, Size::Full}) {
        CPPUNIT_ASSERT(is(
          run(s, sz, Fmt::Auto, Accept{"image/png, image/jpeg"}), run(s, sz, Fmt::Auto, Accept{"image/jpeg, image/png"})
        ));
      }
    }
  }

  void testNonImageTypesAreIgnored() {
    Outcome got = run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{"text/html, application/xhtml+xml, image/jpeg"});
    CPPUNIT_ASSERT_MESSAGE(msg("mixed", got), is(got, expectOriginal()));
    Outcome none = run(Src::Jpeg, Size::Full, Fmt::Auto, Accept{"text/html, application/json"});
    CPPUNIT_ASSERT_MESSAGE(msg("no image", none), is(none, expectError(406)));
  }

  void testVideoWildcardDoesNotMakeImagesAcceptable() {
    Outcome got = run(Src::Jpeg, Size::Thumb, Fmt::Auto, Accept{"video/*"});
    CPPUNIT_ASSERT_MESSAGE(msg("video/*", got), is(got, expectError(406)));
  }

  void testPngSourceFallsBackToJpegWhenPngExcluded() {
    Outcome got = run(Src::Png, Size::Thumb, Fmt::Auto, Accept{"image/png;q=0, image/jpeg"});
    CPPUNIT_ASSERT_MESSAGE(msg("png excluded", got), is(got, expectDerivative(Size::Thumb, Fmt::Jpeg)));
  }

  void testJpegSourceFallsBackToPngWhenJpegExcluded() {
    Outcome got = run(Src::Jpeg, Size::Preview, Fmt::Auto, Accept{"image/jpeg;q=0, image/png"});
    CPPUNIT_ASSERT_MESSAGE(msg("jpeg excluded", got), is(got, expectDerivative(Size::Preview, Fmt::Png)));
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(AcceptNegotiationTest);
