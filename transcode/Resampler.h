#pragma once

#include <cstdint>
#include <functional>
#include <memory>

#include "Image.h"
#include "types/PixelFormat.h"
#include "types/ResampleStatus.h"

namespace transcode {

/// Streaming downscaler (plan 0023 §4.2). The caller pushes the source rows top to bottom; the resampler
///   1. averages k x k pixel blocks (k = boxFactor()) as rows arrive, partial edge blocks over the pixels present,
///   2. resamples that box image to the exact target size with a separable Lanczos-3 filter (support scaled by the
///      ratio, weights normalised per output pixel, windows clipped at the borders and renormalised).
/// RGBA is filtered premultiplied and unpremultiplied (round to nearest) at the end; fully transparent output
/// pixels have RGB = 0. A flat field keeps its value exactly. Memory: the output image plus O(k x width) rows.
/// Precedence: when the target equals the source size the rows are copied byte for byte (no filtering, so RGBA
/// pixels with alpha 0 keep their RGB); "RGB = 0 at alpha 0" applies only to the filtered path.
/// A target larger than the source is allowed (plain Lanczos upscale); the pipeline never asks for it.
class Resampler {
public:
  /// Polled once per pushed row; returning true cancels the resampler.
  using CancelCheck = std::function<bool()>;

  /// Result of the whole-image convenience wrapper; `image` is valid only when status == Ok.
  struct Result {
    ResampleStatus status{ResampleStatus::Ok};
    Image image;
  };

  /// Throws PixelException for a zero dimension, an invalid format, or a size overflow.
  Resampler(
    uint32_t srcWidth,
    uint32_t srcHeight,
    uint32_t dstWidth,
    uint32_t dstHeight,
    PixelFormat format,
    CancelCheck cancel = {}
  );
  ~Resampler();
  Resampler(Resampler&&) noexcept;
  Resampler& operator=(Resampler&&) noexcept;
  Resampler(const Resampler&) = delete;
  Resampler& operator=(const Resampler&) = delete;

  /// Declared source size and layout, so decoders can verify they feed matching rows.
  uint32_t srcWidth() const noexcept;
  uint32_t srcHeight() const noexcept;
  PixelFormat format() const noexcept;

  /// Runs the cancel check now; true once it has fired (sticky: later pushRow/finish report Cancelled). For decoders
  /// to poll during phases that push no rows.
  bool pollCancel();

  /// Feeds the next source row: srcWidth x channels bytes. Ok; Cancelled (check fired, sticky);
  /// TooManyRows (all srcHeight rows already pushed; row ignored); NullRow.
  ResampleStatus pushRow(const uint8_t* row);

  /// Ok when every declared row was pushed; TooFewRows otherwise; Cancelled after a cancel.
  ResampleStatus finish();

  /// Moves the result out after finish() returned Ok; an empty Image otherwise.
  Image release() noexcept;

  /// Resizes a whole image through the streaming path (pushRow per row).
  static Result resize(const Image& src, uint32_t dstWidth, uint32_t dstHeight, CancelCheck cancel = {});

private:
  struct Impl;
  std::unique_ptr<Impl> m_impl;
};

} // namespace transcode
