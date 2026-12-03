#include "JpegCodec.h"

#include <algorithm>
#include <csetjmp>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <vector>

extern "C" {
#include <jpeglib.h>
}

#include "CodecException.h"
#include "Exif.h"
#include "MemoryEstimate.h"

namespace transcode {

namespace {

// libjpeg errors longjmp out of the library, which would skip the destructors of any object living in a frame
// between the setjmp and the failing call. Therefore: every function containing a setjmp (the "stages" below)
// and everything it calls into libjpeg from owns no object with a destructor; all such objects live in
// Reader/Writer, owned by the public entry points, which turn a failed stage into a CodecException.

constexpr size_t MAX_ICC_CHUNK = 65533 - 14; // one APP2 marker: length field and "ICC_PROFILE\0" + 2 bytes
constexpr size_t MAX_ICC_BYTES = 255 * MAX_ICC_CHUNK;
constexpr size_t SCAN_ROWS_BYTES = 128; // per source column: iMCU row coefficients and samples of a streamed decode

struct ErrorManager {
  jpeg_error_mgr pub;
  std::jmp_buf escape;
  char message[JMSG_LENGTH_MAX];
  bool cancelled;
};

/// libjpeg progress hook: polls the sink's cancel check during the long phases and escapes through the error path.
struct CancelHook {
  jpeg_progress_mgr pub;
  Resampler* sink;
};

void onProgress(j_common_ptr cinfo) {
  const auto* hook = reinterpret_cast<CancelHook*>(cinfo->progress);
  if (hook->sink->pollCancel()) {
    auto* em = reinterpret_cast<ErrorManager*>(cinfo->err);
    em->cancelled = true;
    std::longjmp(em->escape, 1);
  }
}

[[noreturn]] void onError(j_common_ptr cinfo) {
  auto* em = reinterpret_cast<ErrorManager*>(cinfo->err);
  (*cinfo->err->format_message)(cinfo, em->message);
  std::longjmp(em->escape, 1);
}

// msg_level < 0 is a data-integrity warning: fatal, like in the validator. Trace messages are dropped.
void onMessage(j_common_ptr cinfo, int level) {
  if (level < 0) {
    onError(cinfo);
  }
}

struct FileCloser {
  void operator()(FILE* f) const noexcept {
    std::fclose(f);
  }
};

using FilePtr = std::unique_ptr<FILE, FileCloser>;

struct FreeDeleter {
  void operator()(void* p) const noexcept {
    std::free(p);
  }
};

struct Reader {
  ErrorManager em{};
  jpeg_decompress_struct cinfo{};
  FilePtr file;                   // file source; null for a memory source
  std::span<const uint8_t> bytes; // memory source (jpeg_mem_src), unused for a file
  bool created{false};
  CancelHook hook{};
  std::vector<uint8_t> row;
  std::vector<uint8_t> rgb;

  explicit Reader(const std::filesystem::path& path)
    : file(std::fopen(path.c_str(), "rb")) {
    if (!file) {
      throw CodecException(CodecErrorCode::OpenFailed, "cannot open " + path.string());
    }
    cinfo.err = jpeg_std_error(&em.pub);
    em.pub.error_exit = onError;
    em.pub.emit_message = onMessage;
  }

  explicit Reader(std::span<const uint8_t> data)
    : bytes(data) {
    cinfo.err = jpeg_std_error(&em.pub);
    em.pub.error_exit = onError;
    em.pub.emit_message = onMessage;
  }

  ~Reader() {
    if (created) {
      jpeg_destroy_decompress(&cinfo);
    }
  }

  Reader(const Reader&) = delete;
  Reader& operator=(const Reader&) = delete;
};

struct Writer {
  ErrorManager em{};
  jpeg_compress_struct cinfo{};
  bool created{false};
  unsigned char* buf{nullptr}; // malloc'd by jpeg_mem_dest
  unsigned long size{0};
  std::vector<uint8_t> row;

  Writer() {
    cinfo.err = jpeg_std_error(&em.pub);
    em.pub.error_exit = onError;
    em.pub.emit_message = onMessage;
  }

  ~Writer() {
    if (created) {
      jpeg_destroy_compress(&cinfo);
    }
    std::free(buf);
  }

