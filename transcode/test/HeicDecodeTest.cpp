// Plan 0023 §4.1/§4.4, binding decision 3: decodeHeic decodes the selected item as 8-bit RGB (RGBA with alpha),
// libheif applies irot/imir so the result orientation is Normal and EXIF inside the HEIC is ignored. Pixels are
// checked against what was ENCODED (quadrant colours, tolerance for HEVC) and against libheif called directly.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include "HeicFixtures.h"
#include "HeicNefSupport.h"
#include "HeicTestUtil.h"

using namespace hn_test;

namespace {

constexpr HeicSel PRIMARY{false, 0};

HeicSel thumb(int i) {
  return {true, i};
}

heic_test::HeicSpec spec(int w, int h, std::vector<std::pair<int, int>> thumbs = {}) {
  heic_test::HeicSpec s;
  s.w = w;
  s.h = h;
  s.thumbs = std::move(thumbs);
  return s;
}

DecodeOut decodeOk(const Bytes& file, HeicSel sel) {
  const DecodeOut out = decodeHeic(file, sel);
  CPPUNIT_ASSERT_MESSAGE("decode failed: " + failText(out.failure), !out.failure.failed);
  CPPUNIT_ASSERT_MESSAGE("unexpected cancel", !out.cancelled);
  return out;
}

} // namespace

class HeicDecodeTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(HeicDecodeTest);
  CPPUNIT_TEST(testPrimaryDecodeReportsPathSizeAndLayout);
  CPPUNIT_TEST(testPrimaryPixelsMatchWhatWasEncoded);
  CPPUNIT_TEST(testThumbnailDecodeUsesTheThumbnailItem);
  CPPUNIT_TEST(testSelectedThumbnailIndexIsTheOneDecoded);
  CPPUNIT_TEST(testPrimaryIsDecodedWhenSelectedEvenWithThumbnailsPresent);
  CPPUNIT_TEST(testSinkFactoryIsCalledOnceWithTheDecodedSizeAndLayout);
  CPPUNIT_TEST(testAlphaImageDecodesToRgba);
  CPPUNIT_TEST(testOpaqueImageDecodesToRgb);
  CPPUNIT_TEST(testEveryTransformIsAppliedByLibheifAndOrientationIsNormal);
  CPPUNIT_TEST(testTransformedThumbnailIsOrientedToo);
  CPPUNIT_TEST(testConflictingExifIsIgnored);
  CPPUNIT_TEST(testTransformAndMatchingExifRotateOnlyOnce);
  CPPUNIT_TEST(testOddDimensionsKeepRowsAligned);
  CPPUNIT_TEST(testTinyImageDecodes);
  CPPUNIT_TEST(testDecodeIsDeterministic);
  CPPUNIT_TEST(testSelectionFromProbeDecodesTheQualifyingThumbnail);
  CPPUNIT_TEST(testSelectionFromProbeDecodesPrimaryWhenNoThumbnailQualifies);
  CPPUNIT_TEST(testMissingThumbnailIndexIsInvalidArgument);
  CPPUNIT_TEST(testCommittedIphonePrimaryMatchesLibheif);
  CPPUNIT_TEST(testCommittedIphoneThumbnailMatchesLibheif);
  CPPUNIT_TEST(testCommittedIphoneSelectionForThumbIsPrimary);
  CPPUNIT_TEST_SUITE_END();

