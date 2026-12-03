#include "NefDecoder.h"

#include <libraw/libraw.h>

#include <algorithm>
#include <fstream>
#include <limits>
#include <memory>
#include <span>
#include <string>

#include "CodecException.h"
#include "Geometry.h"
#include "JpegCodec.h"
#include "MemoryEstimate.h"
#include "types/ProbeResult.h"

namespace transcode {

namespace {

constexpr uint64_t MIB = uint64_t{1} << 20;

struct LibRawDeleter {
  void operator()(libraw_data_t* p) const noexcept {
    libraw_close(p);
  }
};

struct MemImageDeleter {
  void operator()(libraw_processed_image_t* p) const noexcept {
    libraw_dcraw_clear_mem(p);
  }
};

using LibRawPtr = std::unique_ptr<libraw_data_t, LibRawDeleter>;
using MemImagePtr = std::unique_ptr<libraw_processed_image_t, MemImageDeleter>;

/// Reached from LibRaw's progress callback; the check must not throw.
struct ProgressHook {
  const Resampler::CancelCheck* cancel;
};

int onProgress(void* data, LibRaw_progress /*stage*/, int /*iteration*/, int /*expected*/) {
  const auto* hook = static_cast<const ProgressHook*>(data);
  return (*hook->cancel && (*hook->cancel)()) ? 1 : 0;
}

enum class Stage {
  Open,
  Process,
};

CodecErrorCode codeOf(int err, Stage stage) noexcept {
  switch (err) {
    case LIBRAW_IO_ERROR:
      return stage == Stage::Open ? CodecErrorCode::OpenFailed : CodecErrorCode::Corrupt;
    case LIBRAW_FILE_UNSUPPORTED:
    case LIBRAW_UNSUPPORTED_THUMBNAIL:
    case LIBRAW_NOT_IMPLEMENTED:
      return CodecErrorCode::Unsupported;
    case LIBRAW_UNSUFFICIENT_MEMORY:
      return CodecErrorCode::OutOfMemory;
    case LIBRAW_TOO_BIG:
    case LIBRAW_MEMPOOL_OVERFLOW:
      return CodecErrorCode::TooLarge;
    default:
      return CodecErrorCode::Corrupt;
  }
}

void check(int err, Stage stage, const char* what) {
  if (err != LIBRAW_SUCCESS) {
    throw CodecException(codeOf(err, stage), std::string(what) + ": " + libraw_strerror(err));
  }
}

/// Opens `path` with the processing parameters this module always uses.
LibRawPtr openRaw(const std::filesystem::path& path, const DecodeLimits& limits, ProgressHook* hook) {
  LibRawPtr raw{libraw_init(0)};
  if (!raw) {
    throw CodecException(CodecErrorCode::OutOfMemory, "cannot allocate a LibRaw processor");
  }
  libraw_output_params_t& out = raw->params;
  out.use_camera_wb = 1;
  out.output_color = 1; // sRGB
  out.output_bps = 8;
  out.gamm[0] = 1.0 / 2.4;
  out.gamm[1] = 12.92;
  out.user_flip = -1; // the file's flip, applied by LibRaw
  if (limits.maxMemoryBytes != 0) {
    const uint64_t mb =
      std::clamp<uint64_t>((limits.maxMemoryBytes + MIB - 1) / MIB, 1, std::numeric_limits<unsigned>::max());
    raw->rawparams.max_raw_memory_mb = static_cast<unsigned>(mb);
  }
  // LibRaw can misreport a missing path (e.g. "image too big") from uninitialised state: decide open failures here.
  std::error_code statError;
  if (!std::filesystem::is_regular_file(path, statError)) {
    throw CodecException(CodecErrorCode::OpenFailed, "cannot open " + path.string());
  }
  const int openErr = libraw_open_file(raw.get(), path.c_str());
  if (openErr == LIBRAW_IO_ERROR && std::ifstream(path, std::ios::binary)) { // readable, but too short to be a NEF
    throw CodecException(CodecErrorCode::Corrupt, "NEF open: file is too short");
  }
  check(openErr, Stage::Open, "NEF open");
  if (hook != nullptr) { // after open: a cancel then surfaces from an expensive stage, never as a failed open
    libraw_set_progress_handler(raw.get(), onProgress, hook);
  }
  return raw;
}

Extent normalized(Extent e) noexcept {
  return {std::max(e.width, e.height), std::min(e.width, e.height)};
}

bool cancelled(const Resampler::CancelCheck& cancel) {
  return cancel && cancel();
}

DecodeResult cancelledResult(NefSourceKind kind) {
  DecodeResult result;
  result.path = kind == NefSourceKind::Preview
                  ? DecodePath::NefPreview
                  : (kind == NefSourceKind::HalfSize ? DecodePath::NefHalfSize : DecodePath::NefFull);
  result.status = ResampleStatus::Cancelled;
  return result;
}

uint32_t scaled(uint32_t dim, unsigned num) noexcept {
  return static_cast<uint32_t>((uint64_t{dim} * num + 7) / 8);
}

DecodeResult decodePreview(
  libraw_data_t& raw,
  NefSelection selection,
  const DecodeLimits& limits,
  const Resampler::CancelCheck& cancel,
  const SinkFactory& sinkFactory
) {
  const auto& list = raw.thumbs_list;
  if (selection.index >= static_cast<uint32_t>(std::clamp(list.thumbcount, 0, LIBRAW_THUMBNAIL_MAXCOUNT)) ||
      list.thumblist[selection.index].tformat != LIBRAW_INTERNAL_THUMBNAIL_JPEG) {
    throw CodecException(CodecErrorCode::InvalidArgument, "NEF preview index does not name a JPEG preview");
  }
  if (selection.scaleNum < 1 || selection.scaleNum > 8) {
    throw CodecException(CodecErrorCode::InvalidArgument, "NEF preview scale must be 1..8 (over 8)");
  }
  const Orientation orientation = orientationFromFlip(raw.sizes.flip);
  if (cancelled(cancel)) {
    return cancelledResult(NefSourceKind::Preview);
  }
  const int err = libraw_unpack_thumb_ex(&raw, static_cast<int>(selection.index));
  if (err == LIBRAW_CANCELLED_BY_CALLBACK) {
    return cancelledResult(NefSourceKind::Preview);
  }
  check(err, Stage::Process, "NEF preview unpack");
  const libraw_thumbnail_t& thumb = raw.thumbnail;
  if (thumb.tformat != LIBRAW_THUMBNAIL_JPEG || thumb.thumb == nullptr || thumb.tlength == 0) {
    throw CodecException(CodecErrorCode::Corrupt, "NEF preview is not a JPEG");
  }
  const std::span<const uint8_t> bytes{reinterpret_cast<const uint8_t*>(thumb.thumb), thumb.tlength};
  const ProbeResult header = probeJpeg(bytes);
  if (limits.maxPixels != 0 && uint64_t{header.width} * header.height > limits.maxPixels) {
    throw CodecException(CodecErrorCode::TooLarge, "NEF preview exceeds the pixel limit");
  }
  const Extent size{scaled(header.width, selection.scaleNum), scaled(header.height, selection.scaleNum)};
  Resampler& sink = sinkFactory(size, header.format);
  DecodeResult result = decodeJpeg(bytes, selection.scaleNum, sink);
  result.path = DecodePath::NefPreview;
  result.orientation = orientation; // the preview JPEG itself is stored unrotated; the pipeline rotates after resizing
  return result;
}

DecodeResult decodeRaw(
  libraw_data_t& raw, NefSourceKind kind, const Resampler::CancelCheck& cancel, const SinkFactory& sinkFactory
) {
  if (cancelled(cancel)) {
    return cancelledResult(kind);
  }
  int err = libraw_unpack(&raw);
  if (err == LIBRAW_SUCCESS && cancelled(cancel)) {
    return cancelledResult(kind);
  }
  if (err == LIBRAW_SUCCESS) {
    err = libraw_dcraw_process(&raw);
  }
  if (err == LIBRAW_CANCELLED_BY_CALLBACK) {
    return cancelledResult(kind);
  }
  check(err, Stage::Process, kind == NefSourceKind::Full ? "NEF demosaic" : "NEF half-size decode");
  int memErr = LIBRAW_SUCCESS;
  const MemImagePtr image{libraw_dcraw_make_mem_image(&raw, &memErr)};
  if (!image) {
    if (memErr == LIBRAW_CANCELLED_BY_CALLBACK) {
      return cancelledResult(kind);
    }
    check(memErr != LIBRAW_SUCCESS ? memErr : LIBRAW_UNSPECIFIED_ERROR, Stage::Process, "NEF output image");
  }
  libraw_recycle(&raw); // frees the raw and sensor buffers before the rows are resampled; `image` is separate
  const size_t colors = image->colors;
  if (image->type != LIBRAW_IMAGE_BITMAP || image->bits != 8 || (colors != 1 && colors != 3) || image->width == 0 ||
      image->height == 0 || image->data_size < size_t{image->width} * image->height * colors) {
    throw CodecException(CodecErrorCode::Unsupported, "unexpected LibRaw output image layout");
  }
  const Extent size{image->width, image->height};
  const PixelFormat format = colors == 1 ? PixelFormat::Gray : PixelFormat::Rgb;
  DecodeResult result;
  result.path = kind == NefSourceKind::HalfSize ? DecodePath::NefHalfSize : DecodePath::NefFull;
  result.size = size;
  result.orientation = Orientation::Normal; // user_flip = -1: LibRaw applied the file's flip
  Resampler& sink = sinkFactory(size, format);
  if (sink.srcWidth() != size.width || sink.srcHeight() != size.height || sink.format() != format) {
    throw CodecException(CodecErrorCode::InvalidArgument, "Resampler does not match the decoded NEF size or layout");
  }
  const size_t stride = size_t{size.width} * colors;
  for (uint32_t y = 0; y < size.height && result.status == ResampleStatus::Ok; ++y) {
    result.status = sink.pushRow(image->data + y * stride);
  }
  return result;
}

} // namespace

Orientation orientationFromFlip(int flip) noexcept {
  switch (flip) {
    case 3:
      return Orientation::Rotate180;
    case 5:
      return Orientation::Rotate270Cw;
    case 6:
      return Orientation::Rotate90Cw;
    default:
      return Orientation::Normal;
  }
}

NefProbe probeNef(const std::filesystem::path& path) {
  const LibRawPtr raw = openRaw(path, {}, nullptr);
  check(libraw_adjust_sizes_info_only(raw.get()), Stage::Process, "NEF sizes");
  NefProbe probe;
  probe.rawSize = {raw->sizes.iwidth, raw->sizes.iheight};
  probe.orientation = orientationFromFlip(raw->sizes.flip);
  const auto& list = raw->thumbs_list;
  const int count = std::clamp(list.thumbcount, 0, LIBRAW_THUMBNAIL_MAXCOUNT);
  for (int i = 0; i < count; ++i) {
    const libraw_thumbnail_item_t& t = list.thumblist[i];
    probe.previews.push_back({
      static_cast<uint32_t>(i),
      t.tformat == LIBRAW_INTERNAL_THUMBNAIL_JPEG ? NefPreviewFormat::Jpeg : NefPreviewFormat::Bitmap,
      {t.twidth, t.theight},
      t.tlength,
    });
  }
  return probe;
}

NefSelection selectNefSource(const NefProbe& probe, Preset preset, uint32_t targetLongEdge) noexcept {
  const Extent raw = normalized(probe.rawSize);
  const NefProbe::Preview* best = nullptr;
  for (const NefProbe::Preview& p : probe.previews) {
    const Extent n = normalized(p.size);
    if (p.format != NefPreviewFormat::Jpeg || !aspectWithinOnePercent(n, raw)) {
      continue;
    }
    const bool big = preset == Preset::Full ? uint64_t{n.width} * 10 >= uint64_t{raw.width} * 9 &&
                                                uint64_t{n.height} * 10 >= uint64_t{raw.height} * 9
                                            : n.width >= targetLongEdge;
    if (big && (best == nullptr || n.width < normalized(best->size).width)) {
      best = &p;
    }
  }
  if (best != nullptr) {
    const Extent target = targetSize(best->size.width, best->size.height, targetLongEdge);
    return {NefSourceKind::Preview, best->index, chooseJpegScale(best->size, target).num};
  }
  if (preset != Preset::Full && raw.width / 2 >= targetLongEdge) {
    return {NefSourceKind::HalfSize, 0, 8};
  }
  return {NefSourceKind::Full, 0, 8};
}

size_t estimateNefMemory(const NefProbe& probe, NefSelection selection, Extent target) {
  const size_t pixels = satMul(probe.rawSize.width, probe.rawSize.height);
  switch (selection.kind) {
    case NefSourceKind::Preview: {
      if (selection.index >= probe.previews.size() ||
          probe.previews[selection.index].format != NefPreviewFormat::Jpeg) {
        return std::numeric_limits<size_t>::max();
      }
      const NefProbe::Preview& p = probe.previews[selection.index];
      ProbeResult jpeg; // camera previews are baseline 4:2:0 RGB
      jpeg.width = p.size.width;
      jpeg.height = p.size.height;
      return satAdd(p.bytes, estimateJpegMemory(jpeg, target));
    }
    case NefSourceKind::HalfSize: {
      // 2 B per raw pixel + 8 B per quarter-size pixel + 3 B per quarter-size output pixel
      const Extent half{(probe.rawSize.width + 1) / 2, (probe.rawSize.height + 1) / 2};
      size_t total =
        satAdd(CODEC_OVERHEAD_BYTES, satAdd(satMul(pixels, 2), satMul(satMul(half.width, half.height), 11)));
      total = satAdd(total, resamplerBytes(half, target, PixelFormat::Rgb));
      return satAdd(total, finishBytes(target, PixelFormat::Rgb));
    }
    case NefSourceKind::Full:
      break;
  }
  // raw 2 + image 8 + output 3 B per pixel; plan 0023 step 5 measured 13.3 B per raw pixel on a 6 MP D40, 14 adds ~5 %
  size_t total = satAdd(CODEC_OVERHEAD_BYTES, satMul(pixels, 14));
  total = satAdd(total, resamplerBytes(probe.rawSize, target, PixelFormat::Rgb));
  return satAdd(total, finishBytes(target, PixelFormat::Rgb));
}

DecodeResult decodeNef(
  const std::filesystem::path& path,
  NefSelection selection,
  const DecodeLimits& limits,
  const Resampler::CancelCheck& cancel,
  const SinkFactory& sinkFactory
) {
  if (cancelled(cancel)) {
    return cancelledResult(selection.kind);
  }
  ProgressHook hook{&cancel};
  const LibRawPtr raw = openRaw(path, limits, &hook);
  // The pixel cap is a SOURCE cap, applied the same way on every path before any unpack or unpack_thumb_ex. It reads
  // the visible size while half_size is still 0, so the value cannot depend on the selection.
  if (limits.maxPixels != 0 && uint64_t{raw->sizes.width} * raw->sizes.height > limits.maxPixels) {
    throw CodecException(CodecErrorCode::TooLarge, "NEF raw image exceeds the pixel limit");
  }
  raw->params.half_size = selection.kind == NefSourceKind::HalfSize ? 1 : 0; // read by LibRaw at unpack/process
  if (selection.kind == NefSourceKind::Preview) {
    return decodePreview(*raw, selection, limits, cancel, sinkFactory);
  }
  return decodeRaw(*raw, selection.kind, cancel, sinkFactory);
}

} // namespace transcode
