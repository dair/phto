#include "Pipeline.h"

#include <algorithm>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <utility>

#include "CodecException.h"
#include "Geometry.h"
#include "HeicDecoder.h"
#include "Image.h"
#include "JpegCodec.h"
#include "MemoryEstimate.h"
#include "NefDecoder.h"
#include "Orient.h"
#include "PixelException.h"
#include "PngCodec.h"
#include "types/DecodeLimits.h"
#include "types/DecodeResult.h"
#include "types/EncodeResult.h"

namespace transcode {

namespace {

constexpr uint32_t THUMB_EDGE = 512;
constexpr uint32_t PREVIEW_EDGE = 2048;
/// libheif / LibRaw limits are the estimate plus this margin (see decodeMemoryLimit).
constexpr size_t LIMIT_MARGIN_BYTES = size_t{8} * 1024 * 1024;

Extent targetFor(Extent decoded, Preset preset) noexcept {
  return targetSize(decoded.width, decoded.height, presetLongEdge(preset, decoded));
}

RenditionResult cancelledResult(const RenditionPlan& plan) {
  RenditionResult r;
  r.status = RenditionStatus::Cancelled;
  r.format = plan.output;
  r.decodePath = plan.decodePath;
  return r;
}

bool fired(const Resampler::CancelCheck& cancel) {
  return cancel && cancel();
}

DecodeLimits decodeLimits(size_t estimateBytes, const PipelineLimits& limits) noexcept {
  return {limits.maxSourcePixels, decodeMemoryLimit(estimateBytes, limits)};
}

// ---- planning -------------------------------------------------------------------------------------------------

void planJpeg(RenditionPlan& plan) {
  plan.probe = probeJpeg(plan.path);
  plan.sourceSize = plan.probe.size();
}

void planPng(RenditionPlan& plan) {
  plan.probe = probePng(plan.path);
  plan.sourceSize = plan.probe.size();
}

void planHeic(RenditionPlan& plan) {
  plan.heic = probeHeic(plan.path);
  plan.sourceSize = plan.heic.size;
}

void planNef(RenditionPlan& plan) {
  plan.nef = probeNef(plan.path);
  plan.sourceSize = plan.nef.rawSize;
}

/// Selection, target and estimate once the pixel cap has passed.
void selectAndEstimate(RenditionPlan& plan, std::optional<NefSourceKind> forceNef) {
  const Extent full = targetFor(plan.sourceSize, plan.preset);
  switch (plan.source) {
    case SourceFormat::Jpeg:
      plan.target = full;
      plan.jpegScale = chooseJpegScale(plan.sourceSize, full);
      plan.decodePath = DecodePath::JpegScaled;
      plan.estimateBytes = estimateJpegMemory(plan.probe, full);
      break;
    case SourceFormat::Png:
      plan.target = full;
      plan.decodePath = DecodePath::Png;
      plan.estimateBytes = estimatePngMemory(plan.probe, full);
      break;
    case SourceFormat::Heic: {
      plan.heicSelection = selectHeicSource(plan.heic, longEdge(full));
      const Extent src = heicSourceSize(plan.heic, plan.heicSelection);
      plan.target = targetFor(src, plan.preset);
      plan.decodePath =
        plan.heicSelection.kind == HeicSourceKind::Thumbnail ? DecodePath::HeicThumbnail : DecodePath::HeicPrimary;
      plan.estimateBytes = estimateHeicMemory(plan.heic, plan.heicSelection, plan.target);
      break;
    }
    case SourceFormat::Nef: {
      plan.nefSelection = selectNefSource(plan.nef, plan.preset, longEdge(full));
      if (forceNef) {
        plan.nefSelection = {*forceNef, 0, 8};
      }
      plan.target = full;
      if (plan.nefSelection.kind == NefSourceKind::Preview && plan.nefSelection.index < plan.nef.previews.size()) {
        const Extent stored = plan.nef.previews[plan.nefSelection.index].size;
        if (stored.width != 0 && stored.height != 0) {
          plan.target = targetFor(stored, plan.preset);
        }
      }
      plan.decodePath = plan.nefSelection.kind == NefSourceKind::Preview    ? DecodePath::NefPreview
                        : plan.nefSelection.kind == NefSourceKind::HalfSize ? DecodePath::NefHalfSize
                                                                            : DecodePath::NefFull;
      plan.estimateBytes = estimateNefMemory(plan.nef, plan.nefSelection, plan.target);
      break;
    }
    default:
      break;
  }
}

// ---- running --------------------------------------------------------------------------------------------------

/// Completes a decode: finish the resampler, orient, encode. Cancelled when the decoder, the resampler or the check
/// before the encode reports it.
RenditionResult finishRendition(
  const RenditionPlan& plan, Resampler* sink, DecodeResult& dec, const Resampler::CancelCheck& cancel
) {
  if (dec.status == ResampleStatus::Cancelled || sink == nullptr) {
    return cancelledResult(plan);
  }
  if (dec.status != ResampleStatus::Ok) {
    throw CodecException(CodecErrorCode::Corrupt, "decoder delivered an unexpected number of rows");
  }
  const ResampleStatus fin = sink->finish();
  if (fin == ResampleStatus::Cancelled) {
    return cancelledResult(plan);
  }
  if (fin != ResampleStatus::Ok) {
    throw CodecException(CodecErrorCode::Corrupt, "decoder delivered too few rows");
  }
  const Image img = applyOrientation(sink->release(), dec.orientation);
  if (fired(cancel)) {
    return cancelledResult(plan);
  }
  EncodeResult enc =
    plan.output == OutputFormat::Jpeg ? encodeJpeg(img, plan.preset, dec.icc) : encodePng(img, dec.icc);
  RenditionResult r;
  r.bytes = std::move(enc.bytes);
  r.format = plan.output;
  r.width = img.width();
  r.height = img.height();
  r.decodePath = dec.path;
  r.iccDropped = enc.iccDropped;
  r.wideGamutUntagged = dec.wideGamutUntagged;
  return r;
}

/// Builds the sink for the real decoded size (the SinkFactory of the HEIC/NEF decoders).
struct SinkHolder {
  const RenditionPlan& plan;
  const Resampler::CancelCheck& cancel;
  std::unique_ptr<Resampler> sink;