public:
  void testPrimaryDecodeReportsPathSizeAndLayout() {
    const DecodeOut out = decodeOk(heic_test::buildHeic(spec(1200, 800)), PRIMARY);
    CPPUNIT_ASSERT_MESSAGE(pathName(out.path), out.path == Path::HeicPrimary);
    CPPUNIT_ASSERT(out.decoded == (Dim{1200, 800}));
    CPPUNIT_ASSERT_EQUAL(1200, out.image.w);
    CPPUNIT_ASSERT_EQUAL(800, out.image.h);
    CPPUNIT_ASSERT_EQUAL(3, out.image.ch);
    CPPUNIT_ASSERT_EQUAL(1, out.orientation);
    CPPUNIT_ASSERT_EQUAL(8, out.scaleNum);
    CPPUNIT_ASSERT(out.icc.empty());
    CPPUNIT_ASSERT(!out.wideGamutUntagged);
  }

  void testPrimaryPixelsMatchWhatWasEncoded() {
    expectQuadrants("primary", decodeOk(heic_test::buildHeic(spec(1200, 800)), PRIMARY).image, 1);
  }

  void testThumbnailDecodeUsesTheThumbnailItem() {
    const DecodeOut out = decodeOk(heic_test::buildHeic(spec(1200, 800, {{600, 400}})), thumb(0));
    CPPUNIT_ASSERT_MESSAGE(pathName(out.path), out.path == Path::HeicThumbnail);
    CPPUNIT_ASSERT(out.decoded == (Dim{600, 400}));
    CPPUNIT_ASSERT_EQUAL(600, out.image.w);
    CPPUNIT_ASSERT_EQUAL(400, out.image.h);
    expectQuadrants("thumbnail", out.image, 1);
  }

  void testSelectedThumbnailIndexIsTheOneDecoded() {
    const Bytes file = heic_test::buildHeic(spec(1200, 800, {{450, 300}, {600, 400}, {900, 600}}));
    CPPUNIT_ASSERT(decodeOk(file, thumb(0)).decoded == (Dim{450, 300}));
    CPPUNIT_ASSERT(decodeOk(file, thumb(1)).decoded == (Dim{600, 400}));
    CPPUNIT_ASSERT(decodeOk(file, thumb(2)).decoded == (Dim{900, 600}));
  }

  void testPrimaryIsDecodedWhenSelectedEvenWithThumbnailsPresent() {
    const DecodeOut out = decodeOk(heic_test::buildHeic(spec(1200, 800, {{900, 600}})), PRIMARY);
    CPPUNIT_ASSERT(out.path == Path::HeicPrimary);
    CPPUNIT_ASSERT(out.decoded == (Dim{1200, 800}));
  }

  void testSinkFactoryIsCalledOnceWithTheDecodedSizeAndLayout() {
    const DecodeOut out = decodeOk(heic_test::buildHeic(spec(321, 123, {{161, 62}})), thumb(0));
    CPPUNIT_ASSERT_EQUAL(1, out.sinkCalls);
    CPPUNIT_ASSERT(out.sinkSize == out.decoded);
    CPPUNIT_ASSERT(out.sinkSize == (Dim{161, 62}));
    CPPUNIT_ASSERT_EQUAL(3, out.sinkChannels);
  }

  void testAlphaImageDecodesToRgba() {
    heic_test::HeicSpec s = spec(400, 300, {{200, 150}});
    s.alpha = true;
    const Bytes file = heic_test::buildHeic(s);
    for (const HeicSel sel : {PRIMARY, thumb(0)}) {
      const DecodeOut out = decodeOk(file, sel);
      CPPUNIT_ASSERT_EQUAL(4, out.sinkChannels);
      CPPUNIT_ASSERT_EQUAL(4, out.image.ch);
      const int top = quadrantSample(out.image, 0, 3);
      const int bottom = quadrantSample(out.image, 2, 3);
      CPPUNIT_ASSERT_MESSAGE("top alpha " + str(top), top >= 250);
      CPPUNIT_ASSERT_MESSAGE("bottom alpha " + str(bottom), std::abs(bottom - heic_test::ALPHA_BOTTOM) <= 10);
    }
  }

  void testOpaqueImageDecodesToRgb() {
    const DecodeOut out = decodeOk(heic_test::buildHeic(spec(200, 100)), PRIMARY);
    CPPUNIT_ASSERT_EQUAL(3, out.sinkChannels);
    CPPUNIT_ASSERT_EQUAL(3, out.image.ch);
  }

  void testEveryTransformIsAppliedByLibheifAndOrientationIsNormal() {
    for (int o = 1; o <= 8; ++o) {
      heic_test::HeicSpec s = spec(240, 160);
      s.orientation = o;
      const DecodeOut out = decodeOk(heic_test::buildHeic(s), PRIMARY);
      const auto [w, h] = heic_test::orientedSize(240, 160, o);
      const std::string what = "orientation " + std::to_string(o);
      CPPUNIT_ASSERT_MESSAGE(what + " size", out.decoded == (Dim{w, h}));
      CPPUNIT_ASSERT_EQUAL_MESSAGE(what + " reported orientation", 1, out.orientation);
      expectQuadrants(what, out.image, o);
    }
  }

  void testTransformedThumbnailIsOrientedToo() {
    for (int o : {3, 6, 8}) {
      heic_test::HeicSpec s = spec(240, 160, {{120, 80}});
      s.orientation = o;
      const DecodeOut out = decodeOk(heic_test::buildHeic(s), thumb(0));
      const auto [w, h] = heic_test::orientedSize(120, 80, o);
      const std::string what = "thumbnail, orientation " + std::to_string(o);
      CPPUNIT_ASSERT_MESSAGE(what + " size", out.decoded == (Dim{w, h}));
      CPPUNIT_ASSERT_EQUAL_MESSAGE(what + " reported orientation", 1, out.orientation);
      expectQuadrants(what, out.image, o);
    }
  }

  void testConflictingExifIsIgnored() {
    // No transform in the file, EXIF says "rotate 90 CW": the picture must stay as stored (no double rotation).
    for (int exif : {3, 6, 8}) {
      heic_test::HeicSpec s = spec(240, 160, {{120, 80}});
      s.exif = heic_test::exifWithOrientation(exif);
      for (const HeicSel sel : {PRIMARY, thumb(0)}) {
        const DecodeOut out = decodeOk(heic_test::buildHeic(s), sel);
        const std::string what = "EXIF " + std::to_string(exif) + (sel.thumbnail ? " thumbnail" : " primary");
        CPPUNIT_ASSERT_MESSAGE(what + " must not swap the size", out.decoded.w > out.decoded.h);
        CPPUNIT_ASSERT_EQUAL_MESSAGE(what + " reported orientation", 1, out.orientation);
        expectQuadrants(what, out.image, 1);
      }
    }
  }

  void testTransformAndMatchingExifRotateOnlyOnce() {
    // iPhone shape: irot in the file AND the same orientation in EXIF; the result is rotated exactly once.
    for (int o : {6, 8, 3}) {
      heic_test::HeicSpec s = spec(240, 160);
      s.orientation = o;
      s.exif = heic_test::exifWithOrientation(o);
      const DecodeOut out = decodeOk(heic_test::buildHeic(s), PRIMARY);
      expectQuadrants("irot + EXIF " + std::to_string(o), out.image, o);
      CPPUNIT_ASSERT_EQUAL(1, out.orientation);
    }
  }

  void testOddDimensionsKeepRowsAligned() {
    const DecodeOut out = decodeOk(heic_test::buildHeic(spec(201, 99, {{101, 51}})), PRIMARY);
    CPPUNIT_ASSERT(out.decoded == (Dim{201, 99}));
    CPPUNIT_ASSERT_EQUAL(static_cast<std::size_t>(201 * 99 * 3), out.image.px.size());
    expectQuadrants("201x99", out.image, 1, 16);
    const DecodeOut t = decodeOk(heic_test::buildHeic(spec(201, 99, {{101, 51}})), thumb(0));
    CPPUNIT_ASSERT(t.decoded == (Dim{101, 51}));
    expectQuadrants("101x51 thumbnail", t.image, 1, 16);
  }

  void testTinyImageDecodes() {
    const DecodeOut out = decodeOk(heic_test::buildHeic(spec(16, 16)), PRIMARY);
    CPPUNIT_ASSERT(out.decoded == (Dim{16, 16}));
  }

  void testDecodeIsDeterministic() {
    const Bytes file = heic_test::buildHeic(spec(300, 200, {{150, 100}}));
    CPPUNIT_ASSERT(decodeOk(file, PRIMARY).image == decodeOk(file, PRIMARY).image);
    CPPUNIT_ASSERT(decodeOk(file, thumb(0)).image == decodeOk(file, thumb(0)).image);
  }

  void testSelectionFromProbeDecodesTheQualifyingThumbnail() {
    const Bytes file = heic_test::buildHeic(spec(1200, 800, {{450, 300}, {600, 400}, {900, 600}}));
    const HeicProbeOut p = probeHeic(file);
    const HeicSel sel = selectHeic(p.probe, 512);
    CPPUNIT_ASSERT(sel == thumb(1));
    const DecodeOut out = decodeOk(file, sel);
    CPPUNIT_ASSERT(out.path == Path::HeicThumbnail);
    CPPUNIT_ASSERT(out.decoded == heicSourceSize(p.probe, sel));
  }

  void testSelectionFromProbeDecodesPrimaryWhenNoThumbnailQualifies() {
    const Bytes file = heic_test::buildHeic(spec(1200, 800, {{450, 300}}));
    const HeicProbeOut p = probeHeic(file);
    const HeicSel sel = selectHeic(p.probe, 512);
    CPPUNIT_ASSERT(sel == PRIMARY);
    const DecodeOut out = decodeOk(file, sel);
    CPPUNIT_ASSERT(out.path == Path::HeicPrimary);
    CPPUNIT_ASSERT(out.decoded == (Dim{1200, 800}));
  }

  void testMissingThumbnailIndexIsInvalidArgument() {
    const DecodeOut out = decodeHeic(heic_test::buildHeic(spec(240, 160, {{120, 80}})), thumb(3));
    CPPUNIT_ASSERT_MESSAGE(
      "expected a typed failure: " + failText(out.failure), out.failure.failed && out.failure.typed
    );
    CPPUNIT_ASSERT_EQUAL(std::string("InvalidArgument"), out.failure.code);
  }

  void testCommittedIphonePrimaryMatchesLibheif() {
    const Bytes file = committedHeic();
    const DecodeOut out = decodeOk(file, PRIMARY);
    CPPUNIT_ASSERT(out.path == Path::HeicPrimary);
    CPPUNIT_ASSERT(out.decoded == (Dim{3024, 4032}));
    CPPUNIT_ASSERT_EQUAL(3, out.image.ch);
    CPPUNIT_ASSERT_EQUAL(1, out.orientation);
    const double diff = meanDiff(out.image, heic_test::referenceDecode(file, -1));
    CPPUNIT_ASSERT_MESSAGE("mean abs difference to libheif's own decode: " + std::to_string(diff), diff < 1.0);
  }

  void testCommittedIphoneThumbnailMatchesLibheif() {
    const Bytes file = committedHeic();
    const DecodeOut out = decodeOk(file, thumb(0));
    CPPUNIT_ASSERT(out.path == Path::HeicThumbnail);
    CPPUNIT_ASSERT(out.decoded == (Dim{240, 320}));
    const double diff = meanDiff(out.image, heic_test::referenceDecode(file, 0));
    CPPUNIT_ASSERT_MESSAGE("mean abs difference to libheif's own decode: " + std::to_string(diff), diff < 1.0);
  }

  void testCommittedIphoneSelectionForThumbIsPrimary() {
    // 240x320 is below the 512 px thumb preset, so the real file takes the Primary branch (and 320 hits the boundary).
    const HeicProbeOut p = probeHeic(committedHeic());
    CPPUNIT_ASSERT(selectHeic(p.probe, 512) == PRIMARY);
    CPPUNIT_ASSERT(selectHeic(p.probe, 321) == PRIMARY);
    CPPUNIT_ASSERT(selectHeic(p.probe, 320) == thumb(0));
    CPPUNIT_ASSERT(selectHeic(p.probe, 100) == thumb(0));
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(HeicDecodeTest);
