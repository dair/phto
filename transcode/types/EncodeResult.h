#pragma once

#include <cstdint>
#include <vector>

namespace transcode {

/// Encoded bytes of an in-memory encode.
struct EncodeResult {
  std::vector<uint8_t> bytes;
  bool iccDropped{false}; ///< an ICC profile was supplied but rejected; the output has none
};

} // namespace transcode
