// Plan 0023 §8.2, binding decisions 6 and 7: cancelling a NEF decode through LibRaw's progress callback (and per
// row on the preview path) is a RESULT (Cancelled), never an exception and never Corrupt.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include "CodecFixtures.h"
#include "HeicNefSupport.h"
#include "HeicTestUtil.h"

using namespace hn_test;

namespace {

NefSel kindSel(NefKind k, int index = 0, int scale = 8) {
  NefSel s;
  s.kind = k;
  s.index = index;
  s.scaleNum = scale;
  return s;
}

/// Polls made by the decoder itself (everything but the sink's one-per-row polls).
long decoderPolls(const DecodeOut& o) {
  return o.polls - o.rowsPushed;
}

} // namespace

class NefCancelTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(NefCancelTest);
  CPPUNIT_TEST(testLibRawIsPolledSeveralTimesBeforeTheFirstRow);
  CPPUNIT_TEST(testCancelOnTheFirstPollStopsBeforeAnyWork);
  CPPUNIT_TEST(testCancelPartwayThroughLibRawGivesCancelled);
  CPPUNIT_TEST(testCancelPartwayThroughFullDemosaicGivesCancelled);
  CPPUNIT_TEST(testCancelledLibRawDecodeIsNeverAnError);
  CPPUNIT_TEST(testCancelDuringRowPushesOnTheLibRawPath);
  CPPUNIT_TEST(testCancelOnThePreviewPathStopsPartway);
  CPPUNIT_TEST(testDecoderIsReusableAfterACancel);
  CPPUNIT_TEST(testCancelledDecodesLeakNothing);
  CPPUNIT_TEST_SUITE_END();

