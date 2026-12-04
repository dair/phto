#pragma once

// Test-only generator of interlaced (Adam7) PNG fixtures and of damaged variants of them.
// Shared by the blob validator suite (validations/png/test) and the blob/stream equivalence
// suite (imager/test/PngAdam7Test.cpp) so that both exercise exactly the same inputs.
//
// Everything is generated in memory from libpng / zlib; no fixture files are committed.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace adam7 {

using Bytes = std::vector<uint8_t>;

/// Image shape. `colorType` is one of libpng's PNG_COLOR_TYPE_* values.
struct Spec {
  uint32_t width;
  uint32_t height;
  int colorType;
  int bitDepth;
  bool trns{false}; ///< palette images only: add a tRNS chunk

  std::string label() const;
};

/// What the validators must answer for a case.
enum class Expect {
  Valid,   ///< accepted, and libpng must not print any warning
  Invalid, ///< rejected as broken PNG data
  Either,  ///< outcome depends on libpng internals; blob and stream validators must still agree
};

struct Case {
  std::string label;
  Bytes png;
  Expect expect;
  bool interlaced; ///< IHDR interlace method is Adam7
};

/// Geometry of one Adam7 pass of a given image. Offsets are into the raw (decompressed,
/// filtered) scanline stream; every row there is one filter-type byte plus `rowBytes`.
struct PassGeometry {
  uint32_t width;   ///< pixels per row in this pass (0: pass is empty)
  uint32_t height;  ///< rows in this pass
  size_t rowBytes;  ///< bytes per row without the filter byte
  size_t rawOffset; ///< offset of this pass in the raw stream
  size_t rawSize;   ///< bytes this pass occupies in the raw stream (0 when empty)
};

std::array<PassGeometry, 7> geometry(const Spec& spec);

/// Whole image through the libpng writer (real encoder: adaptive filters, default deflate).
Bytes makeWithLibpng(const Spec& spec, bool interlaced, uint32_t seed);

/// Raw Adam7 scanline stream (filter type 0 on every row, pseudo-random pixels).
Bytes makeRaw(const Spec& spec, uint32_t seed);

/// Hand-assembled interlaced PNG around the given raw stream: signature, IHDR, [PLTE, tRNS],
/// one IDAT holding zlib(raw), IEND. Chunk CRCs are correct, whatever `raw` holds.
Bytes makeHandBuilt(const Spec& spec, const Bytes& raw);

/// Concatenated payload of all IDAT chunks (the zlib stream).
Bytes idatStream(const Bytes& png);

/// The same file with all IDAT chunks replaced by one IDAT holding `stream` (length and CRC
/// recomputed, other chunks untouched). Damage built this way is invisible to a CRC check.
Bytes withIdatStream(const Bytes& png, const Bytes& stream);

/// Valid interlaced PNGs: every colour type / bit depth plus odd sizes (1x1, 1xN, Nx1, 3x5 ...).
std::vector<Case> validCases();

/// Damaged interlaced PNGs with correct CRCs, damage placed in every pass (late passes 6 and 7
/// in particular), plus hand-built undamaged baselines.
std::vector<Case> corruptCases();

/// Non-interlaced controls: valid images and truncated ones.
std::vector<Case> controlCases();

} // namespace adam7
