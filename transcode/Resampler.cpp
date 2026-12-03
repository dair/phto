#include "Resampler.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>
#include <vector>

#include "Geometry.h"
#include "PixelException.h"

namespace transcode {

namespace {

constexpr double LANCZOS_A = 3.0;
constexpr size_t MAX_CHANNELS = 4;

double lanczos(double x) noexcept {
  x = std::fabs(x);
  if (x >= LANCZOS_A) {
    return 0.0;
  }
  if (x < 1e-12) {
    return 1.0;
  }
  const double px = std::numbers::pi * x;
  return LANCZOS_A * std::sin(px) * std::sin(px / LANCZOS_A) / (px * px);
}

/// Filter taps of one axis: output i sums input [first[i], first[i] + count[i]) with weights w[i * taps ...].
struct Axis {
  size_t taps{0};
  std::vector<uint32_t> first;
  std::vector<uint32_t> count;
  std::vector<float> w;

  Axis(uint32_t srcLen, uint32_t dstLen) {
    const double ratio = static_cast<double>(srcLen) / dstLen;
    const double scale = std::max(1.0, ratio);
    const double support = LANCZOS_A * scale;
    taps = static_cast<size_t>(std::ceil(2 * support)) + 2;
    first.resize(dstLen);
    count.resize(dstLen);
    w.assign(taps * dstLen, 0.0f);
    std::vector<double> tmp(taps);
    for (uint32_t i = 0; i < dstLen; ++i) {
      const double center = (i + 0.5) * ratio;
      const double lo = std::max(0.0, std::ceil(center - support - 0.5));
      const double hi = std::min(srcLen - 1.0, std::floor(center + support - 0.5));
      const auto a = static_cast<uint32_t>(lo);
      const auto n = static_cast<uint32_t>(std::max(hi, lo) - lo) + 1;
      double sum = 0;
      for (uint32_t j = 0; j < n; ++j) {
        tmp[j] = lanczos((a + j + 0.5 - center) / scale);
        sum += tmp[j];
      }
      first[i] = a;
      count[i] = n;
      float* out = &w[i * taps];
      if (sum > 1e-9) {
        for (uint32_t j = 0; j < n; ++j) {
          out[j] = static_cast<float>(tmp[j] / sum);
        }
      } else { // degenerate window: nearest input pixel
        out[std::min<uint32_t>(static_cast<uint32_t>(center), srcLen - 1) - a] = 1.0f;
      }
    }
  }
};

uint8_t toByte(float v) noexcept {
  return static_cast<uint8_t>(std::clamp(v, 0.0f, 255.0f) + 0.5f);
}

} // namespace

struct Resampler::Impl {
  uint32_t srcW, srcH, dstW, dstH, k, boxW, boxH;
  size_t ch;
  CancelCheck cancel;
  Axis hx, vy;
  Image out;
  // stage 1
  std::vector<uint64_t> acc;
  std::vector<float> boxRow;
  uint32_t blockRows{0};
  // stage 2: ring of horizontally filtered box rows (premultiplied floats for RGBA)
  size_t ringRows{1};
  std::vector<float> ring;
  std::vector<float> outRow;
  uint32_t boxDone{0};
  uint32_t nextOut{0};
  uint32_t rowsIn{0};
  bool cancelled{false};

  // Member initialisation order matters: both sizes are validated (throwing) before anything divides by them.
  Impl(uint32_t sw, uint32_t sh, uint32_t dw, uint32_t dh, PixelFormat f, CancelCheck c)
    : srcW((Image::checkedBytes(sw, sh, f), sw)),
      srcH(sh),
      dstW((Image::checkedBytes(dw, dh, f), dw)),
      dstH(dh),
      k(boxFactor(sw, sh, dw, dh)),
      boxW(static_cast<uint32_t>((uint64_t{sw} + k - 1) / k)),
      boxH(static_cast<uint32_t>((uint64_t{sh} + k - 1) / k)),
      ch(channelCount(f)),
      cancel(std::move(c)),
      hx(boxW, dw),
      vy(boxH, dh),
      out(dw, dh, f) {
    boxRow.resize(boxW * ch);
    if (k > 1) {
      acc.assign(boxW * ch, 0);
    }
    for (uint32_t i = 0; i < dh; ++i) {
      ringRows = std::max<size_t>(ringRows, vy.count[i]);
    }
    ring.resize(ringRows * dstW * ch);
    outRow.resize(dstW * ch);
  }

