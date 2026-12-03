#include "Parse.h"

namespace transcode {

std::optional<Preset> parsePreset(std::string_view s) noexcept {
  if (s == "thumb") {
    return Preset::Thumb;
  }
  if (s == "preview") {
    return Preset::Preview;
  }
  if (s == "full") {
    return Preset::Full;
  }
  return std::nullopt;
}

std::optional<FormatParam> parseFormatParam(std::string_view s) noexcept {
  if (s == "auto") {
    return FormatParam::Auto;
  }
  if (s == "jpeg") {
    return FormatParam::Jpeg;
  }
  if (s == "png") {
    return FormatParam::Png;
  }
  if (s == "original") {
    return FormatParam::Original;
  }
  return std::nullopt;
}

std::string_view toString(Preset p) noexcept {
  switch (p) {
    case Preset::Thumb:
      return "thumb";
    case Preset::Preview:
      return "preview";
    case Preset::Full:
      return "full";
  }
  return {};
}

std::string_view toString(OutputFormat f) noexcept {
  switch (f) {
    case OutputFormat::Jpeg:
      return "jpeg";
    case OutputFormat::Png:
      return "png";
  }
  return {};
}

} // namespace transcode
