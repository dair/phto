// Plan 0023 §4.4, §4.5, decisions 3-4: derivatives carry no EXIF/XMP/IPTC/COM/text chunks (only JFIF resp. the PNG
// critical chunks plus the ICC profile, passed through byte for byte, also across APP2 chunk boundaries). A profile the
// output encoder rejects is dropped and reported; HEIC with nclx P3/BT.2020 and no profile is flagged.

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/extensions/TestFactoryRegistry.h>

#include <algorithm>

#include "PipelineChecks.h"
#include "TiffFixtures.h"

using namespace pipe_test;

namespace {

constexpr Pst PRESETS[] = {Pst::Thumb, Pst::Preview, Pst::Full};
constexpr Fmt FORMATS[] = {Fmt::Jpeg, Fmt::Png};
const char* const SECRETS[] = {"SECRET-GPS-9", "SECRET-XMP", "SECRET-IPTC", "SECRET-COMMENT", "SECRET-TEXT"};

bool contains(const Bytes& hay, const std::string& needle) {
  return std::search(hay.begin(), hay.end(), needle.begin(), needle.end()) != hay.end();
}

void assertNoSecrets(const std::string& what, const Bytes& out) {
  for (const char* s : SECRETS) {
    CPPUNIT_ASSERT_MESSAGE(what + ": source metadata leaked: " + s, !contains(out, s));
  }
  for (const char* s :
       {"Exif", "http://ns.adobe.com/xap", "Photoshop 3.0", "tEXt", "zTXt", "iTXt", "eXIf", "tIME", "pHYs"}) {
    CPPUNIT_ASSERT_MESSAGE(what + ": metadata signature present: " + s, !contains(out, s));
  }
}

Bytes iccWithPattern(std::size_t size) {
  return rgbIcc(size);
}

} // namespace

class PipelineMetadataTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(PipelineMetadataTest);
  CPPUNIT_TEST(testJpegSourceMetadataIsStripped);
  CPPUNIT_TEST(testJpegMultiChunkIccPassesThroughByteForByte);
  CPPUNIT_TEST(testPngSourceMetadataIsStripped);
  CPPUNIT_TEST(testPngIccPassesThroughToJpegAndPng);
  CPPUNIT_TEST(testProfileRejectedByPngIsDroppedAndReported);
  CPPUNIT_TEST(testProfileWithoutSourceProfileIsNotInvented);
  CPPUNIT_TEST(testHeicWideGamutWithoutProfileIsFlagged);
  CPPUNIT_TEST(testHeicSrgbOrProfiledIsNotFlagged);
  CPPUNIT_TEST_SUITE_END();

  TempDir m_dir;

  Bytes jpegWithMetadata(const Bytes& icc, std::size_t chunk = 65519) {
    rawcodec::JpegOpts o;
    o.quality = 95;
    Bytes tiff = pixel_test::simpleTiff(false, 6);
    const std::string gps = "SECRET-GPS-9";
    tiff.insert(tiff.end(), gps.begin(), gps.end());
    o.markers.push_back(rawcodec::exifMarker(tiff));
    o.markers.push_back(rawcodec::xmpMarker("<x:xmpmeta>SECRET-XMP</x:xmpmeta>"));
    o.markers.push_back(rawcodec::iptcMarker("SECRET-IPTC"));
    o.markers.push_back(rawcodec::comMarker("SECRET-COMMENT"));
    if (!icc.empty()) {
      for (auto& m : rawcodec::iccMarkers(icc, chunk)) {
        o.markers.push_back(std::move(m));
      }
    }
    return rawcodec::writeJpeg(codec_test::quadrants(900, 600, 3), o);
  }

