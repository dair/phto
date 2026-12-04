#pragma once

#include <optional>
#include <string_view>

#include "Accept.h"
#include "types/FormatParam.h"
#include "types/Preset.h"
#include "types/Rendition.h"
#include "types/SourceFormat.h"

namespace transcode {

/// Result of negotiation plus the caching hint the server must apply.
struct Negotiation {
  Rendition rendition;
  bool varyAccept{false}; ///< true iff Accept was consulted (image source + format=auto, incl. 406): `Vary: Accept`

  bool operator==(const Negotiation&) const noexcept = default;
};

/// Plan 0023 §5.2, on already-parsed request values. Pure and total. `accept` is consulted only for an image
/// source with format=auto. Rules, in order:
///  - format=original with size!=full -> 400 (for every source);
///  - Unknown source (unrecognized extension) -> 415;
///  - video/sidecar source: size=full with auto/original -> Original, else 415;
///  - format=jpeg|png -> Original if size=full and the source already has that format, else Derivative;
///  - format=original -> Original;
///  - format=auto -> Original if size=full and the stored type is acceptable; else Derivative in the preferred
///    format (png for PNG sources, jpeg otherwise), then the other one; else 406.
Negotiation negotiate(SourceFormat source, Preset size, FormatParam format, const Accept& accept) noexcept;

/// Same, from raw request strings. When BOTH `size` and `format` are absent the result is Original for every source
/// (Unknown included) and `accept` is not consulted (no Vary): the pre-0023 contract of a plain GET. Otherwise an
/// absent `size` = full, an absent `format` = auto, an absent `accept` = `*/*`.
/// Parameter values are exact lowercase tokens; an unknown or empty value is a BadRequest (checked first).
Negotiation negotiateRequest(
  SourceFormat source,
  std::optional<std::string_view> size,
  std::optional<std::string_view> format,
  std::optional<std::string_view> accept
) noexcept;

} // namespace transcode
