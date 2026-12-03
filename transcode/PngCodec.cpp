#include "PngCodec.h"

#include <png.h>
#include <setjmp.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "CodecException.h"
#include "Exif.h"
#include "MemoryEstimate.h"

namespace transcode {

namespace {

// libpng errors longjmp out of the library, which would skip the destructors of any object living in a frame
// between the setjmp and the failing call. Therefore: every function containing a setjmp (the "stages" below)
// owns no object with a destructor; all such objects live in Reader/Writer, owned by the public entry points,
// which turn a failed stage into a CodecException.

constexpr png_uint_32 NO_LIMIT = 0x7fffffff; // the pipeline applies the pixel cap, not libpng's 1M x 1M default
constexpr size_t SOURCE_ROW_FACTOR = 8;      // libpng row buffers: up to 8 B per column (16-bit RGBA)

struct PngError {
  char message[160]{};
};

[[noreturn]] void onError(png_structp png, png_const_charp message) {
  auto* e = static_cast<PngError*>(png_get_error_ptr(png));
  std::strncpy(e->message, message, sizeof(e->message) - 1);
  png_longjmp(png, 1);
}

void onWarning(png_structp, png_const_charp) {}

struct FileCloser {
  void operator()(FILE* f) const noexcept {
    std::fclose(f);
  }
};

using FilePtr = std::unique_ptr<FILE, FileCloser>;

[[noreturn]] void fail(CodecErrorCode code, const PngError& err, const char* what) {
  throw CodecException(code, std::string(what) + ": " + (err.message[0] ? err.message : "unknown libpng error"));
}

/// libpng read structs with their error state.
struct ReadState {
  PngError err;
  png_structp png{nullptr};
  png_infop info{nullptr};

  ReadState() {
    png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (png) {
      png_set_error_fn(png, &err, onError, onWarning);
      info = png_create_info_struct(png);
    }
    if (!info) {
      if (png) {
        png_destroy_read_struct(&png, nullptr, nullptr);
      }
      throw CodecException(CodecErrorCode::OutOfMemory, "cannot create libpng read structs");
    }
  }

  ~ReadState() {
    png_destroy_read_struct(&png, &info, nullptr);
  }

  ReadState(const ReadState&) = delete;
  ReadState& operator=(const ReadState&) = delete;
};

struct Reader: ReadState {
  FilePtr file;
  std::vector<uint8_t> row;
  Image full; // Adam7: the whole decoded image

  explicit Reader(const std::filesystem::path& path)
    : file(std::fopen(path.c_str(), "rb")) {
    if (!file) {
      throw CodecException(CodecErrorCode::OpenFailed, "cannot open " + path.string());
    }
  }
};

/// Reads the header of an encoded PNG held in memory.
struct MemoryReader: ReadState {
  const std::vector<uint8_t>& data;
  size_t pos{0};

  explicit MemoryReader(const std::vector<uint8_t>& bytes)
    : data(bytes) {}
};

struct Writer {
  PngError err;
  png_structp png{nullptr};
  png_infop info{nullptr};
  std::vector<uint8_t> out;
  bool outOfMemory{false};

  Writer() {
    png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (png) {
      png_set_error_fn(png, &err, onError, onWarning);
      info = png_create_info_struct(png);
    }
    if (!info) {
      throw CodecException(CodecErrorCode::OutOfMemory, "cannot create libpng write structs");
    }
  }

  ~Writer() {
    if (png) {
      png_destroy_write_struct(&png, info ? &info : nullptr);
    }
  }

