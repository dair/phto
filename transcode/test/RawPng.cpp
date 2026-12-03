#include "RawPng.h"

#include <png.h>

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace rawcodec {

namespace {

[[noreturn]] void errorFn(png_structp, png_const_charp msg) {
  throw std::runtime_error(std::string("libpng: ") + msg);
}

void warnFn(png_structp, png_const_charp) {}

struct WriteCtx {
  Bytes* out;
};

void writeData(png_structp png, png_bytep data, png_size_t len) {
  auto* ctx = static_cast<WriteCtx*>(png_get_io_ptr(png));
  ctx->out->insert(ctx->out->end(), data, data + len);
}

void flushData(png_structp) {}

struct ReadCtx {
  const Bytes* in;
  std::size_t pos;
};

void readData(png_structp png, png_bytep data, png_size_t len) {
  auto* ctx = static_cast<ReadCtx*>(png_get_io_ptr(png));
  if (ctx->pos + len > ctx->in->size()) {
    png_error(png, "read past end");
  }
  std::memcpy(data, ctx->in->data() + ctx->pos, len);
  ctx->pos += len;
}

struct Writer {
  png_structp png = nullptr;
  png_infop info = nullptr;

  Writer() {
    png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, errorFn, warnFn);
    if (png == nullptr) {
      throw std::runtime_error("png_create_write_struct");
    }
    info = png_create_info_struct(png);
  }

  ~Writer() {
    png_destroy_write_struct(&png, &info);
  }
};

struct Reader {
  png_structp png = nullptr;
  png_infop info = nullptr;

  Reader() {
    png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, errorFn, warnFn);
    if (png == nullptr) {
      throw std::runtime_error("png_create_read_struct");
    }
    info = png_create_info_struct(png);
  }

  ~Reader() {
    png_destroy_read_struct(&png, &info, nullptr);
  }
};

std::uint32_t crc32(const std::uint8_t* p, std::size_t n) {
  std::uint32_t c = 0xFFFFFFFFu;
  for (std::size_t i = 0; i < n; ++i) {
    c ^= p[i];
    for (int k = 0; k < 8; ++k) {
      c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
    }
  }
  return ~c;
}

void putBe32(std::uint8_t* p, std::uint32_t v) {
  p[0] = static_cast<std::uint8_t>(v >> 24);
  p[1] = static_cast<std::uint8_t>(v >> 16);
  p[2] = static_cast<std::uint8_t>(v >> 8);
  p[3] = static_cast<std::uint8_t>(v);
}

} // namespace

Bytes writePng(const PngSpec& s) {
  Writer wr;
  Bytes out;
  WriteCtx ctx{&out};
  png_set_write_fn(wr.png, &ctx, writeData, flushData);
  png_set_IHDR(
    wr.png,
    wr.info,
    static_cast<png_uint_32>(s.w),
    static_cast<png_uint_32>(s.h),
    s.bitDepth,
    s.colorType,
    s.adam7 ? PNG_INTERLACE_ADAM7 : PNG_INTERLACE_NONE,
    PNG_COMPRESSION_TYPE_DEFAULT,
    PNG_FILTER_TYPE_DEFAULT
  );
  if (s.colorType == PNG_PALETTE) {
    std::vector<png_color> pal;
    for (const auto& e : s.palette) {
      pal.push_back({e[0], e[1], e[2]});
    }
    png_set_PLTE(wr.png, wr.info, pal.data(), static_cast<int>(pal.size()));
    if (!s.trnsAlpha.empty()) {
      png_set_tRNS(wr.png, wr.info, s.trnsAlpha.data(), static_cast<int>(s.trnsAlpha.size()), nullptr);
    }
  }
  if (s.colorKey) {
    png_color_16 key{};
    key.gray = s.key[0];
    key.red = s.key[0];
    key.green = s.key[1];
    key.blue = s.key[2];
    png_set_tRNS(wr.png, wr.info, nullptr, 0, &key);
  }
  if (!s.icc.empty()) {
    png_set_iCCP(
      wr.png, wr.info, "ICC", PNG_COMPRESSION_TYPE_BASE, s.icc.data(), static_cast<png_uint_32>(s.icc.size())
    );
  }
  if (!s.exifTiff.empty()) {
    png_set_eXIf_1(
      wr.png, wr.info, static_cast<png_uint_32>(s.exifTiff.size()), const_cast<png_bytep>(s.exifTiff.data())
    );
  }
  if (s.extraChunks) {
    static char key1[] = "Comment";
    static char val1[] = "SECRET-TEXT-CHUNK";
    static char key2[] = "Author";
    static char val2[] = "SECRET-ZTXT-CHUNK";
    static char key3[] = "Location";
    static char val3[] = "SECRET-ITXT-CHUNK";
    png_text t[3] = {};
    t[0].compression = PNG_TEXT_COMPRESSION_NONE;
    t[0].key = key1;
    t[0].text = val1;
    t[1].compression = PNG_TEXT_COMPRESSION_zTXt;
    t[1].key = key2;
    t[1].text = val2;
    t[2].compression = PNG_ITXT_COMPRESSION_NONE;
    t[2].key = key3;
    t[2].text = val3;
    png_set_text(wr.png, wr.info, t, 3);
    png_time tm{};
    tm.year = 2026;
    tm.month = 12;
    tm.day = 3;
    png_set_tIME(wr.png, wr.info, &tm);
    png_set_pHYs(wr.png, wr.info, 2835, 2835, PNG_RESOLUTION_METER);
  }
  png_write_info(wr.png, wr.info);

  const int spp = s.samplesPerPixel();
  const std::size_t rowBytes = (static_cast<std::size_t>(s.w) * spp * s.bitDepth + 7) / 8;
  std::vector<std::uint8_t> packed(rowBytes * static_cast<std::size_t>(s.h), 0);
  for (int y = 0; y < s.h; ++y) {
    std::uint8_t* row = packed.data() + rowBytes * static_cast<std::size_t>(y);
    for (int i = 0; i < s.w * spp; ++i) {
      const std::uint16_t v = s.samples[static_cast<std::size_t>(y) * s.w * spp + i];
      if (s.bitDepth == 16) {
        row[i * 2] = static_cast<std::uint8_t>(v >> 8);
        row[i * 2 + 1] = static_cast<std::uint8_t>(v & 0xFF);
      } else if (s.bitDepth == 8) {
        row[i] = static_cast<std::uint8_t>(v);
      } else {
        const int bit = i * s.bitDepth;
        row[bit / 8] = static_cast<std::uint8_t>(row[bit / 8] | (v << (8 - s.bitDepth - (bit % 8))));
      }
    }
  }
  std::vector<png_bytep> ptrs;
  for (int y = 0; y < s.h; ++y) {
    ptrs.push_back(packed.data() + rowBytes * static_cast<std::size_t>(y));
  }
  png_write_image(wr.png, ptrs.data());
  png_write_end(wr.png, nullptr);
  return out;
}

