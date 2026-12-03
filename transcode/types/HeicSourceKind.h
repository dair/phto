#pragma once

#include <cstdint>

namespace transcode {

/// Which image item of a HEIC file is decoded.
enum class HeicSourceKind : uint8_t {
  Primary,
  Thumbnail,
};

} // namespace transcode
