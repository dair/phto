#include "Image.h"

#include <limits>
#include <new>
#include <stdexcept>

#include "PixelException.h"

namespace transcode {

namespace {} // namespace

size_t Image::checkedBytes(uint32_t w, uint32_t h, PixelFormat f) {
  if (!isValid(f)) {
    throw PixelException(PixelErrorCode::InvalidFormat, "invalid pixel format");
  }
  if (w == 0 || h == 0) {
    throw PixelException(PixelErrorCode::InvalidDimensions, "zero image dimension");
  }
  constexpr size_t MAX = std::numeric_limits<size_t>::max();
  const size_t stride = channelCount(f);
  if (w > MAX / stride || w * stride > MAX / h) {
    throw PixelException(PixelErrorCode::InvalidDimensions, "image size overflows size_t");
  }
  return w * stride * h;
}

namespace {

std::vector<uint8_t> allocate(size_t bytes) {
  try {
    return std::vector<uint8_t>(bytes);
  } catch (const std::bad_alloc&) {
    throw PixelException(PixelErrorCode::AllocationFailed, "cannot allocate pixel buffer");
  } catch (const std::length_error&) {
    throw PixelException(PixelErrorCode::AllocationFailed, "pixel buffer too large");
  }
}

} // namespace

Image::Image(uint32_t width, uint32_t height, PixelFormat format)
  : m_width(width),
    m_height(height),
    m_format(format),
    m_stride(0),
    m_data(allocate(Image::checkedBytes(width, height, format))) {
  m_stride = size_t{width} * channelCount(format);
}

} // namespace transcode