bool inspectPng(const Bytes& png, PngInfo& out) {
  out = PngInfo{};
  if (png.size() < 8) {
    return false;
  }
  std::size_t p = 8;
  while (p + 12 <= png.size()) {
    const std::size_t len = (static_cast<std::size_t>(png[p]) << 24) | (static_cast<std::size_t>(png[p + 1]) << 16) |
                            (static_cast<std::size_t>(png[p + 2]) << 8) | png[p + 3];
    out.chunks.emplace_back(reinterpret_cast<const char*>(&png[p + 4]), 4);
    p += 12 + len;
  }
  try {
    Reader rd;
    ReadCtx ctx{&png, 0};
    png_set_read_fn(rd.png, &ctx, readData);
    png_read_info(rd.png, rd.info);
    png_uint_32 w = 0;
    png_uint_32 h = 0;
    int bd = 0;
    int ct = 0;
    int il = 0;
    png_get_IHDR(rd.png, rd.info, &w, &h, &bd, &ct, &il, nullptr, nullptr);
    out.width = static_cast<int>(w);
    out.height = static_cast<int>(h);
    out.bitDepth = bd;
    out.colorType = ct;
    out.interlace = il;
    png_charp name = nullptr;
    int comp = 0;
    png_bytep prof = nullptr;
    png_uint_32 plen = 0;
    if (png_get_iCCP(rd.png, rd.info, &name, &comp, &prof, &plen) != 0) {
      out.hasIcc = true;
      out.icc.assign(prof, prof + plen);
    }
  } catch (const std::runtime_error&) {
    return false;
  }
  return true;
}

Img decodePngRaw(const Bytes& png) {
  Reader rd;
  ReadCtx ctx{&png, 0};
  png_set_read_fn(rd.png, &ctx, readData);
  png_read_info(rd.png, rd.info);
  png_uint_32 w = 0;
  png_uint_32 h = 0;
  int bd = 0;
  int ct = 0;
  png_get_IHDR(rd.png, rd.info, &w, &h, &bd, &ct, nullptr, nullptr, nullptr);
  if (bd != 8 || (ct != PNG_GRAY && ct != PNG_RGB && ct != PNG_RGBA)) {
    throw std::runtime_error("decodePngRaw: only 8-bit gray/RGB/RGBA");
  }
  png_set_interlace_handling(rd.png);
  png_read_update_info(rd.png, rd.info);
  Img img;
  img.w = static_cast<int>(w);
  img.h = static_cast<int>(h);
  img.ch = ct == PNG_GRAY ? 1 : (ct == PNG_RGB ? 3 : 4);
  img.px.assign(static_cast<std::size_t>(img.w) * img.h * img.ch, 0);
  std::vector<png_bytep> rows;
  for (int y = 0; y < img.h; ++y) {
    rows.push_back(img.px.data() + static_cast<std::size_t>(y) * img.w * img.ch);
  }
  png_read_image(rd.png, rows.data());
  png_read_end(rd.png, nullptr);
  return img;
}

Bytes patchPngDims(Bytes png, std::uint32_t w, std::uint32_t h) {
  putBe32(&png[16], w);
  putBe32(&png[20], h);
  putBe32(&png[29], crc32(&png[12], 17));
  return png;
}

namespace {

Bytes buildChunk(const char name[5], const Bytes& data) {
  Bytes chunk(12 + data.size(), 0);
  putBe32(&chunk[0], static_cast<std::uint32_t>(data.size()));
  std::memcpy(&chunk[4], name, 4);
  if (!data.empty()) {
    std::memcpy(&chunk[8], data.data(), data.size());
  }
  putBe32(&chunk[8 + data.size()], crc32(&chunk[4], 4 + data.size()));
  return chunk;
}

} // namespace

Bytes insertChunkAfterIhdr(Bytes png, const char name[5], const Bytes& data) {
  const Bytes chunk = buildChunk(name, data);
  png.insert(png.begin() + 33, chunk.begin(), chunk.end()); // signature 8 + IHDR 25
  return png;
}

Bytes insertChunkBeforeIend(Bytes png, const char name[5], const Bytes& data) {
  const Bytes chunk = buildChunk(name, data);
  png.insert(png.end() - 12, chunk.begin(), chunk.end()); // IEND is 12 bytes
  return png;
}

} // namespace rawcodec
