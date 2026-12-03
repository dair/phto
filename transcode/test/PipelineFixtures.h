#pragma once

// Source fixtures and reference helpers for the pipeline tests (plan 0023 step 5). Built on RawJpeg/RawPng/HeicFixtures
// only (plan 0027 §3 independence rule): nothing here includes a <transcode/...> header.

#include <array>
#include <string>
#include <utility>
#include <vector>

#include "CodecFixtures.h"
#include "HeicFixtures.h"
#include "PipelineSupport.h"

namespace pipe_test {

/// A unique temp directory removed (recursively) on destruction.
class TempDir {
public:
  TempDir();
  ~TempDir();
  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;

  /// Writes `bytes` to `<dir>/<name>` and returns the path.
  std::string write(const std::string& name, const Bytes& bytes) const;
  const std::string& dir() const;

private:
  std::string m_dir;
};

// ---- source builders: the four-quadrant pattern of codec_test::quadrants (TL TR BL BR)
// --------------------------------

/// JPEG with the quadrant pattern in `ch` (1 gray, 3 RGB) channels; EXIF orientation written when != 1.
Bytes jpegQuadrants(int w, int h, int ch = 3, int orientation = 1, bool progressive = false);
/// Adobe-style CMYK JPEG whose RGB equivalent is the quadrant pattern.
Bytes jpegCmykQuadrants(int w, int h);
/// 8-bit PNG (ch 1, 3 or 4), eXIf chunk when orientation != 1, Adam7 when `adam7`.
Bytes pngQuadrants(int w, int h, int ch = 3, int orientation = 1, bool adam7 = false);
/// 16-bit RGB PNG whose 8-bit equivalent is the quadrant pattern.
Bytes png16Quadrants(int w, int h);
/// Gray+alpha PNG: the quadrant pattern in gray, alpha 255.
Bytes pngGrayAlphaQuadrants(int w, int h);
/// HEIC with the quadrant pattern; thumbnails given by stored size; irot/imir for orientation.
Bytes heicQuadrants(int w, int h, const std::vector<std::pair<int, int>>& thumbs = {}, int orientation = 1);

/// Copy of `jpeg` whose SOF header declares w x h (the entropy data is left as is: only header reads can succeed).
Bytes patchJpegDims(Bytes jpeg, int w, int h);

/// Reference for the target rule (plan 0023 §3): no upscale; else the long side becomes `edge` and the short side is
/// max(1, round(short * edge / long)), halves rounding up. edge 0 means "unchanged".
std::pair<long, long> refTarget(long w, long h, long edge);

/// Size of w x h after EXIF orientation (5..8 swap).
std::pair<long, long> orientedSize(long w, long h, int orientation);

/// The ICC profile used by the metadata tests: a valid RGB profile of `size` bytes.
Bytes rgbIcc(std::size_t size = 1000);
Bytes grayIcc(std::size_t size = 512);

// ---- output inspection ----------------------------------------------------------------------------------------------

/// Decodes a rendition's bytes with libjpeg/libpng directly (8-bit, 1/3/4 channels as stored).
Img decodeOutput(const Bytes& bytes, Fmt fmt);

/// Mean over (2r+1)^2 pixels around the centre of quadrant 0..3 (colour channels only).
std::array<double, 3> quadrantMean(const Img& img, int quadrant, int radius = 2);

/// Number of colour channels the quadrant pattern uses for a given source channel count.
int patternChannels(int srcChannels);

} // namespace pipe_test
