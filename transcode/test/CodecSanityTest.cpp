#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <transcode/CodecException.h>
#include <transcode/JpegCodec.h>
#include <transcode/PngCodec.h>
#include <unistd.h>

#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace transcode;

class CodecSanityTest: public CppUnit::TestFixture {
  CPPUNIT_TEST_SUITE(CodecSanityTest);
  CPPUNIT_TEST(testJpegScale);
  CPPUNIT_TEST(testJpegRoundTrip);
  CPPUNIT_TEST(testJpegGrayAndAlpha);
  CPPUNIT_TEST(testPngRoundTrip);
  CPPUNIT_TEST(testPngIcc);
  CPPUNIT_TEST(testErrors);
  CPPUNIT_TEST(testEstimate);
  CPPUNIT_TEST_SUITE_END();

  std::filesystem::path m_dir;

  std::filesystem::path write(const std::string& name, const std::vector<uint8_t>& bytes) const {
    const auto p = m_dir / name;
    std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return p;
  }

  static Image gradient(uint32_t w, uint32_t h, PixelFormat f) {
    Image img(w, h, f);
    for (uint32_t y = 0; y < h; ++y) {
      for (uint32_t x = 0; x < w; ++x) {
        for (size_t c = 0; c < img.channels(); ++c) {
          img.row(y)[x * img.channels() + c] = static_cast<uint8_t>((x * 3 + y * 5 + c * 40) & 0xFF);
        }
      }
    }
    return img;
  }

  static std::vector<uint8_t> fakeIcc(size_t n) {
    std::vector<uint8_t> icc(n, 0);
    icc[0] = static_cast<uint8_t>(n >> 24);
    icc[1] = static_cast<uint8_t>(n >> 16);
    icc[2] = static_cast<uint8_t>(n >> 8);
    icc[3] = static_cast<uint8_t>(n);
    const std::array<std::pair<size_t, const char*>, 5> tags{
      {{8, "\x02\x40\0\0"}, {12, "mntr"}, {16, "RGB "}, {20, "XYZ "}, {36, "acsp"}}
    };
    for (const auto& [off, bytes] : tags) {
      std::memcpy(&icc[off], bytes, 4);
    }
    constexpr std::array<uint8_t, 12> d50{0, 0, 0xf6, 0xd6, 0, 1, 0, 0, 0, 0, 0xd3, 0x2d};
    std::memcpy(&icc[68], d50.data(), d50.size());
    icc[131] = 1; // one tag, 'wtpt' at 144, 20 bytes; the rest is pseudo-random (libpng rejects all-zero bodies)
    std::memcpy(&icc[132], "wtpt", 4);
    icc[139] = 144;
    icc[143] = 20;
    for (size_t i = 160; i < n; ++i) {
      icc[i] = static_cast<uint8_t>(i * 2654435761u >> 13);
    }
    return icc;
  }

public:
  void setUp() override {
    m_dir = std::filesystem::temp_directory_path() / ("codec_sanity_" + std::to_string(::getpid()));
    std::filesystem::create_directories(m_dir);
  }

  void tearDown() override {
    std::filesystem::remove_all(m_dir);
  }

  void testJpegScale() {
    CPPUNIT_ASSERT_EQUAL(1, int(chooseJpegScale({4000, 3000}, {500, 375}).num));
    CPPUNIT_ASSERT(chooseJpegScale({4000, 3000}, {500, 375}).size == (Extent{500, 375}));
    CPPUNIT_ASSERT_EQUAL(2, int(chooseJpegScale({4000, 3000}, {501, 375}).num));
    CPPUNIT_ASSERT_EQUAL(8, int(chooseJpegScale({100, 100}, {100, 100}).num));
    CPPUNIT_ASSERT_EQUAL(8, int(chooseJpegScale({100, 100}, {200, 200}).num));
  }

  void testJpegRoundTrip() {
    const Image src = gradient(640, 480, PixelFormat::Rgb);
    const auto icc = fakeIcc(300);
    for (Preset p : {Preset::Thumb, Preset::Preview, Preset::Full}) {
      const auto enc = encodeJpeg(src, p, icc);
      CPPUNIT_ASSERT(!enc.iccDropped);
      const auto path = write("a.jpg", enc.bytes);
      const auto probe = probeJpeg(path);
      CPPUNIT_ASSERT(probe.size() == (Extent{640, 480}));
      CPPUNIT_ASSERT(probe.format == PixelFormat::Rgb);
      CPPUNIT_ASSERT_EQUAL(p == Preset::Preview, probe.progressive);
      CPPUNIT_ASSERT(probe.icc == icc);
      CPPUNIT_ASSERT(probe.orientation == Orientation::Normal);
      const Extent dst{160, 120};
      const auto sc = chooseJpegScale(probe.size(), dst);
      CPPUNIT_ASSERT_EQUAL(2, int(sc.num));
      Resampler rs(sc.size.width, sc.size.height, dst.width, dst.height, probe.format);
      const auto dec = decodeJpeg(path, sc.num, rs);
      CPPUNIT_ASSERT(dec.status == ResampleStatus::Ok);
      CPPUNIT_ASSERT(dec.size == sc.size);
      CPPUNIT_ASSERT(dec.icc == icc);
      CPPUNIT_ASSERT(rs.finish() == ResampleStatus::Ok);
      CPPUNIT_ASSERT(rs.release().width() == 160);
    }
  }

