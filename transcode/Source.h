#pragma once

#include <string_view>

#include "types/MediaKind.h"
#include "types/SourceFormat.h"

namespace transcode {

/// Maps a stored extension to a SourceFormat. Case-insensitive; the leading dot is optional
/// (stored values look like ".jpg"). jpg/jpeg -> Jpeg, heic/heif -> Heic. Unrecognized -> Unknown.
SourceFormat sourceFormatFromExtension(std::string_view ext) noexcept;

/// image: Jpeg/Png/Heic/Nef; video: Mov/Mp4; sidecar: Aae; Unknown otherwise.
MediaKind mediaKindOf(SourceFormat f) noexcept;

} // namespace transcode
