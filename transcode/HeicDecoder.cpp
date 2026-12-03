#include "HeicDecoder.h"

#include <libheif/heif.h>

#include <algorithm>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "CodecException.h"
#include "Geometry.h"
#include "MemoryEstimate.h"

namespace transcode {

namespace {

struct ContextDeleter {
  void operator()(heif_context* c) const noexcept {
    heif_context_free(c);
  }
};

struct HandleDeleter {
  void operator()(heif_image_handle* h) const noexcept {
    heif_image_handle_release(h);
  }
};

struct ImageDeleter {
  void operator()(heif_image* i) const noexcept {
    heif_image_release(i);
  }
};

struct OptionsDeleter {
  void operator()(heif_decoding_options* o) const noexcept {
    heif_decoding_options_free(o);
  }
};

struct NclxDeleter {
  void operator()(heif_color_profile_nclx* n) const noexcept {
    heif_nclx_color_profile_free(n);
  }
};

using ContextPtr = std::unique_ptr<heif_context, ContextDeleter>;
using HandlePtr = std::unique_ptr<heif_image_handle, HandleDeleter>;
using ImagePtr = std::unique_ptr<heif_image, ImageDeleter>;
using OptionsPtr = std::unique_ptr<heif_decoding_options, OptionsDeleter>;
using NclxPtr = std::unique_ptr<heif_color_profile_nclx, NclxDeleter>;

/// Primaries that mean "wider than sRGB": BT.2020/2100, DCI-P3 and Display P3.
bool isWideGamut(heif_color_primaries p) noexcept {
  return p == heif_color_primaries_ITU_R_BT_2020_2_and_2100_0 || p == heif_color_primaries_SMPTE_RP_431_2 ||
         p == heif_color_primaries_SMPTE_EG_432_1;
}

CodecErrorCode codeOf(const heif_error& err) noexcept {
  if (err.subcode == heif_suberror_Security_limit_exceeded) {
    return CodecErrorCode::TooLarge;
  }
  switch (err.code) {
    case heif_error_Input_does_not_exist:
      return CodecErrorCode::OpenFailed;
    case heif_error_Memory_allocation_error:
      return CodecErrorCode::OutOfMemory;
    case heif_error_Unsupported_filetype:
    case heif_error_Unsupported_feature:
    case heif_error_Plugin_loading_error:
      return CodecErrorCode::Unsupported;
    case heif_error_Usage_error:
      return CodecErrorCode::InvalidArgument;
    default:
      return CodecErrorCode::Corrupt;
  }
}

void check(const heif_error& err, const char* what) {
  if (err.code != heif_error_Ok) {
    throw CodecException(
      codeOf(err), std::string(what) + ": " + (err.message != nullptr ? err.message : "libheif error")
    );
  }
}

/// Lowers `cur` to `want` (0 = unset in either).
void tighten(uint64_t& cur, uint64_t want) noexcept {
  if (want != 0 && (cur == 0 || want < cur)) {
    cur = want;
  }
}

ContextPtr openContext(const std::filesystem::path& path, const DecodeLimits& limits) {
  ContextPtr ctx{heif_context_alloc()};
  if (!ctx) {
    throw CodecException(CodecErrorCode::OutOfMemory, "cannot allocate a libheif context");
  }
  heif_context_set_max_decoding_threads(ctx.get(), 1);
  heif_security_limits sec = *heif_context_get_security_limits(ctx.get());
  tighten(sec.max_image_size_pixels, limits.maxPixels);
  tighten(sec.max_total_memory, limits.maxMemoryBytes);
  // libheif 1.21 does not enforce max_total_memory for a plain decode; the block limit refuses the plane allocation.
  tighten(sec.max_memory_block_size, limits.maxMemoryBytes);
  check(heif_context_set_security_limits(ctx.get(), &sec), "libheif security limits");
  // libheif's fopen succeeds on a directory and only the read fails (reported as bad input): say what is wrong.
  std::error_code statError;
  if (!std::filesystem::is_regular_file(path, statError)) {
    throw CodecException(CodecErrorCode::OpenFailed, "cannot open " + path.string());
  }
  check(heif_context_read_from_file(ctx.get(), path.c_str(), nullptr), "HEIC open");
  return ctx;
}

HandlePtr primaryHandle(heif_context* ctx) {
  heif_image_handle* raw = nullptr;
  check(heif_context_get_primary_image_handle(ctx, &raw), "HEIC primary image");
  return HandlePtr{raw};
}

Extent sizeOf(const heif_image_handle* h) noexcept {
  return {
    static_cast<uint32_t>(std::max(heif_image_handle_get_width(h), 0)),
    static_cast<uint32_t>(std::max(heif_image_handle_get_height(h), 0))
  };
}

std::vector<heif_item_id> thumbnailIds(const heif_image_handle* primary) {
  const int count = heif_image_handle_get_number_of_thumbnails(primary);
  std::vector<heif_item_id> ids(static_cast<size_t>(std::max(count, 0)));
  if (!ids.empty()) {
    ids.resize(static_cast<size_t>(heif_image_handle_get_list_of_thumbnail_IDs(primary, ids.data(), count)));
  }
  return ids;
}

/// The profile data one item carries itself.
struct ColorInfo {
  std::vector<uint8_t> icc;
  bool hasNclx{false};
  bool wide{false}; ///< nclx primaries are P3 or BT.2020
};

ColorInfo readColor(const heif_image_handle* h) {
  ColorInfo info;
  const heif_color_profile_type type = heif_image_handle_get_color_profile_type(h);
  if (type == heif_color_profile_type_prof || type == heif_color_profile_type_rICC) {
    std::vector<uint8_t> icc(heif_image_handle_get_raw_color_profile_size(h));
    // A profile that cannot be read is dropped like an absent one: the pixels are still decodable.
    if (!icc.empty() && heif_image_handle_get_raw_color_profile(h, icc.data()).code == heif_error_Ok) {
      info.icc = std::move(icc);
    }
  }
  heif_color_profile_nclx* raw = nullptr;
  if (heif_image_handle_get_nclx_color_profile(h, &raw).code == heif_error_Ok) {
    const NclxPtr nclx{raw};
    if (nclx) {
      info.hasNclx = true;
      info.wide = isWideGamut(nclx->color_primaries);
    }
  }
  return info;
}

struct ResolvedColor {
  std::vector<uint8_t> icc;
  bool wideGamutUntagged{false};
};

/// `item`'s own profile; whatever it lacks comes from the primary (`primary` == `item` for the primary itself).
ResolvedColor resolveColor(ColorInfo item, const ColorInfo& primary) {
  ResolvedColor out;
  out.icc = item.icc.empty() ? primary.icc : std::move(item.icc);
  const ColorInfo& nclx = item.hasNclx ? item : primary;
  out.wideGamutUntagged = out.icc.empty() && nclx.hasNclx && nclx.wide;
  return out;
}

DecodeResult cancelledResult(HeicSourceKind kind) {
  DecodeResult result;
  result.path = kind == HeicSourceKind::Thumbnail ? DecodePath::HeicThumbnail : DecodePath::HeicPrimary;
  result.status = ResampleStatus::Cancelled;
  return result;
}

bool cancelled(const Resampler::CancelCheck& cancel) {
  return cancel && cancel();
}

} // namespace

HeicProbe probeHeic(const std::filesystem::path& path) {
  const ContextPtr ctx = openContext(path, {});
  const HandlePtr primary = primaryHandle(ctx.get());
  HeicProbe probe;
  probe.size = sizeOf(primary.get());
  probe.hasAlpha = heif_image_handle_has_alpha_channel(primary.get()) != 0;
  const ColorInfo color = readColor(primary.get());
  ResolvedColor resolved = resolveColor(color, color);
  probe.icc = std::move(resolved.icc);
  probe.wideGamutUntagged = resolved.wideGamutUntagged;
  const std::vector<heif_item_id> ids = thumbnailIds(primary.get());
  for (size_t i = 0; i < ids.size(); ++i) {
    heif_image_handle* raw = nullptr;
    const heif_error err = heif_image_handle_get_thumbnail(primary.get(), ids[i], &raw);
    const HandlePtr thumb{err.code == heif_error_Ok ? raw : nullptr};
    // An unreadable thumbnail keeps its slot (indices are positions) with size {0, 0}, which never qualifies.
    probe.thumbnails.push_back({static_cast<uint32_t>(i), thumb ? sizeOf(thumb.get()) : Extent{}});
  }
  return probe;
}

HeicSelection selectHeicSource(const HeicProbe& probe, uint32_t targetLongEdge) noexcept {
  const HeicProbe::Thumbnail* best = nullptr;
  for (const HeicProbe::Thumbnail& t : probe.thumbnails) {
    if (longEdge(t.size) < targetLongEdge || !aspectWithinOnePercent(t.size, probe.size)) {
      continue;
    }
    if (best == nullptr || longEdge(t.size) < longEdge(best->size)) {
      best = &t;
    }
  }
  return best != nullptr ? HeicSelection{HeicSourceKind::Thumbnail, best->index} : HeicSelection{};
}

Extent heicSourceSize(const HeicProbe& probe, HeicSelection selection) noexcept {
  if (selection.kind == HeicSourceKind::Primary) {
    return probe.size;
  }
  return selection.index < probe.thumbnails.size() ? probe.thumbnails[selection.index].size : Extent{};
}

size_t estimateHeicMemory(const HeicProbe& probe, HeicSelection selection, Extent target) {
  const Extent src = heicSourceSize(probe, selection);
  if (src.width == 0 || src.height == 0) {
    return std::numeric_limits<size_t>::max();
  }
  const PixelFormat format = probe.hasAlpha ? PixelFormat::Rgba : PixelFormat::Rgb;
  // libheif/libde265 planes + the interleaved output of the whole item. Calibrated in plan 0023 step 5: peak RSS growth
  // was 7.3-7.8 B per source pixel (12 MP and 48 MP x265, 12 MP tiled iPhone-style grid); 9 B (RGBA 11) adds ~15 %.
  size_t total = satAdd(CODEC_OVERHEAD_BYTES, satMul(satMul(src.width, src.height), probe.hasAlpha ? 11 : 9));
  total = satAdd(total, resamplerBytes(src, target, format));
  return satAdd(total, finishBytes(target, format));
}

DecodeResult decodeHeic(
  const std::filesystem::path& path,
  HeicSelection selection,
  const DecodeLimits& limits,
  const Resampler::CancelCheck& cancel,
  const SinkFactory& sinkFactory
) {
  if (cancelled(cancel)) {
    return cancelledResult(selection.kind);
  }
  const ContextPtr ctx = openContext(path, limits);
  const HandlePtr primary = primaryHandle(ctx.get());
  HandlePtr thumbnail;
  if (selection.kind == HeicSourceKind::Thumbnail) {
    const std::vector<heif_item_id> ids = thumbnailIds(primary.get());
    if (selection.index >= ids.size()) {
      throw CodecException(CodecErrorCode::InvalidArgument, "HEIC thumbnail index out of range");
    }
    heif_image_handle* raw = nullptr;
    check(heif_image_handle_get_thumbnail(primary.get(), ids[selection.index], &raw), "HEIC thumbnail");
    thumbnail.reset(raw);
  }
  const heif_image_handle* item = thumbnail ? thumbnail.get() : primary.get();
  const Extent handleSize = sizeOf(item);
  if (limits.maxPixels != 0 && uint64_t{handleSize.width} * handleSize.height > limits.maxPixels) {
    throw CodecException(CodecErrorCode::TooLarge, "HEIC image exceeds the pixel limit");
  }
  const bool alpha = heif_image_handle_has_alpha_channel(item) != 0;
  const PixelFormat format = alpha ? PixelFormat::Rgba : PixelFormat::Rgb;

  const OptionsPtr options{heif_decoding_options_alloc()};
  if (!options) {
    throw CodecException(CodecErrorCode::OutOfMemory, "cannot allocate libheif decoding options");
  }
  options->ignore_transformations = 0;
  options->convert_hdr_to_8bit = 1;
  // As the ingest validator: a damaged file must never yield a partial (then cached) image.
  options->strict_decoding = 1;
  // The libheif decode itself cannot be interrupted (plan 0023 §8.2), so this is the last cancel point before it.
  if (cancelled(cancel)) {
    return cancelledResult(selection.kind);
  }
  heif_image* rawImage = nullptr;
  check(
    heif_decode_image(
      item,
      &rawImage,
      heif_colorspace_RGB,
      alpha ? heif_chroma_interleaved_RGBA : heif_chroma_interleaved_RGB,
      options.get()
    ),
    "HEIC decode"
  );
  const ImagePtr image{rawImage};
  if (heif_image_get_decoding_warnings(image.get(), 0, nullptr, 0) > 0) {
    throw CodecException(CodecErrorCode::Corrupt, "HEIC decode reported warnings");
  }

  const Extent size{
    static_cast<uint32_t>(std::max(heif_image_get_width(image.get(), heif_channel_interleaved), 0)),
    static_cast<uint32_t>(std::max(heif_image_get_height(image.get(), heif_channel_interleaved), 0))
  };
  size_t stride = 0;
  const uint8_t* plane = heif_image_get_plane_readonly2(image.get(), heif_channel_interleaved, &stride);
  const size_t rowBytes = size_t{size.width} * channelCount(format);
  if (plane == nullptr || size.width == 0 || size.height == 0 || stride < rowBytes) {
    throw CodecException(CodecErrorCode::Corrupt, "HEIC decode returned no usable pixel plane");
  }
  if (heif_image_get_bits_per_pixel_range(image.get(), heif_channel_interleaved) != 8) {
    throw CodecException(CodecErrorCode::Unsupported, "HEIC decode did not produce 8-bit samples");
  }
  if (limits.maxPixels != 0 && uint64_t{size.width} * size.height > limits.maxPixels) {
    throw CodecException(CodecErrorCode::TooLarge, "decoded HEIC image exceeds the pixel limit");
  }

  DecodeResult result;
  result.path = thumbnail ? DecodePath::HeicThumbnail : DecodePath::HeicPrimary;
  result.size = size;
  result.orientation = Orientation::Normal; // libheif already applied irot/imir
  const ColorInfo primaryColor = readColor(primary.get());
  ResolvedColor color =
    thumbnail ? resolveColor(readColor(thumbnail.get()), primaryColor) : resolveColor(primaryColor, primaryColor);
  result.icc = std::move(color.icc);
  result.wideGamutUntagged = color.wideGamutUntagged;

  Resampler& sink = sinkFactory(size, format);
  if (sink.srcWidth() != size.width || sink.srcHeight() != size.height || sink.format() != format) {
    throw CodecException(CodecErrorCode::InvalidArgument, "Resampler does not match the decoded HEIC size or layout");
  }
  for (uint32_t y = 0; y < size.height && result.status == ResampleStatus::Ok; ++y) {
    result.status = sink.pushRow(plane + y * stride);
  }
  return result;
}

} // namespace transcode
