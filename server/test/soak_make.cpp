// soak_make — photo-like synthetic sources for the transcode soak (plan 0027 TC-R02, plan 0023 step 11).
//
// Unlike image_make (flat quadrants for pixel checks) these images carry smooth gradients plus per-seed noise, so
// they compress and decode like photographs and every seed is a different image. Rows are produced one at a time, so
// a 24 MP file never exists in memory as a whole. Links libjpeg, libpng and libheif only; nothing here uses
// transcode/.
//
//   soak_make jpeg <out> <w> <h> <seed> [--progressive]
//   soak_make png  <out> <w> <h> <seed> [--alpha] [--adam7]
//   soak_make heic <out> <w> <h> <seed>

#include <libheif/heif_cxx.h>
#include <png.h>

#include <cstdint>
#include <cstdio>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

extern "C" {
#include <jpeglib.h>
}

namespace {

struct FileCloser {
  void operator()(std::FILE* f) const noexcept {
    if (f != nullptr) {
      std::fclose(f);
    }
  }
};

using FilePtr = std::unique_ptr<std::FILE, FileCloser>;

FilePtr openOut(const std::string& path) {
  FilePtr f{std::fopen(path.c_str(), "wb")};
  if (!f) {
    throw std::runtime_error("cannot create " + path);
  }
  return f;
}

/// One row of `ch` interleaved channels (4th = alpha): gradients shifted by the seed plus xorshift noise.
void makeRow(uint32_t y, uint32_t w, uint32_t h, uint32_t seed, int ch, uint8_t* row) {
  uint32_t s = (y + 1) * 2654435761u ^ (seed * 40503u + 12345u);
  const uint32_t sx = seed % 97;
  const uint32_t sy = (seed / 7) % 89;
  for (uint32_t x = 0; x < w; ++x) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    const int noise = static_cast<int>(s & 15u) - 8;
    const int base[3] = {
      static_cast<int>((x * 255ull / w + (y / 64) * 7 + sx) % 256),
      static_cast<int>((y * 255ull / h + (x / 96) * 5 + sy) % 256),
      static_cast<int>(((x + y) * 255ull / (w + h) + ((x ^ y) >> 6) + seed) % 256),
    };
    for (int c = 0; c < 3; ++c) {
      const int v = base[c] + noise;
      row[x * static_cast<uint32_t>(ch) + static_cast<uint32_t>(c)] =
        static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
    }
    if (ch == 4) {
      row[x * 4 + 3] = static_cast<uint8_t>(128 + (x * 127ull) / w);
    }
  }
}

void writeJpeg(const std::string& path, uint32_t w, uint32_t h, uint32_t seed, bool progressive) {
  const FilePtr f = openOut(path);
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
  jpeg_set_quality(&c, 88, TRUE);
  if (progressive) {
    jpeg_simple_progression(&c);
  }
  jpeg_start_compress(&c, TRUE);
  std::vector<uint8_t> row(size_t{w} * 3);
  for (uint32_t y = 0; y < h; ++y) {
    makeRow(y, w, h, seed, 3, row.data());
    uint8_t* rp = row.data();
    jpeg_write_scanlines(&c, &rp, 1);
  }
  jpeg_finish_compress(&c);
  jpeg_destroy_compress(&c);
}

void writePng(const std::string& path, uint32_t w, uint32_t h, uint32_t seed, bool alpha, bool adam7) {
  const FilePtr f = openOut(path);
  png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
  png_infop info = png_create_info_struct(png);
  if (setjmp(png_jmpbuf(png)) != 0) { // generator only: a libpng failure aborts it
    png_destroy_write_struct(&png, &info);
    throw std::runtime_error("libpng failed writing " + path);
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
  std::vector<uint8_t> row(size_t{w} * static_cast<size_t>(ch));
  for (int pass = 0; pass < passes; ++pass) {
    for (uint32_t y = 0; y < h; ++y) {
      makeRow(y, w, h, seed, ch, row.data());
      png_write_row(png, row.data());
    }
  }
  png_write_end(png, info);
  png_destroy_write_struct(&png, &info);
}

void writeHeic(const std::string& path, int w, int h, uint32_t seed) {
  heif::Context ctx;
  heif::Encoder enc(heif_compression_HEVC);
  enc.set_lossy_quality(70);
  try {
    enc.set_string_parameter("preset", "ultrafast");
  } catch (const heif::Error&) {
    // encoder without a "preset" parameter: only slower
  }
  heif::Image img;
  img.create(static_cast<uint32_t>(w), static_cast<uint32_t>(h), heif_colorspace_RGB, heif_chroma_interleaved_RGB);
  img.add_plane(heif_channel_interleaved, w, h, 8);
  int stride = 0;
  uint8_t* data = img.get_plane(heif_channel_interleaved, &stride);
  for (int y = 0; y < h; ++y) {
    makeRow(
      static_cast<uint32_t>(y),
      static_cast<uint32_t>(w),
      static_cast<uint32_t>(h),
      seed,
      3,
      data + size_t{static_cast<uint32_t>(y)} * stride
    );
  }
  heif::Context::EncodingOptions opts;
  ctx.encode_image(img, enc, opts);
  ctx.write_to_file(path);
}

int usage() {
  std::cerr << "usage: soak_make jpeg|png|heic <out> <w> <h> <seed> [--progressive|--alpha|--adam7]\n";
  return 2;
}

} // namespace

int main(int argc, char** argv) {
  if (argc < 6) {
    return usage();
  }
  const std::vector<std::string> args(argv + 1, argv + argc);
  try {
    const uint32_t w = static_cast<uint32_t>(std::stoul(args[2]));
    const uint32_t h = static_cast<uint32_t>(std::stoul(args[3]));
    const uint32_t seed = static_cast<uint32_t>(std::stoul(args[4]));
    bool progressive = false;
    bool alpha = false;
    bool adam7 = false;
    for (size_t i = 5; i < args.size(); ++i) {
      if (args[i] == "--progressive") {
        progressive = true;
      } else if (args[i] == "--alpha") {
        alpha = true;
      } else if (args[i] == "--adam7") {
        adam7 = true;
      } else {
        return usage();
      }
    }
    if (args[0] == "jpeg") {
      writeJpeg(args[1], w, h, seed, progressive);
    } else if (args[0] == "png") {
      writePng(args[1], w, h, seed, alpha, adam7);
    } else if (args[0] == "heic") {
      writeHeic(args[1], static_cast<int>(w), static_cast<int>(h), seed);
    } else {
      return usage();
    }
  } catch (const std::exception& e) {
    std::cerr << "soak_make: " << e.what() << '\n';
    return 1;
  }
  return 0;
}