  bool rgba() const noexcept {
    return ch == 4;
  }

  /// End (exclusive) of source columns of box column `bx`.
  uint32_t blockEnd(uint32_t bx) const noexcept {
    return static_cast<uint32_t>(std::min<uint64_t>(srcW, uint64_t{bx + 1} * k));
  }

  /// k == 1: source row -> float box row (premultiplied for RGBA).
  void load(const uint8_t* p) {
    float* o = boxRow.data();
    if (rgba()) {
      for (uint32_t x = 0; x < srcW; ++x, p += 4, o += 4) {
        const float a = p[3];
        o[0] = p[0] * a / 255.0f;
        o[1] = p[1] * a / 255.0f;
        o[2] = p[2] * a / 255.0f;
        o[3] = a;
      }
    } else {
      for (size_t i = 0; i < size_t{srcW} * ch; ++i) {
        o[i] = p[i];
      }
    }
  }

  /// k > 1: add one source row into the block sums.
  void accumulate(const uint8_t* p) {
    for (uint32_t bx = 0; bx < boxW; ++bx) {
      const uint32_t x1 = blockEnd(bx);
      uint64_t* a = &acc[bx * ch];
      const uint8_t* q = p + size_t{bx} * k * ch;
      for (uint32_t x = bx * k; x < x1; ++x, q += ch) {
        if (rgba()) {
          const uint64_t al = q[3];
          a[0] += q[0] * al;
          a[1] += q[1] * al;
          a[2] += q[2] * al;
          a[3] += al;
        } else {
          for (size_t c = 0; c < ch; ++c) {
            a[c] += q[c];
          }
        }
      }
    }
    ++blockRows;
  }

  /// Averages the finished block row into boxRow (sum / count, exact for flat input) and clears the sums.
  void flushBlock() {
    for (uint32_t bx = 0; bx < boxW; ++bx) {
      const uint32_t cols = blockEnd(bx) - bx * k;
      const double n = static_cast<double>(blockRows) * cols;
      for (size_t c = 0; c < ch; ++c) {
        const double norm = (rgba() && c < 3) ? 255.0 : 1.0;
        uint64_t& a = acc[bx * ch + c];
        boxRow[bx * ch + c] = static_cast<float>(static_cast<double>(a) / (n * norm));
        a = 0;
      }
    }
    blockRows = 0;
  }

  /// Sticky: true once the check has fired.
  bool pollCancel() {
    if (!cancelled && cancel && cancel()) {
      cancelled = true;
    }
    return cancelled;
  }

  void consume(const uint8_t* p) {
    if (srcW == dstW && srcH == dstH) { // same size: exact copy (no filtering, no premultiply round trip)
      std::memcpy(out.row(rowsIn), p, out.stride());
    } else if (k == 1) {
      load(p);
      pushBoxRow();
    } else {
      accumulate(p);
      if (blockRows == k || rowsIn + 1 == srcH) {
        flushBlock();
        pushBoxRow();
      }
    }
    ++rowsIn;
  }

  /// Horizontal Lanczos on boxRow into its ring slot, then emit every output row whose window is complete.
  void pushBoxRow() {
    float* dst = &ring[(boxDone % ringRows) * dstW * ch];
    for (uint32_t x = 0; x < dstW; ++x) {
      float s[MAX_CHANNELS] = {};
      const float* wt = &hx.w[x * hx.taps];
      const float* in = &boxRow[size_t{hx.first[x]} * ch];
      for (uint32_t j = 0; j < hx.count[x]; ++j, in += ch) {
        for (size_t c = 0; c < ch; ++c) {
          s[c] += wt[j] * in[c];
        }
      }
      for (size_t c = 0; c < ch; ++c) {
        dst[x * ch + c] = s[c];
      }
    }
    ++boxDone;
    while (nextOut < dstH && vy.first[nextOut] + vy.count[nextOut] <= boxDone) {
      emit(nextOut++);
    }
  }

