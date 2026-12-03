#include "PipelineSupport.h"

#include <transcode/Pipeline.h>

#include <filesystem>

#include "HeicNefInternal.h"

namespace pipe_test {

namespace {

using hn_test::detail::guarded;
using hn_test::detail::TempFile;

transcode::SourceFormat toLib(Src s) {
  switch (s) {
    case Src::Jpeg:
      return transcode::SourceFormat::Jpeg;
    case Src::Png:
      return transcode::SourceFormat::Png;
    case Src::Heic:
      return transcode::SourceFormat::Heic;
    case Src::Nef:
      return transcode::SourceFormat::Nef;
  }
  return transcode::SourceFormat::Unknown;
}

transcode::Preset toLib(Pst p) {
  return p == Pst::Thumb ? transcode::Preset::Thumb
                         : (p == Pst::Preview ? transcode::Preset::Preview : transcode::Preset::Full);
}

transcode::OutputFormat toLib(Fmt f) {
  return f == Fmt::Jpeg ? transcode::OutputFormat::Jpeg : transcode::OutputFormat::Png;
}

transcode::PipelineLimits toLib(const Limits& l) {
  transcode::PipelineLimits out;
  out.maxSourcePixels = l.maxSourcePixels;
  out.maxMemoryBytes = static_cast<std::size_t>(l.maxMemoryBytes);
  return out;
}

Path fromLib(transcode::DecodePath p) {
  switch (p) {
    case transcode::DecodePath::JpegScaled:
      return Path::JpegScaled;
    case transcode::DecodePath::Png:
      return Path::Png;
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
  }
  return Path::Unknown;
}

Path fromLib(transcode::NefSourceKind k) {
  switch (k) {
    case transcode::NefSourceKind::Preview:
      return Path::NefPreview;
    case transcode::NefSourceKind::HalfSize:
      return Path::NefHalfSize;
    case transcode::NefSourceKind::Full:
      return Path::NefFull;
  }
  return Path::Unknown;
}

// Plans; on success fills `out` (plannedPath) and `plan`.
bool planInto(
  RunOut& out,
  transcode::RenditionPlan& plan,
  const std::string& path,
  Src src,
  Pst preset,
  Fmt fmt,
  const Limits& limits
) {
  out.planFailure =
    guarded([&] { plan = transcode::planRendition(path, toLib(src), toLib(preset), toLib(fmt), toLib(limits)); });
  if (out.planFailure.failed) {
    return false;
  }
  out.plannedPath = fromLib(plan.decodePath);
  return true;
}

void runInto(RunOut& out, const transcode::RenditionPlan& plan, const transcode::Resampler::CancelCheck& cancel) {
  out.runFailure = guarded([&] {
    transcode::RenditionResult r = transcode::runRendition(plan, cancel);
    out.cancelled = r.status == transcode::RenditionStatus::Cancelled;
    out.bytes = std::move(r.bytes);
    out.format = r.format == transcode::OutputFormat::Jpeg ? Fmt::Jpeg : Fmt::Png;
    out.w = r.width;
    out.h = r.height;
    out.path = fromLib(r.decodePath);
    out.iccDropped = r.iccDropped;
    out.wideGamutUntagged = r.wideGamutUntagged;
    out.fellBack = r.fellBack;
  });
}

} // namespace

const char* fmtName(Fmt f) {
  return f == Fmt::Jpeg ? "jpeg" : "png";
}

const char* pstName(Pst p) {
  return p == Pst::Thumb ? "thumb" : (p == Pst::Preview ? "preview" : "full");
}

const char* srcName(Src s) {
  switch (s) {
    case Src::Jpeg:
      return "jpeg";
    case Src::Png:
      return "png";
    case Src::Heic:
      return "heic";
    case Src::Nef:
      return "nef";
  }
  return "?";
}

const char* pathName(Path p) {
  switch (p) {
    case Path::Unknown:
      return "Unknown";
    case Path::JpegScaled:
      return "JpegScaled";
    case Path::Png:
      return "Png";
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
  }
  return "?";
}

long presetEdge(Pst p) {
  return p == Pst::Thumb ? 512 : (p == Pst::Preview ? 2048 : 0);
}

Limits libraryDefaultLimits() {
  const transcode::PipelineLimits d;
  Limits l;
  l.maxSourcePixels = d.maxSourcePixels;
  l.maxMemoryBytes = d.maxMemoryBytes;
  return l;
}

PlanOut plan(const std::string& path, Src src, Pst preset, Fmt fmt, const Limits& limits) {
  PlanOut out;
  transcode::RenditionPlan p;
  RunOut scratch;
  if (!planInto(scratch, p, path, src, preset, fmt, limits)) {
    out.failure = scratch.planFailure;
    return out;
  }
  out.estimate = p.estimateBytes;
  out.path = fromLib(p.decodePath);
  out.sourceW = p.sourceSize.width;
  out.sourceH = p.sourceSize.height;
  out.sourcePixels = p.sourcePixels;
  return out;
}

RunOut render(const std::string& path, Src src, Pst preset, Fmt fmt, const Limits& limits, long cancelAtPoll) {
  RunOut out;
  transcode::RenditionPlan p;
  if (!planInto(out, p, path, src, preset, fmt, limits)) {
    return out;
  }
  long polls = 0;
  const transcode::Resampler::CancelCheck cancel = [&polls, cancelAtPoll] {
    ++polls;
    return cancelAtPoll > 0 && polls >= cancelAtPoll;
  };
  runInto(out, p, cancel);
  out.polls = polls;
  return out;
}

RunOut renderBytes(const Bytes& file, Src src, Pst preset, Fmt fmt, const Limits& limits, long cancelAtPoll) {
  const TempFile f(file);
  return render(f.path().string(), src, preset, fmt, limits, cancelAtPoll);
}

RunOut renderCancelledImmediately(const std::string& path, Src src, Pst preset, Fmt fmt) {
  return render(path, src, preset, fmt, {}, 1);
}

RunOut renderRemovingSourceAfterPlan(const std::string& path, Src src, Pst preset, Fmt fmt) {
  RunOut out;
  transcode::RenditionPlan p;
  if (!planInto(out, p, path, src, preset, fmt, {})) {
    return out;
  }
  std::filesystem::remove(path);
  runInto(out, p, {});
  return out;
}

Failure planNonImage(int kind, const std::string& path) {
  static const transcode::SourceFormat KINDS[] = {
    transcode::SourceFormat::Mov,
    transcode::SourceFormat::Mp4,
    transcode::SourceFormat::Aae,
    transcode::SourceFormat::Unknown
  };
  return guarded([&] {
    (void)transcode::planRendition(path, KINDS[kind], transcode::Preset::Thumb, transcode::OutputFormat::Jpeg);
  });
}

RunOut renderNefForced(const std::string& path, Pst preset, Fmt fmt, bool half) {
  RunOut out;
  transcode::RenditionPlan p;
  out.planFailure = guarded([&] {
    p = transcode::planRendition(
      path,
      transcode::SourceFormat::Nef,
      toLib(preset),
      toLib(fmt),
      {},
      half ? transcode::NefSourceKind::HalfSize : transcode::NefSourceKind::Full
    );
  });
  if (out.planFailure.failed) {
    return out;
  }
  out.plannedPath = fromLib(p.decodePath);
  runInto(out, p, {});
  return out;
}

std::uint64_t decodeMemoryLimitOf(std::uint64_t estimate, const Limits& limits) {
  return transcode::decodeMemoryLimit(static_cast<std::size_t>(estimate), toLib(limits));
}

std::uint32_t presetLongEdgeOf(Pst preset, std::uint32_t decodedW, std::uint32_t decodedH) {
  return transcode::presetLongEdge(toLib(preset), {decodedW, decodedH});
}

Path heicFallbackPath() {
  return fromLib(
    transcode::heicFallbackSelection().kind == transcode::HeicSourceKind::Thumbnail
      ? transcode::DecodePath::HeicThumbnail
      : transcode::DecodePath::HeicPrimary
  );
}

Path nefFallbackPath(long rawW, long rawH, Pst preset, std::uint32_t targetLongEdge) {
  transcode::NefProbe probe;
  probe.rawSize = {static_cast<std::uint32_t>(rawW), static_cast<std::uint32_t>(rawH)};
  return fromLib(transcode::nefFallbackSelection(probe, toLib(preset), targetLongEdge).kind);
}

} // namespace pipe_test
