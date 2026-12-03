// Plan 0023 §5.1, §9: negotiation from raw request strings (?size, ?format, Accept), i.e. parameter validation
// feeding the decision table.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <optional>
#include <string>

#include "Support.h"

using namespace transcode_test;

namespace {

using Opt = std::optional<std::string>;

std::string msg(const std::string& what, const Outcome& got) {
  return what + ": got " + describe(got);
}

} // namespace

class NegotiateRequestTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(NegotiateRequestTest);
  CPPUNIT_TEST(testDefaultsAreFullAndAuto);
  CPPUNIT_TEST(testAbsentParametersMatchEnumCall);
  CPPUNIT_TEST(testUnknownSizeIs400);
  CPPUNIT_TEST(testUnknownFormatIs400);
  CPPUNIT_TEST(testEmptySizeAndFormatAre400);
  CPPUNIT_TEST(testBadParameterIs400ForEverySource);
  CPPUNIT_TEST(testFormatOriginalWithNonFullSizeIs400);
  CPPUNIT_TEST(testFormatOriginalWithFullSizeIsOriginal);
  CPPUNIT_TEST(testRawValuesRoundTripThroughTable);
  CPPUNIT_TEST(testRawAcceptIsOnlyUsedForAuto);
  CPPUNIT_TEST(testHostileParametersAre400NotCrashes);
  CPPUNIT_TEST(testUnknownSourceIs415AfterParamValidation);
  CPPUNIT_TEST(testRawVaryFollowsRuling);
  CPPUNIT_TEST_SUITE_END();

