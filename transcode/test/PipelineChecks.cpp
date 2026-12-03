#include "PipelineChecks.h"

#include <cppunit/extensions/HelperMacros.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <set>

namespace pipe_test {

namespace {

std::string num(long v) {
  return std::to_string(v);
}

void checkJpegContainer(const std::string& what, const Bytes& bytes, const Want& want) {
  rawcodec::JpegInfo info;
  CPPUNIT_ASSERT_MESSAGE(what + ": output is not a readable JPEG", rawcodec::inspectJpeg(bytes, info));
  CPPUNIT_ASSERT_EQUAL_MESSAGE(what + ": JPEG width", want.w, static_cast<long>(info.width));
  CPPUNIT_ASSERT_EQUAL_MESSAGE(what + ": JPEG height", want.h, static_cast<long>(info.height));
  const int comps = want.srcChannels == 1 ? 1 : 3;
  CPPUNIT_ASSERT_EQUAL_MESSAGE(what + ": JPEG components", comps, info.components);
  CPPUNIT_ASSERT_MESSAGE(what + ": progressive only for preview", info.progressive == (want.preset == Pst::Preview));
  CPPUNIT_ASSERT_MESSAGE(what + ": JFIF APP0 expected", info.jfif);
  CPPUNIT_ASSERT_MESSAGE(what + ": no Adobe marker expected", !info.adobe);
  if (comps == 3) {
    const bool is420 = info.sampling.size() == 3 && info.sampling[0] == std::pair<int, int>{2, 2} &&
                       info.sampling[1] == std::pair<int, int>{1, 1} && info.sampling[2] == std::pair<int, int>{1, 1};
    CPPUNIT_ASSERT_MESSAGE(what + ": 4:2:0 subsampling", is420);
  }
  unsigned expected[64];
  rawcodec::expectedLumaQuant(presetQuality(want.preset), expected);
  for (int i = 0; i < 64; ++i) {
    CPPUNIT_ASSERT_EQUAL_MESSAGE(
      what + ": luma quant entry " + num(i) + " (quality " + num(presetQuality(want.preset)) + ")",
      expected[i],
      info.lumaQuant[i]
    );
  }
  CPPUNIT_ASSERT_MESSAGE(what + ": ICC profile byte-equal to the source's", info.icc == want.icc);

  static const std::set<int> allowed = {0xD8, 0xE0, 0xE2, 0xDB, 0xC0, 0xC2, 0xC4, 0xDA, 0xD9, 0xDD};
  for (const int code : markerCodes(bytes)) {
    CPPUNIT_ASSERT_MESSAGE(what + ": unexpected JPEG marker FF" + num(code), allowed.count(code) == 1);
  }
}

void checkPngContainer(const std::string& what, const Bytes& bytes, const Want& want) {
  rawcodec::PngInfo info;
  CPPUNIT_ASSERT_MESSAGE(what + ": output is not a readable PNG", rawcodec::inspectPng(bytes, info));
  CPPUNIT_ASSERT_EQUAL_MESSAGE(what + ": PNG width", want.w, static_cast<long>(info.width));
  CPPUNIT_ASSERT_EQUAL_MESSAGE(what + ": PNG height", want.h, static_cast<long>(info.height));
  const int colour =
    want.srcChannels == 1 ? rawcodec::PNG_GRAY : (want.srcChannels == 3 ? rawcodec::PNG_RGB : rawcodec::PNG_RGBA);
  CPPUNIT_ASSERT_EQUAL_MESSAGE(what + ": PNG colour type keeps the channel layout", colour, info.colorType);
  CPPUNIT_ASSERT_EQUAL_MESSAGE(what + ": PNG bit depth", 8, info.bitDepth);
  CPPUNIT_ASSERT_EQUAL_MESSAGE(what + ": PNG not interlaced", 0, info.interlace);
  static const std::set<std::string> allowed = {"IHDR", "IDAT", "IEND", "iCCP"};
  for (const std::string& c : info.chunks) {
    CPPUNIT_ASSERT_MESSAGE(what + ": unexpected PNG chunk " + c, allowed.count(c) == 1);
  }
  CPPUNIT_ASSERT_MESSAGE(what + ": ICC profile byte-equal to the source's", info.icc == want.icc);
  CPPUNIT_ASSERT_MESSAGE(what + ": iCCP chunk presence", info.hasIcc == !want.icc.empty());
}

} // namespace

std::string describe(const RunOut& r) {
  if (r.planFailure.failed) {
    return "plan failed: " + r.planFailure.code + ": " + r.planFailure.what;
  }
  if (r.runFailure.failed) {
    return "run failed: " + r.runFailure.code + ": " + r.runFailure.what;
  }
  return r.cancelled ? "cancelled" : "ok";
}

double gridDiff(const Img& a, const Img& b, int n) {
  const auto cellMeans = [n](const Img& img) {
    std::vector<double> means;
    for (int cy = 0; cy < n; ++cy) {
      for (int cx = 0; cx < n; ++cx) {
        const int x0 = img.w * cx / n;
        const int x1 = std::max(x0 + 1, img.w * (cx + 1) / n);
        const int y0 = img.h * cy / n;
        const int y1 = std::max(y0 + 1, img.h * (cy + 1) / n);
        for (int c = 0; c < 3; ++c) {
          double sum = 0;
          for (int y = y0; y < y1; ++y) {
            for (int x = x0; x < x1; ++x) {
              sum += img.at(x, y, std::min(c, (img.ch == 1 ? 1 : 3) - 1));
            }
          }
          means.push_back(sum / (static_cast<double>(x1 - x0) * (y1 - y0)));
        }
      }
    }
    return means;
  };
  const std::vector<double> ma = cellMeans(a);
  const std::vector<double> mb = cellMeans(b);
  double worst = 0;
  for (std::size_t i = 0; i < ma.size(); ++i) {
    worst = std::max(worst, std::abs(ma[i] - mb[i]));
  }
  return worst;
}

int presetQuality(Pst p) {
  return p == Pst::Thumb ? 80 : (p == Pst::Preview ? 85 : 90);
}

std::vector<int> markerCodes(const Bytes& jpeg) {
  std::vector<rawcodec::FoundMarker> found;
  std::vector<int> codes;
  if (rawcodec::scanMarkers(jpeg, found)) {
    for (const auto& m : found) {
      codes.push_back(m.code);
    }
  }
  return codes;
}

std::vector<std::string> chunkNames(const Bytes& png) {
  rawcodec::PngInfo info;
  return rawcodec::inspectPng(png, info) ? info.chunks : std::vector<std::string>{};
}

void checkContainer(const std::string& what, const Bytes& bytes, const Want& want) {
  if (want.fmt == Fmt::Jpeg) {
    checkJpegContainer(what, bytes, want);
  } else {
    checkPngContainer(what, bytes, want);
  }
}

void checkUpright(const std::string& what, const Img& img, int orientation, bool grayPattern, int tol) {
  for (int pos = 0; pos < 4; ++pos) {
    const auto want = codec_test::quadrantColour(heic_test::sourceQuadrantAt(orientation, pos), grayPattern ? 1 : 3);
    const auto got = quadrantMean(img, pos);
    for (int c = 0; c < std::min(3, img.ch); ++c) {
      const double expect = grayPattern ? want[0] : want[static_cast<std::size_t>(c)];
      CPPUNIT_ASSERT_MESSAGE(
        what + ": upright quadrant " + num(pos) + " channel " + num(c) + " expected " + std::to_string(expect) +
          " got " + std::to_string(got[static_cast<std::size_t>(c)]),
        std::abs(got[static_cast<std::size_t>(c)] - expect) <= tol
      );
    }
  }
}

void checkRendition(const std::string& what, const RunOut& r, const Want& expect) {
  CPPUNIT_ASSERT_MESSAGE(what + ": " + describe(r), r.ok());
  CPPUNIT_ASSERT_MESSAGE(what + ": output format", r.format == expect.fmt);
  // The long edge is exact; the short side may differ by `slack` (the resize starts from the decoded, DCT-scaled size).
  const bool widthIsLong = expect.w >= expect.h;
  const long slackW = widthIsLong ? 0 : expect.slack;
  const long slackH = widthIsLong ? expect.slack : 0;
  CPPUNIT_ASSERT_MESSAGE(
    what + ": reported width " + num(r.w) + ", expected " + num(expect.w), std::labs(r.w - expect.w) <= slackW
  );
  CPPUNIT_ASSERT_MESSAGE(
    what + ": reported height " + num(r.h) + ", expected " + num(expect.h), std::labs(r.h - expect.h) <= slackH
  );
  CPPUNIT_ASSERT_MESSAGE(what + ": no bytes", !r.bytes.empty());
  Want want = expect;
  want.w = r.w;
  want.h = r.h;
  checkContainer(what, r.bytes, want);
  if (want.orientation != 0) {
    const Img img = decodeOutput(r.bytes, want.fmt);
    CPPUNIT_ASSERT_EQUAL_MESSAGE(what + ": decoded width", want.w, static_cast<long>(img.w));
    CPPUNIT_ASSERT_EQUAL_MESSAGE(what + ": decoded height", want.h, static_cast<long>(img.h));
    checkUpright(what, img, want.orientation, want.grayPattern, want.tol);
  }
}

} // namespace pipe_test
