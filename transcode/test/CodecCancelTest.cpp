// Plan 0023 §8.2, decision 8: cancelling through the resampler's cancel check stops a JPEG/PNG decode partway, reports
// Cancelled (not an error), leaves no state behind and leaks nothing.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <functional>
#include <string>

#include "CodecFixtures.h"
#include "CodecSupport.h"
#include "PixelFixtures.h"

using namespace codec_test;

namespace {

constexpr int W = 160;
constexpr int H = 400;

struct Source {
  std::string name;
  Bytes file;
  bool jpeg;
};

std::vector<Source> sources() {
  const Img rgb = pixel_test::asymmetricScene(W, H, 3);
  rawcodec::JpegOpts base;
  base.sampling = 2;
  rawcodec::JpegOpts prog = base;
  prog.progressive = true;
  rawcodec::JpegOpts gray;
  gray.space = rawcodec::JpegSpace::Gray;
  return {
    {"jpeg baseline", rawcodec::writeJpeg(rgb, base), true},
    {"jpeg progressive", rawcodec::writeJpeg(rgb, prog), true},
    {"jpeg gray", rawcodec::writeJpeg(pixel_test::asymmetricScene(W, H, 1), gray), true},
    {"png plain", rawcodec::writePng(pngSpecFromImg(rgb, false)), false},
    {"png adam7", rawcodec::writePng(pngSpecFromImg(rgb, true)), false},
    {"png rgba 16-bit", rawcodec::writePng(rawcodec::makePngSpec(rawcodec::PNG_RGBA, 16, W, H, false, false)), false},
  };
}

DecodeOut run(const Source& s, long cancelAt) {
  return s.jpeg ? decodeJpeg(s.file, W, H, cancelAt) : decodePng(s.file, W, H, cancelAt);
}

} // namespace

class CodecCancelTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(CodecCancelTest);
  CPPUNIT_TEST(testCancelStopsPartwayAndIsNotAnError);
  CPPUNIT_TEST(testCancelOnTheFirstPoll);
  CPPUNIT_TEST(testScaledJpegDecodeCancels);
  CPPUNIT_TEST(testCancelDuringProgressiveScans);
  CPPUNIT_TEST(testCancelDuringAdam7Read);
  CPPUNIT_TEST(testNeverCancellingPollsAtLeastOncePerRow);
  CPPUNIT_TEST(testDecoderIsReusableAfterACancel);
  CPPUNIT_TEST(testCancelledDecodesLeakNothing);
  CPPUNIT_TEST_SUITE_END();

