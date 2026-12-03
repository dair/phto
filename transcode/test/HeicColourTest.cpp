// Plan 0023 §4.5, binding decision 4: ICC comes from the decoded item, a thumbnail without a profile falls back to the
// primary's; nclx-only P3/BT.2020 sets wideGamutUntagged, sRGB/BT.709 (or nothing) does not; ICC bytes pass through.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include "HeicFixtures.h"
#include "HeicNefSupport.h"
#include "HeicTestUtil.h"

using namespace hn_test;

namespace {

constexpr HeicSel PRIMARY{false, 0};
constexpr HeicSel THUMB0{true, 0};

heic_test::HeicSpec base() {
  heic_test::HeicSpec s;
  s.w = 240;
  s.h = 160;
  s.thumbs = {{120, 80}};
  return s;
}

DecodeOut decodeOk(const heic_test::HeicSpec& s, HeicSel sel) {
  const DecodeOut out = decodeHeic(heic_test::buildHeic(s), sel);
  CPPUNIT_ASSERT_MESSAGE("decode failed: " + failText(out.failure), !out.failure.failed && !out.cancelled);
  return out;
}

} // namespace

class HeicColourTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(HeicColourTest);
  CPPUNIT_TEST(testPrimaryIccIsPassedThroughByteForByte);
  CPPUNIT_TEST(testThumbnailWithoutItsOwnProfileUsesThePrimarys);
  CPPUNIT_TEST(testThumbnailsOwnProfileWinsOverThePrimarys);
  CPPUNIT_TEST(testPrimaryKeepsItsProfileWhenTheThumbnailHasAnother);
  CPPUNIT_TEST(testNoColourInformationMeansNoProfileAndNoFlag);
  CPPUNIT_TEST(testNclxSrgbIsNotWideGamut);
  CPPUNIT_TEST(testNclxDisplayP3SetsWideGamutUntagged);
  CPPUNIT_TEST(testNclxBt2020SetsWideGamutUntagged);
  CPPUNIT_TEST(testWideGamutFlagAppliesToTheThumbnailDecodeToo);
  CPPUNIT_TEST(testIccWithWideGamutNclxIsNotUntagged);
  CPPUNIT_TEST(testCommittedIphoneProfileIsPassedThrough);
  CPPUNIT_TEST(testCommittedIphoneThumbnailCarriesAProfile);
  CPPUNIT_TEST_SUITE_END();

