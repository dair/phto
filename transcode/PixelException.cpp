#include "PixelException.h"

namespace transcode {

PixelException::PixelException(PixelErrorCode code, const std::string& message)
  : std::runtime_error(message),
    m_code(code) {}

PixelErrorCode PixelException::code() const noexcept {
  return m_code;
}

} // namespace transcode
