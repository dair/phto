#pragma once

namespace transcode {

/// Format of a stored item, derived from its stored file extension.
enum class SourceFormat {
  Unknown, ///< Extension not recognized
  Jpeg,
  Png,
  Heic, ///< HEIC and HEIF
  Nef,
  Mov,
  Mp4,
  Aae, ///< Apple adjustment sidecar
};

} // namespace transcode
