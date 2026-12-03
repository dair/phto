#pragma once

// Independent checks of a rendition's output bytes (libjpeg/libpng/marker walkers only; plan 0023 §3, §4.3, §4.4).

#include <string>

#include "PipelineFixtures.h"

namespace pipe_test {

/// What a rendition must look like.
struct Want {
  Fmt fmt = Fmt::Jpeg;
  Pst preset = Pst::Thumb;
  long w = 0;
  long h = 0;
  int srcChannels = 3; ///< layout of the decoded source: 1 gray, 3 RGB, 4 RGBA
  int orientation = 1; ///< pattern orientation to undo (quadrant pattern sources); 0 skips the pixel check
  bool grayPattern = false;
  int slack =
    0;          ///< allowed deviation of the SHORT side (DCT-scaled JPEG / NEF previews are resized from a scaled size)
  int tol = 16; ///< per-channel tolerance at quadrant centres
  Bytes icc;    ///< ICC profile that must come out byte-equal (empty: none)
};

/// Failure text for assertion messages.
std::string describe(const RunOut& r);

/// Asserts a successful run (no failure, not cancelled) and that format, size, encoding parameters (quality, mode,
/// subsampling, PNG layout), metadata (only JFIF/ICC resp. IHDR/IDAT/IEND/iCCP), ICC bytes and, unless
/// want.orientation == 0, the upright quadrant pattern are as `want`.
void checkRendition(const std::string& what, const RunOut& r, const Want& want);

/// Marker/chunk part only (no pixel decode).
void checkContainer(const std::string& what, const Bytes& bytes, const Want& want);

/// Quadrant centres of `img` (output of a pattern source with `orientation`) match the upright pattern.
void checkUpright(const std::string& what, const Img& img, int orientation, bool grayPattern, int tol);

/// Largest absolute difference between the per-cell channel means of the two images on an n x n grid (colour channels
/// only). Independent of the sizes, so a downscaled rendition can be compared with a full-size reference.
double gridDiff(const Img& a, const Img& b, int n);

/// JPEG marker codes found in `bytes` (empty when not a well-formed stream).
std::vector<int> markerCodes(const Bytes& jpeg);

/// PNG chunk names found in `bytes`.
std::vector<std::string> chunkNames(const Bytes& png);

/// JPEG quality used by a preset (decision 4): 80 / 85 / 90.
int presetQuality(Pst p);

} // namespace pipe_test
