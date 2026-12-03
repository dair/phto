#pragma once

namespace transcode {

/// Outcome of runRendition. Errors are CodecException, never a status.
enum class RenditionStatus {
  Ok,
  Cancelled, ///< the CancelCheck fired; the result carries no bytes
};

} // namespace transcode