public:
  void testDefaultsAreFullAndAuto() {
    // No parameters, no Accept: JPEG/PNG original; HEIC/NEF -> JPEG derivative at full size.
    CPPUNIT_ASSERT(sameResult(runRaw(Src::Jpeg, std::nullopt, std::nullopt), expectOriginal()));
    CPPUNIT_ASSERT(sameResult(runRaw(Src::Png, std::nullopt, std::nullopt), expectOriginal()));
    CPPUNIT_ASSERT(sameResult(runRaw(Src::Heic, std::nullopt, std::nullopt), expectDerivative(Size::Full, Fmt::Jpeg)));
    CPPUNIT_ASSERT(sameResult(runRaw(Src::Nef, std::nullopt, std::nullopt), expectDerivative(Size::Full, Fmt::Jpeg)));
    CPPUNIT_ASSERT(sameResult(runRaw(Src::Mov, std::nullopt, std::nullopt), expectOriginal()));
    CPPUNIT_ASSERT(sameResult(runRaw(Src::Aae, std::nullopt, std::nullopt), expectOriginal()));
  }

  void testAbsentParametersMatchEnumCall() {
    for (Src s : {Src::Jpeg, Src::Png, Src::Heic, Src::Nef, Src::Mov, Src::Mp4, Src::Aae}) {
      CPPUNIT_ASSERT_MESSAGE(name(s), sameResult(runRaw(s, std::nullopt, std::nullopt), run(s, Size::Full, Fmt::Auto)));
      CPPUNIT_ASSERT_MESSAGE(
        name(s), sameResult(runRaw(s, Opt{"thumb"}, std::nullopt), run(s, Size::Thumb, Fmt::Auto))
      );
      CPPUNIT_ASSERT_MESSAGE(name(s), sameResult(runRaw(s, std::nullopt, Opt{"png"}), run(s, Size::Full, Fmt::Png)));
    }
  }

  void testUnknownSizeIs400() {
    for (const char* v : {"small", "huge", "512", "THUMB", "Full", "thumb ", "thumbs"}) {
      Outcome got = runRaw(Src::Jpeg, Opt{v}, std::nullopt);
      CPPUNIT_ASSERT_MESSAGE(msg(v, got), sameResult(got, expectError(400)));
    }
  }

  void testUnknownFormatIs400() {
    for (const char* v : {"webp", "avif", "jpg", "gif", "JPEG", "Auto", "image/jpeg", "orig"}) {
      Outcome got = runRaw(Src::Jpeg, std::nullopt, Opt{v});
      CPPUNIT_ASSERT_MESSAGE(msg(v, got), sameResult(got, expectError(400)));
    }
  }

  void testEmptySizeAndFormatAre400() {
    // An empty value is an unknown value (spec: "Unknown values give 400"); it is not "absent".
    Outcome size = runRaw(Src::Jpeg, Opt{""}, std::nullopt);
    CPPUNIT_ASSERT_MESSAGE(msg("size=", size), sameResult(size, expectError(400)));
    Outcome format = runRaw(Src::Jpeg, std::nullopt, Opt{""});
    CPPUNIT_ASSERT_MESSAGE(msg("format=", format), sameResult(format, expectError(400)));
  }

  void testBadParameterIs400ForEverySource() {
    // Parameter validation happens before the source kind is considered (video/AAE do not turn 400 into 415).
    for (Src s : {Src::Jpeg, Src::Png, Src::Heic, Src::Nef, Src::Mov, Src::Mp4, Src::Aae}) {
      Outcome badSize = runRaw(s, Opt{"bogus"}, std::nullopt);
      CPPUNIT_ASSERT_MESSAGE(msg(name(s), badSize), sameResult(badSize, expectError(400)));
      Outcome badFormat = runRaw(s, std::nullopt, Opt{"bogus"});
      CPPUNIT_ASSERT_MESSAGE(msg(name(s), badFormat), sameResult(badFormat, expectError(400)));
      Outcome both = runRaw(s, Opt{"bogus"}, Opt{"bogus"});
      CPPUNIT_ASSERT_MESSAGE(msg(name(s), both), sameResult(both, expectError(400)));
    }
  }

  void testFormatOriginalWithNonFullSizeIs400() {
    for (Src s : {Src::Jpeg, Src::Png, Src::Heic, Src::Nef, Src::Mov, Src::Mp4, Src::Aae, Src::Unknown}) {
      for (const char* size : {"thumb", "preview"}) {
        Outcome got = runRaw(s, Opt{size}, Opt{"original"});
        CPPUNIT_ASSERT_MESSAGE(msg(std::string(name(s)) + " " + size, got), sameResult(got, expectError(400)));
      }
    }
  }

  void testFormatOriginalWithFullSizeIsOriginal() {
    for (Src s : {Src::Jpeg, Src::Png, Src::Heic, Src::Nef, Src::Mov, Src::Mp4, Src::Aae}) {
      Outcome explicitFull = runRaw(s, Opt{"full"}, Opt{"original"});
      CPPUNIT_ASSERT_MESSAGE(msg(name(s), explicitFull), sameResult(explicitFull, expectOriginal()));
      Outcome defaultSize = runRaw(s, std::nullopt, Opt{"original"});
      CPPUNIT_ASSERT_MESSAGE(msg(name(s), defaultSize), sameResult(defaultSize, expectOriginal()));
    }
  }

  void testRawValuesRoundTripThroughTable() {
    for (Src s : {Src::Jpeg, Src::Png, Src::Heic, Src::Nef}) {
      for (Size sz : {Size::Thumb, Size::Preview, Size::Full}) {
        for (Fmt f : {Fmt::Auto, Fmt::Jpeg, Fmt::Png, Fmt::Original}) {
          Outcome viaRaw = runRaw(s, Opt{name(sz)}, Opt{name(f)});
          Outcome viaEnum = run(s, sz, f);
          CPPUNIT_ASSERT_MESSAGE(
            std::string(name(s)) + " " + name(sz) + " " + name(f) + ": " + describe(viaRaw) + " vs " +
              describe(viaEnum),
            sameResult(viaRaw, viaEnum)
          );
        }
      }
    }
  }

  void testRawAcceptIsOnlyUsedForAuto() {
    Outcome heicAuto = runRaw(Src::Heic, std::nullopt, std::nullopt, Opt{"image/heic"});
    CPPUNIT_ASSERT_MESSAGE(msg("auto", heicAuto), sameResult(heicAuto, expectOriginal()));
    Outcome heicJpeg = runRaw(Src::Heic, std::nullopt, Opt{"jpeg"}, Opt{"image/heic"});
    CPPUNIT_ASSERT_MESSAGE(msg("jpeg", heicJpeg), sameResult(heicJpeg, expectDerivative(Size::Full, Fmt::Jpeg)));
    Outcome nothing = runRaw(Src::Heic, std::nullopt, std::nullopt, Opt{"text/html"});
    CPPUNIT_ASSERT_MESSAGE(msg("406", nothing), sameResult(nothing, expectError(406)));
  }

  void testHostileParametersAre400NotCrashes() {
    for (const std::string& v :
         {std::string(100000, 'x'),
          std::string("thumb\0", 6),
          std::string("\0", 1),
          std::string("thumb&format=jpeg"),
          std::string("%74humb"),
          std::string(1000, '\xff')}) {
      Outcome a = runRaw(Src::Jpeg, Opt{v}, std::nullopt);
      CPPUNIT_ASSERT(sameResult(a, expectError(400)));
      Outcome b = runRaw(Src::Heic, std::nullopt, Opt{v});
      CPPUNIT_ASSERT(sameResult(b, expectError(400)));
    }
  }

  void testUnknownSourceIs415AfterParamValidation() {
    for (Size sz : {Size::Thumb, Size::Preview, Size::Full}) {
      for (Fmt f : {Fmt::Auto, Fmt::Jpeg, Fmt::Png}) {
        Outcome got = run(Src::Unknown, sz, f);
        CPPUNIT_ASSERT_MESSAGE(
          std::string(name(sz)) + " " + name(f) + ": " + describe(got), sameResult(got, expectError(415))
        );
      }
    }
    CPPUNIT_ASSERT(sameResult(runRaw(Src::Unknown, std::nullopt, std::nullopt), expectError(415)));
    CPPUNIT_ASSERT(sameResult(runRaw(Src::Unknown, Opt{"bogus"}, std::nullopt), expectError(400)));
    CPPUNIT_ASSERT(sameResult(runRaw(Src::Unknown, Opt{"thumb"}, Opt{"original"}), expectError(400)));
  }

  void testRawVaryFollowsRuling() {
    CPPUNIT_ASSERT(runRaw(Src::Jpeg, std::nullopt, std::nullopt).vary);
    CPPUNIT_ASSERT(runRaw(Src::Heic, Opt{"thumb"}, Opt{"auto"}, Opt{"text/html"}).vary); // 406 still varies
    CPPUNIT_ASSERT(!runRaw(Src::Jpeg, std::nullopt, Opt{"jpeg"}).vary);
    CPPUNIT_ASSERT(!runRaw(Src::Jpeg, Opt{"bogus"}, std::nullopt).vary);
    CPPUNIT_ASSERT(!runRaw(Src::Mov, std::nullopt, std::nullopt).vary);
    CPPUNIT_ASSERT(!runRaw(Src::Jpeg, Opt{"thumb"}, Opt{"original"}).vary);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(NegotiateRequestTest);
