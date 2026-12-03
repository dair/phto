// Plan 0023 §5.2: the negotiation decision table with an absent Accept header (= "*/*").

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <string>
#include <vector>

#include "Support.h"

using namespace transcode_test;

namespace {

struct Row {
  Src src;
  Size size;
  Fmt fmt;
  Outcome expected;
};

constexpr Size T = Size::Thumb;
constexpr Size P = Size::Preview;
constexpr Size F = Size::Full;

Outcome orig() {
  return expectOriginal();
}

Outcome der(Size s, Fmt f) {
  return expectDerivative(s, f);
}

Outcome err(int status) {
  return expectError(status);
}

/// Rows for a source that is JPEG or PNG: `self` is its own format, `other` the opposite one.
void addNativeRows(std::vector<Row>& rows, Src src, Fmt self, Fmt other) {
  rows.push_back({src, T, Fmt::Auto, der(T, self)});
  rows.push_back({src, P, Fmt::Auto, der(P, self)});
  rows.push_back({src, F, Fmt::Auto, orig()});
  rows.push_back({src, T, self, der(T, self)});
  rows.push_back({src, P, self, der(P, self)});
  rows.push_back({src, F, self, orig()});
  rows.push_back({src, T, other, der(T, other)});
  rows.push_back({src, P, other, der(P, other)});
  rows.push_back({src, F, other, der(F, other)});
  rows.push_back({src, T, Fmt::Original, err(400)});
  rows.push_back({src, P, Fmt::Original, err(400)});
  rows.push_back({src, F, Fmt::Original, orig()});
}

/// Rows for a source the client cannot display natively (HEIC, HEIF, NEF): always JPEG unless asked for PNG.
void addForeignRows(std::vector<Row>& rows, Src src) {
  for (Size s : {T, P, F}) {
    rows.push_back({src, s, Fmt::Auto, der(s, Fmt::Jpeg)});
    rows.push_back({src, s, Fmt::Jpeg, der(s, Fmt::Jpeg)});
    rows.push_back({src, s, Fmt::Png, der(s, Fmt::Png)});
  }
  rows.push_back({src, T, Fmt::Original, err(400)});
  rows.push_back({src, P, Fmt::Original, err(400)});
  rows.push_back({src, F, Fmt::Original, orig()});
}

std::vector<Row> imageRows() {
  std::vector<Row> rows;
  addNativeRows(rows, Src::Jpeg, Fmt::Jpeg, Fmt::Png);
  addNativeRows(rows, Src::Png, Fmt::Png, Fmt::Jpeg);
  addForeignRows(rows, Src::Heic);
  addForeignRows(rows, Src::Heif);
  addForeignRows(rows, Src::Nef);
  return rows;
}

std::string rowLabel(const Row& r) {
  return std::string(name(r.src)) + " size=" + name(r.size) + " format=" + name(r.fmt);
}

} // namespace

class DecisionTableTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(DecisionTableTest);
  CPPUNIT_TEST(testImageTableWithoutAccept);
  CPPUNIT_TEST(testImageTableWithWildcardAcceptEqualsAbsent);
  CPPUNIT_TEST(testFormatOriginalWithNonFullSizeIs400ForImages);
  CPPUNIT_TEST(testVideoAndSidecarRenditionsAre415);
  CPPUNIT_TEST(testVideoAndSidecarFullAutoOrOriginalIsOriginal);
  CPPUNIT_TEST(testSizeFullSameFormatIsOriginal);
  CPPUNIT_TEST(testSizeFullOtherFormatIsDerivative);
  CPPUNIT_TEST(testThumbAndPreviewAreAlwaysDerivatives);
  CPPUNIT_TEST(testPngSourceAutoPrefersPng);
  CPPUNIT_TEST(testNonPngSourcesAutoPreferJpeg);
  CPPUNIT_TEST(testHeicNefFullIsNeverOriginalWithoutExplicitAccept);
  CPPUNIT_TEST(testNothingAcceptableIs406);
  CPPUNIT_TEST_SUITE_END();

