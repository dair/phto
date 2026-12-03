// Plan 0023 §4.1/§8.1, binding decisions 3 and 7: security limits give CodecException(TooLarge) (distinct from Corrupt)
// before any row is pushed; corrupt, truncated and missing files give typed exceptions that free everything.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstring>
#include <fstream>
#include <random>

#include "CodecFixtures.h"
#include "HeicFixtures.h"
#include "HeicNefSupport.h"
#include "HeicTestUtil.h"

using namespace hn_test;

namespace {

constexpr HeicSel PRIMARY{false, 0};

Bytes validFile() {
  heic_test::HeicSpec s;
  s.w = 1200;
  s.h = 800;
  s.thumbs = {{600, 400}};
  return heic_test::buildHeic(s);
}

Bytes primaryOnlyFile() {
  heic_test::HeicSpec s;
  s.w = 1200;
  s.h = 800;
  return heic_test::buildHeic(s);
}

Bytes garbage(std::size_t n, unsigned seed) {
  std::mt19937 rng(seed);
  Bytes b(n);
  for (auto& v : b) {
    v = static_cast<std::uint8_t>(rng());
  }
  return b;
}

void expectTyped(const std::string& what, const Failure& f, const std::string& code) {
  CPPUNIT_ASSERT_MESSAGE(what + ": expected " + code + " but " + failText(f), f.failed && f.typed);
  CPPUNIT_ASSERT_EQUAL_MESSAGE(what + " (" + f.what + ")", code, f.code);
}

} // namespace

class HeicErrorTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(HeicErrorTest);
  CPPUNIT_TEST(testPixelLimitBelowTheImageIsTooLarge);
  CPPUNIT_TEST(testPixelLimitAtTheImageSizeIsAccepted);
  CPPUNIT_TEST(testMemoryLimitBelowTheNeedIsTooLarge);
  CPPUNIT_TEST(testGenerousLimitsDecode);
  CPPUNIT_TEST(testTooLargeIsNotCorrupt);
  CPPUNIT_TEST(testTooLargeHappensBeforeAnyRowIsPushed);
  CPPUNIT_TEST(testPixelLimitAppliesToTheCommittedIphonePrimary);
  CPPUNIT_TEST(testMissingFileIsOpenFailed);
  CPPUNIT_TEST(testEmptyAndShortReadableFilesAreCorrupt);
  CPPUNIT_TEST(testMissingFileAndDirectoryAreOpenFailed);
  CPPUNIT_TEST(testUnreadableFileIsOpenFailed);
  CPPUNIT_TEST(testGarbageIsTypedCorrupt);
  CPPUNIT_TEST(testAnotherFormatsFileIsTyped);
  CPPUNIT_TEST(testTruncatedFilesAreTypedCorrupt);
  CPPUNIT_TEST(testTruncatedThumbnailDataIsCorruptOnTheThumbnailPath);
  CPPUNIT_TEST(testDamagedStreamStartIsTypedCorrupt);
  CPPUNIT_TEST(testZeroedPayloadIsCorruptForPrimaryAndThumbnail);
  CPPUNIT_TEST(testProbeOfBrokenFilesIsTyped);
  CPPUNIT_TEST(testFailingDecodesDoNotLeakHeapOrDescriptors);
  CPPUNIT_TEST_SUITE_END();

