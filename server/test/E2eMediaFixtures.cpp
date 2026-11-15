#include <libheif/heif.h>
#include <png.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

// jpeglib requires FILE/size_t declarations before its header.
extern "C" {
#include <jpeglib.h>
}

namespace {

void require(bool ok, const char* message) {
  if (!ok) {
    throw std::runtime_error(message);
  }
}

void progressiveJpeg(const std::filesystem::path& path) {
  FILE* output = std::fopen(path.c_str(), "wb");
  require(output != nullptr, "open JPEG output");
  jpeg_compress_struct compressor{};
  jpeg_error_mgr error{};
  compressor.err = jpeg_std_error(&error);
  jpeg_create_compress(&compressor);
  jpeg_stdio_dest(&compressor, output);
  compressor.image_width = 1536;
  compressor.image_height = 1024;
  compressor.input_components = 3;
  compressor.in_color_space = JCS_RGB;
  jpeg_set_defaults(&compressor);
  jpeg_set_quality(&compressor, 85, TRUE);
  jpeg_simple_progression(&compressor);
  jpeg_start_compress(&compressor, TRUE);
  std::vector<unsigned char> row(1536 * 3);
  uint32_t random = 24;
  while (compressor.next_scanline < compressor.image_height) {
    for (auto& value : row) {
      random = random * 1664525U + 1013904223U;
      value = static_cast<unsigned char>(random >> 24);
    }
    JSAMPROW rows[] = {row.data()};
    jpeg_write_scanlines(&compressor, rows, 1);
  }
  jpeg_finish_compress(&compressor);
  jpeg_destroy_compress(&compressor);
  require(std::fclose(output) == 0, "close JPEG output");
}

void interlacedPng(const std::filesystem::path& path) {
  FILE* output = std::fopen(path.c_str(), "wb");
  require(output != nullptr, "open PNG output");
  auto* png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
  require(png != nullptr, "create PNG writer");
  auto* info = png_create_info_struct(png);
  require(info != nullptr, "create PNG info");
  constexpr int width = 1024, height = 1024;
  std::vector<unsigned char> data(width * height * 3);
  std::vector<png_bytep> rows(height);
  uint32_t random = 25;
  for (auto& value : data) {
    random = random * 1664525U + 1013904223U;
    value = static_cast<unsigned char>(random >> 24);
  }
  for (int y = 0; y < height; ++y) {
    rows[y] = data.data() + y * width * 3;
  }
  // libpng errors exit this dedicated generator; no application process is involved.
  png_init_io(png, output);
  png_set_IHDR(
    png,
    info,
    width,
    height,
    8,
    PNG_COLOR_TYPE_RGB,
    PNG_INTERLACE_ADAM7,
    PNG_COMPRESSION_TYPE_DEFAULT,
    PNG_FILTER_TYPE_DEFAULT
  );
  png_set_rows(png, info, rows.data());
  png_write_png(png, info, PNG_TRANSFORM_IDENTITY, nullptr);
  png_destroy_write_struct(&png, &info);
  require(std::fclose(output) == 0, "close PNG output");
}

void heif(const std::filesystem::path& path) {
  auto* context = heif_context_alloc();
  require(context != nullptr, "create HEIF context");
  heif_encoder* encoder = nullptr;
  require(
    heif_context_get_encoder_for_format(context, heif_compression_HEVC, &encoder).code == heif_error_Ok,
    "HEVC encoder required for generated HEIF fixture"
  );
  heif_encoder_set_parameter_integer(encoder, "threads", 1);
  heif_encoder_set_lossy_quality(encoder, 70);
  heif_image* image = nullptr;
  require(
    heif_image_create(96, 64, heif_colorspace_RGB, heif_chroma_interleaved_RGB, &image).code == heif_error_Ok,
    "create HEIF image"
  );
  require(heif_image_add_plane(image, heif_channel_interleaved, 96, 64, 24).code == heif_error_Ok, "create HEIF plane");
  int stride = 0;
  auto* plane = heif_image_get_plane(image, heif_channel_interleaved, &stride);
  require(plane != nullptr, "get HEIF plane");
  for (int y = 0; y < 64; ++y) {
    for (int x = 0; x < 96; ++x) {
      plane[y * stride + x * 3] = static_cast<uint8_t>(x * 2);
      plane[y * stride + x * 3 + 1] = static_cast<uint8_t>(y * 3);
      plane[y * stride + x * 3 + 2] = static_cast<uint8_t>(x + y);
    }
  }
  heif_image_handle* handle = nullptr;
  require(
    heif_context_encode_image(context, image, encoder, nullptr, &handle).code == heif_error_Ok, "encode HEIF image"
  );
  require(heif_context_write_to_file(context, path.c_str()).code == heif_error_Ok, "write HEIF fixture");
  heif_image_handle_release(handle);
  heif_image_release(image);
  heif_encoder_release(encoder);
  heif_context_free(context);
}

} // namespace

int main(int argc, char** argv) {
  try {
    require(argc == 2, "usage: e2e_media_fixtures OUTPUT_DIRECTORY");
    const std::filesystem::path directory(argv[1]);
    std::filesystem::create_directories(directory);
    progressiveJpeg(directory / "progressive.jpg");
    interlacedPng(directory / "interlaced.png");
    heif(directory / "generated.heif");
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "fixture generation: " << error.what() << '\n';
    return 1;
  }
}
