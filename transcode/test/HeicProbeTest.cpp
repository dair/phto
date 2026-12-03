// Plan 0023 §4.1/§4.4: probeHeic reads the container and item headers only. Sizes are what libheif decodes (after
// irot/imir), thumbnails come in file order with their own post-transform sizes, alpha and colour data are reported.
// Oracles: the committed iPhone file and generated files, both checked against libheif called directly.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include "HeicFixtures.h"
#include "HeicNefSupport.h"
#include "HeicTestUtil.h"

using namespace hn_test;

namespace {

heic_test::HeicSpec spec(int w, int h, std::vector<std::pair<int, int>> thumbs = {}) {
  heic_test::HeicSpec s;
  s.w = w;
  s.h = h;
  s.thumbs = std::move(thumbs);
  return s;
}

HeicProbeOut probeOf(const heic_test::HeicSpec& s) {
  const HeicProbeOut p = probeHeic(heic_test::buildHeic(s));
  CPPUNIT_ASSERT_MESSAGE("probe failed: " + failText(p.failure), !p.failure.failed);
  return p;
}

} // namespace

class HeicProbeTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(HeicProbeTest);
  CPPUNIT_TEST(testCommittedIphoneFileMatchesLibheif);
  CPPUNIT_TEST(testCommittedIphoneFileReportsItsProfileAndNoWideGamutFlag);
  CPPUNIT_TEST(testPrimaryOnlyFileHasNoThumbnails);
  CPPUNIT_TEST(testThumbnailsAreListedInFileOrderWithTheirOwnSizes);
  CPPUNIT_TEST(testSizesAreReportedAfterTheTransformations);
  CPPUNIT_TEST(testEveryOrientationSwapsOnlyWhenTheTransformRotates);
  CPPUNIT_TEST(testConflictingExifDoesNotChangeTheReportedSize);
  CPPUNIT_TEST(testAlphaIsReported);
  CPPUNIT_TEST(testIccProfileBytesAreReported);
  CPPUNIT_TEST(testNclxP3AndBt2020AreFlaggedWideGamutUntagged);
  CPPUNIT_TEST(testNclxSrgbAndNoColourInfoAreNotWideGamut);
  CPPUNIT_TEST(testAnIccProfileSuppressesTheWideGamutFlag);
  CPPUNIT_TEST(testProbeDoesNotDecodePixelData);
  CPPUNIT_TEST_SUITE_END();

