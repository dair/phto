// Plan 0023 §4.1/§4.4/§4.5, binding decisions 5 and 6: NEF preview decode (embedded JPEG, DCT scaling, flip reported,
// pixels not rotated) and the LibRaw paths (half_size / full: sRGB, 8 bit, camera white balance, flip applied).
// Oracles: the preview JPEG bytes cut out by offset and decoded with libjpeg directly; a LibRaw reference render.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include "HeicNefSupport.h"
#include "HeicTestUtil.h"
#include "NefFixtures.h"
#include "NefSelectCommon.h"
#include "RawJpeg.h"

using namespace hn_test;
using namespace nefsel;

namespace {

NefSel previewSel(int index, int scale) {
  NefSel s;
  s.kind = NefKind::Preview;
  s.index = index;
  s.scaleNum = scale;
  return s;
}

DecodeOut decodeOk(NefSel sel) {
  const DecodeOut out = decodeNef(committedNef(), sel);
  CPPUNIT_ASSERT_MESSAGE("decode failed: " + failText(out.failure), !out.failure.failed && !out.cancelled);
  return out;
}

const nef_test::RawRef& ref() {
  static const nef_test::RawRef r = nef_test::inspectNef(nef_test::committedNefPath());
  return r;
}

} // namespace

class NefDecodeTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(NefDecodeTest);
  CPPUNIT_TEST(testThumbSelectionDecodesTheSmallQualifyingPreview);
  CPPUNIT_TEST(testPreviewSelectionDecodesTheLargePreviewWithDctScaling);
  CPPUNIT_TEST(testFullSelectionDecodesTheNearlyFullSizePreviewUnscaled);
  CPPUNIT_TEST(testDctScalingShrinksTheDecodedSizeBelowThePreview);
  CPPUNIT_TEST(testEveryScaleMatchesLibjpegAtThatScale);
  CPPUNIT_TEST(testPreviewDecodeReportsFlipOrientationAndLeavesPixelsAlone);
  CPPUNIT_TEST(testPreviewIccIsWhatTheJpegCarries);
  CPPUNIT_TEST(testSinkFactoryIsCalledOnceWithTheScaledSize);
  CPPUNIT_TEST(testHalfSizePathMatchesTheLibRawReference);
  CPPUNIT_TEST(testFullPathMatchesTheLibRawReference);
  CPPUNIT_TEST(testLibRawPathsAreSrgbEightBitWithoutIcc);
  CPPUNIT_TEST(testLibRawPathsApplyTheFlipThemselves);
  CPPUNIT_TEST(testBitmapOrMissingPreviewIndexIsInvalidArgument);
  CPPUNIT_TEST_SUITE_END();

