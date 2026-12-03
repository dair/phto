#pragma once

namespace transcode {

/// Negotiation failures; the value is the HTTP status the server answers with.
enum class ErrorKind : int {
  BadRequest = 400,
  NotAcceptable = 406,
  UnsupportedFormat = 415,
};

} // namespace transcode
