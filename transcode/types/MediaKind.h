#pragma once

namespace transcode {

/// Coarse class of a stored item; only images can be rendered in v1.
enum class MediaKind {
  Unknown, ///< Unrecognized extension (negotiation answers 415)
  Image,
  Video,
  Sidecar,
};

} // namespace transcode