  Resampler& make(Extent size, PixelFormat format) {
    const Extent t = targetFor(size, plan.preset);
    sink = std::make_unique<Resampler>(size.width, size.height, t.width, t.height, format, cancel);
    return *sink;
  }
};

RenditionResult runJpeg(const RenditionPlan& plan, const Resampler::CancelCheck& cancel) {
  const Extent scaled = plan.jpegScale.size;
  const Extent t = targetFor(scaled, plan.preset);
  Resampler sink{scaled.width, scaled.height, t.width, t.height, plan.probe.format, cancel};
  DecodeResult dec = decodeJpeg(plan.path, plan.jpegScale.num, sink);
  return finishRendition(plan, &sink, dec, cancel);
}

RenditionResult runPng(const RenditionPlan& plan, const Resampler::CancelCheck& cancel) {
  const Extent src = plan.sourceSize;
  const Extent t = targetFor(src, plan.preset);
  Resampler sink{src.width, src.height, t.width, t.height, plan.probe.format, cancel};
  DecodeResult dec = decodePng(plan.path, sink);
  return finishRendition(plan, &sink, dec, cancel);
}

RenditionResult attemptHeic(
  const RenditionPlan& plan, HeicSelection selection, const DecodeLimits& limits, const Resampler::CancelCheck& cancel
) {
  SinkHolder holder{plan, cancel, nullptr};
  DecodeResult dec =
    decodeHeic(plan.path, selection, limits, cancel, [&holder](Extent size, PixelFormat format) -> Resampler& {
      return holder.make(size, format);
    });
  return finishRendition(plan, holder.sink.get(), dec, cancel);
}

RenditionResult attemptNef(
  const RenditionPlan& plan, NefSelection selection, const DecodeLimits& limits, const Resampler::CancelCheck& cancel
) {
  SinkHolder holder{plan, cancel, nullptr};
  DecodeResult dec =
    decodeNef(plan.path, selection, limits, cancel, [&holder](Extent size, PixelFormat format) -> Resampler& {
      return holder.make(size, format);
    });
  return finishRendition(plan, holder.sink.get(), dec, cancel);
}

void checkBudget(size_t estimateBytes, const PipelineLimits& limits) {
  if (estimateBytes > limits.maxMemoryBytes) {
    throw CodecException(
      CodecErrorCode::TooLarge,
      "estimated memory " + std::to_string(estimateBytes) + " bytes exceeds the budget of " +
        std::to_string(limits.maxMemoryBytes)
    );
  }
}

RenditionResult runHeic(const RenditionPlan& plan, const Resampler::CancelCheck& cancel) {
  try {
    return attemptHeic(plan, plan.heicSelection, decodeLimits(plan.estimateBytes, plan.limits), cancel);
  } catch (const CodecException& e) {
    // A damaged embedded thumbnail in an otherwise valid file must not fail the request.
    if (e.code() != CodecErrorCode::Corrupt || plan.heicSelection.kind != HeicSourceKind::Thumbnail) {
      throw;
    }
  }
  const HeicSelection fallback = heicFallbackSelection();
  const Extent target = targetFor(heicSourceSize(plan.heic, fallback), plan.preset);
  const size_t estimate = estimateHeicMemory(plan.heic, fallback, target);
  checkBudget(estimate, plan.limits);
  RenditionResult r = attemptHeic(plan, fallback, decodeLimits(estimate, plan.limits), cancel);
  r.fellBack = true;
  return r;
}

RenditionResult runNef(const RenditionPlan& plan, const Resampler::CancelCheck& cancel) {
  try {
    return attemptNef(plan, plan.nefSelection, decodeLimits(plan.estimateBytes, plan.limits), cancel);
  } catch (const CodecException& e) {
    if (e.code() != CodecErrorCode::Corrupt || plan.nefSelection.kind != NefSourceKind::Preview) {
      throw;
    }
  }
  const Extent target = targetFor(plan.nef.rawSize, plan.preset);
  const NefSelection fallback = nefFallbackSelection(plan.nef, plan.preset, longEdge(target));
  const size_t estimate = estimateNefMemory(plan.nef, fallback, target);
  checkBudget(estimate, plan.limits);
  RenditionResult r = attemptNef(plan, fallback, decodeLimits(estimate, plan.limits), cancel);
  r.fellBack = true;
  return r;
}

} // namespace

uint32_t presetLongEdge(Preset preset, Extent decoded) noexcept {
  switch (preset) {
    case Preset::Thumb:
      return THUMB_EDGE;
    case Preset::Preview:
      return PREVIEW_EDGE;
    case Preset::Full:
      break;
  }
  return longEdge(decoded);
}

HeicSelection heicFallbackSelection() noexcept {
  return {HeicSourceKind::Primary, 0};
}

NefSelection nefFallbackSelection(const NefProbe& probe, Preset preset, uint32_t targetLongEdge) noexcept {
  NefProbe withoutPreviews;
  withoutPreviews.rawSize = probe.rawSize;
  withoutPreviews.orientation = probe.orientation;
  return selectNefSource(withoutPreviews, preset, targetLongEdge);
}

size_t decodeMemoryLimit(size_t estimateBytes, const PipelineLimits& limits) noexcept {
  const size_t padded = satAdd(satAdd(estimateBytes, estimateBytes / 4), LIMIT_MARGIN_BYTES);
  return std::min(padded, limits.maxMemoryBytes);
}

RenditionPlan planRendition(
  const std::filesystem::path& path,
  SourceFormat source,
  Preset preset,
  OutputFormat output,
  const PipelineLimits& limits,
  std::optional<NefSourceKind> forceNef
) {
  RenditionPlan plan;
  plan.path = path;
  plan.source = source;
  plan.preset = preset;
  plan.output = output;
  plan.limits = limits;
  switch (source) {
    case SourceFormat::Jpeg:
      planJpeg(plan);
      break;
    case SourceFormat::Png:
      planPng(plan);
      break;
    case SourceFormat::Heic:
      planHeic(plan);
      break;
    case SourceFormat::Nef:
      planNef(plan);
      break;
    default:
      throw CodecException(CodecErrorCode::InvalidArgument, "source format has no image decoder");
  }
  plan.sourcePixels = uint64_t{plan.sourceSize.width} * plan.sourceSize.height;
  if (plan.sourcePixels > limits.maxSourcePixels) {
    throw CodecException(
      CodecErrorCode::TooLarge,
      "source has " + std::to_string(plan.sourcePixels) + " pixels, the limit is " +
        std::to_string(limits.maxSourcePixels)
    );
  }
  selectAndEstimate(plan, forceNef);
  checkBudget(plan.estimateBytes, limits);
  return plan;
}

RenditionResult runRendition(const RenditionPlan& plan, const Resampler::CancelCheck& cancel) {
  if (fired(cancel)) {
    return cancelledResult(plan);
  }
  try {
    switch (plan.source) {
      case SourceFormat::Jpeg:
        return runJpeg(plan, cancel);
      case SourceFormat::Png:
        return runPng(plan, cancel);
      case SourceFormat::Heic:
        return runHeic(plan, cancel);
      case SourceFormat::Nef:
        return runNef(plan, cancel);
      default:
        break;
    }
  } catch (const PixelException& e) {
    throw CodecException(
      e.code() == PixelErrorCode::AllocationFailed ? CodecErrorCode::OutOfMemory : CodecErrorCode::InvalidArgument,
      e.what()
    );
  } catch (const std::bad_alloc&) {
    throw CodecException(CodecErrorCode::OutOfMemory, "out of memory");
  }
  throw CodecException(CodecErrorCode::InvalidArgument, "plan has no decodable source format");
}

} // namespace transcode
