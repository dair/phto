#pragma once

// Test-side adapter between the plan 0023 step 3 spec (JPEG/PNG probe, estimate, decode, encode) and the transcode
// library API. All codec tests talk to this header only; CodecSupport.cpp is the single place that includes the codec
// <transcode/...> headers. Fixtures and output checks use libjpeg/libpng directly (RawJpeg.h / RawPng.h).

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "PixelSupport.h"

namespace codec_test {

using pixel_test::Img;
using Bytes = std::vector<std::uint8_t>;

/// How an operation failed. `typed` is true when the library threw its documented exception type; any other
/// exception (std::bad_alloc, a bare std::exception, ...) leaves it false so the tests can reject it.
struct Failure {
  bool failed = false;
  bool typed = false;
  std::string code; ///< CodecErrorCode name when typed: OpenFailed, Corrupt, Unsupported, InvalidArgument, ...
  std::string what;
};

enum class Preset {
  Thumb,
  Preview,
  Full,
};

/// Header-only inspection (decision 9). `channels` is the layout the decoder will deliver (1 gray, 3 RGB, 4 RGBA).
struct ProbeInfo {
  Failure failure;
  long w = 0;
  long h = 0;
  int channels = 0;
  bool progressive = false; ///< JPEG progressive / PNG interlaced.
  int orientation = 1;      ///< 1..8, reported and not applied.
  Bytes icc;                ///< Empty when the source has none (or it was dropped, e.g. CMYK).
};

ProbeInfo probeJpeg(const Bytes& file);
ProbeInfo probePng(const Bytes& file);

/// Memory estimate in bytes for decoding a w x h source (given layout/mode) down to dstW x dstH.
std::size_t estimateJpeg(long w, long h, int channels, bool progressive, long dstW, long dstH);
std::size_t estimatePng(long w, long h, int channels, bool interlaced, long dstW, long dstH);

struct DecodeOut {
  Failure failure;
  bool cancelled = false;
  Img image;        ///< dstW x dstH after the resampler; valid only when !failure.failed && !cancelled.
  int scaleNum = 0; ///< JPEG: scale_num the decoder reports having used (always 8 for PNG).
  long scaledW = 0; ///< Size of the rows the decoder pushed (JPEG: libjpeg output size at that scale).
  long scaledH = 0;
  int chosenNum = 0; ///< JPEG: what chooseJpegScale() returned for the same source/destination.
  long chosenW = 0;
  long chosenH = 0;
  int orientation = 1; ///< As reported by the decoder result (never applied).
  Bytes icc;           ///< As reported by the decoder result.
  long polls = 0;      ///< How often the cancel check was polled.
};

/// Pure scale choice (chooseJpegScale) on extents, no file involved.
struct ScaleChoice {
  int num = 0;
  long w = 0;
  long h = 0;
};

ScaleChoice chooseScale(long srcW, long srcH, long dstW, long dstH);

/// Decoder called with a Resampler whose declared source size is off by one: must be rejected as InvalidArgument.
Failure decodeJpegWrongSink(const Bytes& file);
Failure decodePngWrongSink(const Bytes& file);

/// Whether a file path that does not exist is reported as a typed failure (OpenFailed), for probe and decode.
Failure probeMissingFile();
Failure decodeMissingFile();

/// Decodes into a Resampler producing dstW x dstH. `cancelAtPoll` > 0 makes the cancel check return true from that
/// (1-based) call on; 0 never cancels.
DecodeOut decodeJpeg(const Bytes& file, long dstW, long dstH, long cancelAtPoll = 0);
DecodeOut decodePng(const Bytes& file, long dstW, long dstH, long cancelAtPoll = 0);

struct EncodeOut {
  Failure failure;
  Bytes bytes;
  bool iccDropped = false; ///< The ICC profile was rejected and left out (decision 7).
};

/// JPEG encoder with a preset (decision 5). `icc` may be empty.
EncodeOut encodeJpeg(const Img& img, Preset preset, const Bytes& icc);
/// PNG encoder (decision 6).
EncodeOut encodePng(const Img& img, const Bytes& icc);

} // namespace codec_test
