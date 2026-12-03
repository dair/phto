#pragma once

#include <stdexcept>
#include <string>

#include "types/PixelErrorCode.h"

namespace transcode {

/// Thrown by Image and Resampler construction for arguments that cannot describe a pixel buffer.
class PixelException: public std::runtime_error {
public:
  PixelException(PixelErrorCode code, const std::string& message);
  PixelErrorCode code() const noexcept;

private:
  PixelErrorCode m_code;
};

} // namespace transcode