public:
  void testThumbSelectionDecodesTheSmallQualifyingPreview() {
    const NefProbeOut p = probeNef(committedNef());
    const NefSel sel = selectNef(p.probe, Preset::Thumb, 512);
    expectPreview("thumb 512", 2, sel);
    const DecodeOut out = decodeOk(sel);
    CPPUNIT_ASSERT_MESSAGE(pathName(out.path), out.path == Path::NefPreview);
    CPPUNIT_ASSERT(out.decoded == (Dim{570, 375}));
    CPPUNIT_ASSERT_EQUAL(8, out.scaleNum);
    const Img refImg = rawcodec::decodeJpegRaw(ref().previews[2].bytes, 8);
    const double diff = meanDiff(out.image, refImg);
    CPPUNIT_ASSERT_MESSAGE("mean abs difference to libjpeg: " + std::to_string(diff), diff < 1.0);
  }

  void testPreviewSelectionDecodesTheLargePreviewWithDctScaling() {
    const NefProbeOut p = probeNef(committedNef());
    const NefSel sel = selectNef(p.probe, Preset::Preview, 2048);
    expectPreview("preview 2048", 1, sel);
    CPPUNIT_ASSERT_EQUAL(6, sel.scaleNum);
    const DecodeOut out = decodeOk(sel);
    CPPUNIT_ASSERT(out.path == Path::NefPreview);
    CPPUNIT_ASSERT_EQUAL(6, out.scaleNum);
    int w = 0;
    int h = 0;
    rawcodec::scaledSizeRaw(ref().previews[1].bytes, 6, w, h);
    CPPUNIT_ASSERT_MESSAGE("decoded " + str(out.decoded.w) + "x" + str(out.decoded.h), out.decoded == (Dim{w, h}));
    CPPUNIT_ASSERT_MESSAGE("DCT scaling must shrink the 3008 px preview", out.decoded.w < 3008 && out.decoded.h < 2000);
    CPPUNIT_ASSERT(out.decoded.w >= 2048);
    const double diff = meanDiff(out.image, rawcodec::decodeJpegRaw(ref().previews[1].bytes, 6));
    CPPUNIT_ASSERT_MESSAGE("mean abs difference to libjpeg at 6/8: " + std::to_string(diff), diff < 1.0);
  }

  void testFullSelectionDecodesTheNearlyFullSizePreviewUnscaled() {
    const NefProbeOut p = probeNef(committedNef());
    const NefSel sel = selectNef(p.probe, Preset::Full, 3039);
    expectPreview("full", 1, sel);
    const DecodeOut out = decodeOk(sel);
    CPPUNIT_ASSERT(out.path == Path::NefPreview);
    CPPUNIT_ASSERT(out.decoded == (Dim{3008, 2000}));
    CPPUNIT_ASSERT_EQUAL(8, out.scaleNum);
    CPPUNIT_ASSERT_MESSAGE(
      "full decode differs from libjpeg", meanDiff(out.image, rawcodec::decodeJpegRaw(ref().previews[1].bytes, 8)) < 1.0
    );
  }

  void testDctScalingShrinksTheDecodedSizeBelowThePreview() {
    // Thumb of a 3008x2000 preview (when it is the only candidate): 2/8 is enough for 512 px.
    const NefProbeIn only = probe({3039, 2014}, {{true, {3008, 2000}}});
    const NefSel sel = selectNef(only, Preset::Thumb, 512);
    CPPUNIT_ASSERT_EQUAL(2, sel.scaleNum);
    NefSel forced = previewSel(1, sel.scaleNum);
    const DecodeOut out = decodeOk(forced);
    CPPUNIT_ASSERT_MESSAGE(
      "scaled size " + str(out.decoded.w) + "x" + str(out.decoded.h), out.decoded.w == 752 && out.decoded.h == 500
    );
  }

  void testEveryScaleMatchesLibjpegAtThatScale() {
    for (int n = 1; n <= 8; ++n) {
      const DecodeOut out = decodeOk(previewSel(2, n));
      int w = 0;
      int h = 0;
      rawcodec::scaledSizeRaw(ref().previews[2].bytes, n, w, h);
      CPPUNIT_ASSERT_MESSAGE("scale " + std::to_string(n), out.decoded == (Dim{w, h}));
      CPPUNIT_ASSERT_EQUAL_MESSAGE("reported scale", n, out.scaleNum);
    }
  }

  void testPreviewDecodeReportsFlipOrientationAndLeavesPixelsAlone() {
    // The committed file has flip 0. The flip table 0->1, 3->3, 5->8, 6->6 is proven on synthetic probes only (gap).
    const DecodeOut out = decodeOk(previewSel(2, 8));
    CPPUNIT_ASSERT_EQUAL(1, out.orientation);
    CPPUNIT_ASSERT_MESSAGE("a landscape preview must stay landscape", out.decoded.w > out.decoded.h);
  }

  void testPreviewIccIsWhatTheJpegCarries() {
    rawcodec::JpegInfo info;
    CPPUNIT_ASSERT(rawcodec::inspectJpeg(ref().previews[1].bytes, info));
    const DecodeOut out = decodeOk(previewSel(1, 8));
    CPPUNIT_ASSERT_MESSAGE("ICC differs from the preview's APP2 chunks", out.icc == info.icc);
  }

  void testSinkFactoryIsCalledOnceWithTheScaledSize() {
    const DecodeOut out = decodeOk(previewSel(2, 4));
    CPPUNIT_ASSERT_EQUAL(1, out.sinkCalls);
    CPPUNIT_ASSERT(out.sinkSize == out.decoded);
    CPPUNIT_ASSERT_EQUAL(3, out.sinkChannels);
  }

  void testHalfSizePathMatchesTheLibRawReference() {
    NefSel sel;
    sel.kind = NefKind::HalfSize;
    const DecodeOut out = decodeOk(sel);
    CPPUNIT_ASSERT_MESSAGE(pathName(out.path), out.path == Path::NefHalfSize);
    const Img refImg = nef_test::referenceRender(nef_test::committedNefPath(), true);
    // Ruling: the half-size long edge is within [floor(rawLong / 2), ceil(rawLong / 2)] (3039 -> 1519 or 1520, which
    // depends on when LibRaw reads half_size); the height is exactly 2014 / 2.
    CPPUNIT_ASSERT_MESSAGE("width " + str(out.decoded.w), out.decoded.w >= 3039 / 2 && out.decoded.w <= (3039 + 1) / 2);
    CPPUNIT_ASSERT_EQUAL(1007L, out.decoded.h);
    CPPUNIT_ASSERT_MESSAGE("reference width " + str(refImg.w), std::abs(out.decoded.w - refImg.w) <= 1);
    CPPUNIT_ASSERT_EQUAL(3, out.image.ch);
    const double diff = cropDiff(out.image, refImg);
    CPPUNIT_ASSERT_MESSAGE("mean abs difference to the LibRaw reference: " + std::to_string(diff), diff < 2.0);
  }

  void testFullPathMatchesTheLibRawReference() {
    NefSel sel;
    sel.kind = NefKind::Full;
    const DecodeOut out = decodeOk(sel);
    CPPUNIT_ASSERT_MESSAGE(pathName(out.path), out.path == Path::NefFull);
    CPPUNIT_ASSERT(out.decoded == (Dim{3039, 2014}));
    const Img refImg = nef_test::referenceRender(nef_test::committedNefPath(), false);
    const double diff = meanDiff(out.image, refImg);
    CPPUNIT_ASSERT_MESSAGE("mean abs difference to the LibRaw reference: " + std::to_string(diff), diff < 2.0);
  }

  void testLibRawPathsAreSrgbEightBitWithoutIcc() {
    for (const NefKind k : {NefKind::HalfSize, NefKind::Full}) {
      NefSel sel;
      sel.kind = k;
      const DecodeOut out = decodeOk(sel);
      CPPUNIT_ASSERT_EQUAL(3, out.sinkChannels);
      CPPUNIT_ASSERT_MESSAGE("LibRaw output is converted to sRGB: no profile", out.icc.empty());
      CPPUNIT_ASSERT(!out.wideGamutUntagged);
      CPPUNIT_ASSERT_EQUAL(8, out.scaleNum);
    }
  }

  void testLibRawPathsApplyTheFlipThemselves() {
    // Flip 0 on the committed file: the result must say Normal. (A flipped file would be rotated by LibRaw, not by us.)
    NefSel sel;
    sel.kind = NefKind::HalfSize;
    CPPUNIT_ASSERT_EQUAL(1, decodeOk(sel).orientation);
  }

  void testBitmapOrMissingPreviewIndexIsInvalidArgument() {
    for (int index : {0, 3, 17}) {
      const DecodeOut out = decodeNef(committedNef(), previewSel(index, 8));
      CPPUNIT_ASSERT_MESSAGE(
        "index " + std::to_string(index) + ": " + failText(out.failure), out.failure.failed && out.failure.typed
      );
      CPPUNIT_ASSERT_EQUAL_MESSAGE("index " + std::to_string(index), std::string("InvalidArgument"), out.failure.code);
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(NefDecodeTest);
