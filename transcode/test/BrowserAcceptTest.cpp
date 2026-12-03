// Plan 0023 §5.3: the Accept strings real clients send, and the result the table promises for each.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <string>

#include "Support.h"

using namespace transcode_test;

namespace {

// Verbatim from plan 0023 §5.3.
const char* const CHROME = "image/avif,image/webp,image/apng,image/svg+xml,image/*,*/*;q=0.8";
const char* const FIREFOX = "image/avif,image/webp,image/png,image/svg+xml,image/*;q=0.8,*/*;q=0.5";
const char* const IOS_APP = "image/heic, image/png, image/jpeg";
const char* const ANDROID_APP = "image/jpeg, image/png";
// §5.3 only says Safari "lists image/heic explicitly before image/*"; this is the string Safari 17 sends
// for <img> (recorded from the browser, not from the plan).
const char* const SAFARI =
  "image/webp,image/avif,image/jxl,image/heic,image/heic-sequence,video/*;q=0.8,image/png,image/svg+xml,image/"
  "*;q=0.8,*/*;q=0.5";
// fetch() and URLSession defaults.
const char* const FETCH_DEFAULT = "*/*";

bool is(const Outcome& got, const Outcome& expected) {
  return sameResult(got, expected);
}

void checkThumbsJpegForJpegHeicNef(const char* client, const char* accept) {
  for (Src s : {Src::Jpeg, Src::Heic, Src::Heif, Src::Nef}) {
    for (Size sz : {Size::Thumb, Size::Preview}) {
      Outcome got = run(s, sz, Fmt::Auto, Accept{accept});
      CPPUNIT_ASSERT_MESSAGE(
        std::string(client) + " " + name(s) + " " + name(sz) + ": got " + describe(got),
        is(got, expectDerivative(sz, Fmt::Jpeg))
      );
    }
  }
  // PNG sources keep PNG for thumbnails (§3 output format rule).
  for (Size sz : {Size::Thumb, Size::Preview}) {
    Outcome got = run(Src::Png, sz, Fmt::Auto, Accept{accept});
    CPPUNIT_ASSERT_MESSAGE(
      std::string(client) + " png " + name(sz) + ": got " + describe(got), is(got, expectDerivative(sz, Fmt::Png))
    );
  }
}

void checkJpegPngFullAreOriginals(const char* client, const char* accept) {
  for (Src s : {Src::Jpeg, Src::Png}) {
    Outcome got = run(s, Size::Full, Fmt::Auto, Accept{accept});
    CPPUNIT_ASSERT_MESSAGE(
      std::string(client) + " " + name(s) + " full: got " + describe(got), is(got, expectOriginal())
    );
  }
}

} // namespace

class BrowserAcceptTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(BrowserAcceptTest);
  CPPUNIT_TEST(testChrome);
  CPPUNIT_TEST(testFirefox);
  CPPUNIT_TEST(testSafari);
  CPPUNIT_TEST(testIosApp);
  CPPUNIT_TEST(testAndroidApp);
  CPPUNIT_TEST(testFetchDefaultAccept);
  CPPUNIT_TEST(testAllClientsGetVaryAccept);
  CPPUNIT_TEST(testBrowserStringsNeverYieldNotAcceptable);
  CPPUNIT_TEST_SUITE_END();

