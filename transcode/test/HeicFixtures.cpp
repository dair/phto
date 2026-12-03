#include "HeicFixtures.h"

#include <libheif/heif_cxx.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>

namespace heic_test {

namespace {

constexpr std::array<std::array<std::uint8_t, 3>, 4> QUAD_RGB = {
  {{200, 40, 40}, {40, 200, 40}, {40, 40, 200}, {220, 220, 60}}
};

heif::ColorProfile_nclx makeNclx(Nclx kind) {
  heif::ColorProfile_nclx p;
  p.set_color_primaries(
    kind == Nclx::Srgb        ? heif_color_primaries_ITU_R_BT_709_5
    : kind == Nclx::DisplayP3 ? heif_color_primaries_SMPTE_EG_432_1
                              : heif_color_primaries_ITU_R_BT_2020_2_and_2100_0
  );
  p.set_transfer_characteristics(
    kind == Nclx::Bt2020 ? heif_transfer_characteristic_ITU_R_BT_2020_2_10bit
                         : heif_transfer_characteristic_IEC_61966_2_1
  );
  p.set_matrix_coefficients(
    kind == Nclx::Bt2020 ? heif_matrix_coefficients_ITU_R_BT_2020_2_non_constant_luminance
                         : heif_matrix_coefficients_ITU_R_BT_601_6
  );
  p.set_full_range_flag(true);
  return p;
}

/// Quadrant pattern at w x h as an interleaved RGB(A) libheif image.
heif::Image patternImage(int w, int h, bool alpha, const HeicSpec& spec, const Bytes& icc) {
  heif::Image img;
  img.create(w, h, heif_colorspace_RGB, alpha ? heif_chroma_interleaved_RGBA : heif_chroma_interleaved_RGB);
  img.add_plane(heif_channel_interleaved, w, h, 8);
  int stride = 0;
  std::uint8_t* data = img.get_plane(heif_channel_interleaved, &stride);
  const int ch = alpha ? 4 : 3;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const int q = (y >= h / 2 ? 2 : 0) + (x >= w / 2 ? 1 : 0);
      std::uint8_t* px = data + static_cast<std::size_t>(y) * stride + static_cast<std::size_t>(x) * ch;
      px[0] = QUAD_RGB[static_cast<std::size_t>(q)][0];
      px[1] = QUAD_RGB[static_cast<std::size_t>(q)][1];
      px[2] = QUAD_RGB[static_cast<std::size_t>(q)][2];
      if (alpha) {
        px[3] = y >= h / 2 ? static_cast<std::uint8_t>(ALPHA_BOTTOM) : 255;
      }
    }
  }
  if (!icc.empty()) {
    img.set_raw_color_profile(heif_color_profile_type_prof, icc);
  }
  if (spec.nclx != Nclx::None) {
    img.set_nclx_color_profile(makeNclx(spec.nclx));
  }
  return img;
}

Bytes toBytes(const std::string& s) {
  return Bytes(s.begin(), s.end());
}

struct MemWriter: heif::Context::Writer {
  Bytes out;

  heif_error write(const void* data, size_t size) override {
    const auto* p = static_cast<const std::uint8_t*>(data);
    out.insert(out.end(), p, p + size);
    return {heif_error_Ok, heif_suberror_Unspecified, "ok"};
  }
};

} // namespace

void quadrantRgb(int quadrant, std::uint8_t out[3]) {
  std::memcpy(out, QUAD_RGB[static_cast<std::size_t>(quadrant)].data(), 3);
}

int sourceQuadrantAt(int orientation, int pos) {
  // Rows are output positions TL TR BL BR; values are source quadrants (0 TL, 1 TR, 2 BL, 3 BR).
  static constexpr int TABLE[9][4] = {
    {0, 0, 0, 0},
    {0, 1, 2, 3},
    {1, 0, 3, 2},
    {3, 2, 1, 0},
    {2, 3, 0, 1},
    {0, 2, 1, 3},
    {2, 0, 3, 1},
    {3, 1, 2, 0},
    {1, 3, 0, 2},
  };
  return TABLE[orientation][pos];
}

