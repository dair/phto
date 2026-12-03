#include "Support.h"

#include <transcode/Accept.h>
#include <transcode/Negotiation.h>
#include <transcode/Parse.h>
#include <transcode/Source.h>

namespace transcode_test {

namespace {

transcode::SourceFormat toSource(Src s) {
  switch (s) {
    case Src::Jpeg:
      return transcode::SourceFormat::Jpeg;
    case Src::Png:
      return transcode::SourceFormat::Png;
    case Src::Heic:
    case Src::Heif:
      return transcode::SourceFormat::Heic;
    case Src::Nef:
      return transcode::SourceFormat::Nef;
    case Src::Mov:
      return transcode::SourceFormat::Mov;
    case Src::Mp4:
      return transcode::SourceFormat::Mp4;
    case Src::Aae:
      return transcode::SourceFormat::Aae;
    case Src::Unknown:
      break;
  }
  return transcode::SourceFormat::Unknown;
}

transcode::Preset toPreset(Size s) {
  switch (s) {
    case Size::Thumb:
      return transcode::Preset::Thumb;
    case Size::Preview:
      return transcode::Preset::Preview;
    case Size::Full:
      break;
  }
  return transcode::Preset::Full;
}

transcode::FormatParam toFormatParam(Fmt f) {
  switch (f) {
    case Fmt::Auto:
      return transcode::FormatParam::Auto;
    case Fmt::Jpeg:
      return transcode::FormatParam::Jpeg;
    case Fmt::Png:
      return transcode::FormatParam::Png;
    case Fmt::Original:
      break;
  }
  return transcode::FormatParam::Original;
}

Size fromPreset(transcode::Preset p) {
  switch (p) {
    case transcode::Preset::Thumb:
      return Size::Thumb;
    case transcode::Preset::Preview:
      return Size::Preview;
    case transcode::Preset::Full:
      break;
  }
  return Size::Full;
}

Fmt fromFormatParam(transcode::FormatParam f) {
  switch (f) {
    case transcode::FormatParam::Auto:
      return Fmt::Auto;
    case transcode::FormatParam::Jpeg:
      return Fmt::Jpeg;
    case transcode::FormatParam::Png:
      return Fmt::Png;
    case transcode::FormatParam::Original:
      break;
  }
  return Fmt::Original;
}

Outcome convert(const transcode::Negotiation& n) {
  Outcome o;
  o.vary = n.varyAccept;
  const transcode::Rendition& r = n.rendition;
  if (r.isOriginal()) {
    o.kind = Kind::Original;
  } else if (r.isDerivative()) {
    o.kind = Kind::Derivative;
    o.size = fromPreset(r.preset);
    o.fmt = r.format == transcode::OutputFormat::Png ? Fmt::Png : Fmt::Jpeg;
  } else {
    o.kind = Kind::Error;
    o.status = r.httpStatus();
  }
  return o;
}

std::optional<std::string_view> view(const std::optional<std::string>& s) {
  if (!s) {
    return std::nullopt;
  }
  return std::string_view{*s};
}

} // namespace

Outcome run(Src src, Size size, Fmt fmt, const Accept& accept) {
  transcode::Accept parsed = accept ? transcode::Accept::parse(*accept) : transcode::Accept{};
  return convert(transcode::negotiate(toSource(src), toPreset(size), toFormatParam(fmt), parsed));
}

Outcome runRaw(
  Src src,
  const std::optional<std::string>& size,
  const std::optional<std::string>& format,
  const std::optional<std::string>& accept
) {
  return convert(transcode::negotiateRequest(toSource(src), view(size), view(format), view(accept)));
}

Outcome expectOriginal() {
  Outcome o;
  o.kind = Kind::Original;
  return o;
}

Outcome expectDerivative(Size size, Fmt fmt) {
  Outcome o;
  o.kind = Kind::Derivative;
  o.size = size;
  o.fmt = fmt;
  return o;
}

Outcome expectError(int status) {
  Outcome o;
  o.kind = Kind::Error;
  o.status = status;
  return o;
}

bool sameResult(const Outcome& a, const Outcome& b) {
  if (a.kind != b.kind) {
    return false;
  }
  switch (a.kind) {
    case Kind::Original:
      return true;
    case Kind::Derivative:
      return a.size == b.size && a.fmt == b.fmt;
    case Kind::Error:
      return a.status == b.status;
  }
  return false;
}

std::string describe(const Outcome& o) {
  switch (o.kind) {
    case Kind::Original:
      return o.vary ? "Original (Vary)" : "Original";
    case Kind::Derivative:
      return std::string("Derivative{") + name(o.size) + "," + name(o.fmt) + (o.vary ? "} (Vary)" : "}");
    case Kind::Error:
      return "Error " + std::to_string(o.status);
  }
  return "?";
}

bool isSaneImageAutoOutcome(const Outcome& o) {
  switch (o.kind) {
    case Kind::Original:
      return true;
    case Kind::Derivative:
      return o.fmt == Fmt::Jpeg || o.fmt == Fmt::Png;
    case Kind::Error:
      return o.status == 406;
  }
  return false;
}

std::optional<Size> parseSize(std::string_view value) {
  auto p = transcode::parsePreset(value);
  if (!p) {
    return std::nullopt;
  }
  return fromPreset(*p);
}

std::optional<Fmt> parseFormat(std::string_view value) {
  auto f = transcode::parseFormatParam(value);
  if (!f) {
    return std::nullopt;
  }
  return fromFormatParam(*f);
}

std::optional<Src> sourceFromExtension(std::string_view ext) {
  switch (transcode::sourceFormatFromExtension(ext)) {
    case transcode::SourceFormat::Jpeg:
      return Src::Jpeg;
    case transcode::SourceFormat::Png:
      return Src::Png;
    case transcode::SourceFormat::Heic:
      return Src::Heic;
    case transcode::SourceFormat::Nef:
      return Src::Nef;
    case transcode::SourceFormat::Mov:
      return Src::Mov;
    case transcode::SourceFormat::Mp4:
      return Src::Mp4;
    case transcode::SourceFormat::Aae:
      return Src::Aae;
    case transcode::SourceFormat::Unknown:
      break;
  }
  return std::nullopt;
}

const char* name(Src s) {
  switch (s) {
    case Src::Jpeg:
      return "jpeg";
    case Src::Png:
      return "png";
    case Src::Heic:
      return "heic";
    case Src::Heif:
      return "heif";
    case Src::Nef:
      return "nef";
    case Src::Mov:
      return "mov";
    case Src::Mp4:
      return "mp4";
    case Src::Aae:
      return "aae";
    case Src::Unknown:
      break;
  }
  return "unknown";
}

const char* name(Size s) {
  switch (s) {
    case Size::Thumb:
      return "thumb";
    case Size::Preview:
      return "preview";
    case Size::Full:
      break;
  }
  return "full";
}

const char* name(Fmt f) {
  switch (f) {
    case Fmt::Auto:
      return "auto";
    case Fmt::Jpeg:
      return "jpeg";
    case Fmt::Png:
      return "png";
    case Fmt::Original:
      break;
  }
  return "original";
}

} // namespace transcode_test
