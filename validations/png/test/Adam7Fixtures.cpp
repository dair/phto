#include "Adam7Fixtures.h"

#include <png.h>
#include <setjmp.h>
#include <zlib.h>

#include <cstring>
#include <stdexcept>
#include <utility>

namespace adam7 {

namespace {

constexpr uint32_t X_START[7] = {0, 4, 0, 2, 0, 1, 0};
constexpr uint32_t Y_START[7] = {0, 0, 4, 0, 2, 0, 1};
constexpr uint32_t X_INC[7] = {8, 8, 4, 4, 2, 2, 1};
constexpr uint32_t Y_INC[7] = {8, 8, 8, 4, 4, 2, 2};

struct Rng {
  uint32_t state;

  uint8_t next() {
    state = state * 1664525u + 1013904223u;
    return static_cast<uint8_t>(state >> 24);
  }
};

int channelsOf(int colorType) {
  switch (colorType) {
    case PNG_COLOR_TYPE_GRAY:
    case PNG_COLOR_TYPE_PALETTE:
      return 1;
    case PNG_COLOR_TYPE_GRAY_ALPHA:
      return 2;
    case PNG_COLOR_TYPE_RGB:
      return 3;
    default:
      return 4;
  }
}

size_t rowBytesOf(uint32_t width, int colorType, int bitDepth) {
  return (static_cast<size_t>(width) * static_cast<size_t>(channelsOf(colorType)) * static_cast<size_t>(bitDepth) + 7) /
         8;
}

size_t paletteSize(const Spec& s) {
  return static_cast<size_t>(1) << s.bitDepth;
}

Bytes paletteBytes(const Spec& s) {
  Bytes p;
  for (size_t i = 0; i < paletteSize(s); ++i) {
    p.push_back(static_cast<uint8_t>(i * 37));
    p.push_back(static_cast<uint8_t>(i * 91 + 5));
    p.push_back(static_cast<uint8_t>(i * 17 + 9));
  }
  return p;
}

Bytes transBytes(const Spec& s) {
  Bytes t;
  for (size_t i = 0; i < paletteSize(s); ++i) {
    t.push_back(static_cast<uint8_t>(i * 13 + 1));
  }
  return t;
}

void putU32(Bytes& out, uint32_t v) {
  out.push_back(static_cast<uint8_t>(v >> 24));
  out.push_back(static_cast<uint8_t>(v >> 16));
  out.push_back(static_cast<uint8_t>(v >> 8));
  out.push_back(static_cast<uint8_t>(v));
}

uint32_t getU32(const uint8_t* p) {
  return (uint32_t{p[0]} << 24) | (uint32_t{p[1]} << 16) | (uint32_t{p[2]} << 8) | uint32_t{p[3]};
}

struct Chunk {
  std::string type;
  Bytes data;
};

void putChunk(Bytes& out, const std::string& type, const Bytes& data) {
  putU32(out, static_cast<uint32_t>(data.size()));
  out.insert(out.end(), type.begin(), type.end());
  out.insert(out.end(), data.begin(), data.end());
  uLong crc = crc32(0L, reinterpret_cast<const Bytef*>(type.data()), static_cast<uInt>(type.size()));
  if (!data.empty()) { // crc32(crc, nullptr, 0) would reset the checksum
    crc = crc32(crc, data.data(), static_cast<uInt>(data.size()));
  }
  putU32(out, static_cast<uint32_t>(crc));
}

const uint8_t PNG_SIGNATURE[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};

std::vector<Chunk> parseChunks(const Bytes& png) {
  if (png.size() < 8 || std::memcmp(png.data(), PNG_SIGNATURE, 8) != 0) {
    throw std::runtime_error("fixture is not a PNG");
  }
  std::vector<Chunk> chunks;
  size_t pos = 8;
  while (pos + 12 <= png.size()) {
    uint32_t len = getU32(png.data() + pos);
    if (pos + 12 + len > png.size()) {
      throw std::runtime_error("fixture chunk overruns file");
    }
    chunks.push_back(
      {std::string(reinterpret_cast<const char*>(png.data() + pos + 4), 4),
       Bytes(
         png.begin() + static_cast<std::ptrdiff_t>(pos + 8), png.begin() + static_cast<std::ptrdiff_t>(pos + 8 + len)
       )}
    );
    pos += 12 + len;
  }
  return chunks;
}

Bytes serialize(const std::vector<Chunk>& chunks) {
  Bytes out(PNG_SIGNATURE, PNG_SIGNATURE + 8);
  for (const auto& c : chunks) {
    putChunk(out, c.type, c.data);
  }
  return out;
}

Bytes zlibCompress(const Bytes& raw, int level) {
  uLongf n = compressBound(static_cast<uLong>(raw.size()));
  Bytes out(n);
  if (compress2(out.data(), &n, raw.data(), static_cast<uLong>(raw.size()), level) != Z_OK) {
    throw std::runtime_error("compress2 failed");
  }
  out.resize(n);
  return out;
}

void pngWrite(png_structp p, png_bytep d, png_size_t n) {
  auto* v = static_cast<Bytes*>(png_get_io_ptr(p));
  v->insert(v->end(), d, d + n);
}

void pngFlush(png_structp) {}

std::string colourName(const Spec& s) {
  switch (s.colorType) {
    case PNG_COLOR_TYPE_GRAY:
      return "gray";
    case PNG_COLOR_TYPE_GRAY_ALPHA:
      return "graya";
    case PNG_COLOR_TYPE_RGB:
      return "rgb";
    case PNG_COLOR_TYPE_RGBA:
      return "rgba";
    default:
      return s.trns ? "pal+trns" : "pal";
  }
}

} // namespace

std::string Spec::label() const {
  return colourName(*this) + std::to_string(bitDepth) + " " + std::to_string(width) + "x" + std::to_string(height);
}

std::array<PassGeometry, 7> geometry(const Spec& s) {
  std::array<PassGeometry, 7> g{};
  size_t offset = 0;
  for (size_t i = 0; i < 7; ++i) {
    uint32_t pw = s.width > X_START[i] ? (s.width - X_START[i] + X_INC[i] - 1) / X_INC[i] : 0;
    uint32_t ph = s.height > Y_START[i] ? (s.height - Y_START[i] + Y_INC[i] - 1) / Y_INC[i] : 0;
    size_t rb = (pw && ph) ? rowBytesOf(pw, s.colorType, s.bitDepth) : 0;
    size_t size = (pw && ph) ? static_cast<size_t>(ph) * (rb + 1) : 0;
    g[i] = {(pw && ph) ? pw : 0, (pw && ph) ? ph : 0, rb, offset, size};
    offset += size;
  }
  return g;
}

Bytes makeWithLibpng(const Spec& s, bool interlaced, uint32_t seed) {
  const size_t rowBytes = rowBytesOf(s.width, s.colorType, s.bitDepth);
  Bytes img(rowBytes * s.height);
  Rng rng{seed};
  for (auto& b : img) {
    b = rng.next();
  }
  const Bytes pal = paletteBytes(s);
  const Bytes trans = transBytes(s);

  Bytes out;
  png_structp p = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
  png_infop info = png_create_info_struct(p);
  if (setjmp(png_jmpbuf(p))) {
    png_destroy_write_struct(&p, &info);
    return {};
  }
  png_set_write_fn(p, &out, pngWrite, pngFlush);
  png_set_IHDR(
    p,
    info,
    s.width,
    s.height,
    s.bitDepth,
    s.colorType,
    interlaced ? PNG_INTERLACE_ADAM7 : PNG_INTERLACE_NONE,
    PNG_COMPRESSION_TYPE_DEFAULT,
    PNG_FILTER_TYPE_DEFAULT
  );
  if (s.colorType == PNG_COLOR_TYPE_PALETTE) {
    png_color entries[256];
    for (size_t i = 0; i < paletteSize(s); ++i) {
      entries[i] = {pal[i * 3], pal[i * 3 + 1], pal[i * 3 + 2]};
    }
    png_set_PLTE(p, info, entries, static_cast<int>(paletteSize(s)));
    if (s.trns) {
      png_set_tRNS(p, info, trans.data(), static_cast<int>(trans.size()), nullptr);
    }
  }
  png_write_info(p, info);
  const int passes = interlaced ? png_set_interlace_handling(p) : 1;
  for (int pass = 0; pass < passes; ++pass) {
    for (uint32_t y = 0; y < s.height; ++y) {
      png_write_row(p, img.data() + static_cast<size_t>(y) * rowBytes);
    }
  }
  png_write_end(p, info);
  png_destroy_write_struct(&p, &info);
  return out;
}

Bytes makeRaw(const Spec& s, uint32_t seed) {
  const auto g = geometry(s);
  Bytes raw;
  Rng rng{seed};
  for (const auto& pass : g) {
    for (uint32_t row = 0; row < pass.height; ++row) {
      raw.push_back(0); // filter type: none
      for (size_t i = 0; i < pass.rowBytes; ++i) {
        raw.push_back(rng.next());
      }
    }
  }
  return raw;
}

Bytes makeHandBuilt(const Spec& s, const Bytes& raw) {
  std::vector<Chunk> chunks;
  Bytes ihdr;
  putU32(ihdr, s.width);
  putU32(ihdr, s.height);
  ihdr.push_back(static_cast<uint8_t>(s.bitDepth));
  ihdr.push_back(static_cast<uint8_t>(s.colorType));
  ihdr.push_back(0); // compression
  ihdr.push_back(0); // filter
  ihdr.push_back(1); // interlace: Adam7
  chunks.push_back({"IHDR", ihdr});
  if (s.colorType == PNG_COLOR_TYPE_PALETTE) {
    chunks.push_back({"PLTE", paletteBytes(s)});
    if (s.trns) {
      chunks.push_back({"tRNS", transBytes(s)});
    }
  }
  chunks.push_back({"IDAT", zlibCompress(raw, 6)});
  chunks.push_back({"IEND", {}});
  return serialize(chunks);
}

Bytes idatStream(const Bytes& png) {
  Bytes stream;
  for (const auto& c : parseChunks(png)) {
    if (c.type == "IDAT") {
      stream.insert(stream.end(), c.data.begin(), c.data.end());
    }
  }
  return stream;
}

Bytes withIdatStream(const Bytes& png, const Bytes& stream) {
  std::vector<Chunk> out;
  bool placed = false;
  for (auto& c : parseChunks(png)) {
    if (c.type != "IDAT") {
      out.push_back(std::move(c));
    } else if (!placed) {
      out.push_back({"IDAT", stream});
      placed = true;
    }
  }
  return serialize(out);
}

} // namespace adam7