std::pair<int, int> orientedSize(int w, int h, int orientation) {
  return orientation >= 5 ? std::pair{h, w} : std::pair{w, h};
}

Bytes exifWithOrientation(int orientation) {
  Bytes b = toBytes(std::string("Exif\0\0", 6));
  const std::uint8_t tiff[] = {
    'I', 'I', 42, 0, 8, 0, 0, 0, 1, 0, 0x12, 0x01, 3, 0, 1, 0, 0, 0, static_cast<std::uint8_t>(orientation),
    0,   0,   0,  0, 0, 0, 0
  };
  b.insert(b.end(), std::begin(tiff), std::end(tiff));
  return b;
}

Bytes fakeIcc(std::size_t size, std::uint8_t seed) {
  Bytes p(std::max<std::size_t>(size, 176), seed);
  std::fill(p.begin(), p.begin() + 128, 0);
  const auto put32 = [&p](std::size_t off, std::uint32_t v) {
    p[off] = static_cast<std::uint8_t>(v >> 24);
    p[off + 1] = static_cast<std::uint8_t>(v >> 16);
    p[off + 2] = static_cast<std::uint8_t>(v >> 8);
    p[off + 3] = static_cast<std::uint8_t>(v);
  };
  put32(0, static_cast<std::uint32_t>(p.size()));
  std::memcpy(&p[12], "mntr", 4);
  std::memcpy(&p[16], "RGB ", 4);
  std::memcpy(&p[20], "XYZ ", 4);
  std::memcpy(&p[36], "acsp", 4);
  put32(128, 1); // tag count
  std::memcpy(&p[132], "desc", 4);
  put32(136, 144);
  put32(140, static_cast<std::uint32_t>(p.size() - 144));
  return p;
}

namespace {

[[noreturn]] void fail(const std::string& what, const heif_error& e) {
  throw std::runtime_error(what + ": " + (e.message ? e.message : "?"));
}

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

using CtxPtr = std::unique_ptr<heif_context, ContextDeleter>;
using HandlePtr = std::unique_ptr<heif_image_handle, HandleDeleter>;
using ImagePtr = std::unique_ptr<heif_image, ImageDeleter>;

CtxPtr openContext(const Bytes& file) {
  CtxPtr ctx{heif_context_alloc()};
  const heif_error e = heif_context_read_from_memory_without_copy(ctx.get(), file.data(), file.size(), nullptr);
  if (e.code != heif_error_Ok) {
    fail("heif read", e);
  }
  return ctx;
}

HandlePtr primaryOf(heif_context* ctx) {
  heif_image_handle* h = nullptr;
  const heif_error e = heif_context_get_primary_image_handle(ctx, &h);
  if (e.code != heif_error_Ok) {
    fail("heif primary", e);
  }
  return HandlePtr{h};
}

HandlePtr thumbOf(const heif_image_handle* primary, int index) {
  std::vector<heif_item_id> ids(static_cast<std::size_t>(heif_image_handle_get_number_of_thumbnails(primary)));
  heif_image_handle_get_list_of_thumbnail_IDs(primary, ids.data(), static_cast<int>(ids.size()));
  if (index < 0 || static_cast<std::size_t>(index) >= ids.size()) {
    throw std::runtime_error("no such thumbnail");
  }
  heif_image_handle* t = nullptr;
  const heif_error e = heif_image_handle_get_thumbnail(primary, ids[static_cast<std::size_t>(index)], &t);
  if (e.code != heif_error_Ok) {
    fail("heif thumbnail", e);
  }
  return HandlePtr{t};
}

Bytes iccOf(const heif_image_handle* h) {
  const std::size_t n = heif_image_handle_get_raw_color_profile_size(h);
  Bytes out(n);
  if (n > 0) {
    heif_image_handle_get_raw_color_profile(h, out.data());
  }
  return out;
}

} // namespace