  void emit(uint32_t y) {
    const size_t rowLen = dstW * ch;
    std::fill(outRow.begin(), outRow.end(), 0.0f);
    const float* wt = &vy.w[y * vy.taps];
    for (uint32_t j = 0; j < vy.count[y]; ++j) {
      const float* in = &ring[((vy.first[y] + j) % ringRows) * rowLen];
      for (size_t i = 0; i < rowLen; ++i) {
        outRow[i] += wt[j] * in[i];
      }
    }
    uint8_t* o = out.row(y);
    const float* f = outRow.data();
    if (!rgba()) {
      for (size_t i = 0; i < rowLen; ++i) {
        o[i] = toByte(f[i]);
      }
      return;
    }
    for (uint32_t x = 0; x < dstW; ++x, f += 4, o += 4) {
      const float a = std::clamp(f[3], 0.0f, 255.0f);
      o[3] = toByte(a);
      if (o[3] == 0) {
        o[0] = o[1] = o[2] = 0;
        continue;
      }
      for (size_t c = 0; c < 3; ++c) {
        o[c] = toByte(f[c] * 255.0f / a);
      }
    }
  }
};

Resampler::Resampler(
  uint32_t srcWidth, uint32_t srcHeight, uint32_t dstWidth, uint32_t dstHeight, PixelFormat format, CancelCheck cancel
)
  : m_impl(std::make_unique<Impl>(srcWidth, srcHeight, dstWidth, dstHeight, format, std::move(cancel))) {}

Resampler::~Resampler() = default;
Resampler::Resampler(Resampler&&) noexcept = default;
Resampler& Resampler::operator=(Resampler&&) noexcept = default;

uint32_t Resampler::srcWidth() const noexcept {
  return m_impl->srcW;
}

uint32_t Resampler::srcHeight() const noexcept {
  return m_impl->srcH;
}

PixelFormat Resampler::format() const noexcept {
  return m_impl->ch == 1 ? PixelFormat::Gray : (m_impl->ch == 3 ? PixelFormat::Rgb : PixelFormat::Rgba);
}

bool Resampler::pollCancel() {
  return m_impl->pollCancel();
}

ResampleStatus Resampler::pushRow(const uint8_t* row) {
  Impl& s = *m_impl;
  if (s.pollCancel()) {
    return ResampleStatus::Cancelled;
  }
  if (s.rowsIn >= s.srcH) {
    return ResampleStatus::TooManyRows;
  }
  if (row == nullptr) {
    return ResampleStatus::NullRow;
  }
  s.consume(row);
  return ResampleStatus::Ok;
}

ResampleStatus Resampler::finish() {
  if (m_impl->pollCancel()) {
    return ResampleStatus::Cancelled;
  }
  return m_impl->rowsIn == m_impl->srcH ? ResampleStatus::Ok : ResampleStatus::TooFewRows;
}

Image Resampler::release() noexcept {
  Impl& s = *m_impl;
  if (s.cancelled || s.rowsIn != s.srcH) {
    return {};
  }
  return std::move(s.out);
}

Resampler::Result Resampler::resize(const Image& src, uint32_t dstWidth, uint32_t dstHeight, CancelCheck cancel) {
  Resampler r(src.width(), src.height(), dstWidth, dstHeight, src.format(), std::move(cancel));
  for (uint32_t y = 0; y < src.height(); ++y) {
    if (const auto st = r.pushRow(src.row(y)); st != ResampleStatus::Ok) {
      return {st, {}};
    }
  }
  const auto st = r.finish();
  return {st, st == ResampleStatus::Ok ? r.release() : Image{}};
}

} // namespace transcode