public:
  void testCommittedIphoneFileMatchesLibheif() {
    const Bytes file = committedHeic();
    const heic_test::HeicRef ref = heic_test::inspectHeic(file);
    const HeicProbeOut p = probeHeic(file);
    CPPUNIT_ASSERT_MESSAGE(failText(p.failure), !p.failure.failed);
    CPPUNIT_ASSERT_EQUAL(3024L, p.probe.primary.w); // portrait after the iPhone's irot
    CPPUNIT_ASSERT_EQUAL(4032L, p.probe.primary.h);
    CPPUNIT_ASSERT_EQUAL(static_cast<long>(ref.w), p.probe.primary.w);
    CPPUNIT_ASSERT_EQUAL(static_cast<long>(ref.h), p.probe.primary.h);
    CPPUNIT_ASSERT(!p.probe.alpha);
    // The one thumbnail item is 240x320, below the 512 px thumb preset: the real file only proves "no qualifying
    // thumbnail -> Primary" (docs/testing/transcode-heic-nef.md, gaps).
    CPPUNIT_ASSERT_EQUAL(std::size_t{1}, p.probe.thumbs.size());
    CPPUNIT_ASSERT_EQUAL(static_cast<std::size_t>(ref.thumbs.size()), p.probe.thumbs.size());
    CPPUNIT_ASSERT_EQUAL(240L, p.probe.thumbs[0].w);
    CPPUNIT_ASSERT_EQUAL(320L, p.probe.thumbs[0].h);
  }

  void testCommittedIphoneFileReportsItsProfileAndNoWideGamutFlag() {
    const Bytes file = committedHeic();
    const heic_test::HeicRef ref = heic_test::inspectHeic(file);
    const HeicProbeOut p = probeHeic(file);
    CPPUNIT_ASSERT_EQUAL(std::size_t{536}, ref.icc.size());
    CPPUNIT_ASSERT_MESSAGE("probe ICC differs from libheif's", p.icc == ref.icc);
    CPPUNIT_ASSERT(!p.wideGamutUntagged);
  }

  void testPrimaryOnlyFileHasNoThumbnails() {
    const HeicProbeOut p = probeOf(spec(1200, 800));
    CPPUNIT_ASSERT(p.probe.primary == (Dim{1200, 800}));
    CPPUNIT_ASSERT(p.probe.thumbs.empty());
    CPPUNIT_ASSERT(!p.probe.alpha);
    CPPUNIT_ASSERT(p.icc.empty());
  }

  void testThumbnailsAreListedInFileOrderWithTheirOwnSizes() {
    const HeicProbeOut p = probeOf(spec(1200, 800, {{600, 400}, {450, 300}, {512, 341}}));
    CPPUNIT_ASSERT_EQUAL(std::size_t{3}, p.probe.thumbs.size());
    CPPUNIT_ASSERT(p.probe.thumbs[0] == (Dim{600, 400}));
    CPPUNIT_ASSERT(p.probe.thumbs[1] == (Dim{450, 300}));
    CPPUNIT_ASSERT(p.probe.thumbs[2] == (Dim{512, 341}));
  }

  void testSizesAreReportedAfterTheTransformations() {
    heic_test::HeicSpec s = spec(1200, 800, {{600, 400}});
    s.orientation = 6; // irot 270: the stored 1200x800 displays as 800x1200
    const HeicProbeOut p = probeOf(s);
    CPPUNIT_ASSERT_MESSAGE(
      "primary " + str(p.probe.primary.w) + "x" + str(p.probe.primary.h), p.probe.primary == (Dim{800, 1200})
    );
    CPPUNIT_ASSERT_MESSAGE("thumbnail carries its own transform", p.probe.thumbs.at(0) == (Dim{400, 600}));
  }

  void testEveryOrientationSwapsOnlyWhenTheTransformRotates() {
    for (int o = 1; o <= 8; ++o) {
      heic_test::HeicSpec s = spec(240, 160, {{120, 80}});
      s.orientation = o;
      const HeicProbeOut p = probeOf(s);
      const auto [w, h] = heic_test::orientedSize(240, 160, o);
      const auto [tw, th] = heic_test::orientedSize(120, 80, o);
      const std::string what = "orientation " + std::to_string(o);
      CPPUNIT_ASSERT_MESSAGE(what + " primary", p.probe.primary == (Dim{w, h}));
      CPPUNIT_ASSERT_MESSAGE(what + " thumbnail", p.probe.thumbs.at(0) == (Dim{tw, th}));
    }
  }

  void testConflictingExifDoesNotChangeTheReportedSize() {
    heic_test::HeicSpec s = spec(240, 160);
    s.exif = heic_test::exifWithOrientation(6);
    const HeicProbeOut p = probeOf(s);
    CPPUNIT_ASSERT_MESSAGE("EXIF orientation 6 must be ignored", p.probe.primary == (Dim{240, 160}));
  }

  void testAlphaIsReported() {
    heic_test::HeicSpec s = spec(240, 160, {{120, 80}});
    s.alpha = true;
    CPPUNIT_ASSERT(probeOf(s).probe.alpha);
  }

  void testIccProfileBytesAreReported() {
    heic_test::HeicSpec s = spec(240, 160);
    s.icc = heic_test::fakeIcc(536, 7);
    const HeicProbeOut p = probeOf(s);
    CPPUNIT_ASSERT(p.icc == s.icc);
    CPPUNIT_ASSERT(!p.wideGamutUntagged);
  }

  void testNclxP3AndBt2020AreFlaggedWideGamutUntagged() {
    for (const auto kind : {heic_test::Nclx::DisplayP3, heic_test::Nclx::Bt2020}) {
      heic_test::HeicSpec s = spec(240, 160);
      s.nclx = kind;
      const HeicProbeOut p = probeOf(s);
      CPPUNIT_ASSERT_MESSAGE("nclx kind " + std::to_string(static_cast<int>(kind)), p.wideGamutUntagged);
      CPPUNIT_ASSERT(p.icc.empty());
    }
  }

  void testNclxSrgbAndNoColourInfoAreNotWideGamut() {
    for (const auto kind : {heic_test::Nclx::Srgb, heic_test::Nclx::None}) {
      heic_test::HeicSpec s = spec(240, 160);
      s.nclx = kind;
      CPPUNIT_ASSERT_MESSAGE("nclx kind " + std::to_string(static_cast<int>(kind)), !probeOf(s).wideGamutUntagged);
    }
  }

  void testAnIccProfileSuppressesTheWideGamutFlag() {
    // Both colr boxes are written (prof + nclx P3): "untagged" means no ICC profile AND P3/BT.2020 primaries.
    heic_test::HeicSpec s = spec(240, 160);
    s.icc = heic_test::fakeIcc(300, 3);
    s.nclx = heic_test::Nclx::DisplayP3;
    CPPUNIT_ASSERT(!probeOf(s).wideGamutUntagged);
  }

  void testProbeDoesNotDecodePixelData() {
    // Damage the HEVC bitstream at the end of the file (the primary's mdat payload): the headers stay valid, so a
    // header-only probe succeeds while a pixel decode of the primary would not.
    Bytes file = heic_test::buildHeic(spec(1200, 800, {{600, 400}}));
    for (std::size_t i = file.size() - 400; i < file.size(); ++i) {
      file[i] = static_cast<std::uint8_t>(file[i] ^ 0xA5);
    }
    const HeicProbeOut p = probeHeic(file);
    CPPUNIT_ASSERT_MESSAGE("probe must not touch pixel data: " + failText(p.failure), !p.failure.failed);
    CPPUNIT_ASSERT(p.probe.primary == (Dim{1200, 800}));
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(HeicProbeTest);