public:
  void testCancelStopsPartwayAndIsNotAnError() {
    for (const Source& s : sources()) {
      const DecodeOut out = run(s, 40);
      CPPUNIT_ASSERT_MESSAGE(s.name + ": " + out.failure.what, !out.failure.failed);
      CPPUNIT_ASSERT_MESSAGE(s.name + ": cancellation not reported", out.cancelled);
      CPPUNIT_ASSERT_MESSAGE(s.name + ": no image may be produced", out.image.px.empty());
      CPPUNIT_ASSERT_MESSAGE(s.name + ": polled " + std::to_string(out.polls), out.polls >= 40);
      CPPUNIT_ASSERT_MESSAGE(
        s.name + ": decode did not stop partway, polled " + std::to_string(out.polls) + " of " + std::to_string(H) +
          " rows",
        out.polls <= H / 2
      );
    }
  }

  void testCancelOnTheFirstPoll() {
    for (const Source& s : sources()) {
      const DecodeOut out = run(s, 1);
      CPPUNIT_ASSERT_MESSAGE(s.name + ": " + out.failure.what, !out.failure.failed);
      CPPUNIT_ASSERT_MESSAGE(s.name + ": cancellation not reported", out.cancelled);
      CPPUNIT_ASSERT_MESSAGE(s.name + ": polled " + std::to_string(out.polls), out.polls >= 1 && out.polls <= 8);
    }
  }

  void testScaledJpegDecodeCancels() {
    const Bytes file = rawcodec::writeJpeg(pixel_test::asymmetricScene(800, 600, 3), {});
    const DecodeOut out = decodeJpeg(file, 200, 150, 10); // scaled to 2/8: 150 rows reach the resampler
    CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
    CPPUNIT_ASSERT(out.cancelled);
    CPPUNIT_ASSERT_EQUAL(2, out.scaleNum);
    CPPUNIT_ASSERT_MESSAGE("polled " + std::to_string(out.polls), out.polls >= 10 && out.polls <= 75);
  }

  void testCancelDuringProgressiveScans() {
    // A progressive file is read scan by scan before the first output row exists; the cancel check must be honoured
    // there too (plan 0023 §8.2), so a very early cancel stops long before the decode would have finished.
    rawcodec::JpegOpts prog;
    prog.progressive = true;
    prog.sampling = 2;
    const Bytes file = rawcodec::writeJpeg(pixel_test::noise(400, 600, 3, 17), prog);
    const DecodeOut out = decodeJpeg(file, 400, 600, 3);
    CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
    CPPUNIT_ASSERT(out.cancelled);
    CPPUNIT_ASSERT(out.image.px.empty());
    CPPUNIT_ASSERT_MESSAGE("polled " + std::to_string(out.polls), out.polls >= 3 && out.polls <= 24);
  }

  void testCancelDuringAdam7Read() {
    // Adam7 files are decoded whole; the check must fire during the passes, before any row reaches the resampler.
    const Bytes file = rawcodec::writePng(pngSpecFromImg(pixel_test::noise(300, 500, 4, 8), true));
    const DecodeOut out = decodePng(file, 300, 500, 40);
    CPPUNIT_ASSERT_MESSAGE(out.failure.what, !out.failure.failed);
    CPPUNIT_ASSERT(out.cancelled);
    CPPUNIT_ASSERT(out.image.px.empty());
    CPPUNIT_ASSERT_MESSAGE("polled " + std::to_string(out.polls), out.polls >= 40 && out.polls <= 120);
  }

  void testNeverCancellingPollsAtLeastOncePerRow() {
    for (const Source& s : sources()) {
      const DecodeOut out = run(s, 0);
      CPPUNIT_ASSERT_MESSAGE(s.name + ": " + out.failure.what, !out.failure.failed);
      CPPUNIT_ASSERT_MESSAGE(s.name + ": spurious cancel", !out.cancelled);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(s.name + " height", H, out.image.h);
      CPPUNIT_ASSERT_MESSAGE(
        s.name + ": polled " + std::to_string(out.polls) + " times for " + std::to_string(H) + " rows", out.polls >= H
      );
    }
  }

  void testDecoderIsReusableAfterACancel() {
    for (const Source& s : sources()) {
      const DecodeOut clean = run(s, 0);
      CPPUNIT_ASSERT(run(s, 25).cancelled);
      const DecodeOut again = run(s, 0);
      CPPUNIT_ASSERT_MESSAGE(s.name + ": " + again.failure.what, !again.failure.failed && !again.cancelled);
      CPPUNIT_ASSERT_MESSAGE(s.name + ": decode after a cancel differs", clean.image == again.image);
    }
  }

  void testCancelledDecodesLeakNothing() {
    for (const Source& s : sources()) {
      for (int i = 0; i < 8; ++i) {
        (void)run(s, 5);
      }
      const std::size_t heap = heapInUse();
      const std::size_t fds = openFdCount();
      for (int i = 0; i < 300; ++i) {
        CPPUNIT_ASSERT(run(s, 5).cancelled);
      }
      const std::size_t grown = heapInUse() > heap ? heapInUse() - heap : 0;
      CPPUNIT_ASSERT_MESSAGE(s.name + ": heap grew by " + std::to_string(grown), grown < 768 * 1024);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(s.name + ": open descriptors", fds, openFdCount());
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(CodecCancelTest);
