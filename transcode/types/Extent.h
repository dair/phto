#pragma once

#include <cstdint>

namespace transcode {

/// Pixel dimensions. {0, 0} means "invalid".
struct Extent {
  uint32_t width{0};
  uint32_t height{0};

  bool operator==(const Extent&) const noexcept = default;
};

} // namespace transcode