public:
  void testChrome() {
    Outcome heic = run(Src::Heic, Size::Full, Fmt::Auto, Accept{CHROME});
    CPPUNIT_ASSERT_MESSAGE(describe(heic), is(heic, expectDerivative(Size::Full, Fmt::Jpeg)));
    Outcome nef = run(Src::Nef, Size::Full, Fmt::Auto, Accept{CHROME});
    CPPUNIT_ASSERT_MESSAGE(describe(nef), is(nef, expectDerivative(Size::Full, Fmt::Jpeg)));
    checkThumbsJpegForJpegHeicNef("chrome", CHROME);
    checkJpegPngFullAreOriginals("chrome", CHROME);
  }

  void testFirefox() {
    Outcome heic = run(Src::Heic, Size::Full, Fmt::Auto, Accept{FIREFOX});
    CPPUNIT_ASSERT_MESSAGE(describe(heic), is(heic, expectDerivative(Size::Full, Fmt::Jpeg)));
    Outcome nef = run(Src::Nef, Size::Full, Fmt::Auto, Accept{FIREFOX});
    CPPUNIT_ASSERT_MESSAGE(describe(nef), is(nef, expectDerivative(Size::Full, Fmt::Jpeg)));
    checkThumbsJpegForJpegHeicNef("firefox", FIREFOX);
    checkJpegPngFullAreOriginals("firefox", FIREFOX);
  }

  void testSafari() {
    Outcome heic = run(Src::Heic, Size::Full, Fmt::Auto, Accept{SAFARI});
    CPPUNIT_ASSERT_MESSAGE(describe(heic), is(heic, expectOriginal()));
    Outcome heif = run(Src::Heif, Size::Full, Fmt::Auto, Accept{SAFARI});
    CPPUNIT_ASSERT_MESSAGE(describe(heif), is(heif, expectOriginal()));
    Outcome nef = run(Src::Nef, Size::Full, Fmt::Auto, Accept{SAFARI});
    CPPUNIT_ASSERT_MESSAGE(describe(nef), is(nef, expectDerivative(Size::Full, Fmt::Jpeg)));
    checkThumbsJpegForJpegHeicNef("safari", SAFARI);
    checkJpegPngFullAreOriginals("safari", SAFARI);
  }

  void testIosApp() {
    Outcome heic = run(Src::Heic, Size::Full, Fmt::Auto, Accept{IOS_APP});
    CPPUNIT_ASSERT_MESSAGE(describe(heic), is(heic, expectOriginal()));
    Outcome nef = run(Src::Nef, Size::Full, Fmt::Auto, Accept{IOS_APP});
    CPPUNIT_ASSERT_MESSAGE(describe(nef), is(nef, expectDerivative(Size::Full, Fmt::Jpeg)));
    checkThumbsJpegForJpegHeicNef("ios", IOS_APP);
    checkJpegPngFullAreOriginals("ios", IOS_APP);
  }

  void testAndroidApp() {
    Outcome heic = run(Src::Heic, Size::Full, Fmt::Auto, Accept{ANDROID_APP});
    CPPUNIT_ASSERT_MESSAGE(describe(heic), is(heic, expectDerivative(Size::Full, Fmt::Jpeg)));
    Outcome nef = run(Src::Nef, Size::Full, Fmt::Auto, Accept{ANDROID_APP});
    CPPUNIT_ASSERT_MESSAGE(describe(nef), is(nef, expectDerivative(Size::Full, Fmt::Jpeg)));
    checkThumbsJpegForJpegHeicNef("android", ANDROID_APP);
    checkJpegPngFullAreOriginals("android", ANDROID_APP);
  }

  void testFetchDefaultAccept() {
    // `*/*` must not select HEIC or NEF.
    Outcome heic = run(Src::Heic, Size::Full, Fmt::Auto, Accept{FETCH_DEFAULT});
    CPPUNIT_ASSERT_MESSAGE(describe(heic), is(heic, expectDerivative(Size::Full, Fmt::Jpeg)));
    Outcome nef = run(Src::Nef, Size::Full, Fmt::Auto, Accept{FETCH_DEFAULT});
    CPPUNIT_ASSERT_MESSAGE(describe(nef), is(nef, expectDerivative(Size::Full, Fmt::Jpeg)));
    checkThumbsJpegForJpegHeicNef("fetch", FETCH_DEFAULT);
    checkJpegPngFullAreOriginals("fetch", FETCH_DEFAULT);
  }

  void testAllClientsGetVaryAccept() {
    for (const char* accept : {CHROME, FIREFOX, SAFARI, IOS_APP, ANDROID_APP, FETCH_DEFAULT}) {
      for (Src s : {Src::Jpeg, Src::Png, Src::Heic, Src::Nef}) {
        for (Size sz : {Size::Thumb, Size::Preview, Size::Full}) {
          Outcome got = run(s, sz, Fmt::Auto, Accept{accept});
          CPPUNIT_ASSERT_MESSAGE(std::string(accept) + " " + name(s) + " " + name(sz), got.vary);
        }
      }
    }
  }

  void testBrowserStringsNeverYieldNotAcceptable() {
    for (const char* accept : {CHROME, FIREFOX, SAFARI, IOS_APP, ANDROID_APP, FETCH_DEFAULT}) {
      for (Src s : {Src::Jpeg, Src::Png, Src::Heic, Src::Heif, Src::Nef}) {
        for (Size sz : {Size::Thumb, Size::Preview, Size::Full}) {
          Outcome got = run(s, sz, Fmt::Auto, Accept{accept});
          CPPUNIT_ASSERT_MESSAGE(
            std::string(accept) + " " + name(s) + " " + name(sz) + ": " + describe(got), got.kind != Kind::Error
          );
        }
      }
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(BrowserAcceptTest);
