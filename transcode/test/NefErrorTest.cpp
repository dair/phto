// Plan 0023 §4.1/§8.1, binding decisions 6 and 7: LibRaw limits (pixels, memory) give TooLarge before any row is
// pushed; corrupt, truncated and missing files give typed exceptions; failures free everything.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>
#include <sys/stat.h>
#include <unistd.h>

#include <fstream>
#include <random>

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

constexpr std::uint64_t RAW_PIXELS = 3039ull * 2014;

void expectTyped(const std::string& what, const Failure& f, const std::string& code) {
  CPPUNIT_ASSERT_MESSAGE(what + ": expected " + code + " but " + failText(f), f.failed && f.typed);
  CPPUNIT_ASSERT_EQUAL_MESSAGE(what + " (" + f.what + ")", code, f.code);
}

Bytes junk(std::size_t n) {
  std::mt19937 rng(9);
  Bytes b(n);
  for (auto& v : b) {
    v = static_cast<std::uint8_t>(rng());
  }
  return b;
}

} // namespace

class NefErrorTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(NefErrorTest);
  CPPUNIT_TEST(testPixelLimitBelowTheRawOutputIsTooLargeForBothLibRawPaths);
  CPPUNIT_TEST(testPixelLimitAtTheRawOutputIsAccepted);
  CPPUNIT_TEST(testMemoryLimitBelowTheNeedIsTooLarge);
  CPPUNIT_TEST(testTooLargeIsNotCorruptAndPushesNoRow);
  CPPUNIT_TEST(testGenerousLimitsDecode);
  CPPUNIT_TEST(testMissingFileIsOpenFailed);
  CPPUNIT_TEST(testEmptyAndShortReadableFilesAreCorrupt);
  CPPUNIT_TEST(testGarbageIsCorruptOrUnsupportedNeverOpenFailed);
  CPPUNIT_TEST(testMissingFileAndDirectoryAreOpenFailed);
  CPPUNIT_TEST(testUnreadableFileIsOpenFailed);
  CPPUNIT_TEST(testPixelCapIsASourceCapOnEveryPath);
  CPPUNIT_TEST(testPixelCapAtTheRawSizeAcceptsEveryPath);
  CPPUNIT_TEST(testTruncatedInsideTheRawPayloadIsTypedCorrupt);
  CPPUNIT_TEST(testTruncatedInsideTheSelectedPreviewIsTypedCorrupt);
  CPPUNIT_TEST(testSmallPreviewSurvivesATruncationBehindIt);
  CPPUNIT_TEST(testTinyTruncationIsTyped);
  CPPUNIT_TEST(testFailingDecodesDoNotLeakHeapOrDescriptors);
  CPPUNIT_TEST_SUITE_END();

