// transcode_genfixtures <outdir>: writes large synthetic sources for the memory measurements (plan 0023 step 5).
// Pixels come from a deterministic generator (smooth gradients plus mild noise, so the files compress like photos)
// and are produced row by row, so the JPEG/PNG writers never hold a whole frame.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

// libjpeg's header needs size_t and FILE declared first: keep these in their own block after the standard headers.
#include <jpeglib.h>
#include <libheif/heif_cxx.h>
#include <png.h>

namespace {

struct FileCloser {
  void operator()(std::FILE* f) const noexcept {
    if (f != nullptr) {
      std::fclose(f);
    }
  }
};

using FilePtr = std::unique_ptr<std::FILE, FileCloser>;

FilePtr openOut(const std::filesystem::path& p) {
  FilePtr f{std::fopen(p.c_str(), "wb")};
  if (!f) {
    throw std::runtime_error("cannot write " + p.string());
  }
  return f;
}

/// Fills one row of `ch` interleaved channels (4th channel, when present, is alpha).
void makeRow(uint32_t y, uint32_t w, uint32_t h, int ch, uint8_t* row) {
  uint32_t s = y * 2654435761u + 12345u;
  for (uint32_t x = 0; x < w; ++x) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    const int noise = static_cast<int>(s & 15u) - 8;
    const int base[3] = {
      static_cast<int>((x * 255ull / w + (y / 64) * 7) % 256),
      static_cast<int>((y * 255ull / h + (x / 96) * 5) % 256),
      static_cast<int>(((x + y) * 255ull / (w + h) + ((x ^ y) >> 6)) % 256),
    };
    for (int c = 0; c < 3; ++c) {
      const int v = base[c] + noise;
      row[x * ch + c] = static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
    }
    if (ch == 4) {
      row[x * 4 + 3] = static_cast<uint8_t>(128 + (x * 127ull) / w);
    }
  }
}

void writeJpeg(const std::filesystem::path& p, uint32_t w, uint32_t h, bool progressive) {
  const FilePtr f = openOut(p);
  jpeg_compress_struct c{};
  jpeg_error_mgr err{};
  c.err = jpeg_std_error(&err);
  jpeg_create_compress(&c);
  jpeg_stdio_dest(&c, f.get());
  c.image_width = w;
  c.image_height = h;
  c.input_components = 3;
  c.in_color_space = JCS_RGB;
  jpeg_set_defaults(&c);
  jpeg_set_quality(&c, 90, TRUE);
  if (progressive) {
    jpeg_simple_progression(&c);
  }
  jpeg_start_compress(&c, TRUE);
  std::vector<uint8_t> row(size_t{w} * 3);
  for (uint32_t y = 0; y < h; ++y) {
    makeRow(y, w, h, 3, row.data());
    uint8_t* rp = row.data();
    jpeg_write_scanlines(&c, &rp, 1);
  }
  jpeg_finish_compress(&c);
  jpeg_destroy_compress(&c);
}

void writePng(const std::filesystem::path& p, uint32_t w, uint32_t h, bool alpha, bool adam7) {
  const FilePtr f = openOut(p);
  png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
  png_infop info = png_create_info_struct(png);
  if (setjmp(png_jmpbuf(png)) != 0) {
    png_destroy_write_struct(&png, &info);
    throw std::runtime_error("libpng failed writing " + p.string());
  }
  png_init_io(png, f.get());
  png_set_IHDR(
    png,
    info,
    w,
    h,
    8,
    alpha ? PNG_COLOR_TYPE_RGBA : PNG_COLOR_TYPE_RGB,
    adam7 ? PNG_INTERLACE_ADAM7 : PNG_INTERLACE_NONE,
    PNG_COMPRESSION_TYPE_DEFAULT,
    PNG_FILTER_TYPE_DEFAULT
  );
  png_set_compression_level(png, 3);
  png_write_info(png, info);
  const int passes = adam7 ? png_set_interlace_handling(png) : 1;
  const int ch = alpha ? 4 : 3;
  std::vector<uint8_t> row(size_t{w} * ch);
  for (int pass = 0; pass < passes; ++pass) {
    for (uint32_t y = 0; y < h; ++y) {
      makeRow(y, w, h, ch, row.data());
      png_write_row(png, row.data());
    }
  }
  png_write_end(png, info);
  png_destroy_write_struct(&png, &info);
}

void writeHeic(const std::filesystem::path& p, int w, int h) {
  heif::Context ctx;
  heif::Encoder enc(heif_compression_HEVC);
  enc.set_lossy_quality(70);
  try {
    enc.set_string_parameter("preset", "ultrafast");
  } catch (const heif::Error&) {
    // encoder without a "preset" parameter: the default speed is only slower
  }
  heif::Image img;
  img.create(w, h, heif_colorspace_RGB, heif_chroma_interleaved_RGB);
  img.add_plane(heif_channel_interleaved, w, h, 8);
  int stride = 0;
  uint8_t* data = img.get_plane(heif_channel_interleaved, &stride);
  for (int y = 0; y < h; ++y) {
    makeRow(
      static_cast<uint32_t>(y),
      static_cast<uint32_t>(w),
      static_cast<uint32_t>(h),
      3,
      data + size_t{static_cast<uint32_t>(y)} * stride
    );
  }
  heif::Context::EncodingOptions opts;
  ctx.encode_image(img, enc, opts);
  ctx.write_to_file(p.string());
}

} // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: transcode_genfixtures <outdir>\n");
    return 2;
  }
  try {
    const std::filesystem::path dir{argv[1]};
    std::filesystem::create_directories(dir);
    writeJpeg(dir / "jpeg24_baseline.jpg", 6000, 4000, false);
    writeJpeg(dir / "jpeg24_progressive.jpg", 6000, 4000, true);
    writePng(dir / "png24_rgb.png", 6000, 4000, false, false);
    writePng(dir / "png12_adam7_rgba.png", 4000, 3000, true, true);
    writeHeic(dir / "heic12.heic", 4000, 3000);
    writeHeic(dir / "heic48.heic", 8000, 6000);
    std::printf("fixtures written to %s\n", dir.c_str());
  } catch (const std::exception& e) {
    std::fprintf(stderr, "transcode_genfixtures: %s\n", e.what());
    return 1;
  }
  return 0;
}
