#pragma once

#include <string_view>

#include "types/OutputFormat.h"
#include "types/SourceFormat.h"

namespace transcode {

/// Content-Type of a derivative: "image/jpeg" | "image/png".
std::string_view mimeType(OutputFormat f) noexcept;

/// Content-Type of a stored original, identical to `contentType()` in server/ItemRoutes.cpp:
/// image/jpeg, image/png, image/heic, image/x-nikon-nef, video/quicktime, video/mp4, application/xml,
/// application/octet-stream (Unknown).
std::string_view mimeType(SourceFormat f) noexcept;

/// Cache file extension without dot: "jpg" | "png".
std::string_view fileExtension(OutputFormat f) noexcept;

} // namespace transcode
