#include "Negotiation.h"

#include "Parse.h"
#include "Source.h"

namespace transcode {

namespace {

OutputFormat toOutput(FormatParam f) noexcept {
  return f == FormatParam::Png ? OutputFormat::Png : OutputFormat::Jpeg;
}

bool sameFormat(SourceFormat s, FormatParam f) noexcept {
  return (s == SourceFormat::Jpeg && f == FormatParam::Jpeg) || (s == SourceFormat::Png && f == FormatParam::Png);
}

Rendition resolve(SourceFormat source, Preset size, FormatParam format, const Accept& accept) noexcept {
  const bool full = size == Preset::Full;
  if (format == FormatParam::Original && !full) {
    return Rendition::failure(ErrorKind::BadRequest); // parameter validation precedes the kind check
  }
  const auto kind = mediaKindOf(source);
  if (kind == MediaKind::Unknown) {
    return Rendition::failure(ErrorKind::UnsupportedFormat);
  }
  if (kind != MediaKind::Image) {
    if (full && (format == FormatParam::Auto || format == FormatParam::Original)) {
      return Rendition::original();
    }
    return Rendition::failure(ErrorKind::UnsupportedFormat);
  }
  switch (format) {
    case FormatParam::Original:
      return Rendition::original();
    case FormatParam::Jpeg:
    case FormatParam::Png:
      if (full && sameFormat(source, format)) {
        return Rendition::original();
      }
      return Rendition::derivative(size, toOutput(format));
    case FormatParam::Auto:
      break;
  }
  if (full && accept.acceptsOriginal(source)) {
    return Rendition::original();
  }
  const auto preferred = source == SourceFormat::Png ? OutputFormat::Png : OutputFormat::Jpeg;
  const auto other = preferred == OutputFormat::Png ? OutputFormat::Jpeg : OutputFormat::Png;
  for (const auto f : {preferred, other}) {
    if (accept.acceptsOutput(f)) {
      return Rendition::derivative(size, f);
    }
  }
  return Rendition::failure(ErrorKind::NotAcceptable);
}

} // namespace

Negotiation negotiate(SourceFormat source, Preset size, FormatParam format, const Accept& accept) noexcept {
  // Accept is consulted (and Vary applies) only for an image source with format=auto.
  const bool consulted = format == FormatParam::Auto && mediaKindOf(source) == MediaKind::Image;
  return {resolve(source, size, format, accept), consulted};
}

Negotiation negotiateRequest(
  SourceFormat source,
  std::optional<std::string_view> size,
  std::optional<std::string_view> format,
  std::optional<std::string_view> accept
) noexcept {
  if (!size && !format) {
    return {Rendition::original(), false}; // pre-0023 contract: no parameters means the stored bytes, Accept ignored
  }
  const auto preset = size ? parsePreset(*size) : std::optional{Preset::Full};
  const auto param = format ? parseFormatParam(*format) : std::optional{FormatParam::Auto};
  if (!preset || !param) {
    return {Rendition::failure(ErrorKind::BadRequest), false};
  }
  return negotiate(source, *preset, *param, accept ? Accept::parse(*accept) : Accept{});
}

} // namespace transcode