public:
  void testJpegSourceMetadataIsStripped() {
    const std::string path = m_dir.write("meta.jpg", jpegWithMetadata(iccWithPattern(3000)));
    for (const Pst preset : PRESETS) {
      for (const Fmt fmt : FORMATS) {
        const RunOut r = render(path, Src::Jpeg, preset, fmt);
        const std::string what = std::string("jpeg source ") + pstName(preset) + " -> " + fmtName(fmt);
        CPPUNIT_ASSERT_MESSAGE(what + ": " + describe(r), r.ok());
        assertNoSecrets(what, r.bytes);
        Want want;
        want.fmt = fmt;
        want.preset = preset;
        want.w = r.w;
        want.h = r.h;
        want.icc = iccWithPattern(3000);
        want.orientation = 0;
        checkContainer(what, r.bytes, want);
      }
    }
  }

  void testJpegMultiChunkIccPassesThroughByteForByte() {
    // 150000 bytes need three APP2 chunks (65519 per chunk); a boundary-sized one is exactly one chunk.
    for (const std::size_t size : {std::size_t{65516}, std::size_t{65520}, std::size_t{150000}}) {
      const Bytes icc = iccWithPattern(size);
      const std::string path = m_dir.write("icc" + std::to_string(size) + ".jpg", jpegWithMetadata(icc));
      for (const Fmt fmt : FORMATS) {
        const RunOut r = render(path, Src::Jpeg, Pst::Preview, fmt);
        const std::string what = "ICC " + std::to_string(size) + " bytes -> " + fmtName(fmt);
        CPPUNIT_ASSERT_MESSAGE(what + ": " + describe(r), r.ok());
        CPPUNIT_ASSERT_MESSAGE(what + ": reported dropped", !r.iccDropped);
        Want want;
        want.fmt = fmt;
        want.preset = Pst::Preview;
        want.w = r.w;
        want.h = r.h;
        want.icc = icc;
        want.orientation = 0;
        checkContainer(what, r.bytes, want);
      }
    }
  }

  void testPngSourceMetadataIsStripped() {
    rawcodec::PngSpec s = codec_test::pngSpecFromImg(codec_test::quadrants(900, 600, 4));
    s.extraChunks = true; // tEXt, zTXt, iTXt, tIME, pHYs
    s.exifTiff = pixel_test::simpleTiff(false, 3);
    s.icc = iccWithPattern(3000);
    Bytes file = rawcodec::writePng(s);
    file = rawcodec::insertChunkAfterIhdr(
      file, "tEXt", Bytes{'k', 0, 'S', 'E', 'C', 'R', 'E', 'T', '-', 'T', 'E', 'X', 'T'}
    );
    const std::string path = m_dir.write("meta.png", file);
    for (const Pst preset : PRESETS) {
      for (const Fmt fmt : FORMATS) {
        const RunOut r = render(path, Src::Png, preset, fmt);
        const std::string what = std::string("png source ") + pstName(preset) + " -> " + fmtName(fmt);
        CPPUNIT_ASSERT_MESSAGE(what + ": " + describe(r), r.ok());
        assertNoSecrets(what, r.bytes);
        Want want;
        want.fmt = fmt;
        want.preset = preset;
        want.w = r.w;
        want.h = r.h;
        want.srcChannels = 4;
        want.icc = iccWithPattern(3000);
        want.orientation = 0;
        checkContainer(what, r.bytes, want);
      }
    }
  }

  void testPngIccPassesThroughToJpegAndPng() {
    rawcodec::PngSpec s = codec_test::pngSpecFromImg(codec_test::quadrants(700, 500, 3));
    s.icc = iccWithPattern(12000);
    const std::string path = m_dir.write("icc.png", rawcodec::writePng(s));
    for (const Fmt fmt : FORMATS) {
      const RunOut r = render(path, Src::Png, Pst::Thumb, fmt);
      Want want;
      want.fmt = fmt;
      want.preset = Pst::Thumb;
      want.w = r.w;
      want.h = r.h;
      want.icc = iccWithPattern(12000);
      want.orientation = 0;
      CPPUNIT_ASSERT_MESSAGE(describe(r), r.ok());
      checkContainer(std::string("png icc -> ") + fmtName(fmt), r.bytes, want);
    }
  }

  void testProfileRejectedByPngIsDroppedAndReported() {
    // The JPEG container takes any bytes as a profile; libpng refuses garbage and a GRAY profile on RGB pixels.
    Bytes garbage(300);
    for (std::size_t i = 0; i < garbage.size(); ++i) {
      garbage[i] = static_cast<std::uint8_t>(i * 13 + 5);
    }
    for (const Bytes& icc : {garbage, rawcodec::makeIccProfile(400, true)}) {
      rawcodec::JpegOpts o;
      o.quality = 95;
      o.markers = rawcodec::iccMarkers(icc);
      const std::string path = m_dir.write(
        "bad" + std::to_string(icc.size()) + ".jpg", rawcodec::writeJpeg(codec_test::quadrants(600, 400, 3), o)
      );
      const RunOut asPng = render(path, Src::Jpeg, Pst::Thumb, Fmt::Png);
      CPPUNIT_ASSERT_MESSAGE(describe(asPng), asPng.ok());
      CPPUNIT_ASSERT_MESSAGE("rejected profile must be reported as dropped", asPng.iccDropped);
      rawcodec::PngInfo info;
      CPPUNIT_ASSERT(rawcodec::inspectPng(asPng.bytes, info));
      CPPUNIT_ASSERT_MESSAGE("no iCCP chunk may be written", !info.hasIcc);
      CPPUNIT_ASSERT_MESSAGE("the output is still a decodable PNG", rawcodec::decodePngRaw(asPng.bytes).w == asPng.w);
      const RunOut asJpeg = render(path, Src::Jpeg, Pst::Thumb, Fmt::Jpeg);
      CPPUNIT_ASSERT_MESSAGE(describe(asJpeg), asJpeg.ok());
      CPPUNIT_ASSERT_MESSAGE("JPEG takes the profile as is", !asJpeg.iccDropped);
      rawcodec::JpegInfo ji;
      CPPUNIT_ASSERT(rawcodec::inspectJpeg(asJpeg.bytes, ji));
      CPPUNIT_ASSERT_MESSAGE("profile byte-equal in JPEG", ji.icc == icc);
    }
  }

  void testProfileWithoutSourceProfileIsNotInvented() {
    const std::string jpg = m_dir.write("plain.jpg", jpegQuadrants(900, 600));
    const std::string png = m_dir.write("plain.png", pngQuadrants(900, 600, 3));
    for (const auto& [path, kind] : {std::pair{jpg, Src::Jpeg}, std::pair{png, Src::Png}}) {
      for (const Fmt fmt : FORMATS) {
        const RunOut r = render(path, kind, Pst::Thumb, fmt);
        CPPUNIT_ASSERT_MESSAGE(describe(r), r.ok());
        Want want;
        want.fmt = fmt;
        want.preset = Pst::Thumb;
        want.w = r.w;
        want.h = r.h;
        want.orientation = 0;
        checkContainer(std::string(srcName(kind)) + " without profile", r.bytes, want);
      }
    }
  }

  void testHeicWideGamutWithoutProfileIsFlagged() {
    for (const auto nclx : {heic_test::Nclx::DisplayP3, heic_test::Nclx::Bt2020}) {
      heic_test::HeicSpec spec;
      spec.w = 800;
      spec.h = 600;
      spec.nclx = nclx;
      const std::string path =
        m_dir.write("wide" + std::to_string(static_cast<int>(nclx)) + ".heic", heic_test::buildHeic(spec));
      for (const Fmt fmt : FORMATS) {
        const RunOut r = render(path, Src::Heic, Pst::Thumb, fmt);
        CPPUNIT_ASSERT_MESSAGE(describe(r), r.ok());
        CPPUNIT_ASSERT_MESSAGE(
          "wide gamut without ICC must be flagged (" + std::string(fmtName(fmt)) + ")", r.wideGamutUntagged
        );
        CPPUNIT_ASSERT_MESSAGE("nothing to pass through", !r.iccDropped);
      }
    }
  }

  void testHeicSrgbOrProfiledIsNotFlagged() {
    heic_test::HeicSpec srgb;
    srgb.w = 800;
    srgb.h = 600;
    srgb.nclx = heic_test::Nclx::Srgb;
    heic_test::HeicSpec profiled = srgb;
    profiled.nclx = heic_test::Nclx::DisplayP3;
    profiled.icc = rgbIcc(1000);
    const std::string a = m_dir.write("srgb.heic", heic_test::buildHeic(srgb));
    const std::string b = m_dir.write("p3icc.heic", heic_test::buildHeic(profiled));
    for (const std::string& path : {a, b}) {
      const RunOut r = render(path, Src::Heic, Pst::Thumb, Fmt::Jpeg);
      CPPUNIT_ASSERT_MESSAGE(describe(r), r.ok());
      CPPUNIT_ASSERT_MESSAGE(path + ": sRGB nclx or a profile means not flagged", !r.wideGamutUntagged);
    }
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(PipelineMetadataTest);
