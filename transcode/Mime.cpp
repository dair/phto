#include "Mime.h"

namespace transcode {

std::string_view mimeType(OutputFormat f) noexcept {
  return f == OutputFormat::Png ? "image/png" : "image/jpeg";
}

std::string_view mimeType(SourceFormat f) noexcept {
  switch (f) {
    case SourceFormat::Jpeg:
      return "image/jpeg";
    case SourceFormat::Png:
      return "image/png";
    case SourceFormat::Heic:
      return "image/heic";
    case SourceFormat::Nef:
      return "image/x-nikon-nef";
    case SourceFormat::Mov:
      return "video/quicktime";
    case SourceFormat::Mp4:
      return "video/mp4";
    case SourceFormat::Aae:
      return "application/xml";
    case SourceFormat::Unknown:
      break;
  }
  return "application/octet-stream";
}

std::string_view fileExtension(OutputFormat f) noexcept {
  return f == OutputFormat::Png ? "png" : "jpg";
}

} // namespace transcode