public:
  void testPrimaryIccIsPassedThroughByteForByte() {
    heic_test::HeicSpec s = base();
    s.icc = heic_test::fakeIcc(536, 11);
    const DecodeOut out = decodeOk(s, PRIMARY);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("size", s.icc.size(), out.icc.size());
    CPPUNIT_ASSERT_MESSAGE("bytes differ", out.icc == s.icc);
    CPPUNIT_ASSERT(!out.wideGamutUntagged);
  }

  void testThumbnailWithoutItsOwnProfileUsesThePrimarys() {
    heic_test::HeicSpec s = base();
    s.icc = heic_test::fakeIcc(536, 11);
    CPPUNIT_ASSERT_MESSAGE(
      "fixture: the thumbnail must have no profile of its own",
      heic_test::inspectHeic(heic_test::buildHeic(s)).thumbIcc.empty()
    );
    const DecodeOut out = decodeOk(s, THUMB0);
    CPPUNIT_ASSERT_MESSAGE("thumbnail did not fall back to the primary's profile", out.icc == s.icc);
  }

  void testThumbnailsOwnProfileWinsOverThePrimarys() {
    heic_test::HeicSpec s = base();
    s.icc = heic_test::fakeIcc(536, 11);
    s.thumbIcc = heic_test::fakeIcc(300, 22);
    const DecodeOut out = decodeOk(s, THUMB0);
    CPPUNIT_ASSERT_MESSAGE(
      "expected the thumbnail's own 300-byte profile, got " + str(static_cast<long>(out.icc.size())),
      out.icc == s.thumbIcc
    );
  }

  void testPrimaryKeepsItsProfileWhenTheThumbnailHasAnother() {
    heic_test::HeicSpec s = base();
    s.icc = heic_test::fakeIcc(536, 11);
    s.thumbIcc = heic_test::fakeIcc(300, 22);
    CPPUNIT_ASSERT(decodeOk(s, PRIMARY).icc == s.icc);
  }

  void testNoColourInformationMeansNoProfileAndNoFlag() {
    for (const HeicSel sel : {PRIMARY, THUMB0}) {
      const DecodeOut out = decodeOk(base(), sel);
      CPPUNIT_ASSERT(out.icc.empty());
      CPPUNIT_ASSERT(!out.wideGamutUntagged);
    }
  }

  void testNclxSrgbIsNotWideGamut() {
    heic_test::HeicSpec s = base();
    s.nclx = heic_test::Nclx::Srgb;
    CPPUNIT_ASSERT(!decodeOk(s, PRIMARY).wideGamutUntagged);
    CPPUNIT_ASSERT(decodeOk(s, PRIMARY).icc.empty());
  }

  void testNclxDisplayP3SetsWideGamutUntagged() {
    heic_test::HeicSpec s = base();
    s.nclx = heic_test::Nclx::DisplayP3;
    const DecodeOut out = decodeOk(s, PRIMARY);
    CPPUNIT_ASSERT(out.wideGamutUntagged);
    CPPUNIT_ASSERT(out.icc.empty());
  }

  void testNclxBt2020SetsWideGamutUntagged() {
    heic_test::HeicSpec s = base();
    s.nclx = heic_test::Nclx::Bt2020;
    const DecodeOut out = decodeOk(s, PRIMARY);
    CPPUNIT_ASSERT(out.wideGamutUntagged);
    CPPUNIT_ASSERT(out.icc.empty());
  }

  void testWideGamutFlagAppliesToTheThumbnailDecodeToo() {
    // The thumbnail item itself carries no colr box; the tag is the primary's (same fallback as the profile).
    heic_test::HeicSpec s = base();
    s.nclx = heic_test::Nclx::DisplayP3;
    CPPUNIT_ASSERT_MESSAGE("thumbnail decode lost the primary's P3 tag", decodeOk(s, THUMB0).wideGamutUntagged);
  }

  void testIccWithWideGamutNclxIsNotUntagged() {
    heic_test::HeicSpec s = base();
    s.icc = heic_test::fakeIcc(300, 5);
    s.nclx = heic_test::Nclx::DisplayP3;
    const DecodeOut out = decodeOk(s, PRIMARY);
    CPPUNIT_ASSERT(!out.wideGamutUntagged);
    CPPUNIT_ASSERT(out.icc == s.icc);
  }

  void testCommittedIphoneProfileIsPassedThrough() {
    const Bytes file = committedHeic();
    const heic_test::HeicRef ref = heic_test::inspectHeic(file);
    const DecodeOut out = decodeHeic(file, PRIMARY);
    CPPUNIT_ASSERT_MESSAGE(failText(out.failure), !out.failure.failed);
    CPPUNIT_ASSERT_EQUAL(std::size_t{536}, out.icc.size());
    CPPUNIT_ASSERT_MESSAGE("ICC bytes differ from libheif's", out.icc == ref.icc);
    CPPUNIT_ASSERT(!out.wideGamutUntagged);
  }

  void testCommittedIphoneThumbnailCarriesAProfile() {
    const Bytes file = committedHeic();
    const heic_test::HeicRef ref = heic_test::inspectHeic(file);
    const DecodeOut out = decodeHeic(file, THUMB0);
    CPPUNIT_ASSERT_MESSAGE(failText(out.failure), !out.failure.failed);
    CPPUNIT_ASSERT_MESSAGE(
      "thumbnail profile must be the thumbnail's own or the primary's",
      out.icc == (ref.thumbIcc.empty() ? ref.icc : ref.thumbIcc)
    );
    CPPUNIT_ASSERT(!out.icc.empty());
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(HeicColourTest);
