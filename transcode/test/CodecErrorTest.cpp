// Plan 0023 §8.2, decision 8: truncated or corrupt JPEG/PNG files give a typed CodecException (never std::bad_alloc,
// never a hang or crash) and leak nothing. The loops make leaks visible: heap and descriptor counts must not grow.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <algorithm>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "CodecFixtures.h"
#include "CodecSupport.h"
#include "PixelFixtures.h"

using namespace codec_test;

namespace {

Bytes noiseJpeg(bool progressive) {
  rawcodec::JpegOpts o;
  o.quality = 90;
  o.sampling = 2;
  o.progressive = progressive;
  return rawcodec::writeJpeg(pixel_test::noise(256, 256, 3, 21), o);
}

Bytes noisePng(bool adam7) {
  return rawcodec::writePng(pngSpecFromImg(pixel_test::noise(128, 128, 3, 4), adam7));
}

void assertTyped(const Failure& f, const std::string& msg) {
  CPPUNIT_ASSERT_MESSAGE(msg + ": expected a failure", f.failed);
  CPPUNIT_ASSERT_MESSAGE(msg + ": exception is not the typed codec exception (" + f.what + ")", f.typed);
  CPPUNIT_ASSERT_MESSAGE(msg + ": reported as out of memory", f.code != "OutOfMemory");
}

void assertDecodeFails(const std::function<DecodeOut()>& run, const std::string& msg) {
  const DecodeOut out = run();
  assertTyped(out.failure, msg);
  CPPUNIT_ASSERT_MESSAGE(msg + ": no pixels may be reported", out.image.px.empty());
}

// Runs `fn` repeatedly; heap and descriptor use must be flat after a warm-up.
void assertNoGrowth(const std::function<void()>& fn, int iterations, const std::string& msg) {
  for (int i = 0; i < 8; ++i) {
    fn();
  }
  const std::size_t heap = heapInUse();
  const std::size_t fds = openFdCount();
  for (int i = 0; i < iterations; ++i) {
    fn();
  }
  const std::size_t grown = heapInUse() > heap ? heapInUse() - heap : 0;
  CPPUNIT_ASSERT_MESSAGE(
    msg + ": heap grew by " + std::to_string(grown) + " bytes over " + std::to_string(iterations) + " failures",
    grown < 768 * 1024
  );
  CPPUNIT_ASSERT_EQUAL_MESSAGE(msg + ": open descriptors", fds, openFdCount());
}

} // namespace

class CodecErrorTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(CodecErrorTest);
  CPPUNIT_TEST(testJpegTruncatedAtSeveralCutPoints);
  CPPUNIT_TEST(testJpegTruncatedInsideHeader);
  CPPUNIT_TEST(testJpegGarbageAndEmptyInput);
  CPPUNIT_TEST(testJpegCorruptHeaderFields);
  CPPUNIT_TEST(testPngTruncatedAtSeveralCutPoints);
  CPPUNIT_TEST(testPngCorruptData);
  CPPUNIT_TEST(testPngGarbageAndEmptyInput);
  CPPUNIT_TEST(testMissingFileIsOpenFailed);
  CPPUNIT_TEST(testMismatchedResamplerIsInvalidArgument);
  CPPUNIT_TEST(testJpegFailuresLeakNothing);
  CPPUNIT_TEST(testPngFailuresLeakNothing);
  CPPUNIT_TEST(testMiscFailuresLeakNothing);
  CPPUNIT_TEST_SUITE_END();

