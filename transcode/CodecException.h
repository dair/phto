#pragma once

#include <stdexcept>
#include <string>

#include "types/CodecErrorCode.h"

namespace transcode {

/// Thrown by the codecs (JPEG, PNG, HEIC, NEF); the library's own message is part of what().
class CodecException: public std::runtime_error {
public:
  CodecException(CodecErrorCode code, const std::string& message);
  CodecErrorCode code() const noexcept;

private:
  CodecErrorCode m_code;
};

} // namespace transcode
