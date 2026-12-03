#pragma once

// HEIC fixture generator for the step 4 tests (plan 0027 §3 independence rule): builds HEIC files by calling libheif
// (x265 encoder plugin) directly. Nothing here includes a <transcode/...> header, and the production decoder is never
// used to build or check a fixture.

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "PixelSupport.h"

namespace heic_test {

using Bytes = std::vector<std::uint8_t>;

/// Colour description written as an nclx `colr` box (together with the ICC profile when `HeicSpec::icc` is set).
enum class Nclx {
  None,      ///< no nclx written by us (libheif may still add its default)
  Srgb,      ///< BT.709 primaries, sRGB transfer
  DisplayP3, ///< primaries 12
  Bt2020,    ///< primaries 9
};

struct HeicSpec {
  int w = 1200; ///< stored (pre-transform) size of the primary
  int h = 800;
  bool alpha = false; ///< RGBA: alpha is 255 in the top half and kAlphaBottom in the bottom half
  /// Stored (pre-transform) sizes of thumbnail items, in order. Each is the quadrant pattern at that size.
  std::vector<std::pair<int, int>> thumbs;
  int orientation = 1; ///< 1..8: irot/imir written by libheif for the primary AND every thumbnail
  Bytes icc;           ///< 'prof' colour profile on the primary; empty = none (may be combined with `nclx`)
  Bytes thumbIcc;      ///< 'prof' profile written on every thumbnail; empty = none (the thumbnail has no colr)
  Nclx nclx = Nclx::None;
  Bytes exif; ///< EXIF metadata block (`Exif` header-offset prefix is added by the builder); empty = none
};

constexpr int ALPHA_BOTTOM = 100;

/// Builds the file. Throws std::runtime_error with libheif's message on failure.
Bytes buildHeic(const HeicSpec& spec);

/// RGB of quadrant 0..3 (TL, TR, BL, BR) of the source pattern, before any transform.
void quadrantRgb(int quadrant, std::uint8_t out[3]);

/// Which source quadrant ends up at output position `pos` (0 TL, 1 TR, 2 BL, 3 BR) once EXIF orientation 1..8 has been
/// applied. Hand-written table, independent of every production code path.
int sourceQuadrantAt(int orientation, int pos);

/// Output size of a w x h source after EXIF orientation (5..8 swap).
std::pair<int, int> orientedSize(int w, int h, int orientation);

/// `Exif\0\0` + a little-endian TIFF block with only an orientation tag (what libheif's add_exif_metadata takes)
/// (libheif writes the TIFF header offset itself).
Bytes exifWithOrientation(int orientation);

/// Syntactically plausible ICC profile of `size` bytes (>= 176): header with 'acsp', a 1-tag table, distinct fill so
/// two profiles with different `seed` differ.
Bytes fakeIcc(std::size_t size, std::uint8_t seed);

/// What libheif itself reports for a file (independent oracle for the probe tests).
struct HeicRef {
  int w = 0; ///< primary size as libheif reports it (after transformations)
  int h = 0;
  bool alpha = false;
  std::vector<std::pair<int, int>> thumbs;
  Bytes icc;              ///< primary 'prof' bytes
  Bytes thumbIcc;         ///< first thumbnail's own 'prof' bytes (empty when none)
  int nclxPrimaries = -1; ///< primary nclx colour primaries code, -1 when no nclx
};

/// Reads `file` with libheif directly. Throws std::runtime_error when libheif rejects it.
HeicRef inspectHeic(const Bytes& file);

/// libheif's own decode (transformations applied, default options) of the primary (thumbIndex < 0) or a thumbnail,
/// as RGB (RGBA when the item has alpha).
pixel_test::Img referenceDecode(const Bytes& file, int thumbIndex);

} // namespace heic_test