public:
  void testPixelLimitBelowTheImageIsTooLarge() {
    Limits l;
    l.maxPixels = 1200ull * 800 - 1;
    expectTyped("959999 px cap", decodeHeic(validFile(), PRIMARY, l).failure, "TooLarge");
  }

  void testPixelLimitAtTheImageSizeIsAccepted() {
    Limits l;
    l.maxPixels = 1200ull * 800;
    const DecodeOut out = decodeHeic(validFile(), PRIMARY, l);
    CPPUNIT_ASSERT_MESSAGE("the exact pixel count must pass: " + failText(out.failure), !out.failure.failed);
  }

  void testMemoryLimitBelowTheNeedIsTooLarge() {
    Limits l;
    l.maxMemoryBytes = 64 * 1024;
    expectTyped("64 KiB memory cap", decodeHeic(validFile(), PRIMARY, l).failure, "TooLarge");
  }

  void testGenerousLimitsDecode() {
    Limits l;
    l.maxPixels = 100ull * 1000 * 1000;
    l.maxMemoryBytes = 1ull << 30;
    const DecodeOut out = decodeHeic(validFile(), PRIMARY, l);
    CPPUNIT_ASSERT_MESSAGE(failText(out.failure), !out.failure.failed && !out.cancelled);
    CPPUNIT_ASSERT(out.decoded == (Dim{1200, 800}));
  }

  void testTooLargeIsNotCorrupt() {
    Limits l;
    l.maxPixels = 10;
    const Failure f = decodeHeic(validFile(), PRIMARY, l).failure;
    CPPUNIT_ASSERT_MESSAGE(failText(f), f.failed && f.typed && f.code != "Corrupt" && f.code != "OpenFailed");
  }

  void testTooLargeHappensBeforeAnyRowIsPushed() {
    Limits l;
    l.maxPixels = 1000;
    const DecodeOut out = decodeHeic(validFile(), PRIMARY, l);
    CPPUNIT_ASSERT(out.failure.failed);
    CPPUNIT_ASSERT_EQUAL(0L, out.rowsPushed);
    CPPUNIT_ASSERT(out.image.px.empty());
  }

  void testPixelLimitAppliesToTheCommittedIphonePrimary() {
    Limits l;
    l.maxPixels = 10ull * 1000 * 1000; // the iPhone file is 12.2 MP
    expectTyped("10 MP cap on a 12 MP file", decodeHeic(committedHeic(), PRIMARY, l).failure, "TooLarge");
    l.maxPixels = 13ull * 1000 * 1000;
    const DecodeOut ok = decodeHeic(committedHeic(), PRIMARY, l);
    CPPUNIT_ASSERT_MESSAGE("13 MP cap: " + failText(ok.failure), !ok.failure.failed);
  }

  void testMissingFileIsOpenFailed() {
    const HeicProbeOut p = probeHeicPath("/nonexistent/dir/missing.heic");
    expectTyped("probe of a missing file", p.failure, "OpenFailed");
  }

  void testEmptyAndShortReadableFilesAreCorrupt() {
    // Ruling: a readable empty or short file is Corrupt; OpenFailed is only for OS-level open failures.
    for (const std::size_t n : {std::size_t{0}, std::size_t{3}}) {
      expectTyped("decode of " + std::to_string(n) + " bytes", decodeHeic(garbage(n, 1), PRIMARY).failure, "Corrupt");
      expectTyped("probe of " + std::to_string(n) + " bytes", probeHeic(garbage(n, 1)).failure, "Corrupt");
    }
  }

  void testMissingFileAndDirectoryAreOpenFailed() {
    expectTyped("decode, missing", decodeHeicPath("/nonexistent/dir/missing.heic", PRIMARY).failure, "OpenFailed");
    expectTyped("decode, directory", decodeHeicPath("/tmp", PRIMARY).failure, "OpenFailed");
    expectTyped("probe, directory", probeHeicPath("/tmp").failure, "OpenFailed");
  }

  void testUnreadableFileIsOpenFailed() {
    if (::geteuid() == 0) {
      return; // root ignores file modes: skipped as root (ruling)
    }
    const std::string path = "/tmp/hn_unreadable_" + std::to_string(::getpid()) + ".heic";
    {
      std::ofstream out(path, std::ios::binary);
      out << "x";
    }
    ::chmod(path.c_str(), 0);
    const Failure f = decodeHeicPath(path, PRIMARY).failure;
    ::unlink(path.c_str());
    expectTyped("file without read permission", f, "OpenFailed");
  }

  void testGarbageIsTypedCorrupt() {
    for (std::size_t n : {std::size_t{1}, std::size_t{16}, std::size_t{4096}}) {
      expectTyped("garbage " + std::to_string(n), decodeHeic(garbage(n, 7), PRIMARY).failure, "Corrupt");
    }
  }

  void testAnotherFormatsFileIsTyped() {
    const Bytes jpeg = codec_test::committedJpeg();
    const Failure f = decodeHeic(jpeg, PRIMARY).failure;
    CPPUNIT_ASSERT_MESSAGE("a JPEG fed to the HEIC decoder: " + failText(f), f.failed && f.typed);
  }

  void testTruncatedFilesAreTypedCorrupt() {
    const Bytes file = primaryOnlyFile();
    for (const std::size_t n :
         {std::size_t{0},
          std::size_t{4},
          std::size_t{12},
          std::size_t{100},
          file.size() / 4,
          file.size() / 2,
          file.size() * 9 / 10,
          file.size() - 1}) {
      const DecodeOut out = decodeHeic(codec_test::truncated(file, n), PRIMARY);
      const std::string what = "cut at " + std::to_string(n) + " of " + std::to_string(file.size());
      CPPUNIT_ASSERT_MESSAGE(what + ": " + failText(out.failure), out.failure.failed && out.failure.typed);
      CPPUNIT_ASSERT_MESSAGE(what + ": code " + out.failure.code, out.failure.code == "Corrupt");
      CPPUNIT_ASSERT_MESSAGE(what + ": no image may be produced", out.image.px.empty());
      CPPUNIT_ASSERT_EQUAL_MESSAGE(what + ": no sink may be created", 0, out.sinkCalls);
    }
  }

  void testTruncatedThumbnailDataIsCorruptOnTheThumbnailPath() {
    // libheif stores the thumbnail after the primary: the tail of the file belongs to it. Strict decoding applies to
    // thumbnail items too (t4-dev), so the thumbnail decode fails while the intact primary still decodes.
    const Bytes file = validFile();
    const Bytes cut = codec_test::truncated(file, file.size() * 9 / 10);
    const DecodeOut thumb = decodeHeic(cut, HeicSel{true, 0});
    expectTyped("thumbnail of a cut file", thumb.failure, "Corrupt");
    CPPUNIT_ASSERT_EQUAL(0, thumb.sinkCalls);
    const DecodeOut primary = decodeHeic(cut, PRIMARY);
    CPPUNIT_ASSERT_MESSAGE("the primary is intact: " + failText(primary.failure), !primary.failure.failed);
  }

  /// Offset of the first payload byte of the `mdat` box (box type at +4, payload after the 8-byte header).
  static std::size_t mdatPayload(const Bytes& file) {
    for (std::size_t i = 4; i + 8 < file.size(); ++i) {
      if (std::memcmp(&file[i], "mdat", 4) == 0) {
        return i + 4;
      }
    }
    CPPUNIT_FAIL("fixture has no mdat box");
    return 0;
  }

  void testDamagedStreamStartIsTypedCorrupt() {
    // Ruling: HEIC decoding is strict; a damaged stream never yields a partial image. Damage that destroys the
    // bitstream structure (NAL header / slice header) is detected; random payload bytes inside a slice are not
    // detectable by libheif/libde265 and are recorded as a gap (docs/testing/transcode-heic-nef.md).
    const Bytes clean = primaryOnlyFile();
    const std::size_t start = mdatPayload(clean);
    for (const std::size_t len : {std::size_t{4}, std::size_t{16}, std::size_t{64}}) {
      Bytes file = clean;
      std::mt19937 rng(static_cast<unsigned>(len));
      for (std::size_t i = start; i < start + len; ++i) {
        file[i] = static_cast<std::uint8_t>(rng());
      }
      const DecodeOut out = decodeHeic(file, PRIMARY);
      const std::string what = "first " + std::to_string(len) + " bytes randomised";
      expectTyped(what, out.failure, "Corrupt");
      CPPUNIT_ASSERT_EQUAL_MESSAGE(what, 0, out.sinkCalls);
      CPPUNIT_ASSERT_MESSAGE(what, out.image.px.empty());
    }
  }

  void testZeroedPayloadIsCorruptForPrimaryAndThumbnail() {
    Bytes file = validFile();
    for (std::size_t i = mdatPayload(file); i < file.size(); ++i) {
      file[i] = 0;
    }
    for (const HeicSel sel : {PRIMARY, HeicSel{true, 0}}) {
      const DecodeOut out = decodeHeic(file, sel);
      expectTyped(sel.thumbnail ? "thumbnail" : "primary", out.failure, "Corrupt");
      CPPUNIT_ASSERT_EQUAL(0, out.sinkCalls);
      CPPUNIT_ASSERT(out.image.px.empty());
    }
  }

  void testProbeOfBrokenFilesIsTyped() {
    const Bytes file = validFile();
    for (const Bytes& broken : {Bytes{}, garbage(512, 3), codec_test::truncated(file, 100)}) {
      const HeicProbeOut p = probeHeic(broken);
      CPPUNIT_ASSERT_MESSAGE("probe of broken input: " + failText(p.failure), p.failure.failed && p.failure.typed);
    }
  }

  void testFailingDecodesDoNotLeakHeapOrDescriptors() {
    const Bytes file = validFile();
    const Bytes cut = codec_test::truncated(file, file.size() / 2);
    const Bytes junk = garbage(2048, 11);
    Limits tiny;
    tiny.maxPixels = 100;
    const auto round = [&] {
      (void)decodeHeic(cut, PRIMARY);
      (void)decodeHeic(junk, PRIMARY);
      (void)decodeHeic(file, PRIMARY, tiny);
      (void)probeHeic(cut);
    };
    for (int i = 0; i < 5; ++i) {
      round(); // warm-up: plugin loading, thread pools, allocator arenas
    }
    const std::size_t heap0 = codec_test::heapInUse();
    const std::size_t fds0 = codec_test::openFdCount();
    for (int i = 0; i < 100; ++i) {
      round();
    }
    const std::size_t heap1 = codec_test::heapInUse();
    const std::size_t grown = heap1 > heap0 ? heap1 - heap0 : 0;
    CPPUNIT_ASSERT_MESSAGE(
      "heap grew by " + std::to_string(grown) + " bytes over 400 failing calls", grown < 768 * 1024
    );
    CPPUNIT_ASSERT_EQUAL_MESSAGE("descriptors", fds0, codec_test::openFdCount());
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(HeicErrorTest);