public:
  void testPixelLimitBelowTheRawOutputIsTooLargeForBothLibRawPaths() {
    Limits l;
    l.maxPixels = RAW_PIXELS - 1;
    expectTyped("full", decodeNef(committedNef(), kindSel(NefKind::Full), l).failure, "TooLarge");
    expectTyped("half", decodeNef(committedNef(), kindSel(NefKind::HalfSize), l).failure, "TooLarge");
  }

  void testPixelLimitAtTheRawOutputIsAccepted() {
    Limits l;
    l.maxPixels = RAW_PIXELS;
    const DecodeOut out = decodeNef(committedNef(), kindSel(NefKind::HalfSize), l);
    CPPUNIT_ASSERT_MESSAGE("exactly the raw pixel count must pass: " + failText(out.failure), !out.failure.failed);
  }

  void testMemoryLimitBelowTheNeedIsTooLarge() {
    Limits l;
    l.maxMemoryBytes = 1024 * 1024; // LibRaw needs >= 12 MB for the 6 MP raw
    expectTyped("full with 1 MiB", decodeNef(committedNef(), kindSel(NefKind::Full), l).failure, "TooLarge");
    expectTyped("half with 1 MiB", decodeNef(committedNef(), kindSel(NefKind::HalfSize), l).failure, "TooLarge");
  }

  void testTooLargeIsNotCorruptAndPushesNoRow() {
    Limits l;
    l.maxPixels = 1000;
    const DecodeOut out = decodeNef(committedNef(), kindSel(NefKind::Full), l);
    CPPUNIT_ASSERT_MESSAGE(
      failText(out.failure), out.failure.failed && out.failure.typed && out.failure.code != "Corrupt"
    );
    CPPUNIT_ASSERT_EQUAL(0L, out.rowsPushed);
    CPPUNIT_ASSERT_EQUAL(0, out.sinkCalls);
    CPPUNIT_ASSERT(out.image.px.empty());
  }

  void testGenerousLimitsDecode() {
    Limits l;
    l.maxPixels = 100ull * 1000 * 1000;
    l.maxMemoryBytes = 1ull << 30;
    const DecodeOut out = decodeNef(committedNef(), kindSel(NefKind::HalfSize), l);
    CPPUNIT_ASSERT_MESSAGE(failText(out.failure), !out.failure.failed && !out.cancelled);
  }

  void testMissingFileIsOpenFailed() {
    const NefProbeOut p = probeNefPath("/nonexistent/dir/missing.nef");
    expectTyped("probe", p.failure, "OpenFailed");
  }

  void testEmptyAndShortReadableFilesAreCorrupt() {
    for (const NefKind k : {NefKind::Preview, NefKind::HalfSize, NefKind::Full}) {
      for (const std::size_t len : {std::size_t{0}, std::size_t{3}}) {
        expectTyped(
          "kind " + std::to_string(static_cast<int>(k)) + ", " + std::to_string(len) + " bytes",
          decodeNef(junk(len), kindSel(k, 1)).failure,
          "Corrupt"
        );
      }
    }
  }

  void testGarbageIsCorruptOrUnsupportedNeverOpenFailed() {
    const Failure f = decodeNef(junk(8192), kindSel(NefKind::Full)).failure;
    CPPUNIT_ASSERT_MESSAGE("garbage: " + failText(f), f.failed && f.typed);
    CPPUNIT_ASSERT_MESSAGE("code " + f.code, f.code == "Corrupt" || f.code == "Unsupported");
  }

  void testMissingFileAndDirectoryAreOpenFailed() {
    expectTyped("missing", decodeNefPath("/nonexistent/dir/missing.nef", kindSel(NefKind::Full)).failure, "OpenFailed");
    expectTyped("directory", decodeNefPath("/tmp", kindSel(NefKind::Full)).failure, "OpenFailed");
  }

  void testUnreadableFileIsOpenFailed() {
    if (::geteuid() == 0) {
      return; // root ignores file modes: skipped as root (ruling)
    }
    const std::string path = "/tmp/hn_unreadable_" + std::to_string(::getpid()) + ".nef";
    {
      std::ofstream out(path, std::ios::binary);
      out << "x";
    }
    ::chmod(path.c_str(), 0);
    const Failure f = decodeNefPath(path, kindSel(NefKind::Full)).failure;
    ::unlink(path.c_str());
    expectTyped("file without read permission", f, "OpenFailed");
  }

  void testPixelCapIsASourceCapOnEveryPath() {
    // Ruling: compared against the UNHALVED raw size (3039x2014) for Preview, HalfSize and Full alike.
    Limits l;
    l.maxPixels = RAW_PIXELS - 1;
    for (const NefSel& sel :
         {kindSel(NefKind::Preview, 2),
          kindSel(NefKind::Preview, 1),
          kindSel(NefKind::HalfSize),
          kindSel(NefKind::Full)}) {
      const DecodeOut out = decodeNef(committedNef(), sel, l);
      expectTyped(
        "kind " + std::to_string(static_cast<int>(sel.kind)) + " index " + std::to_string(sel.index),
        out.failure,
        "TooLarge"
      );
      CPPUNIT_ASSERT_EQUAL(0, out.sinkCalls);
    }
    l.maxPixels = 570ull * 375 + 1; // between the preview/half sizes and the raw size
    expectTyped(
      "preview 570x375 under a 214 kpx cap",
      decodeNef(committedNef(), kindSel(NefKind::Preview, 2), l).failure,
      "TooLarge"
    );
    l.maxPixels = 1519ull * 1007 + 1;
    expectTyped(
      "half size under a 1.5 Mpx cap", decodeNef(committedNef(), kindSel(NefKind::HalfSize), l).failure, "TooLarge"
    );
  }

  void testPixelCapAtTheRawSizeAcceptsEveryPath() {
    Limits l;
    l.maxPixels = RAW_PIXELS;
    for (const NefSel& sel : {kindSel(NefKind::Preview, 2), kindSel(NefKind::HalfSize)}) {
      const DecodeOut out = decodeNef(committedNef(), sel, l);
      CPPUNIT_ASSERT_MESSAGE(
        "kind " + std::to_string(static_cast<int>(sel.kind)) + ": " + failText(out.failure),
        !out.failure.failed && !out.cancelled
      );
    }
  }

  void testTruncatedInsideTheRawPayloadIsTypedCorrupt() {
    // Previews end at byte 840832; the compressed raw data follows. Cut in the middle of it.
    for (const std::size_t n : {std::size_t{1500000}, std::size_t{3000000}, std::size_t{5300000}}) {
      const Bytes cut = codec_test::truncated(committedNef(), n);
      for (const NefKind k : {NefKind::HalfSize, NefKind::Full}) {
        const DecodeOut out = decodeNef(cut, kindSel(k));
        const std::string what = "cut at " + std::to_string(n) + (k == NefKind::Full ? " full" : " half");
        expectTyped(what, out.failure, "Corrupt");
        CPPUNIT_ASSERT_MESSAGE(what + ": no image may be produced", out.image.px.empty());
      }
    }
  }

  void testTruncatedInsideTheSelectedPreviewIsTypedCorrupt() {
    // Preview 1 (3008x2000) spans 169728..840832; a 400 kB prefix holds the headers and only part of it.
    const Bytes cut = codec_test::truncated(committedNef(), 400000);
    expectTyped("cut preview", decodeNef(cut, kindSel(NefKind::Preview, 1)).failure, "Corrupt");
  }

  void testSmallPreviewSurvivesATruncationBehindIt() {
    // Preview 2 (570x375, bytes 13464..111781) is complete in a 400 kB prefix: the preview path needs nothing else.
    const DecodeOut out = decodeNef(codec_test::truncated(committedNef(), 400000), kindSel(NefKind::Preview, 2));
    CPPUNIT_ASSERT_MESSAGE(failText(out.failure), !out.failure.failed && !out.cancelled);
    CPPUNIT_ASSERT(out.decoded == (Dim{570, 375}));
  }

  void testTinyTruncationIsTyped() {
    for (std::size_t n : {std::size_t{16}, std::size_t{2048}}) {
      const Failure f = decodeNef(codec_test::truncated(committedNef(), n), kindSel(NefKind::Full)).failure;
      CPPUNIT_ASSERT_MESSAGE("cut at " + std::to_string(n) + ": " + failText(f), f.failed && f.typed);
    }
  }

  void testFailingDecodesDoNotLeakHeapOrDescriptors() {
    const Bytes good = committedNef();
    const Bytes rawCut = codec_test::truncated(good, 2000000);
    const Bytes previewCut = codec_test::truncated(good, 400000);
    const Bytes garbage = junk(4096);
    Limits tiny;
    tiny.maxPixels = 1000;
    const auto round = [&] {
      (void)decodeNef(rawCut, kindSel(NefKind::HalfSize));
      (void)decodeNef(previewCut, kindSel(NefKind::Preview, 1));
      (void)decodeNef(garbage, kindSel(NefKind::Full));
      (void)decodeNef(good, kindSel(NefKind::Full), tiny);
    };
    for (int i = 0; i < 3; ++i) {
      round();
    }
    const std::size_t heap0 = codec_test::heapInUse();
    const std::size_t fds0 = codec_test::openFdCount();
    for (int i = 0; i < 40; ++i) {
      round();
    }
    const std::size_t heap1 = codec_test::heapInUse();
    const std::size_t grown = heap1 > heap0 ? heap1 - heap0 : 0;
    CPPUNIT_ASSERT_MESSAGE(
      "heap grew by " + std::to_string(grown) + " bytes over 160 failing decodes", grown < 768 * 1024
    );
    CPPUNIT_ASSERT_EQUAL_MESSAGE("descriptors", fds0, codec_test::openFdCount());
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(NefErrorTest);