public:
  void testImageTableWithoutAccept() {
    std::string failures;
    for (const Row& r : imageRows()) {
      Outcome got = run(r.src, r.size, r.fmt);
      if (!sameResult(got, r.expected)) {
        failures += "\n  " + rowLabel(r) + ": expected " + describe(r.expected) + ", got " + describe(got);
      }
    }
    CPPUNIT_ASSERT_MESSAGE("decision table mismatches:" + failures, failures.empty());
  }

  void testImageTableWithWildcardAcceptEqualsAbsent() {
    for (const char* accept : {"*/*", "image/*", "image/jpeg, image/png"}) {
      for (const Row& r : imageRows()) {
        Outcome got = run(r.src, r.size, r.fmt, Accept{accept});
        CPPUNIT_ASSERT_MESSAGE(
          std::string("Accept '") + accept + "' " + rowLabel(r) + ": expected " + describe(r.expected) + ", got " +
            describe(got),
          sameResult(got, r.expected)
        );
      }
    }
  }

  void testFormatOriginalWithNonFullSizeIs400ForImages() {
    for (Src s : {Src::Jpeg, Src::Png, Src::Heic, Src::Heif, Src::Nef}) {
      for (Size sz : {Size::Thumb, Size::Preview}) {
        Outcome got = run(s, sz, Fmt::Original);
        CPPUNIT_ASSERT_EQUAL_MESSAGE(std::string(name(s)) + " " + name(sz), int(Kind::Error), int(got.kind));
        CPPUNIT_ASSERT_EQUAL_MESSAGE(std::string(name(s)) + " " + name(sz), 400, got.status);
      }
    }
  }

  void testVideoAndSidecarRenditionsAre415() {
    for (Src s : {Src::Mov, Src::Mp4, Src::Aae}) {
      for (Size sz : {Size::Thumb, Size::Preview}) {
        for (Fmt f : {Fmt::Auto, Fmt::Jpeg, Fmt::Png}) {
          Outcome got = run(s, sz, f);
          std::string label = std::string(name(s)) + " " + name(sz) + " " + name(f);
          CPPUNIT_ASSERT_EQUAL_MESSAGE(label, int(Kind::Error), int(got.kind));
          CPPUNIT_ASSERT_EQUAL_MESSAGE(label, 415, got.status);
        }
      }
      // size=full with an explicit image format is a rendition too.
      for (Fmt f : {Fmt::Jpeg, Fmt::Png}) {
        Outcome got = run(s, Size::Full, f);
        std::string label = std::string(name(s)) + " full " + name(f);
        CPPUNIT_ASSERT_EQUAL_MESSAGE(label, int(Kind::Error), int(got.kind));
        CPPUNIT_ASSERT_EQUAL_MESSAGE(label, 415, got.status);
      }
    }
  }

  void testVideoAndSidecarFullAutoOrOriginalIsOriginal() {
    for (Src s : {Src::Mov, Src::Mp4, Src::Aae}) {
      for (Fmt f : {Fmt::Auto, Fmt::Original}) {
        Outcome got = run(s, Size::Full, f);
        CPPUNIT_ASSERT_MESSAGE(
          std::string(name(s)) + " " + name(f) + ": expected Original, got " + describe(got),
          sameResult(got, expectOriginal())
        );
      }
    }
  }

  void testSizeFullSameFormatIsOriginal() {
    CPPUNIT_ASSERT(sameResult(run(Src::Jpeg, Size::Full, Fmt::Jpeg), expectOriginal()));
    CPPUNIT_ASSERT(sameResult(run(Src::Png, Size::Full, Fmt::Png), expectOriginal()));
  }

  void testSizeFullOtherFormatIsDerivative() {
    CPPUNIT_ASSERT(sameResult(run(Src::Jpeg, Size::Full, Fmt::Png), expectDerivative(Size::Full, Fmt::Png)));
    CPPUNIT_ASSERT(sameResult(run(Src::Png, Size::Full, Fmt::Jpeg), expectDerivative(Size::Full, Fmt::Jpeg)));
    for (Src s : {Src::Heic, Src::Heif, Src::Nef}) {
      CPPUNIT_ASSERT(sameResult(run(s, Size::Full, Fmt::Jpeg), expectDerivative(Size::Full, Fmt::Jpeg)));
      CPPUNIT_ASSERT(sameResult(run(s, Size::Full, Fmt::Png), expectDerivative(Size::Full, Fmt::Png)));
    }
  }

  void testThumbAndPreviewAreAlwaysDerivatives() {
    for (Src s : {Src::Jpeg, Src::Png, Src::Heic, Src::Heif, Src::Nef}) {
      for (Size sz : {Size::Thumb, Size::Preview}) {
        for (Fmt f : {Fmt::Auto, Fmt::Jpeg, Fmt::Png}) {
          Outcome got = run(s, sz, f);
          std::string label = std::string(name(s)) + " " + name(sz) + " " + name(f);
          CPPUNIT_ASSERT_EQUAL_MESSAGE(label, int(Kind::Derivative), int(got.kind));
          CPPUNIT_ASSERT_EQUAL_MESSAGE(label, int(sz), int(got.size));
        }
      }
    }
  }

  void testPngSourceAutoPrefersPng() {
    for (Size sz : {Size::Thumb, Size::Preview}) {
      CPPUNIT_ASSERT(sameResult(run(Src::Png, sz, Fmt::Auto), expectDerivative(sz, Fmt::Png)));
    }
    CPPUNIT_ASSERT(sameResult(run(Src::Png, Size::Full, Fmt::Auto), expectOriginal()));
  }

  void testNonPngSourcesAutoPreferJpeg() {
    for (Src s : {Src::Jpeg, Src::Heic, Src::Heif, Src::Nef}) {
      for (Size sz : {Size::Thumb, Size::Preview}) {
        CPPUNIT_ASSERT_MESSAGE(
          std::string(name(s)) + " " + name(sz), sameResult(run(s, sz, Fmt::Auto), expectDerivative(sz, Fmt::Jpeg))
        );
      }
    }
  }

  void testHeicNefFullIsNeverOriginalWithoutExplicitAccept() {
    for (Src s : {Src::Heic, Src::Heif, Src::Nef}) {
      for (const char* accept : {"*/*", "image/*", "image/jpeg", "image/png", "image/jpeg, image/png, */*"}) {
        Outcome got = run(s, Size::Full, Fmt::Auto, Accept{accept});
        CPPUNIT_ASSERT_MESSAGE(
          std::string(name(s)) + " with '" + accept + "': got " + describe(got), got.kind == Kind::Derivative
        );
      }
      Outcome none = run(s, Size::Full, Fmt::Auto);
      CPPUNIT_ASSERT_EQUAL(int(Kind::Derivative), int(none.kind));
    }
  }

  void testNothingAcceptableIs406() {
    for (const char* accept :
         {"text/html",
          "image/webp",
          "image/avif, image/webp",
          "video/mp4",
          "image/gif",
          "image/jpeg;q=0, image/png;q=0",
          "image/*;q=0",
          "*/*;q=0",
          "application/json"}) {
      for (Src s : {Src::Jpeg, Src::Png, Src::Heic, Src::Heif, Src::Nef}) {
        for (Size sz : {Size::Thumb, Size::Preview, Size::Full}) {
          Outcome got = run(s, sz, Fmt::Auto, Accept{accept});
          std::string label = std::string(name(s)) + " " + name(sz) + " '" + accept + "': got " + describe(got);
          CPPUNIT_ASSERT_MESSAGE(label, got.kind == Kind::Error && got.status == 406);
        }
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

CPPUNIT_TEST_SUITE_REGISTRATION(DecisionTableTest);
