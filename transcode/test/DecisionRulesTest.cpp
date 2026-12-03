// Plan 0023 §5.1/§5.2 ordering rules: Vary, parameter validation before kind, Accept consulted only for format=auto.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <string>
#include <vector>

#include "Support.h"

using namespace transcode_test;

class DecisionRulesTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(DecisionRulesTest);
  CPPUNIT_TEST(testVaryOnlyWhenFormatIsAuto);
  CPPUNIT_TEST(testVaryIsFalseWhenAcceptIsNotConsulted);
  CPPUNIT_TEST(testFormatOriginalWithNonFullSizeIs400ForEverySource);
  CPPUNIT_TEST(testUnknownSourceIs415UnlessParamsAreBad);
  CPPUNIT_TEST(testExplicitFormatIgnoresAccept);
  CPPUNIT_TEST(testFormatOriginalIgnoresAccept);
  CPPUNIT_TEST(testRepeatedCallsAreDeterministic);
  CPPUNIT_TEST_SUITE_END();

public:
  void testVaryOnlyWhenFormatIsAuto() {
    // Ruling 3: Vary is true exactly when Accept was consulted: image source + format=auto, also for 406.
    for (Src s : {Src::Jpeg, Src::Png, Src::Heic, Src::Heif, Src::Nef}) {
      for (Size sz : {Size::Thumb, Size::Preview, Size::Full}) {
        for (const Accept& accept :
             {Accept{},
              Accept{"image/jpeg"},
              Accept{"*/*"},
              Accept{"image/heic, image/*"},
              Accept{"text/html"},
              Accept{"image/jpeg;q=0, image/png;q=0"}}) {
          Outcome got = run(s, sz, Fmt::Auto, accept);
          std::string label = std::string(name(s)) + " " + name(sz) + " " + describe(got);
          CPPUNIT_ASSERT_MESSAGE("format=auto on an image must report Vary: Accept: " + label, got.vary);
        }
        for (Fmt f : {Fmt::Jpeg, Fmt::Png, Fmt::Original}) {
          Outcome got = run(s, sz, f, Accept{"image/jpeg"});
          std::string label = std::string(name(s)) + " " + name(sz) + " " + name(f) + " " + describe(got);
          CPPUNIT_ASSERT_MESSAGE("explicit format (or its 400) must not report Vary: " + label, !got.vary);
        }
      }
    }
  }

  void testVaryIsFalseWhenAcceptIsNotConsulted() {
    for (Src s : {Src::Mov, Src::Mp4, Src::Aae, Src::Unknown}) {
      for (Size sz : {Size::Thumb, Size::Preview, Size::Full}) {
        for (Fmt f : {Fmt::Auto, Fmt::Jpeg, Fmt::Png, Fmt::Original}) {
          Outcome got = run(s, sz, f, Accept{"image/jpeg"});
          CPPUNIT_ASSERT_MESSAGE(
            std::string(name(s)) + " " + name(sz) + " " + name(f) + " " + describe(got), !got.vary
          );
        }
      }
    }
  }

  void testFormatOriginalWithNonFullSizeIs400ForEverySource() {
    // Ruling 1: parameter validation precedes the kind check, so video/AAE/unknown also give 400, not 415.
    for (Src s : {Src::Jpeg, Src::Png, Src::Heic, Src::Heif, Src::Nef, Src::Mov, Src::Mp4, Src::Aae, Src::Unknown}) {
      for (Size sz : {Size::Thumb, Size::Preview}) {
        Outcome got = run(s, sz, Fmt::Original);
        CPPUNIT_ASSERT_MESSAGE(
          std::string(name(s)) + " " + name(sz) + ": " + describe(got), sameResult(got, expectError(400))
        );
      }
    }
  }

  void testUnknownSourceIs415UnlessParamsAreBad() {
    for (Size sz : {Size::Thumb, Size::Preview, Size::Full}) {
      for (Fmt f : {Fmt::Auto, Fmt::Jpeg, Fmt::Png}) {
        Outcome got = run(Src::Unknown, sz, f);
        CPPUNIT_ASSERT_MESSAGE(
          std::string(name(sz)) + " " + name(f) + ": " + describe(got), sameResult(got, expectError(415))
        );
      }
    }
    CPPUNIT_ASSERT(sameResult(run(Src::Unknown, Size::Full, Fmt::Original), expectError(415)));
  }

  void testExplicitFormatIgnoresAccept() {
    // §5.1: Accept is consulted only when format=auto, even if it is hostile.
    for (const char* accept : {"text/html", "image/webp", "image/jpeg;q=0, image/png;q=0", "image/png", "*/*;q=0"}) {
      CPPUNIT_ASSERT_MESSAGE(
        accept,
        sameResult(run(Src::Heic, Size::Thumb, Fmt::Jpeg, Accept{accept}), expectDerivative(Size::Thumb, Fmt::Jpeg))
      );
      CPPUNIT_ASSERT_MESSAGE(
        accept,
        sameResult(run(Src::Heic, Size::Thumb, Fmt::Png, Accept{accept}), expectDerivative(Size::Thumb, Fmt::Png))
      );
      CPPUNIT_ASSERT_MESSAGE(
        accept, sameResult(run(Src::Jpeg, Size::Full, Fmt::Jpeg, Accept{accept}), expectOriginal())
      );
    }
  }

  void testFormatOriginalIgnoresAccept() {
    for (const char* accept : {"text/html", "image/webp", "image/png", "*/*;q=0"}) {
      for (Src s : {Src::Jpeg, Src::Png, Src::Heic, Src::Nef, Src::Mov, Src::Aae}) {
        CPPUNIT_ASSERT_MESSAGE(
          std::string(name(s)) + " '" + accept + "'",
          sameResult(run(s, Size::Full, Fmt::Original, Accept{accept}), expectOriginal())
        );
      }
    }
  }

  void testRepeatedCallsAreDeterministic() {
    Outcome first = run(Src::Heic, Size::Full, Fmt::Auto, Accept{"image/heic, image/*;q=0.8"});
    for (int i = 0; i < 100; ++i) {
      CPPUNIT_ASSERT(sameResult(first, run(Src::Heic, Size::Full, Fmt::Auto, Accept{"image/heic, image/*;q=0.8"})));
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(DecisionRulesTest);