  void testJpegGrayAndAlpha() {
    const auto gray = encodeJpeg(gradient(33, 21, PixelFormat::Gray), Preset::Full, {});
    CPPUNIT_ASSERT(probeJpeg(write("g.jpg", gray.bytes)).format == PixelFormat::Gray);
    Image rgba(8, 8, PixelFormat::Rgba); // fully transparent black -> white
    const auto enc = encodeJpeg(rgba, Preset::Full, {});
    const auto path = write("t.jpg", enc.bytes);
    Resampler rs(8, 8, 8, 8, PixelFormat::Rgb);
    CPPUNIT_ASSERT(decodeJpeg(path, 8, rs).status == ResampleStatus::Ok);
    CPPUNIT_ASSERT(rs.finish() == ResampleStatus::Ok);
    CPPUNIT_ASSERT(rs.release().row(3)[5] >= 250);
  }

  void testPngRoundTrip() {
    for (PixelFormat f : {PixelFormat::Gray, PixelFormat::Rgb, PixelFormat::Rgba}) {
      const Image src = gradient(37, 29, f);
      const auto path = write("a.png", encodePng(src, {}).bytes);
      const auto probe = probePng(path);
      CPPUNIT_ASSERT(probe.size() == (Extent{37, 29}));
      CPPUNIT_ASSERT(probe.format == f);
      CPPUNIT_ASSERT(!probe.progressive && probe.icc.empty());
      Resampler rs(37, 29, 37, 29, f);
      CPPUNIT_ASSERT(decodePng(path, rs).status == ResampleStatus::Ok);
      CPPUNIT_ASSERT(rs.finish() == ResampleStatus::Ok);
      const Image out = rs.release();
      CPPUNIT_ASSERT(out.sizeBytes() == src.sizeBytes() && std::memcmp(out.data(), src.data(), src.sizeBytes()) == 0);
    }
  }

  void testPngIcc() {
    const Image src = gradient(16, 16, PixelFormat::Rgb);
    const auto icc = fakeIcc(400);
    const auto good = encodePng(src, icc);
    CPPUNIT_ASSERT(!good.iccDropped);
    CPPUNIT_ASSERT(probePng(write("i.png", good.bytes)).icc == icc);
    const std::vector<uint8_t> junk(50, 7);
    const auto bad = encodePng(src, junk);
    CPPUNIT_ASSERT(bad.iccDropped);
    CPPUNIT_ASSERT(probePng(write("j.png", bad.bytes)).icc.empty());
  }

  void testErrors() {
    const auto none = m_dir / "missing.jpg";
    CPPUNIT_ASSERT_THROW(probeJpeg(none), CodecException);
    CPPUNIT_ASSERT_THROW(probePng(none), CodecException);
    const auto junk = write("x.jpg", std::vector<uint8_t>(100, 1));
    CPPUNIT_ASSERT_THROW(probeJpeg(junk), CodecException);
    CPPUNIT_ASSERT_THROW(probePng(junk), CodecException);
    auto bytes = encodeJpeg(gradient(64, 64, PixelFormat::Rgb), Preset::Full, {}).bytes;
    bytes.resize(bytes.size() / 2);
    const auto cut = write("cut.jpg", bytes);
    Resampler rs(64, 64, 64, 64, PixelFormat::Rgb);
    CPPUNIT_ASSERT_THROW(decodeJpeg(cut, 8, rs), CodecException);
    Resampler wrong(10, 10, 5, 5, PixelFormat::Rgb);
    const auto ok = write("ok.jpg", encodeJpeg(gradient(64, 64, PixelFormat::Rgb), Preset::Full, {}).bytes);
    CPPUNIT_ASSERT_THROW(decodeJpeg(ok, 8, wrong), CodecException);
  }

  void testEstimate() {
    ProbeResult p;
    p.width = 6000;
    p.height = 4000;
    const size_t base = estimateJpegMemory(p, {512, 341});
    p.progressive = true;
    CPPUNIT_ASSERT(estimateJpegMemory(p, {512, 341}) >= base + 6000u * 4000u * 6u);
    p.width = p.height = 0x7fffffff;
    CPPUNIT_ASSERT(estimatePngMemory(p, {512, 512}) > size_t{1} << 60);
    p.width = p.height = 4000;
    CPPUNIT_ASSERT(estimatePngMemory(p, {512, 512}) < size_t{64} << 20);
    p.progressive = true;
    CPPUNIT_ASSERT(estimatePngMemory(p, {512, 512}) >= size_t{4000} * 4000 * 3);
  }
};

CPPUNIT_TEST_SUITE_REGISTRATION(CodecSanityTest);
