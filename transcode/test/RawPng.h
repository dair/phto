#pragma once

// Independent libpng helpers for the codec tests (plan 0027 §3): build PNG fixtures of every colour type, bit depth
// and interlace mode, compute the 8-bit pixels a decoder must produce (decision 3), and inspect PNG output.
// Nothing here includes a <transcode/...> header.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "PixelSupport.h"

namespace rawcodec {

using Bytes = std::vector<std::uint8_t>;
using pixel_test::Img;

/// PNG colour-type numbers (the on-disk values).
constexpr int PNG_GRAY = 0;
constexpr int PNG_RGB = 2;
constexpr int PNG_PALETTE = 3;
constexpr int PNG_GRAY_ALPHA = 4;
constexpr int PNG_RGBA = 6;

struct PngSpec {
  int w = 1;
  int h = 1;
  int colorType = PNG_RGB;
  int bitDepth = 8;
  bool adam7 = false;
  /// Row-major samples, `samplesPerPixel()` per pixel, each below 2^bitDepth. Palette: the index.
  std::vector<std::uint16_t> samples;
  std::vector<std::array<std::uint8_t, 3>> palette;
  std::vector<std::uint8_t> trnsAlpha; ///< Palette tRNS (may be shorter than the palette).
  bool colorKey = false;               ///< tRNS colour key (gray or RGB): sample values in the file's bit depth.
  std::array<std::uint16_t, 3> key{};  ///< Gray uses key[0]; RGB uses r, g, b.
  Bytes icc;                           ///< iCCP chunk when non-empty.
  Bytes exifTiff;                      ///< eXIf chunk (raw TIFF) when non-empty.
  bool extraChunks = false;            ///< Adds tEXt, zTXt, tIME and pHYs chunks.

  int samplesPerPixel() const;
};

/// Deterministic spec of the given type: varied samples including 0 and the maximum, a 2^depth-entry palette (at most
/// 256), tRNS for `withTrns` (palette: alphas 0, 128, 255, ... ; gray/RGB: the colour key is the first pixel, which
/// becomes transparent; other pixels differ).
PngSpec makePngSpec(int colorType, int bitDepth, int w, int h, bool adam7, bool withTrns);

Bytes writePng(const PngSpec& spec);

/// The 8-bit image a decoder following decision 3 yields: gray -> 1 channel (sub-8-bit expanded, 16-bit scaled with
/// libpng's rounding), gray+alpha / gray+tRNS / RGB+tRNS / RGBA -> 4, palette -> 3 (4 with tRNS), RGB -> 3.
Img expectedPng(const PngSpec& spec);

/// libpng's png_set_scale_16 rule for one sample.
std::uint8_t scale16(std::uint16_t v);

struct PngInfo {
  int width = 0;
  int height = 0;
  int colorType = -1;
  int bitDepth = 0;
  int interlace = 0;
  std::vector<std::string> chunks; ///< Chunk names in file order.
  Bytes icc;                       ///< iCCP profile as libpng reports it.
  bool hasIcc = false;
};

/// Chunk walk (names only) plus libpng's header/iCCP view. False for an unreadable file.
bool inspectPng(const Bytes& png, PngInfo& out);

/// Reads an 8-bit non-palette PNG as stored (1, 3 or 4 channels, no transforms). Throws std::runtime_error.
Img decodePngRaw(const Bytes& png);

/// Returns a copy with the IHDR width/height replaced and the IHDR CRC recomputed.
Bytes patchPngDims(Bytes png, std::uint32_t w, std::uint32_t h);

/// Returns a copy with an extra chunk (length, name, data, CRC) inserted right after IHDR (before any IDAT).
Bytes insertChunkAfterIhdr(Bytes png, const char name[5], const Bytes& data);
/// Returns a copy with an extra chunk (length, name, data, CRC) inserted right before IEND.
Bytes insertChunkBeforeIend(Bytes png, const char name[5], const Bytes& data);

/// A syntactically valid ICC profile that libpng accepts for RGB (`gray` = false) or GRAY images: `size` bytes, a
/// 128-byte header with D50 illuminant, a one-entry tag table ('desc' at offset 144) and non-trivial tag data. `size`
/// must be a multiple of 4 and at least 176 (libpng rejects shorter ones as "too short").
Bytes makeIccProfile(std::size_t size, bool gray = false);

} // namespace rawcodec
