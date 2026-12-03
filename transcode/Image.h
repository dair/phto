#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "types/PixelFormat.h"

namespace transcode {

/// Owned 8-bit interleaved pixel buffer (gray, RGB or RGBA), zero-initialised, rows tightly packed.
/// The constructor throws PixelException for zero dimensions, an invalid format, size_t overflow of
/// width x height x channels, or allocation failure. Copyable and movable.
class Image {
public:
  Image() = default;
  Image(uint32_t width, uint32_t height, PixelFormat format);

  /// Validates like the constructor without allocating; returns width x height x channels.
  static size_t checkedBytes(uint32_t width, uint32_t height, PixelFormat format);

  uint32_t width() const noexcept {
    return m_width;
  }

  uint32_t height() const noexcept {
    return m_height;
  }

  PixelFormat format() const noexcept {
    return m_format;
  }

  size_t channels() const noexcept {
    return channelCount(m_format);
  }

  /// Bytes between the starts of consecutive rows (== width * channels).
  size_t stride() const noexcept {
    return m_stride;
  }

  size_t sizeBytes() const noexcept {
    return m_data.size();
  }

  bool empty() const noexcept {
    return m_data.empty();
  }

  uint8_t* data() noexcept {
    return m_data.data();
  }

  const uint8_t* data() const noexcept {
    return m_data.data();
  }

  /// Start of row `y` (precondition: y < height()).
  uint8_t* row(uint32_t y) noexcept {
    return m_data.data() + y * m_stride;
  }

  const uint8_t* row(uint32_t y) const noexcept {
    return m_data.data() + y * m_stride;
  }

private:
  uint32_t m_width{0};
  uint32_t m_height{0};
  PixelFormat m_format{PixelFormat::Rgb};
  size_t m_stride{0};
  std::vector<uint8_t> m_data;
};

} // namespace transcode
