#pragma once

#include <optional>
#include <string_view>

#include "types/FormatParam.h"
#include "types/OutputFormat.h"
#include "types/Preset.h"

namespace transcode {

/// Exact, case-sensitive parse of the `size` parameter: "thumb" | "preview" | "full". Anything else is nullopt.
std::optional<Preset> parsePreset(std::string_view s) noexcept;

/// Exact, case-sensitive parse of the `format` parameter: "auto" | "jpeg" | "png" | "original".
std::optional<FormatParam> parseFormatParam(std::string_view s) noexcept;

/// Canonical request/cache spelling ("thumb", "preview", "full").
std::string_view toString(Preset p) noexcept;

/// Canonical request spelling ("jpeg", "png").
std::string_view toString(OutputFormat f) noexcept;

} // namespace transcode
