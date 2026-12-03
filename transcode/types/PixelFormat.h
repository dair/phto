#pragma once

#include <cstddef>
#include <cstdint>

namespace transcode {

/// 8-bit interleaved pixel layouts. The value is the channel count.
enum class PixelFormat : uint8_t {
  Gray = 1,
  Rgb = 3,
  Rgba = 4,
};

constexpr size_t channelCount(PixelFormat f) noexcept {
  return static_cast<size_t>(f);
}

constexpr bool isValid(PixelFormat f) noexcept {
  return f == PixelFormat::Gray || f == PixelFormat::Rgb || f == PixelFormat::Rgba;
}

} // namespace transcode
