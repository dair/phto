#pragma once

#include <cstdint>

namespace transcode {

/// Which source decodeNef uses.
enum class NefSourceKind : uint8_t {
  Preview,  ///< embedded JPEG preview (DCT-scaled)
  HalfSize, ///< LibRaw half_size, no demosaic
  Full,     ///< LibRaw full demosaic
};

} // namespace transcode
