// Plan 0023 §8.2, binding decisions 3 and 7: cancelling a HEIC decode is a RESULT (Cancelled), never an exception and
// never Corrupt. libheif's own decode cannot be interrupted, so the check is honoured before it and per pushed row.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include "CodecFixtures.h"
#include "HeicFixtures.h"
#include "HeicNefSupport.h"
#include "HeicTestUtil.h"

using namespace hn_test;

namespace {

constexpr HeicSel PRIMARY{false, 0};
constexpr int W = 600;
constexpr int H = 800;

Bytes file() {
  heic_test::HeicSpec s;
  s.w = W;
  s.h = H;
  s.thumbs = {{300, 400}};
  return heic_test::buildHeic(s);
}

} // namespace

class HeicCancelTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(HeicCancelTest);
  CPPUNIT_TEST(testCancelOnTheFirstPollStopsBeforeTheDecode);
  CPPUNIT_TEST(testCancelBeforeTheDecodeIsNotAnError);
  CPPUNIT_TEST(testCancelDuringRowPushesStopsPartway);
  CPPUNIT_TEST(testCancelledDecodeProducesNoImage);
  CPPUNIT_TEST(testCancelledThumbnailDecode);
  CPPUNIT_TEST(testNeverCancellingPollsOncePerRowAtLeast);
  CPPUNIT_TEST(testDecoderIsReusableAfterACancel);
  CPPUNIT_TEST(testCancelledDecodesLeakNothing);
  CPPUNIT_TEST(testCancelIsNeverReportedAsCorrupt);
  CPPUNIT_TEST_SUITE_END();

public:
  void testCancelOnTheFirstPollStopsBeforeTheDecode() {
    const DecodeOut out = decodeHeic(file(), PRIMARY, {}, 1);
    CPPUNIT_ASSERT_MESSAGE(failText(out.failure), !out.failure.failed);
    CPPUNIT_ASSERT(out.cancelled);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("no row may be pushed", 0L, out.rowsPushed);
    CPPUNIT_ASSERT_MESSAGE("the decode never ran, so no size", out.decoded == (Dim{0, 0}));
    CPPUNIT_ASSERT_EQUAL(0, out.sinkCalls);
  }

  void testCancelBeforeTheDecodeIsNotAnError() {
    const DecodeOut out = decodeHeic(file(), PRIMARY, {}, 1);
    CPPUNIT_ASSERT(out.cancelled && !out.failure.failed);
    CPPUNIT_ASSERT(out.polls >= 1);
  }

  void testCancelDuringRowPushesStopsPartway() {
    // The decoder's own pre-decode poll counts as poll 1; the rest are the resampler's one-per-row polls.
    const DecodeOut out = decodeHeic(file(), PRIMARY, {}, 200);
    CPPUNIT_ASSERT_MESSAGE(failText(out.failure), !out.failure.failed);
    CPPUNIT_ASSERT_MESSAGE("cancellation not reported", out.cancelled);
    CPPUNIT_ASSERT_EQUAL(1, out.sinkCalls);
    CPPUNIT_ASSERT_MESSAGE("rows pushed " + str(out.rowsPushed), out.rowsPushed >= 190 && out.rowsPushed <= 210);
    CPPUNIT_ASSERT_MESSAGE("decode did not stop partway: " + str(out.rowsPushed) + " of " + str(H), out.rowsPushed < H);
  }

  void testCancelledDecodeProducesNoImage() {
    const DecodeOut out = decodeHeic(file(), PRIMARY, {}, 50);
    CPPUNIT_ASSERT(out.cancelled);
    CPPUNIT_ASSERT(out.image.px.empty());
  }

  void testCancelledThumbnailDecode() {
    const DecodeOut out = decodeHeic(file(), HeicSel{true, 0}, {}, 100);
    CPPUNIT_ASSERT_MESSAGE(failText(out.failure), !out.failure.failed);
    CPPUNIT_ASSERT(out.cancelled);
    CPPUNIT_ASSERT_MESSAGE("thumbnail has 400 rows", out.rowsPushed < 400);
  }

  void testNeverCancellingPollsOncePerRowAtLeast() {
    const DecodeOut out = decodeHeic(file(), PRIMARY);
    CPPUNIT_ASSERT_MESSAGE(failText(out.failure), !out.failure.failed && !out.cancelled);
    CPPUNIT_ASSERT_MESSAGE("polled " + str(out.polls) + " times for " + str(H) + " rows", out.polls >= H);
  }

  void testDecoderIsReusableAfterACancel() {
    const Bytes f = file();
    const DecodeOut clean = decodeHeic(f, PRIMARY);
    CPPUNIT_ASSERT(decodeHeic(f, PRIMARY, {}, 120).cancelled);
    const DecodeOut again = decodeHeic(f, PRIMARY);
    CPPUNIT_ASSERT_MESSAGE(failText(again.failure), !again.failure.failed && !again.cancelled);
    CPPUNIT_ASSERT_MESSAGE("decode after a cancel differs", clean.image == again.image);
  }

  void testCancelledDecodesLeakNothing() {
    const Bytes f = file();
    for (int i = 0; i < 5; ++i) {
      (void)decodeHeic(f, PRIMARY, {}, 60);
      (void)decodeHeic(f, PRIMARY, {}, 1);
    }
    const std::size_t heap0 = codec_test::heapInUse();
    const std::size_t fds0 = codec_test::openFdCount();
    for (int i = 0; i < 100; ++i) {
      (void)decodeHeic(f, PRIMARY, {}, 60);
      (void)decodeHeic(f, PRIMARY, {}, 1);
    }
    const std::size_t heap1 = codec_test::heapInUse();
    const std::size_t grown = heap1 > heap0 ? heap1 - heap0 : 0;
    CPPUNIT_ASSERT_MESSAGE(
      "heap grew by " + std::to_string(grown) + " bytes over 200 cancelled decodes", grown < 768 * 1024
    );
    CPPUNIT_ASSERT_EQUAL_MESSAGE("descriptors", fds0, codec_test::openFdCount());
  }

  void testCancelIsNeverReportedAsCorrupt() {
    for (long at : {1L, 2L, 100L, 399L}) {
      const DecodeOut out = decodeHeic(file(), PRIMARY, {}, at);
      CPPUNIT_ASSERT_MESSAGE("cancel at poll " + str(at) + ": " + failText(out.failure), !out.failure.failed);
      CPPUNIT_ASSERT_MESSAGE("cancel at poll " + str(at) + " not reported", out.cancelled);
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(HeicCancelTest);
