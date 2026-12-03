#include <unistd.h>

#include <atomic>
#include <filesystem>
#include <fstream>

#include "HeicNefInternal.h"

namespace hn_test {

namespace detail {

namespace {

const char* codeName(transcode::CodecErrorCode c) {
  switch (c) {
    case transcode::CodecErrorCode::OpenFailed:
      return "OpenFailed";
    case transcode::CodecErrorCode::Corrupt:
      return "Corrupt";
    case transcode::CodecErrorCode::Unsupported:
      return "Unsupported";
    case transcode::CodecErrorCode::InvalidArgument:
      return "InvalidArgument";
    case transcode::CodecErrorCode::EncodeFailed:
      return "EncodeFailed";
    case transcode::CodecErrorCode::OutOfMemory:
      return "OutOfMemory";
    case transcode::CodecErrorCode::TooLarge:
      return "TooLarge";
  }
  return "?";
}

} // namespace

TempFile::TempFile(const Bytes& bytes) {
  static std::atomic<unsigned> counter{0};
  m_path = std::filesystem::temp_directory_path() /
           ("hn_test_" + std::to_string(::getpid()) + "_" + std::to_string(counter++) + ".bin");
  std::ofstream out(m_path, std::ios::binary);
  out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

TempFile::~TempFile() {
  std::error_code ec;
  std::filesystem::remove(m_path, ec);
}

const std::filesystem::path& TempFile::path() const {
  return m_path;
}

Failure guarded(const std::function<void()>& fn) {
  Failure f;
  try {
    fn();
  } catch (const transcode::CodecException& e) {
    f.failed = true;
    f.typed = true;
    f.code = codeName(e.code());
    f.what = e.what();
  } catch (const std::exception& e) {
    f.failed = true;
    f.what = std::string("untyped: ") + e.what();
  } catch (...) {
    f.failed = true;
    f.what = "untyped non-std exception";
  }
  return f;
}

transcode::Extent ext(Dim d) {
  return {static_cast<std::uint32_t>(d.w), static_cast<std::uint32_t>(d.h)};
}

Dim dim(transcode::Extent e) {
  return {e.width, e.height};
}

transcode::HeicSelection toLib(HeicSel s) {
  transcode::HeicSelection out;
  out.kind = s.thumbnail ? transcode::HeicSourceKind::Thumbnail : transcode::HeicSourceKind::Primary;
  out.index = s.thumbnail ? static_cast<std::uint32_t>(s.index) : 0;
  return out;
}

transcode::NefSelection toLib(NefSel s) {
  transcode::NefSelection out;
  out.kind = s.kind == NefKind::Preview    ? transcode::NefSourceKind::Preview
             : s.kind == NefKind::HalfSize ? transcode::NefSourceKind::HalfSize
                                           : transcode::NefSourceKind::Full;
  out.index = s.kind == NefKind::Preview ? static_cast<std::uint32_t>(s.index) : 0;
  out.scaleNum = static_cast<std::uint8_t>(s.scaleNum);
  return out;
}

Path toPath(transcode::DecodePath p) {
  switch (p) {
    case transcode::DecodePath::HeicThumbnail:
      return Path::HeicThumbnail;
    case transcode::DecodePath::HeicPrimary:
      return Path::HeicPrimary;
    case transcode::DecodePath::NefPreview:
      return Path::NefPreview;
    case transcode::DecodePath::NefHalfSize:
      return Path::NefHalfSize;
    case transcode::DecodePath::NefFull:
      return Path::NefFull;
    default:
      return Path::Unknown;
  }
}

} // namespace detail

namespace {

using detail::dim;
using detail::ext;
using detail::guarded;
using detail::TempFile;
using detail::toLib;

transcode::Preset toPreset(Preset p) {
  return p == Preset::Thumb     ? transcode::Preset::Thumb
         : p == Preset::Preview ? transcode::Preset::Preview
                                : transcode::Preset::Full;
}

transcode::HeicProbe toLib(const HeicProbeIn& in) {
  transcode::HeicProbe p;
  p.size = ext(in.primary);
  p.hasAlpha = in.alpha;
  std::uint32_t i = 0;
  for (const Dim& t : in.thumbs) {
    p.thumbnails.push_back({i++, ext(t)});
  }
  return p;
}

transcode::NefProbe toLib(const NefProbeIn& in) {
  transcode::NefProbe p;
  p.rawSize = ext(in.raw);
  p.orientation = static_cast<transcode::Orientation>(in.orientation);
  std::uint32_t i = 0;
  for (const NefPreviewIn& v : in.previews) {
    transcode::NefProbe::Preview pv;
    pv.index = i++;
    pv.format = v.jpeg ? transcode::NefPreviewFormat::Jpeg : transcode::NefPreviewFormat::Bitmap;
    pv.size = ext(v.size);
    pv.bytes = 100000;
    p.previews.push_back(pv);
  }
  return p;
}

HeicProbeIn fromLib(const transcode::HeicProbe& p) {
  HeicProbeIn out;
  out.primary = dim(p.size);
  out.alpha = p.hasAlpha;
  for (const auto& t : p.thumbnails) {
    out.thumbs.push_back(dim(t.size));
  }
  return out;
}

NefProbeIn fromLib(const transcode::NefProbe& p) {
  NefProbeIn out;
  out.raw = dim(p.rawSize);
  out.orientation = static_cast<int>(p.orientation);
  for (const auto& v : p.previews) {
    out.previews.push_back({v.format == transcode::NefPreviewFormat::Jpeg, dim(v.size)});
  }
  return out;
}

} // namespace

const char* pathName(Path p) {
  switch (p) {
    case Path::HeicThumbnail:
      return "HeicThumbnail";
    case Path::HeicPrimary:
      return "HeicPrimary";
    case Path::NefPreview:
      return "NefPreview";
    case Path::NefHalfSize:
      return "NefHalfSize";
    case Path::NefFull:
      return "NefFull";
    case Path::Unknown:
      break;
  }
  return "Unknown";
}

long presetEdge(Preset p) {
  return p == Preset::Thumb ? 512 : (p == Preset::Preview ? 2048 : 0);
}

HeicSel selectHeic(const HeicProbeIn& probe, long targetLongEdge) {
  const transcode::HeicSelection s =
    transcode::selectHeicSource(toLib(probe), static_cast<std::uint32_t>(targetLongEdge));
  return {s.kind == transcode::HeicSourceKind::Thumbnail, static_cast<int>(s.index)};
}

Dim heicSourceSize(const HeicProbeIn& probe, HeicSel sel) {
  return dim(transcode::heicSourceSize(toLib(probe), toLib(sel)));
}

std::size_t estimateHeic(const HeicProbeIn& probe, HeicSel sel, Dim target) {
  return transcode::estimateHeicMemory(toLib(probe), toLib(sel), ext(target));
}

HeicProbeOut probeHeicPath(const std::string& path) {
  HeicProbeOut out;
  out.failure = guarded([&] {
    const transcode::HeicProbe p = transcode::probeHeic(path);
    out.probe = fromLib(p);
    out.icc = p.icc;
    out.wideGamutUntagged = p.wideGamutUntagged;
  });
  return out;
}

HeicProbeOut probeHeic(const Bytes& file) {
  const TempFile f(file);
  return probeHeicPath(f.path().string());
}

NefSel selectNef(const NefProbeIn& probe, Preset preset, long targetLongEdge) {
  const transcode::NefSelection s =
    transcode::selectNefSource(toLib(probe), toPreset(preset), static_cast<std::uint32_t>(targetLongEdge));
  NefSel out;
  out.kind = s.kind == transcode::NefSourceKind::Preview    ? NefKind::Preview
             : s.kind == transcode::NefSourceKind::HalfSize ? NefKind::HalfSize
                                                            : NefKind::Full;
  out.index = static_cast<int>(s.index);
  out.scaleNum = s.scaleNum;
  return out;
}

int orientationFromFlip(int flip) {
  return static_cast<int>(transcode::orientationFromFlip(flip));
}

std::size_t estimateNef(const NefProbeIn& probe, NefSel sel, Dim target) {
  return transcode::estimateNefMemory(toLib(probe), toLib(sel), ext(target));
}

NefProbeOut probeNefPath(const std::string& path) {
  NefProbeOut out;
  out.failure = guarded([&] { out.probe = fromLib(transcode::probeNef(path)); });
  return out;
}

NefProbeOut probeNef(const Bytes& file) {
  const TempFile f(file);
  return probeNefPath(f.path().string());
}

} // namespace hn_test