HeicRef inspectHeic(const Bytes& file) {
  const CtxPtr ctx = openContext(file);
  const HandlePtr primary = primaryOf(ctx.get());
  HeicRef r;
  r.w = heif_image_handle_get_width(primary.get());
  r.h = heif_image_handle_get_height(primary.get());
  r.alpha = heif_image_handle_has_alpha_channel(primary.get()) != 0;
  r.icc = iccOf(primary.get());
  const int n = heif_image_handle_get_number_of_thumbnails(primary.get());
  for (int i = 0; i < n; ++i) {
    const HandlePtr t = thumbOf(primary.get(), i);
    r.thumbs.emplace_back(heif_image_handle_get_width(t.get()), heif_image_handle_get_height(t.get()));
    if (i == 0) {
      r.thumbIcc = iccOf(t.get());
    }
  }
  heif_color_profile_nclx* nclx = nullptr;
  if (heif_image_handle_get_nclx_color_profile(primary.get(), &nclx).code == heif_error_Ok && nclx != nullptr) {
    r.nclxPrimaries = static_cast<int>(nclx->color_primaries);
    heif_nclx_color_profile_free(nclx);
  }
  return r;
}

pixel_test::Img referenceDecode(const Bytes& file, int thumbIndex) {
  const CtxPtr ctx = openContext(file);
  const HandlePtr primary = primaryOf(ctx.get());
  const HandlePtr item = thumbIndex < 0 ? HandlePtr{} : thumbOf(primary.get(), thumbIndex);
  const heif_image_handle* h = thumbIndex < 0 ? primary.get() : item.get();
  const bool alpha = heif_image_handle_has_alpha_channel(h) != 0;
  heif_image* raw = nullptr;
  const heif_error e = heif_decode_image(
    h, &raw, heif_colorspace_RGB, alpha ? heif_chroma_interleaved_RGBA : heif_chroma_interleaved_RGB, nullptr
  );
  if (e.code != heif_error_Ok) {
    fail("heif decode", e);
  }
  const ImagePtr img{raw};
  int stride = 0;
  const std::uint8_t* data = heif_image_get_plane_readonly(img.get(), heif_channel_interleaved, &stride);
  pixel_test::Img out;
  out.w = heif_image_get_width(img.get(), heif_channel_interleaved);
  out.h = heif_image_get_height(img.get(), heif_channel_interleaved);
  out.ch = alpha ? 4 : 3;
  const std::size_t rowBytes = static_cast<std::size_t>(out.w) * static_cast<std::size_t>(out.ch);
  out.px.resize(rowBytes * static_cast<std::size_t>(out.h));
  for (int y = 0; y < out.h; ++y) {
    std::memcpy(&out.px[static_cast<std::size_t>(y) * rowBytes], data + static_cast<std::size_t>(y) * stride, rowBytes);
  }
  return out;
}

Bytes buildHeic(const HeicSpec& spec) {
  try {
    heif::Context ctx;
    heif::Encoder enc(heif_compression_HEVC);
    enc.set_lossy_quality(100);
    heif::Context::EncodingOptions opts;
    opts.image_orientation = static_cast<heif_orientation>(spec.orientation);
    opts.save_two_colr_boxes_when_ICC_and_nclx_available = 1;

    const heif::Image primary = patternImage(spec.w, spec.h, spec.alpha, spec, spec.icc);
    heif::ImageHandle master = ctx.encode_image(primary, enc, opts);
    for (const auto& [tw, th] : spec.thumbs) {
      HeicSpec thumbSpec = spec;
      thumbSpec.nclx = Nclx::None;
      const heif::Image t = patternImage(tw, th, spec.alpha, thumbSpec, spec.thumbIcc);
      heif::ImageHandle thumb = ctx.encode_image(t, enc, opts);
      ctx.assign_thumbnail(thumb, master);
    }
    if (!spec.exif.empty()) {
      ctx.add_exif_metadata(master, spec.exif.data(), static_cast<int>(spec.exif.size()));
    }
    MemWriter w;
    ctx.write(w);
    return w.out;
  } catch (const heif::Error& e) {
    throw std::runtime_error("libheif fixture build failed: " + e.get_message());
  }
}

} // namespace heic_test
