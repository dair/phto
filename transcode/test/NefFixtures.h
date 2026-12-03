#pragma once

// Independent NEF references for the step 4 tests (plan 0027 §3 independence rule). LibRaw is called directly: the
// embedded previews are cut out of the file by the offsets LibRaw lists, and the reference render uses the settings the
// spec lists (§4.1) without going through any <transcode/...> header.

#include <cstdint>
#include <string>
#include <vector>

#include "PixelSupport.h"

namespace nef_test {

using Bytes = std::vector<std::uint8_t>;
using pixel_test::Img;

/// One entry of LibRaw's thumbs_list, with the JPEG bytes cut from the file when it is a JPEG.
struct PreviewRef {
  bool jpeg = false; ///< LibRaw reports a JPEG-format thumbnail (not PPM/bitmap/other).
  int w = 0;
  int h = 0;
  Bytes bytes; ///< Empty unless jpeg.
};

struct RawRef {
  int w = 0; ///< LibRaw output size (sizes.width/height), before flip.
  int h = 0;
  int flip = 0;
  std::vector<PreviewRef> previews;
};

/// Reads the NEF header with LibRaw. Throws std::runtime_error when LibRaw cannot open it.
RawRef inspectNef(const std::string& path);

/// Full or half-size LibRaw render: camera WB, sRGB output, 8 bit, sRGB gamma, user_flip = -1 (file orientation
/// applied). Returned size is post-flip.
Img referenceRender(const std::string& path, bool halfSize);

/// The committed Nikon D40 fixture (validations/nef/test/fixtures/valid.nef).
std::string committedNefPath();

/// The committed iPhone HEIC fixture (validations/heic/test/fixtures/valid.heic).
std::string committedHeicPath();

} // namespace nef_test