public:
  void testJpegTruncatedAtSeveralCutPoints() {
    for (const bool progressive : {false, true}) {
      const Bytes file = noiseJpeg(progressive);
      for (const double frac : {0.25, 0.5, 0.9, 0.99}) {
        const Bytes cut = truncated(file, static_cast<std::size_t>(static_cast<double>(file.size()) * frac));
        const std::string msg =
          std::string(progressive ? "progressive" : "baseline") + " cut at " + std::to_string(frac);
        assertDecodeFails([&] { return decodeJpeg(cut, 256, 256); }, msg);
        assertDecodeFails([&] { return decodeJpeg(cut, 64, 64); }, msg + " (scaled)");
      }
    }
  }

  void testJpegTruncatedInsideHeader() {
    const Bytes file = noiseJpeg(false);
    const std::size_t sos = jpegSosOffset(file);
    for (const std::size_t n : {std::size_t{2}, std::size_t{4}, std::size_t{11}, sos / 2, sos - 1, sos}) {
      const Bytes cut = truncated(file, n);
      const std::string msg = "cut at byte " + std::to_string(n);
      assertTyped(probeJpeg(cut).failure, msg + " (probe)");
      assertDecodeFails([&] { return decodeJpeg(cut, 256, 256); }, msg + " (decode)");
    }
  }

  void testJpegGarbageAndEmptyInput() {
    Bytes noise(2048);
    for (std::size_t i = 0; i < noise.size(); ++i) {
      noise[i] = static_cast<std::uint8_t>(i * 131 + (i >> 3) * 7);
    }
    const std::vector<std::pair<std::string, Bytes>> inputs = {
      {"empty", {}},
      {"one byte", {0xFF}},
      {"SOI only", {0xFF, 0xD8}},
      {"SOI EOI", {0xFF, 0xD8, 0xFF, 0xD9}},
      {"text", Bytes{'h', 'e', 'l', 'l', 'o', ' ', 'w', 'o', 'r', 'l', 'd'}},
      {"noise", noise},
      {"a PNG", noisePng(false)}
    };
    for (const auto& [label, bytes] : inputs) {
      assertTyped(probeJpeg(bytes).failure, label + " (probe)");
      assertDecodeFails([&] { return decodeJpeg(bytes, 16, 16); }, label + " (decode)");
    }
  }

  void testJpegCorruptHeaderFields() {
    const Bytes file = noiseJpeg(false);
    Bytes badPrecision = file;
    Bytes badHuffman = file;
    for (std::size_t p = 2; p + 4 < file.size();
         p += 2 + ((static_cast<std::size_t>(file[p + 2]) << 8) | file[p + 3])) {
      if (file[p + 1] == 0xDA) {
        break; // entropy-coded data follows
      }
      if (file[p + 1] == 0xC0) {
        badPrecision[p + 4] = 99; // sample precision
      } else if (file[p + 1] == 0xC4) {
        const std::size_t len = (static_cast<std::size_t>(file[p + 2]) << 8) | file[p + 3];
        std::fill(
          badHuffman.begin() + static_cast<std::ptrdiff_t>(p + 4),
          badHuffman.begin() + static_cast<std::ptrdiff_t>(p + 2 + len),
          std::uint8_t{0xFF}
        );
      }
    }
    CPPUNIT_ASSERT(badPrecision != file && badHuffman != file);
    assertTyped(probeJpeg(badPrecision).failure, "bad sample precision (probe)");
    assertDecodeFails([&] { return decodeJpeg(badPrecision, 32, 32); }, "bad sample precision");
    assertDecodeFails([&] { return decodeJpeg(badHuffman, 32, 32); }, "bogus Huffman table");
  }

  void testPngTruncatedAtSeveralCutPoints() {
    for (const bool adam7 : {false, true}) {
      const Bytes file = noisePng(adam7);
      for (const std::size_t n :
           {std::size_t{20},
            std::size_t{33},
            std::size_t{45},
            std::size_t{100},
            file.size() / 2,
            file.size() * 9 / 10,
            file.size() * 99 / 100}) {
        const std::string msg = std::string(adam7 ? "adam7" : "plain") + " cut at " + std::to_string(n);
        assertDecodeFails([&] { return decodePng(truncated(file, n), 128, 128); }, msg);
      }
      assertTyped(probePng(truncated(file, 20)).failure, "cut inside IHDR (probe)");
    }
  }

  void testPngCorruptData() {
    for (const bool adam7 : {false, true}) {
      const Bytes file = noisePng(adam7);
      Bytes badIdat = file;
      badIdat[file.size() / 2] ^= 0x5A; // CRC of the IDAT chunk no longer matches
      assertDecodeFails(
        [&] { return decodePng(badIdat, 128, 128); }, std::string(adam7 ? "adam7" : "plain") + " flipped IDAT byte"
      );
      Bytes badIhdr = file;
      badIhdr[18] ^= 0x01; // inside the IHDR width: header CRC mismatch
      assertTyped(probePng(badIhdr).failure, "IHDR CRC (probe)");
      assertDecodeFails([&] { return decodePng(badIhdr, 128, 128); }, "IHDR CRC (decode)");
      Bytes badSig = file;
      badSig[1] = 'X';
      assertTyped(probePng(badSig).failure, "signature (probe)");
    }
  }

  void testPngGarbageAndEmptyInput() {
    const std::vector<std::pair<std::string, Bytes>> inputs = {
      {"empty", {}},
      {"signature only", {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A}},
      {"text", Bytes{'n', 'o', 't', ' ', 'a', ' ', 'p', 'n', 'g', '!', '!'}},
      {"a JPEG", noiseJpeg(false)}
    };
    for (const auto& [label, bytes] : inputs) {
      assertTyped(probePng(bytes).failure, label + " (probe)");
      assertDecodeFails([&] { return decodePng(bytes, 8, 8); }, label + " (decode)");
    }
  }

  void testMissingFileIsOpenFailed() {
    const Failure p = probeMissingFile();
    assertTyped(p, "probe of a missing file");
    CPPUNIT_ASSERT_EQUAL(std::string("OpenFailed"), p.code);
    const Failure d = decodeMissingFile();
    assertTyped(d, "decode of a missing file");
    CPPUNIT_ASSERT_EQUAL(std::string("OpenFailed"), d.code);
  }

  void testMismatchedResamplerIsInvalidArgument() {
    const Failure j = decodeJpegWrongSink(noiseJpeg(false));
    assertTyped(j, "JPEG with a resampler of the wrong size");
    CPPUNIT_ASSERT_EQUAL(std::string("InvalidArgument"), j.code);
    const Failure p = decodePngWrongSink(noisePng(false));
    assertTyped(p, "PNG with a resampler of the wrong size");
    CPPUNIT_ASSERT_EQUAL(std::string("InvalidArgument"), p.code);
  }

  void testJpegFailuresLeakNothing() {
    const Bytes base = noiseJpeg(false);
    const Bytes prog = noiseJpeg(true);
    const Bytes cutBase = truncated(base, base.size() / 2);
    const Bytes cutProg = truncated(prog, prog.size() * 3 / 4);
    const Bytes cutHeader = truncated(base, jpegSosOffset(base) / 2);
    assertNoGrowth(
      [&] { CPPUNIT_ASSERT(decodeJpeg(cutBase, 256, 256).failure.failed); }, 300, "baseline truncated decode"
    );
    assertNoGrowth(
      [&] { CPPUNIT_ASSERT(decodeJpeg(cutProg, 64, 64).failure.failed); }, 300, "progressive truncated decode"
    );
    assertNoGrowth([&] { CPPUNIT_ASSERT(probeJpeg(cutHeader).failure.failed); }, 300, "header-truncated probe");
  }

  void testPngFailuresLeakNothing() {
    const Bytes plain = noisePng(false);
    const Bytes adam = noisePng(true);
    Bytes flipped = plain;
    flipped[plain.size() / 2] ^= 0x33;
    const Bytes cutPlain = truncated(plain, plain.size() / 2);
    const Bytes cutAdam = truncated(adam, adam.size() * 3 / 4);
    assertNoGrowth(
      [&] { CPPUNIT_ASSERT(decodePng(cutPlain, 128, 128).failure.failed); }, 300, "plain truncated decode"
    );
    assertNoGrowth([&] { CPPUNIT_ASSERT(decodePng(cutAdam, 128, 128).failure.failed); }, 300, "adam7 truncated decode");
    assertNoGrowth([&] { CPPUNIT_ASSERT(decodePng(flipped, 128, 128).failure.failed); }, 300, "corrupt IDAT decode");
  }

  void testMiscFailuresLeakNothing() {
    const Bytes jpeg = noiseJpeg(false);
    const Bytes png = noisePng(false);
    assertNoGrowth([&] { CPPUNIT_ASSERT(decodeJpegWrongSink(jpeg).failed); }, 300, "wrong sink (JPEG)");
    assertNoGrowth([&] { CPPUNIT_ASSERT(decodePngWrongSink(png).failed); }, 300, "wrong sink (PNG)");
    assertNoGrowth([&] { CPPUNIT_ASSERT(probeMissingFile().failed); }, 300, "missing file probe");
    assertNoGrowth([&] { CPPUNIT_ASSERT(decodeMissingFile().failed); }, 300, "missing file decode");
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(CodecErrorTest);
