#pragma once

// Driver for the "one source through every preset and both output formats" tests (plan 0027 TC-U05).

#include <array>
#include <string>
#include <utility>

#include "PipelineFixtures.h"

namespace pipe_test {

struct Source {
  std::string name;
  Src kind = Src::Jpeg;
  std::string path;
  long w = 0; ///< decoded (upright) size of the source image
  long h = 0;
  int channels = 3; ///< layout the decoder delivers: 1 gray, 3 RGB, 4 RGBA
  bool grayPattern = false;
  Bytes icc;                      ///< profile that must pass through byte-equal
  Path pathThumb = Path::Unknown; ///< expected DecodePath for the thumb preset (Unknown: not checked)
  Path pathOther = Path::Unknown; ///< ... for preview and full
  /// Size of the image the decoder produces per preset (Thumb, Preview, Full); {0, 0} means (w, h). The output size is
  /// targetSize(decoded, edge) (decision 2).
  std::array<std::pair<long, long>, 3> decoded{};
  /// Real photographs: when non-empty the output is compared with this upright reference on a coarse grid instead of
  /// the quadrant pattern.
  Img reference;
  double gridTol = 12;
  bool skipFullPng = false; ///< skip the (slow) full-size PNG encode of very large sources
};

/// Runs thumb/preview/full x jpeg/png and checks size, format, encoding, metadata, ICC, pixels, flags and path.
void runAllCombos(const Source& s);

} // namespace pipe_test
