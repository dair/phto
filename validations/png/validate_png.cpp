#include "validate_png.h"

#include <png.h>
#include <setjmp.h>

#include <cstdint>
#include <cstring>
#include <vector>

namespace {

struct PngReadState {
  const uint8_t* data;
  size_t size;
  size_t pos;
};

void pngReadCallback(png_structp png_ptr, png_bytep out, png_size_t count) {
  auto* s = static_cast<PngReadState*>(png_get_io_ptr(png_ptr));
  if (s->pos + count > s->size) {
    png_error(png_ptr, "read past end of data");
  }
  std::memcpy(out, s->data + s->pos, count);
  s->pos += count;
}

struct PngReadGuard {
  png_structp png_ptr{nullptr};
  png_infop info_ptr{nullptr};
  PngReadGuard() = default;

  ~PngReadGuard() {
    if (png_ptr) {
      png_destroy_read_struct(&png_ptr, info_ptr ? &info_ptr : nullptr, nullptr);
    }
  }

  PngReadGuard(const PngReadGuard&) = delete;
  PngReadGuard& operator=(const PngReadGuard&) = delete;
};

} // namespace

png_detail::ValidationResult png_detail::validatePng(const void* data, size_t dataSize) {
  static const uint8_t PNG_SIG[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};

  if (dataSize < 8 || std::memcmp(data, PNG_SIG, 8) != 0) {
    return WRONG;
  }

  PngReadGuard guard;
  guard.png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
  if (!guard.png_ptr) {
    return INVALID;
  }

  guard.info_ptr = png_create_info_struct(guard.png_ptr);
  if (!guard.info_ptr) {
    return INVALID;
  }

  PngReadState state{static_cast<const uint8_t*>(data), dataSize, 0};

  // Must be declared before setjmp: libpng errors longjmp back here, which
  // would skip the destructor of any non-trivial object constructed after it.
  std::vector<uint8_t> row;

  if (setjmp(png_jmpbuf(guard.png_ptr))) {
    return INVALID;
  }

  // libpng warnings are deliberately not fatal (unlike JPEG, where pixel-data damage only warns): pixel-data damage
  // here (truncation, bad IDAT CRC, zlib errors) is already png_error, and the remaining warnings are ancillary-chunk
  // problems (bad iCCP, tIME, ...) that libpng recovers from and common valid files trigger.
  png_set_read_fn(guard.png_ptr, &state, pngReadCallback);
  png_read_info(guard.png_ptr, guard.info_ptr);

  // Adam7 images are stored as 7 passes; libpng needs one png_read_row per row per pass (1 pass if not interlaced).
  // Rows are processed one at a time, so no full-image buffer is needed.
  const int passes = png_set_interlace_handling(guard.png_ptr);
  const uint32_t height = png_get_image_height(guard.png_ptr, guard.info_ptr);
  const size_t rowbytes = png_get_rowbytes(guard.png_ptr, guard.info_ptr);

  row.resize(rowbytes);
  for (int pass = 0; pass < passes; ++pass) {
    for (uint32_t y = 0; y < height; ++y) {
      png_read_row(guard.png_ptr, row.data(), nullptr);
    }
  }

  png_read_end(guard.png_ptr, guard.info_ptr);
  return VALID;
}
