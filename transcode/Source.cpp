#include "Source.h"

#include <array>
#include <cstddef>

namespace transcode {

namespace {

constexpr size_t MAX_EXT = 8;

char lower(char c) noexcept {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

} // namespace

SourceFormat sourceFormatFromExtension(std::string_view ext) noexcept {
  if (!ext.empty() && ext.front() == '.') {
    ext.remove_prefix(1);
  }
  if (ext.empty() || ext.size() > MAX_EXT) {
    return SourceFormat::Unknown;
  }
  std::array<char, MAX_EXT> buf{};
  for (size_t i = 0; i < ext.size(); ++i) {
    buf[i] = lower(ext[i]);
  }
  const std::string_view e{buf.data(), ext.size()};
  if (e == "jpg" || e == "jpeg") {
    return SourceFormat::Jpeg;
  }
  if (e == "png") {
    return SourceFormat::Png;
  }
  if (e == "heic" || e == "heif") {
    return SourceFormat::Heic;
  }
  if (e == "nef") {
    return SourceFormat::Nef;
  }
  if (e == "mov") {
    return SourceFormat::Mov;
  }
  if (e == "mp4") {
    return SourceFormat::Mp4;
  }
  if (e == "aae") {
    return SourceFormat::Aae;
  }
  return SourceFormat::Unknown;
}

MediaKind mediaKindOf(SourceFormat f) noexcept {
  switch (f) {
    case SourceFormat::Jpeg:
    case SourceFormat::Png:
    case SourceFormat::Heic:
    case SourceFormat::Nef:
      return MediaKind::Image;
    case SourceFormat::Mov:
    case SourceFormat::Mp4:
      return MediaKind::Video;
    case SourceFormat::Aae:
      return MediaKind::Sidecar;
    case SourceFormat::Unknown:
      break;
  }
  return MediaKind::Unknown;
}

} // namespace transcode
