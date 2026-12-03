// Plan 0023 §4.4, decision 3: orientation is applied after resizing and every derivative is upright. EXIF 1-8 JPEG and
// PNG sources, irot/imir HEIC sources (EXIF inside HEIC is informational and ignored) for every preset, checked by
// decoding the output and reading the asymmetric quadrant pattern.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include "PipelineChecks.h"

using namespace pipe_test;

namespace {

constexpr Pst PRESETS[] = {Pst::Thumb, Pst::Preview, Pst::Full};
constexpr Fmt FORMATS[] = {Fmt::Jpeg, Fmt::Png};

// Renders every preset/format and checks the oriented, resized result against the pattern of orientation `o`.
void checkUprightAll(
  const std::string& label,
  const std::string& path,
  Src kind,
  long srcW,
  long srcH,
  int o,
  const Pst* presets,
  std::size_t nPresets
) {
  const auto [ow, oh] = orientedSize(srcW, srcH, o);
  for (std::size_t i = 0; i < nPresets; ++i) {
    for (const Fmt fmt : FORMATS) {
      const std::string what =
        label + " orientation " + std::to_string(o) + " " + pstName(presets[i]) + " -> " + fmtName(fmt);
      const auto [w, h] = refTarget(ow, oh, presetEdge(presets[i]));
      Want want;
      want.fmt = fmt;
      want.preset = presets[i];
      want.w = w;
      want.h = h;
      want.orientation = o;
      want.slack = kind == Src::Jpeg && presets[i] != Pst::Full ? 1 : 0;
      checkRendition(what, render(path, kind, presets[i], fmt), want);
    }
  }
}

} // namespace

class PipelineOrientationTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(PipelineOrientationTest);
  CPPUNIT_TEST(testJpegExifOneToEightAllPresets);
  CPPUNIT_TEST(testPngExifOneToEightAllPresets);
  CPPUNIT_TEST(testJpegLargerThanThePreviewEdge);
  CPPUNIT_TEST(testHeicIrotImirOneToEightAllPresets);
  CPPUNIT_TEST(testHeicThumbnailPathIsUprightToo);
  CPPUNIT_TEST(testHeicIgnoresExifOrientation);
  CPPUNIT_TEST(testHeicDoesNotRotateTwice);
  CPPUNIT_TEST(testGrayJpegOrientation);
  CPPUNIT_TEST_SUITE_END();

  TempDir m_dir;

public:
  void testJpegExifOneToEightAllPresets() {
    for (int o = 1; o <= 8; ++o) {
      const std::string path = m_dir.write("o" + std::to_string(o) + ".jpg", jpegQuadrants(1000, 600, 3, o));
      checkUprightAll("jpeg 1000x600", path, Src::Jpeg, 1000, 600, o, PRESETS, 3);
    }
  }

  void testPngExifOneToEightAllPresets() {
    for (int o = 1; o <= 8; ++o) {
      const std::string path = m_dir.write("o" + std::to_string(o) + ".png", pngQuadrants(1000, 600, 3, o));
      checkUprightAll("png 1000x600", path, Src::Png, 1000, 600, o, PRESETS, 3);
    }
  }

  void testJpegLargerThanThePreviewEdge() {
    // Preview of a 2300 x 1500 source: 2048 on the long edge of the ORIENTED image (about 1336 x 2048 for 5-8).
    for (const int o : {1, 3, 6, 8}) {
      const std::string path = m_dir.write("big" + std::to_string(o) + ".jpg", jpegQuadrants(2300, 1500, 3, o));
      const Pst presets[] = {Pst::Preview};
      checkUprightAll("jpeg 2300x1500", path, Src::Jpeg, 2300, 1500, o, presets, 1);
    }
  }

  void testHeicIrotImirOneToEightAllPresets() {
    for (int o = 1; o <= 8; ++o) {
      const std::string path = m_dir.write("o" + std::to_string(o) + ".heic", heicQuadrants(1200, 800, {}, o));
      checkUprightAll("heic 1200x800", path, Src::Heic, 1200, 800, o, PRESETS, 3);
    }
  }

  void testHeicThumbnailPathIsUprightToo() {
    // Thumbnail items carry their own transforms, applied by libheif: the thumb preset (via the 768 x 512 item) is
    // upright.
    for (const int o : {3, 6, 8}) {
      const std::string path =
        m_dir.write("t" + std::to_string(o) + ".heic", heicQuadrants(1200, 800, {{768, 512}}, o));
      const auto [ow, oh] = orientedSize(1200, 800, o);
      const RunOut r = render(path, Src::Heic, Pst::Thumb, Fmt::Jpeg);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(
        "orientation " + std::to_string(o) + " path",
        std::string(pathName(Path::HeicThumbnail)),
        std::string(pathName(r.path))
      );
      Want want;
      want.preset = Pst::Thumb;
      want.w = refTarget(ow, oh, 512).first;
      want.h = refTarget(ow, oh, 512).second;
      want.orientation = o;
      checkRendition("heic thumbnail item orientation " + std::to_string(o), r, want);
    }
  }

  void testHeicIgnoresExifOrientation() {
    // irot = none, EXIF says 6: libheif owns the transforms, the informational EXIF block must not rotate the output.
    heic_test::HeicSpec spec;
    spec.w = 1200;
    spec.h = 800;
    spec.orientation = 1;
    spec.exif = heic_test::exifWithOrientation(6);
    const std::string path = m_dir.write("exif6.heic", heic_test::buildHeic(spec));
    for (const Pst preset : PRESETS) {
      Want want;
      want.preset = preset;
      want.w = refTarget(1200, 800, presetEdge(preset)).first;
      want.h = refTarget(1200, 800, presetEdge(preset)).second;
      want.orientation = 1;
      checkRendition(std::string("heic exif6 ") + pstName(preset), render(path, Src::Heic, preset, Fmt::Jpeg), want);
    }
  }

  void testHeicDoesNotRotateTwice() {
    // irot says 6 AND the EXIF block says 6 (what an iPhone file looks like): rotated once only.
    heic_test::HeicSpec spec;
    spec.w = 1200;
    spec.h = 800;
    spec.orientation = 6;
    spec.exif = heic_test::exifWithOrientation(6);
    const std::string path = m_dir.write("both6.heic", heic_test::buildHeic(spec));
    for (const Pst preset : PRESETS) {
      Want want;
      want.preset = preset;
      want.w = refTarget(800, 1200, presetEdge(preset)).first;
      want.h = refTarget(800, 1200, presetEdge(preset)).second;
      want.orientation = 6;
      checkRendition(
        std::string("heic irot6+exif6 ") + pstName(preset), render(path, Src::Heic, preset, Fmt::Jpeg), want
      );
    }
  }

  void testGrayJpegOrientation() {
    for (const int o : {2, 5, 6, 7, 8}) {
      const std::string path = m_dir.write("gray" + std::to_string(o) + ".jpg", jpegQuadrants(1000, 600, 1, o));
      const auto [ow, oh] = orientedSize(1000, 600, o);
      for (const Fmt fmt : FORMATS) {
        Want want;
        want.fmt = fmt;
        want.preset = Pst::Thumb;
        want.w = refTarget(ow, oh, 512).first;
        want.h = refTarget(ow, oh, 512).second;
        want.srcChannels = 1;
        want.slack = 1;
        want.grayPattern = true;
        want.orientation = o;
        checkRendition("gray jpeg orientation " + std::to_string(o), render(path, Src::Jpeg, Pst::Thumb, fmt), want);
      }
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(PipelineOrientationTest);
