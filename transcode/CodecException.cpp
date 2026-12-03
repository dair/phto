#include "CodecException.h"

namespace transcode {

CodecException::CodecException(CodecErrorCode code, const std::string& message)
  : std::runtime_error(message),
    m_code(code) {}

CodecErrorCode CodecException::code() const noexcept {
  return m_code;
}

} // namespace transcode
