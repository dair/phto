#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "TranscodeStatus.h"

namespace transcode {

/// Result of TranscodeService::get. For Hit and Generated exactly one of `path` (a regular file in the derivative
/// cache) or `bytes` (publishing failed; the encoded derivative is served from memory) is set.
struct TranscodeResult {
  TranscodeStatus status{TranscodeStatus::Failed};
  std::filesystem::path path;                        ///< Hit/Generated: the cache file
  std::shared_ptr<const std::vector<uint8_t>> bytes; ///< Generated, publish failed: the encoded derivative
  std::string message;                               ///< Failed/TooLarge/InvalidArgument: diagnostic (also for logs)

  bool ok() const noexcept {
    return status == TranscodeStatus::Hit || status == TranscodeStatus::Generated;
  }
};

} // namespace transcode
