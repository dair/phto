// image_probe — independent output checker for the live transcode test (plan 0027 §3).
//
// Links libjpeg and libpng only. It deliberately does NOT use transcode/ (no pipeline, no EXIF reader): the
// live-server test must judge the daemon's output with code that shares nothing with it.
//
//   image_probe info   <file>                       key=value report: format, size, components, progressive,
//                                                   ICC length/hash, marker or chunk list, leaked metadata
//   image_probe icc    <file> <out>                 write the embedded ICC profile (exit 1 if none)
//   image_probe pixel  <file> <fx> <fy>             "r g b a" of the pixel at fractions (0..1) of width/height
//   image_probe region <file> <fx0> <fy0> <fx1> <fy1>   mean "r g b a" of a rectangle (fractions)
//
// Exit codes: 0 ok, 1 not a decodable JPEG/PNG (prints error=...), 2 usage.

#include <png.h>

#include <algorithm>
#include <csetjmp>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

extern "C" {
#include <jpeglib.h>
}

namespace {

using Bytes = std::vector<uint8_t>;

struct Raster {
  uint32_t width{0};
  uint32_t height{0};
  Bytes rgba; ///< 8-bit RGBA, rows top to bottom
};

struct Report {
  std::string format;
  uint32_t width{0};
  uint32_t height{0};
  int components{0};
  std::string color;
  std::string sampling{"none"}; ///< JPEG: h x v sampling factor per component
  bool progressive{false};
  bool interlaced{false};
  bool alpha{false};
  std::vector<std::string> markers;
  std::set<std::string> metadata;
  Bytes icc;
};

Bytes readFile(const std::string& path) {
  std::ifstream in{path, std::ios::binary};
  if (!in) {
    throw std::runtime_error("cannot open " + path);
  }
  return Bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

uint32_t be32(const uint8_t* p) {
  return (uint32_t{p[0]} << 24) | (uint32_t{p[1]} << 16) | (uint32_t{p[2]} << 8) | uint32_t{p[3]};
}

uint64_t fnv64(const Bytes& data) {
  uint64_t h = 1469598103934665603ULL;
  for (const auto b : data) {
    h ^= b;
    h *= 1099511628211ULL;
  }
  return h;
}

std::string printable(const uint8_t* p, size_t n) {
  std::string s;
  for (size_t i = 0; i < n && p[i] != 0 && s.size() < 24; ++i) {
    s += (p[i] >= 32 && p[i] < 127 && p[i] != ',' && p[i] != '=') ? static_cast<char>(p[i]) : '?';
  }
  return s;
}

// ---- JPEG --------------------------------------------------------------------------------------------------------

/// Walks every marker of the file, including those between progressive scans (entropy data is skipped by looking for
/// 0xFF followed by a real marker code).
void scanJpegMarkers(const Bytes& d, Report& r) {
  if (d.size() < 4 || d[0] != 0xFF || d[1] != 0xD8) {
    throw std::runtime_error("not a JPEG (no SOI)");
  }
  r.markers.push_back("SOI");
  std::map<int, Bytes> iccChunks;
  size_t i = 2;
  while (i + 1 < d.size()) {
    if (d[i] != 0xFF) {
      ++i; // entropy-coded data
      continue;
    }
    const uint8_t m = d[i + 1];
    if (m == 0x00 || m == 0xFF || (m >= 0xD0 && m <= 0xD7)) {
      i += (m == 0xFF) ? 1 : 2;
      continue;
    }
    if (m == 0xD9) {
      r.markers.push_back("EOI");
      break;
    }
    if (m == 0x01 || m == 0xD8) {
      i += 2;
      continue;
    }
    if (i + 4 > d.size()) {
      throw std::runtime_error("truncated marker");
    }
    const size_t len = (size_t{d[i + 2]} << 8) | d[i + 3];
    if (len < 2 || i + 2 + len > d.size()) {
      throw std::runtime_error("bad marker length");
    }
    const uint8_t* payload = d.data() + i + 4;
    const size_t plen = len - 2;
    std::string name;
    if (m >= 0xE0 && m <= 0xEF) {
      const int n = m - 0xE0;
      std::string ident = printable(payload, plen);
      if (n == 1 && ident.rfind("http://ns.adobe.com/xap", 0) == 0) {
        ident = "XMP";
      }
      name = "APP" + std::to_string(n) + ":" + ident;
      const bool allowed = name == "APP0:JFIF" || name == "APP2:ICC_PROFILE" || name == "APP14:Adobe";
      if (!allowed) {
        r.metadata.insert(name);
      }
      if (name == "APP2:ICC_PROFILE" && plen > 14) {
        iccChunks[payload[12]] = Bytes(payload + 14, payload + plen);
      }
    } else if (m == 0xFE) {
      name = "COM";
      r.metadata.insert(name);
    } else if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) {
      name = "SOF" + std::to_string(m - 0xC0);
      if (m == 0xC2) {
        r.progressive = true;
      }
    } else if (m == 0xDB) {
      name = "DQT";
    } else if (m == 0xC4) {
      name = "DHT";
    } else if (m == 0xDA) {
      name = "SOS";
    } else if (m == 0xDD) {
      name = "DRI";
    } else {
      char buf[16];
      std::snprintf(buf, sizeof buf, "FF%02X", m);
      name = buf;
    }
    r.markers.push_back(name);
    i += 2 + len;
  }
  for (const auto& [seq, chunk] : iccChunks) {
    r.icc.insert(r.icc.end(), chunk.begin(), chunk.end());
  }
}

struct JpegErr {
  jpeg_error_mgr base;
  std::jmp_buf jump;
};

extern "C" void jpegErrorExit(j_common_ptr cinfo) {
  std::longjmp(reinterpret_cast<JpegErr*>(cinfo->err)->jump, 1);
}

const char* jpegColorName(J_COLOR_SPACE cs) {
  switch (cs) {
    case JCS_GRAYSCALE:
      return "gray";
    case JCS_RGB:
      return "rgb";
    case JCS_YCbCr:
      return "ycbcr";
    case JCS_CMYK:
      return "cmyk";
    case JCS_YCCK:
      return "ycck";
    default:
      return "other";
  }
}

/// Header facts through libjpeg, plus the pixels when `raster` is non-null. Returns false on a libjpeg error.
bool jpegDecode(const Bytes& data, Report* report, Raster* raster) {
  jpeg_decompress_struct cinfo{};
  JpegErr err{};
  cinfo.err = jpeg_std_error(&err.base);
  err.base.error_exit = jpegErrorExit;
  err.base.output_message = [](j_common_ptr) {
  };
  Bytes row;
  if (setjmp(err.jump) != 0) {
    jpeg_destroy_decompress(&cinfo);
    return false;
  }
  jpeg_create_decompress(&cinfo);
  jpeg_mem_src(&cinfo, data.data(), data.size());
  jpeg_read_header(&cinfo, TRUE);
  if (report != nullptr) {
    report->format = "jpeg";
    report->width = cinfo.image_width;
    report->height = cinfo.image_height;
    report->components = cinfo.num_components;
    report->color = jpegColorName(cinfo.jpeg_color_space);
    report->sampling.clear();
    for (int c = 0; c < cinfo.num_components; ++c) {
      report->sampling += (c == 0 ? "" : ",") + std::to_string(cinfo.comp_info[c].h_samp_factor) + "x" +
                          std::to_string(cinfo.comp_info[c].v_samp_factor);
    }
    if (cinfo.progressive_mode != 0) {
      report->progressive = true;
    }
  }
  if (raster != nullptr) {
    cinfo.out_color_space = JCS_RGB;
    jpeg_start_decompress(&cinfo);
    raster->width = cinfo.output_width;
    raster->height = cinfo.output_height;
    raster->rgba.assign(size_t{raster->width} * raster->height * 4, 255);
    row.resize(size_t{cinfo.output_width} * 3);
    while (cinfo.output_scanline < cinfo.output_height) {
      const auto y = cinfo.output_scanline;
      JSAMPROW rows[] = {row.data()};
      jpeg_read_scanlines(&cinfo, rows, 1);
      for (uint32_t x = 0; x < raster->width; ++x) {
        std::memcpy(&raster->rgba[(size_t{y} * raster->width + x) * 4], &row[size_t{x} * 3], 3);
      }
    }
    jpeg_finish_decompress(&cinfo);
  }
  jpeg_destroy_decompress(&cinfo);
  return true;
}

// ---- PNG ---------------------------------------------------------------------------------------------------------

void scanPngChunks(const Bytes& d, Report& r) {
  static const uint8_t SIG[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  if (d.size() < 8 || std::memcmp(d.data(), SIG, 8) != 0) {
    throw std::runtime_error("not a PNG (bad signature)");
  }
  static const std::set<std::string> META{"tEXt", "zTXt", "iTXt", "eXIf", "tIME"};
  size_t i = 8;
  while (i + 12 <= d.size()) {
    const size_t len = be32(&d[i]);
    const std::string type(reinterpret_cast<const char*>(&d[i + 4]), 4);
    if (i + 12 + len > d.size()) {
      throw std::runtime_error("truncated chunk " + type);
    }
    if (r.markers.empty() || r.markers.back() != type) {
      r.markers.push_back(type);
    }
    if (META.count(type) != 0) {
      r.metadata.insert(type);
    }
    i += 12 + len;
    if (type == "IEND") {
      break;
    }
  }
}

bool pngDecode(const Bytes& data, Report* report, Raster* raster) {
  png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
  png_infop info = png_create_info_struct(png);

  struct Cursor {
    const Bytes* data;
    size_t pos;
  } cursor{&data, 0};

  Bytes pixels;
  std::vector<png_bytep> rows;
  if (setjmp(png_jmpbuf(png)) != 0) {
    png_destroy_read_struct(&png, &info, nullptr);
    return false;
  }
  png_set_read_fn(png, &cursor, [](png_structp p, png_bytep out, png_size_t n) {
    auto* c = static_cast<Cursor*>(png_get_io_ptr(p));
    if (c->pos + n > c->data->size()) {
      png_error(p, "short read");
    }
    std::memcpy(out, c->data->data() + c->pos, n);
    c->pos += n;
  });
  png_read_info(png, info);
  const uint32_t w = png_get_image_width(png, info);
  const uint32_t h = png_get_image_height(png, info);
  const int colorType = png_get_color_type(png, info);
  if (report != nullptr) {
    report->format = "png";
    report->width = w;
    report->height = h;
    static const std::map<int, const char*> NAMES{
      {PNG_COLOR_TYPE_GRAY, "gray"},
      {PNG_COLOR_TYPE_GRAY_ALPHA, "graya"},
      {PNG_COLOR_TYPE_RGB, "rgb"},
      {PNG_COLOR_TYPE_RGB_ALPHA, "rgba"},
      {PNG_COLOR_TYPE_PALETTE, "palette"}
    };
    report->color = NAMES.at(colorType);
    report->components = png_get_channels(png, info);
    report->interlaced = png_get_interlace_type(png, info) != PNG_INTERLACE_NONE;
    report->alpha = (colorType & PNG_COLOR_MASK_ALPHA) != 0 || png_get_valid(png, info, PNG_INFO_tRNS) != 0;
    png_charp name = nullptr;
    int compression = 0;
    png_bytep profile = nullptr;
    png_uint_32 profileLen = 0;
    if (png_get_iCCP(png, info, &name, &compression, &profile, &profileLen) != 0 && profile != nullptr) {
      report->icc.assign(profile, profile + profileLen);
    }
  }
  if (raster != nullptr) {
    png_set_expand(png);
    png_set_strip_16(png);
    png_set_gray_to_rgb(png);
    png_set_filler(png, 0xFF, PNG_FILLER_AFTER); // no-op when an alpha channel exists
    png_read_update_info(png, info);
    raster->width = w;
    raster->height = h;
    pixels.resize(size_t{w} * h * 4);
    rows.resize(h);
    for (uint32_t y = 0; y < h; ++y) {
      rows[y] = pixels.data() + size_t{y} * w * 4;
    }
    png_read_image(png, rows.data());
    raster->rgba = pixels;
  }
  png_destroy_read_struct(&png, &info, nullptr);
  return true;
}

// ---- commands ----------------------------------------------------------------------------------------------------

bool isJpeg(const Bytes& d) {
  return d.size() > 2 && d[0] == 0xFF && d[1] == 0xD8;
}

Report inspect(const Bytes& data) {
  Report r;
  if (isJpeg(data)) {
    scanJpegMarkers(data, r);
    if (!jpegDecode(data, &r, nullptr)) {
      throw std::runtime_error("libjpeg rejected the header");
    }
  } else {
    scanPngChunks(data, r);
    if (!pngDecode(data, &r, nullptr)) {
      throw std::runtime_error("libpng rejected the header");
    }
  }
  return r;
}

Raster decode(const Bytes& data) {
  Raster ras;
  const bool ok = isJpeg(data) ? jpegDecode(data, nullptr, &ras) : pngDecode(data, nullptr, &ras);
  if (!ok || ras.rgba.empty()) {
    throw std::runtime_error("pixel decode failed");
  }
  return ras;
}

std::string join(const std::vector<std::string>& v) {
  std::string s;
  for (const auto& e : v) {
    s += (s.empty() ? "" : ",") + e;
  }
  return s;
}

void printInfo(const Report& r) {
  std::cout << "format=" << r.format << "\nwidth=" << r.width << "\nheight=" << r.height
            << "\ncomponents=" << r.components << "\ncolor=" << r.color << "\nsampling=" << r.sampling
            << "\nprogressive=" << (r.progressive ? 1 : 0) << "\ninterlaced=" << (r.interlaced ? 1 : 0)
            << "\nalpha=" << (r.alpha ? 1 : 0) << "\nicc_len=" << r.icc.size() << "\nicc_fnv64=" << std::hex
            << fnv64(r.icc) << std::dec << "\nmarkers=" << join(r.markers) << "\nmetadata=";
  if (r.metadata.empty()) {
    std::cout << "none";
  } else {
    std::cout << join(std::vector<std::string>(r.metadata.begin(), r.metadata.end()));
  }
  std::cout << '\n';
}

void printRegion(const Raster& ras, double fx0, double fy0, double fx1, double fy1) {
  const auto clampX = [&](double f) {
    return std::min<uint32_t>(ras.width - 1, static_cast<uint32_t>(f * ras.width));
  };
  const auto clampY = [&](double f) {
    return std::min<uint32_t>(ras.height - 1, static_cast<uint32_t>(f * ras.height));
  };
  const uint32_t x0 = clampX(fx0), y0 = clampY(fy0);
  const uint32_t x1 = std::max(x0, clampX(fx1)), y1 = std::max(y0, clampY(fy1));
  uint64_t sum[4] = {0, 0, 0, 0};
  uint64_t n = 0;
  for (uint32_t y = y0; y <= y1; ++y) {
    for (uint32_t x = x0; x <= x1; ++x) {
      for (int c = 0; c < 4; ++c) {
        sum[c] += ras.rgba[(size_t{y} * ras.width + x) * 4 + c];
      }
      ++n;
    }
  }
  std::cout << sum[0] / n << ' ' << sum[1] / n << ' ' << sum[2] / n << ' ' << sum[3] / n << '\n';
}

int usage() {
  std::cerr << "usage: image_probe info <file> | icc <file> <out> | pixel <file> <fx> <fy> | "
               "region <file> <fx0> <fy0> <fx1> <fy1>\n";
  return 2;
}

} // namespace

int main(int argc, char** argv) {
  if (argc < 3) {
    return usage();
  }
  const std::string cmd = argv[1];
  try {
    const Bytes data = readFile(argv[2]);
    if (cmd == "info" && argc == 3) {
      printInfo(inspect(data));
    } else if (cmd == "icc" && argc == 4) {
      const Report r = inspect(data);
      if (r.icc.empty()) {
        return 1;
      }
      std::ofstream out{argv[3], std::ios::binary};
      out.write(reinterpret_cast<const char*>(r.icc.data()), static_cast<std::streamsize>(r.icc.size()));
    } else if (cmd == "pixel" && argc == 5) {
      const double fx = std::stod(argv[3]);
      const double fy = std::stod(argv[4]);
      printRegion(decode(data), fx, fy, fx, fy);
    } else if (cmd == "region" && argc == 7) {
      printRegion(decode(data), std::stod(argv[3]), std::stod(argv[4]), std::stod(argv[5]), std::stod(argv[6]));
    } else {
      return usage();
    }
  } catch (const std::exception& e) {
    std::cout << "error=" << e.what() << '\n';
    return 1;
  }
  return 0;
}
