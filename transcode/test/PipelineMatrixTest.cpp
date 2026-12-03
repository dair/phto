// Plan 0023 §3, §4.1, §4.3-§4.5, 0027 TC-U05: every source kind through every preset and both output formats. Size,
// format, components, encoding parameters, orientation, ICC, metadata stripping and pixel content are checked on the
// output bytes with raw libjpeg/libpng (no production reader involved).

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include "PipelineFixtures.h"
#include "PipelineMatrix.h"

using namespace pipe_test;

namespace {

void runAll(const Source& s) {
  runAllCombos(s);
}

} // namespace

class PipelineMatrixTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(PipelineMatrixTest);
  CPPUNIT_TEST(testJpegBaseline);
  CPPUNIT_TEST(testJpegProgressive);
  CPPUNIT_TEST(testJpegGrayKeepsOneChannelAndItsProfile);
  CPPUNIT_TEST(testJpegCmykBecomesRgbWithoutProfile);
  CPPUNIT_TEST(testPngRgb);
  CPPUNIT_TEST(testPngRgbaKeepsAlphaChannelLayout);
  CPPUNIT_TEST(testPngGray);
  CPPUNIT_TEST(testPngGrayAlphaDeliversRgba);
  CPPUNIT_TEST(testPng16BitBecomes8Bit);
  CPPUNIT_TEST(testPngAdam7);
  CPPUNIT_TEST(testPngWithProfile);
  CPPUNIT_TEST(testSmallSourcesAreNeverUpscaled);
  CPPUNIT_TEST(testSourcesLargerThanPreviewEdgeAreCapped);
  CPPUNIT_TEST_SUITE_END();

  TempDir m_dir;

  Source jpegSource(const std::string& name, const Bytes& file, long w, long h, int ch) {
    Source s;
    s.name = name;
    s.kind = Src::Jpeg;
    s.path = m_dir.write(name + ".jpg", file);
    s.w = w;
    s.h = h;
    s.channels = ch;
    s.grayPattern = ch == 1;
    s.pathThumb = s.pathOther = Path::JpegScaled;
    return s;
  }

  Source pngSource(const std::string& name, const Bytes& file, long w, long h, int ch) {
    Source s;
    s.name = name;
    s.kind = Src::Png;
    s.path = m_dir.write(name + ".png", file);
    s.w = w;
    s.h = h;
    s.channels = ch;
    s.grayPattern = ch == 1;
    s.pathThumb = s.pathOther = Path::Png;
    return s;
  }

public:
  void testJpegBaseline() {
    runAll(jpegSource("jpeg-baseline", jpegQuadrants(1000, 700), 1000, 700, 3));
  }

  void testJpegProgressive() {
    runAll(jpegSource("jpeg-progressive", jpegQuadrants(1000, 700, 3, 1, true), 1000, 700, 3));
  }

  void testJpegGrayKeepsOneChannelAndItsProfile() {
    // Gray stays gray: one JPEG component / PNG colour type 0, and the gray ICC profile passes through byte-equal.
    Bytes file;
    {
      rawcodec::JpegOpts o;
      o.quality = 95;
      o.space = rawcodec::JpegSpace::Gray;
      o.markers = rawcodec::iccMarkers(grayIcc());
      file = rawcodec::writeJpeg(codec_test::quadrants(1000, 700, 1), o);
    }
    Source s = jpegSource("jpeg-gray", file, 1000, 700, 1);
    s.icc = grayIcc();
    runAll(s);
  }

  void testJpegCmykBecomesRgbWithoutProfile() {
    runAll(jpegSource("jpeg-cmyk", jpegCmykQuadrants(1000, 700), 1000, 700, 3));
  }

  void testPngRgb() {
    runAll(pngSource("png-rgb", pngQuadrants(1000, 700, 3), 1000, 700, 3));
  }

  void testPngRgbaKeepsAlphaChannelLayout() {
    runAll(pngSource("png-rgba", pngQuadrants(1000, 700, 4), 1000, 700, 4));
  }

  void testPngGray() {
    runAll(pngSource("png-gray", pngQuadrants(1000, 700, 1), 1000, 700, 1));
  }

  void testPngGrayAlphaDeliversRgba() {
    Source s = pngSource("png-gray-alpha", pngGrayAlphaQuadrants(1000, 700), 1000, 700, 4);
    s.grayPattern = true;
    runAll(s);
  }

  void testPng16BitBecomes8Bit() {
    runAll(pngSource("png-16bit", png16Quadrants(1000, 700), 1000, 700, 3));
  }

  void testPngAdam7() {
    runAll(pngSource("png-adam7", pngQuadrants(1000, 700, 3, 1, true), 1000, 700, 3));
  }

  void testPngWithProfile() {
    rawcodec::PngSpec spec = codec_test::pngSpecFromImg(codec_test::quadrants(1000, 700, 3));
    spec.icc = rgbIcc(1000);
    Source s = pngSource("png-icc", rawcodec::writePng(spec), 1000, 700, 3);
    s.icc = rgbIcc(1000);
    runAll(s);
  }

  void testSmallSourcesAreNeverUpscaled() {
    // 300 x 200 is below every preset edge: all presets re-encode at the source size.
    runAll(jpegSource("jpeg-small", jpegQuadrants(300, 200), 300, 200, 3));
    runAll(pngSource("png-small", pngQuadrants(300, 200, 3), 300, 200, 3));
  }

  void testSourcesLargerThanPreviewEdgeAreCapped() {
    // 2600 x 1700: thumb 512 x 335, preview 2048 x 1339, full 2600 x 1700 (no upscale, no cap for full).
    runAll(jpegSource("jpeg-large", jpegQuadrants(2600, 1700), 2600, 1700, 3));
    runAll(pngSource("png-large", pngQuadrants(2600, 1700, 3), 2600, 1700, 3));
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(PipelineMatrixTest);
