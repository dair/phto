// Plan 0023 §4.1, 0027 TC-U05: HEIC (generated with and without a usable thumbnail, real iPhone file) and the real
// Nikon NEF through every preset and both output formats, with the decode path chosen by the pipeline.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include "NefFixtures.h"
#include "PipelineMatrix.h"

using namespace pipe_test;

namespace {

Source heicSource(const TempDir& dir, const std::string& name, const Bytes& file, long w, long h) {
  Source s;
  s.name = name;
  s.kind = Src::Heic;
  s.path = dir.write(name + ".heic", file);
  s.w = w;
  s.h = h;
  s.channels = 3;
  return s;
}

} // namespace

class PipelineHeicNefTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(PipelineHeicNefTest);
  CPPUNIT_TEST(testHeicWithThumbnailUsesItOnlyForThumb);
  CPPUNIT_TEST(testHeicThumbnailBelowTheEdgeIsNotUsed);
  CPPUNIT_TEST(testHeicWithoutThumbnailUsesPrimary);
  CPPUNIT_TEST(testHeicProfilePassesThroughOnEveryPath);
  CPPUNIT_TEST(testRealHeic);
  CPPUNIT_TEST(testRealNef);
  CPPUNIT_TEST_SUITE_END();

  TempDir m_dir;

public:
  void testHeicWithThumbnailUsesItOnlyForThumb() {
    // 768 x 512 is >= 512 and has the primary's aspect: the cheapest decode for thumb. Preview and full need the
    // primary.
    Source s = heicSource(m_dir, "heic-thumb", heicQuadrants(1200, 800, {{768, 512}}), 1200, 800);
    s.pathThumb = Path::HeicThumbnail;
    s.pathOther = Path::HeicPrimary;
    s.decoded[0] = {768, 512};
    runAllCombos(s);
  }

  void testHeicThumbnailBelowTheEdgeIsNotUsed() {
    Source s = heicSource(m_dir, "heic-small-thumb", heicQuadrants(1200, 800, {{320, 213}}), 1200, 800);
    s.pathThumb = s.pathOther = Path::HeicPrimary;
    runAllCombos(s);
  }

  void testHeicWithoutThumbnailUsesPrimary() {
    Source s = heicSource(m_dir, "heic-plain", heicQuadrants(1200, 800), 1200, 800);
    s.pathThumb = s.pathOther = Path::HeicPrimary;
    runAllCombos(s);
  }

  void testHeicProfilePassesThroughOnEveryPath() {
    // The thumbnail item has no profile of its own: the primary's profile is used (decision: ICC byte-for-byte).
    heic_test::HeicSpec spec;
    spec.w = 1200;
    spec.h = 800;
    spec.thumbs = {{768, 512}};
    spec.icc = rgbIcc(1000);
    Source s = heicSource(m_dir, "heic-icc", heic_test::buildHeic(spec), 1200, 800);
    s.icc = rgbIcc(1000);
    s.pathThumb = Path::HeicThumbnail;
    s.pathOther = Path::HeicPrimary;
    s.decoded[0] = {768, 512};
    runAllCombos(s);
  }

  void testRealHeic() {
    // iPhone file: primary 3024 x 4032 after irot, one 240 x 320 thumbnail (below 512: primary path for all presets).
    const Bytes file = codec_test::readFile(TRANSCODE_TEST_HEIC);
    const heic_test::HeicRef ref = heic_test::inspectHeic(file);
    CPPUNIT_ASSERT_EQUAL(3024, ref.w);
    CPPUNIT_ASSERT_EQUAL(4032, ref.h);
    Source s = heicSource(m_dir, "heic-real", file, ref.w, ref.h);
    s.icc = ref.icc;
    CPPUNIT_ASSERT_MESSAGE("fixture should carry a profile", !ref.icc.empty());
    s.pathThumb = s.pathOther = Path::HeicPrimary;
    s.reference = heic_test::referenceDecode(file, -1);
    s.gridTol = 10;
    s.skipFullPng = true; // a 12 MP PNG encode adds seconds; generated HEICs cover full -> png
    runAllCombos(s);
  }

  void testRealNef() {
    // Nikon D40: raw 3039 x 2014; previews [0] bitmap 160x120, [1] JPEG 3008x2000, [2] JPEG 570x375. thumb -> [2],
    // preview -> [1], full -> [1] (>= 90 % of the raw output): all via the embedded preview, never the raw path.
    const std::string path = nef_test::committedNefPath();
    const nef_test::RawRef raw = nef_test::inspectNef(path);
    CPPUNIT_ASSERT_EQUAL(3, static_cast<int>(raw.previews.size()));
    CPPUNIT_ASSERT(raw.previews[1].jpeg && raw.previews[1].w == 3008 && raw.previews[1].h == 2000);
    CPPUNIT_ASSERT(raw.previews[2].jpeg && raw.previews[2].w == 570 && raw.previews[2].h == 375);
    Source s;
    s.name = "nef-real";
    s.kind = Src::Nef;
    s.path = path;
    s.w = 3008;
    s.h = 2000;
    s.channels = 3;
    s.pathThumb = s.pathOther = Path::NefPreview;
    s.decoded[0] = {570, 375};
    s.reference = rawcodec::decodeJpegRaw(raw.previews[1].bytes, 8);
    s.gridTol = 14;
    runAllCombos(s);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(PipelineHeicNefTest);