  Writer(const Writer&) = delete;
  Writer& operator=(const Writer&) = delete;
};

PixelFormat deliveredFormat(int colorType, bool trns) noexcept {
  switch (colorType) {
    case PNG_COLOR_TYPE_GRAY:
      return trns ? PixelFormat::Rgba : PixelFormat::Gray;
    case PNG_COLOR_TYPE_GRAY_ALPHA:
    case PNG_COLOR_TYPE_RGB_ALPHA:
      return PixelFormat::Rgba;
    default: // palette, RGB
      return trns ? PixelFormat::Rgba : PixelFormat::Rgb;
  }
}

// ---- read stages (setjmp; no objects with destructors) ----

bool readHeader(Reader& r) {
  if (setjmp(png_jmpbuf(r.png))) {
    return false;
  }
  png_set_user_limits(r.png, NO_LIMIT, NO_LIMIT);
  png_init_io(r.png, r.file.get());
  png_read_info(r.png, r.info);
  return true;
}

/// Installs the transforms for the delivered layout; `passes` receives the number of interlace passes.
bool configure(Reader& r, int& passes) {
  if (setjmp(png_jmpbuf(r.png))) {
    return false;
  }
  png_structp png = r.png;
  const int colorType = png_get_color_type(png, r.info);
  const bool trns = png_get_valid(png, r.info, PNG_INFO_tRNS) != 0;
  if (png_get_bit_depth(png, r.info) == 16) {
    png_set_scale_16(png);
  }
  if (colorType == PNG_COLOR_TYPE_PALETTE) {
    png_set_palette_to_rgb(png);
  }
  if (colorType == PNG_COLOR_TYPE_GRAY && png_get_bit_depth(png, r.info) < 8) {
    png_set_expand_gray_1_2_4_to_8(png);
  }
  if (trns) {
    png_set_tRNS_to_alpha(png);
  }
  if (colorType == PNG_COLOR_TYPE_GRAY || colorType == PNG_COLOR_TYPE_GRAY_ALPHA) {
    if (trns || colorType == PNG_COLOR_TYPE_GRAY_ALPHA) {
      png_set_gray_to_rgb(png);
    }
  }
  passes = png_set_interlace_handling(png);
  png_read_update_info(png, r.info);
  return true;
}

/// Orientation of an eXIf chunk seen so far; Normal when none.
Orientation exifOrientation(const ReadState& r) {
#ifdef PNG_eXIf_SUPPORTED
  png_uint_32 n = 0;
  png_bytep exif = nullptr;
  if (png_get_eXIf_1(r.png, r.info, &n, &exif) != 0 && exif != nullptr) {
    return parseExifOrientation({exif, n});
  }
#else
  (void)r;
#endif
  return Orientation::Normal;
}

/// Non-interlaced: row by row into the sink. Adam7: all passes into r.full, then its rows into the sink.
bool readRows(Reader& r, Resampler& sink, ResampleStatus& status, bool interlaced, int passes, uint32_t height) {
  if (setjmp(png_jmpbuf(r.png))) {
    return false;
  }
  if (!interlaced) {
    for (uint32_t y = 0; y < height; ++y) {
      png_read_row(r.png, r.row.data(), nullptr);
      status = sink.pushRow(r.row.data());
      if (status != ResampleStatus::Ok) {
        return true;
      }
    }
  } else {
    for (int pass = 0; pass < passes; ++pass) {
      for (uint32_t y = 0; y < height; ++y) {
        if (sink.pollCancel()) { // the passes can take seconds on a large image
          status = ResampleStatus::Cancelled;
          return true;
        }
        png_read_row(r.png, r.full.row(y), nullptr);
      }
    }
    for (uint32_t y = 0; y < height; ++y) {
      status = sink.pushRow(r.full.row(y));
      if (status != ResampleStatus::Ok) {
        return true;
      }
    }
  }
  png_read_end(r.png, r.info);
  return true;
}

ProbeResult describe(const ReadState& r) {
  png_structp png = r.png;
  ProbeResult p;
  p.width = png_get_image_width(png, r.info);
  p.height = png_get_image_height(png, r.info);
  p.format = deliveredFormat(png_get_color_type(png, r.info), png_get_valid(png, r.info, PNG_INFO_tRNS) != 0);
  p.progressive = png_get_interlace_type(png, r.info) != PNG_INTERLACE_NONE;
  p.orientation = exifOrientation(r);
  png_charp name = nullptr;
  int compression = 0;
  png_bytep profile = nullptr;
  png_uint_32 len = 0;
  if (png_get_iCCP(png, r.info, &name, &compression, &profile, &len) != 0 && profile != nullptr) {
    p.icc.assign(profile, profile + len);
  }
  return p;
}

void memoryRead(png_structp png, png_bytep out, size_t count) {
  auto* r = static_cast<MemoryReader*>(png_get_io_ptr(png));
  if (count > r->data.size() - r->pos) {
    png_error(png, "read past end of data");
  }
  std::memcpy(out, r->data.data() + r->pos, count);
  r->pos += count;
}

/// True when libpng accepts the iCCP chunk of the encoded image (its read side validates the profile).
bool iccReadsBack(MemoryReader& r) {
  if (setjmp(png_jmpbuf(r.png))) {
    return false;
  }
  png_set_read_fn(r.png, &r, memoryRead);
  png_read_info(r.png, r.info);
  png_charp name = nullptr;
  int compression = 0;
  png_bytep profile = nullptr;
  png_uint_32 len = 0;
  return png_get_iCCP(r.png, r.info, &name, &compression, &profile, &len) != 0;
}

// ---- write stage ----

void writeCallback(png_structp png, png_bytep data, size_t length) {
  auto* w = static_cast<Writer*>(png_get_io_ptr(png));
  try {
    w->out.insert(w->out.end(), data, data + length);
    return;
  } catch (const std::exception&) {
    w->outOfMemory = true;
  }
  png_error(png, "cannot grow the output buffer");
}

void flushCallback(png_structp) {}

bool write(Writer& w, const Image& img, const uint8_t* icc, size_t iccLen) {
  if (setjmp(png_jmpbuf(w.png))) {
    return false;
  }
  png_structp png = w.png;
  png_set_write_fn(png, &w, writeCallback, flushCallback);
  png_set_compression_level(png, 6);
  const int colorType = img.format() == PixelFormat::Gray
                          ? PNG_COLOR_TYPE_GRAY
                          : (img.format() == PixelFormat::Rgb ? PNG_COLOR_TYPE_RGB : PNG_COLOR_TYPE_RGB_ALPHA);
  png_set_IHDR(
    png,
    w.info,
    img.width(),
    img.height(),
    8,
    colorType,
    PNG_INTERLACE_NONE,
    PNG_COMPRESSION_TYPE_DEFAULT,
    PNG_FILTER_TYPE_DEFAULT
  );
  if (iccLen != 0) {
    png_set_iCCP(png, w.info, "ICC profile", PNG_COMPRESSION_TYPE_BASE, icc, static_cast<png_uint_32>(iccLen));
  }
  png_write_info(png, w.info);
  for (uint32_t y = 0; y < img.height(); ++y) {
    png_write_row(png, img.row(y));
  }
  png_write_end(png, nullptr);
  return true;
}

} // namespace

ProbeResult probePng(const std::filesystem::path& path) {
  Reader r(path);
  if (!readHeader(r)) {
    fail(CodecErrorCode::Corrupt, r.err, "PNG header");
  }
  return describe(r);
}

size_t estimatePngMemory(const ProbeResult& probe, Extent target) {
  const size_t ch = channelCount(probe.format);
  size_t total = CODEC_OVERHEAD_BYTES;
  total = satAdd(total, satMul(probe.width, SOURCE_ROW_FACTOR * 2)); // libpng row buffers + our row
  if (probe.progressive) {
    // the whole decoded image; calibrated in plan 0023 step 5 (measured 1.0 x it plus library state), +12.5 % margin
    const size_t image = satMul(satMul(probe.width, probe.height), ch);
    total = satAdd(total, satAdd(image, image / 8));
  }
  total = satAdd(total, resamplerBytes(probe.size(), target, probe.format));
  return satAdd(total, finishBytes(target, probe.format));
}

DecodeResult decodePng(const std::filesystem::path& path, Resampler& sink) {
  Reader r(path);
  if (!readHeader(r)) {
    fail(CodecErrorCode::Corrupt, r.err, "PNG header");
  }
  const ProbeResult header = describe(r);
  if (sink.srcWidth() != header.width || sink.srcHeight() != header.height || sink.format() != header.format) {
    throw CodecException(CodecErrorCode::InvalidArgument, "Resampler does not match the PNG size or layout");
  }
  int passes = 1;
  if (!configure(r, passes)) {
    fail(CodecErrorCode::Corrupt, r.err, "PNG setup");
  }
  const size_t rowBytes = png_get_rowbytes(r.png, r.info);
  if (rowBytes != size_t{header.width} * channelCount(header.format)) {
    throw CodecException(CodecErrorCode::Unsupported, "unexpected PNG row layout");
  }
  if (header.progressive) {
    r.full = Image(header.width, header.height, header.format);
  } else {
    r.row.resize(rowBytes);
  }
  DecodeResult result{};
  result.path = DecodePath::Png;
  result.size = header.size();
  result.icc = header.icc;
  result.orientation = header.orientation;
  if (!readRows(r, sink, result.status, header.progressive, passes, header.height)) {
    fail(CodecErrorCode::Corrupt, r.err, "PNG decode");
  }
  if (result.status == ResampleStatus::Ok && result.orientation == Orientation::Normal) {
    result.orientation = exifOrientation(r); // an eXIf chunk after the image data
  }
  return result;
}

EncodeResult encodePng(const Image& img, std::span<const uint8_t> icc) {
  if (img.empty() || !isValid(img.format())) {
    throw CodecException(CodecErrorCode::InvalidArgument, "cannot encode an empty image");
  }
  EncodeResult result;
  // libpng writes any profile but validates it when reading: keep the profile only if the output reads back with it.
  for (bool withIcc : {!icc.empty(), false}) {
    Writer w;
    if (!write(w, img, icc.data(), withIcc ? icc.size() : 0)) {
      if (w.outOfMemory) {
        throw CodecException(CodecErrorCode::OutOfMemory, "PNG output buffer");
      }
      if (!withIcc) { // nothing left to drop: a genuine failure
        fail(CodecErrorCode::EncodeFailed, w.err, "PNG encode");
      }
      continue;
    }
    if (withIcc) {
      MemoryReader check(w.out);
      if (!iccReadsBack(check)) {
        continue;
      }
    }
    result.bytes = std::move(w.out);
    result.iccDropped = !icc.empty() && !withIcc;
    return result;
  }
  throw CodecException(CodecErrorCode::EncodeFailed, "PNG encode failed"); // not reached
}

} // namespace transcode