public:
  void testLibRawIsPolledSeveralTimesBeforeTheFirstRow() {
    // Binding decision 6: cancellation goes through LibRaw's progress callback, so the stages of dcraw_process poll.
    for (const NefKind k : {NefKind::HalfSize, NefKind::Full}) {
      const DecodeOut out = decodeNef(committedNef(), kindSel(k));
      CPPUNIT_ASSERT_MESSAGE(failText(out.failure), !out.failure.failed && !out.cancelled);
      CPPUNIT_ASSERT_MESSAGE("decoder polled only " + str(decoderPolls(out)) + " times", decoderPolls(out) >= 6);
    }
  }

  void testCancelOnTheFirstPollStopsBeforeAnyWork() {
    for (const NefKind k : {NefKind::HalfSize, NefKind::Full}) {
      const DecodeOut out = decodeNef(committedNef(), kindSel(k), {}, 1);
      CPPUNIT_ASSERT_MESSAGE(failText(out.failure), !out.failure.failed);
      CPPUNIT_ASSERT(out.cancelled);
      CPPUNIT_ASSERT_EQUAL(0L, out.rowsPushed);
      CPPUNIT_ASSERT(out.image.px.empty());
    }
  }

  void testCancelPartwayThroughLibRawGivesCancelled() {
    const DecodeOut clean = decodeNef(committedNef(), kindSel(NefKind::HalfSize));
    const long total = decoderPolls(clean);
    for (const long at : {total / 3, total / 2, total - 1}) {
      const DecodeOut out = decodeNef(committedNef(), kindSel(NefKind::HalfSize), {}, at);
      CPPUNIT_ASSERT_MESSAGE("cancel at poll " + str(at) + ": " + failText(out.failure), !out.failure.failed);
      CPPUNIT_ASSERT_MESSAGE("cancel at poll " + str(at) + " not reported", out.cancelled);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("no row may be pushed", 0L, out.rowsPushed);
      CPPUNIT_ASSERT(out.image.px.empty());
    }
  }

  void testCancelPartwayThroughFullDemosaicGivesCancelled() {
    const DecodeOut clean = decodeNef(committedNef(), kindSel(NefKind::Full));
    const DecodeOut out = decodeNef(committedNef(), kindSel(NefKind::Full), {}, decoderPolls(clean) / 2);
    CPPUNIT_ASSERT_MESSAGE(failText(out.failure), !out.failure.failed);
    CPPUNIT_ASSERT(out.cancelled);
    CPPUNIT_ASSERT_EQUAL(0L, out.rowsPushed);
  }

  void testCancelledLibRawDecodeIsNeverAnError() {
    for (const long at : {1L, 2L, 3L, 4L, 5L}) {
      const DecodeOut out = decodeNef(committedNef(), kindSel(NefKind::Full), {}, at);
      CPPUNIT_ASSERT_MESSAGE("cancel at poll " + str(at) + ": " + failText(out.failure), !out.failure.failed);
      CPPUNIT_ASSERT_MESSAGE("cancel at poll " + str(at) + " not reported", out.cancelled);
    }
  }

  void testCancelDuringRowPushesOnTheLibRawPath() {
    const DecodeOut clean = decodeNef(committedNef(), kindSel(NefKind::HalfSize));
    const long during = decoderPolls(clean) + 200; // 200 rows into the push phase
    const DecodeOut out = decodeNef(committedNef(), kindSel(NefKind::HalfSize), {}, during);
    CPPUNIT_ASSERT_MESSAGE(failText(out.failure), !out.failure.failed);
    CPPUNIT_ASSERT(out.cancelled);
    CPPUNIT_ASSERT_MESSAGE("rows pushed " + str(out.rowsPushed), out.rowsPushed > 0 && out.rowsPushed < 1007);
  }

  void testCancelOnThePreviewPathStopsPartway() {
    const DecodeOut out = decodeNef(committedNef(), kindSel(NefKind::Preview, 1, 8), {}, 150);
    CPPUNIT_ASSERT_MESSAGE(failText(out.failure), !out.failure.failed);
    CPPUNIT_ASSERT(out.cancelled);
    CPPUNIT_ASSERT_MESSAGE("rows pushed " + str(out.rowsPushed), out.rowsPushed < 2000);
    CPPUNIT_ASSERT(out.image.px.empty());
  }

  void testDecoderIsReusableAfterACancel() {
    const DecodeOut clean = decodeNef(committedNef(), kindSel(NefKind::HalfSize));
    CPPUNIT_ASSERT(decodeNef(committedNef(), kindSel(NefKind::HalfSize), {}, decoderPolls(clean) / 2).cancelled);
    const DecodeOut again = decodeNef(committedNef(), kindSel(NefKind::HalfSize));
    CPPUNIT_ASSERT_MESSAGE(failText(again.failure), !again.failure.failed && !again.cancelled);
    CPPUNIT_ASSERT_MESSAGE("decode after a cancel differs", clean.image == again.image);
  }

  void testCancelledDecodesLeakNothing() {
    const Bytes nef = committedNef();
    for (int i = 0; i < 2; ++i) {
      (void)decodeNef(nef, kindSel(NefKind::Full), {}, 3);
    }
    const std::size_t heap0 = codec_test::heapInUse();
    const std::size_t fds0 = codec_test::openFdCount();
    for (int i = 0; i < 30; ++i) {
      (void)decodeNef(nef, kindSel(NefKind::Full), {}, 4);
      (void)decodeNef(nef, kindSel(NefKind::HalfSize), {}, 1);
      (void)decodeNef(nef, kindSel(NefKind::Preview, 1, 8), {}, 100);
    }
    const std::size_t heap1 = codec_test::heapInUse();
    const std::size_t grown = heap1 > heap0 ? heap1 - heap0 : 0;
    CPPUNIT_ASSERT_MESSAGE(
      "heap grew by " + std::to_string(grown) + " bytes over 90 cancelled decodes", grown < 768 * 1024
    );
    CPPUNIT_ASSERT_EQUAL_MESSAGE("descriptors", fds0, codec_test::openFdCount());
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(NefCancelTest);