  Writer(const Writer&) = delete;
  Writer& operator=(const Writer&) = delete;
};

bool isCmyk(const jpeg_decompress_struct& c) noexcept {
  return c.jpeg_color_space == JCS_CMYK || c.jpeg_color_space == JCS_YCCK;
}

PixelFormat deliveredFormat(const jpeg_decompress_struct& c) {
  switch (c.jpeg_color_space) {
    case JCS_GRAYSCALE:
      return PixelFormat::Gray;
    case JCS_RGB:
    case JCS_YCbCr:
    case JCS_CMYK:
    case JCS_YCCK:
      return PixelFormat::Rgb;
    default:
      throw CodecException(CodecErrorCode::Unsupported, "unsupported JPEG colour space");
  }
}

[[noreturn]] void fail(CodecErrorCode code, const ErrorManager& em, const char* what) {
  throw CodecException(code, std::string(what) + ": " + (em.message[0] ? em.message : "unknown libjpeg error"));
}

// ---- decompress stages (setjmp; no objects with destructors) ----

bool openHeader(Reader& r) {
  if (setjmp(r.em.escape)) {
    return false;
  }
  r.created = true;
  jpeg_create_decompress(&r.cinfo);
  if (r.file) {
    jpeg_stdio_src(&r.cinfo, r.file.get());
  } else {
    jpeg_mem_src(&r.cinfo, r.bytes.data(), r.bytes.size());
  }
  jpeg_save_markers(&r.cinfo, JPEG_APP0 + 1, 0xFFFF);
  jpeg_save_markers(&r.cinfo, JPEG_APP0 + 2, 0xFFFF);
  return jpeg_read_header(&r.cinfo, TRUE) == JPEG_HEADER_OK;
}

bool selectScale(Reader& r, uint8_t scaleNum) {
  if (setjmp(r.em.escape)) {
    return false;
  }
  jpeg_decompress_struct& c = r.cinfo;
  c.scale_num = scaleNum;
  c.scale_denom = 8;
  c.out_color_space = isCmyk(c) ? JCS_CMYK : (c.jpeg_color_space == JCS_GRAYSCALE ? JCS_GRAYSCALE : JCS_RGB);
  jpeg_calc_output_dimensions(&c);
  return true;
}

/// Naive CMYK -> RGB. `adobe`: the samples are stored inverted (255 = no ink), as Photoshop writes them.
void cmykToRgb(const uint8_t* in, uint8_t* out, uint32_t width, bool adobe) noexcept {
  for (uint32_t x = 0; x < width; ++x, in += 4, out += 3) {
    unsigned c = in[0], m = in[1], y = in[2], k = in[3];
    if (!adobe) {
      c = 255 - c;
      m = 255 - m;
      y = 255 - y;
      k = 255 - k;
    }
    out[0] = static_cast<uint8_t>((c * k + 127) / 255);
    out[1] = static_cast<uint8_t>((m * k + 127) / 255);
    out[2] = static_cast<uint8_t>((y * k + 127) / 255);
  }
}

/// Decodes every scanline into `sink`; `status` receives the last push status. Returns false on a libjpeg error.
bool readScanlines(Reader& r, Resampler& sink, ResampleStatus& status) {
  if (setjmp(r.em.escape)) {
    return false;
  }
  jpeg_decompress_struct& c = r.cinfo;
  const bool cmyk = isCmyk(c);
  const bool adobe = c.saw_Adobe_marker != 0;
  const uint32_t width = c.output_width;
  JSAMPROW rows[1] = {r.row.data()};
  jpeg_start_decompress(&c);
  while (c.output_scanline < c.output_height) {
    if (jpeg_read_scanlines(&c, rows, 1) != 1) {
      return false;
    }
    const uint8_t* pixels = r.row.data();
    if (cmyk) {
      cmykToRgb(pixels, r.rgb.data(), width, adobe);
      pixels = r.rgb.data();
    }
    status = sink.pushRow(pixels);
    if (status != ResampleStatus::Ok) {
      return true; // cancelled: the destructor releases the library state
    }
  }
  jpeg_finish_decompress(&c);
  return true;
}

// ---- header description (no libjpeg call that can longjmp) ----

ProbeResult describe(Reader& r) {
  jpeg_decompress_struct& c = r.cinfo;
  ProbeResult p;
  p.width = c.image_width;
  p.height = c.image_height;
  p.format = deliveredFormat(c);
  p.progressive = c.progressive_mode != 0;
  p.cmyk = isCmyk(c);
  for (jpeg_saved_marker_ptr m = c.marker_list; m != nullptr; m = m->next) {
    if (m->marker == JPEG_APP0 + 1 && m->data_length >= 6 && std::memcmp(m->data, "Exif\0\0", 6) == 0) {
      p.orientation = parseJpegExifOrientation({m->data, m->data_length});
      break;
    }
  }
  if (!p.cmyk) {
    JOCTET* raw = nullptr;
    unsigned int len = 0;
    if (jpeg_read_icc_profile(&c, &raw, &len)) { // only walks the saved markers; never raises an error
      const std::unique_ptr<JOCTET, FreeDeleter> icc(raw);
      p.icc.assign(raw, raw + len);
    }
  }
  return p;
}

/// Opens `path` and reads the header; throws on failure.
void open(Reader& r) {
  if (!openHeader(r)) {
    fail(CodecErrorCode::Corrupt, r.em, "JPEG header");
  }
}

// ---- compress stage ----

/// Composites straight-alpha RGBA on white into 3-byte RGB.
void compositeOnWhite(const uint8_t* in, uint8_t* out, uint32_t width) noexcept {
  for (uint32_t x = 0; x < width; ++x, in += 4, out += 3) {
    const unsigned a = in[3];
    for (int i = 0; i < 3; ++i) {
      out[i] = static_cast<uint8_t>((in[i] * a + 255 * (255 - a) + 127) / 255);
    }
  }
}

bool compress(Writer& w, const Image& img, Preset preset, const uint8_t* icc, size_t iccLen) {
  if (setjmp(w.em.escape)) {
    return false;
  }
  jpeg_compress_struct& c = w.cinfo;
  w.created = true;
  jpeg_create_compress(&c);
  jpeg_mem_dest(&c, &w.buf, &w.size);
  const bool gray = img.format() == PixelFormat::Gray;
  c.image_width = img.width();
  c.image_height = img.height();
  c.input_components = gray ? 1 : 3;
  c.in_color_space = gray ? JCS_GRAYSCALE : JCS_RGB;
  jpeg_set_defaults(&c);
  jpeg_set_quality(&c, preset == Preset::Thumb ? 80 : (preset == Preset::Preview ? 85 : 90), TRUE);
  if (!gray) { // 4:2:0
    c.comp_info[0].h_samp_factor = 2;
    c.comp_info[0].v_samp_factor = 2;
    c.comp_info[1].h_samp_factor = 1;
    c.comp_info[1].v_samp_factor = 1;
    c.comp_info[2].h_samp_factor = 1;
    c.comp_info[2].v_samp_factor = 1;
  }
  c.optimize_coding = preset == Preset::Thumb ? TRUE : FALSE;
  if (preset == Preset::Preview) {
    jpeg_simple_progression(&c);
  }
  jpeg_start_compress(&c, TRUE);
  if (iccLen != 0) {
    jpeg_write_icc_profile(&c, icc, static_cast<unsigned int>(iccLen));
  }
  const bool rgba = img.format() == PixelFormat::Rgba;
  while (c.next_scanline < c.image_height) {
    const uint8_t* src = img.row(c.next_scanline);
    if (rgba) {
      compositeOnWhite(src, w.row.data(), img.width());
      src = w.row.data();
    }
    JSAMPROW rows[1] = {const_cast<JSAMPROW>(src)};
    jpeg_write_scanlines(&c, rows, 1);
  }
  jpeg_finish_compress(&c);
  return true;
}

} // namespace

ProbeResult probeJpeg(const std::filesystem::path& path) {
  Reader r(path);
  open(r);
  return describe(r);
}

ProbeResult probeJpeg(std::span<const uint8_t> bytes) {
  Reader r(bytes);
  open(r);
  return describe(r);
}

JpegScale chooseJpegScale(Extent src, Extent dst) noexcept {
  const auto scaled = [](uint32_t dim, unsigned num) {
    return static_cast<uint32_t>((uint64_t{dim} * num + 7) / 8);
  };
  for (unsigned n = 1; n < 8; ++n) {
    if (scaled(src.width, n) >= dst.width && scaled(src.height, n) >= dst.height) {
      return {static_cast<uint8_t>(n), {scaled(src.width, n), scaled(src.height, n)}};
    }
  }
  return {8, src};
}

size_t estimateJpegMemory(const ProbeResult& probe, Extent target) {
  const JpegScale scale = chooseJpegScale(probe.size(), target);
  const size_t components = probe.format == PixelFormat::Gray ? 1 : (probe.cmyk ? 4 : 3);
  const size_t srcPixels = satMul(probe.width, probe.height);
  size_t total = CODEC_OVERHEAD_BYTES;
  total = satAdd(total, satMul(probe.width, SCAN_ROWS_BYTES));
  if (probe.progressive) { // the whole coefficient array: 2 B per sample, 3-6 B per pixel in colour
    total = satAdd(total, satMul(srcPixels, 2 * components));
  }
  total = satAdd(total, satMul(scale.size.width, 4 * components)); // row + CMYK conversion row
  total = satAdd(total, resamplerBytes(scale.size, target, probe.format));
  return satAdd(total, finishBytes(target, probe.format));
}

namespace {

void checkScale(uint8_t scaleNum) {
  if (scaleNum < 1 || scaleNum > 8) {
    throw CodecException(CodecErrorCode::InvalidArgument, "JPEG scale must be 1..8 (over 8)");
  }
}

DecodeResult decodeFrom(Reader& r, uint8_t scaleNum, Resampler& sink) {
  open(r);
  DecodeResult result{};
  result.path = DecodePath::JpegScaled;
  const ProbeResult header = describe(r);
  if (!selectScale(r, scaleNum)) {
    fail(CodecErrorCode::Corrupt, r.em, "JPEG scale");
  }
  const jpeg_decompress_struct& c = r.cinfo;
  result.size = {c.output_width, c.output_height};
  result.scaleNum = scaleNum;
  result.orientation = header.orientation;
  result.icc = header.icc;
  if (sink.srcWidth() != c.output_width || sink.srcHeight() != c.output_height || sink.format() != header.format) {
    throw CodecException(CodecErrorCode::InvalidArgument, "Resampler does not match the scaled JPEG output");
  }
  r.row.resize(size_t{c.output_width} * static_cast<size_t>(c.out_color_components));
  r.rgb.resize(header.cmyk ? size_t{c.output_width} * 3 : 0);
  r.hook.pub.progress_monitor = onProgress;
  r.hook.sink = &sink;
  r.cinfo.progress = &r.hook.pub;
  if (!readScanlines(r, sink, result.status)) {
    if (!r.em.cancelled) {
      fail(CodecErrorCode::Corrupt, r.em, "JPEG decode");
    }
    result.status = ResampleStatus::Cancelled;
  }
  return result;
}

} // namespace

DecodeResult decodeJpeg(const std::filesystem::path& path, uint8_t scaleNum, Resampler& sink) {
  checkScale(scaleNum);
  Reader r(path);
  return decodeFrom(r, scaleNum, sink);
}

DecodeResult decodeJpeg(std::span<const uint8_t> bytes, uint8_t scaleNum, Resampler& sink) {
  checkScale(scaleNum);
  Reader r(bytes);
  return decodeFrom(r, scaleNum, sink);
}

EncodeResult encodeJpeg(const Image& img, Preset preset, std::span<const uint8_t> icc) {
  if (img.empty() || !isValid(img.format())) {
    throw CodecException(CodecErrorCode::InvalidArgument, "cannot encode an empty image");
  }
  EncodeResult result;
  const bool useIcc = !icc.empty() && icc.size() <= MAX_ICC_BYTES;
  result.iccDropped = !icc.empty() && !useIcc;
  Writer w;
  if (img.format() == PixelFormat::Rgba) {
    w.row.resize(size_t{img.width()} * 3);
  }
  if (!compress(w, img, preset, icc.data(), useIcc ? icc.size() : 0)) {
    fail(CodecErrorCode::EncodeFailed, w.em, "JPEG encode");
  }
  result.bytes.assign(w.buf, w.buf + w.size);
  return result;
}

} // namespace transcode
