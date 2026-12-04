// image_make — synthetic fixture generator for the live transcode test (plan 0027 §3).
//
// Writes asymmetric four-quadrant images (top-left red, top-right green, bottom-left blue, bottom-right yellow, in
// STORED pixel space) so orientation, no-upscale and downscale are checkable by sampling interior regions. Links
// libjpeg and libpng only; nothing here uses transcode/.
//
//   image_make jpeg <out> <w> <h> [--orient N] [--big-endian] [--progressive] [--gps] [--xmp] [--com]
//                                 [--icc FILE] [--icc-chunk BYTES]
//   image_make png  <out> <w> <h> [--alpha] [--text] [--exif] [--interlace] [--icc FILE]
//   image_make icc  <out> [--tag TEXT]          minimal valid RGB display profile (distinct per --tag)
//
// --orient writes an EXIF orientation tag (1..8); --gps/--xmp/--com/--text/--exif add the metadata the daemon must
// strip. The markers PhtoTestCam, PhtoXmpMarker, PhtoComment and PhtoTextMarker identify them in the output.
//
// Quadrant colours (stored space): TL (220,30,30)  TR (30,200,30)  BL (30,30,220)  BR (230,230,30).
// PNG --alpha: TL alpha 255, TR alpha 128, BL alpha 255, BR alpha 0 (fully transparent, saturated hidden RGB).

#include <png.h>

#include <algorithm>
#include <csetjmp>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

extern "C" {
#include <jpeglib.h>
}

namespace {

using Bytes = std::vector<uint8_t>;

struct Options {
  int orient{0};
  bool bigEndian{false};
  bool progressive{false};
  bool gps{false};
  bool xmp{false};
  bool com{false};
  bool alpha{false};
  bool text{false};
  bool exif{false};
  bool interlace{false};
  std::string iccFile;
  size_t iccChunk{60000};
  std::string tag{"default"};
};

struct Rgba {
  uint8_t r, g, b, a;
};

Rgba quadrant(uint32_t x, uint32_t y, uint32_t w, uint32_t h, bool alpha) {
  const bool right = x >= w / 2;
  const bool bottom = y >= h / 2;
  if (!right && !bottom) {
    return {220, 30, 30, 255};
  }
  if (right && !bottom) {
    return {30, 200, 30, static_cast<uint8_t>(alpha ? 128 : 255)};
  }
  if (!right && bottom) {
    return {30, 30, 220, 255};
  }
  return {230, 230, 30, static_cast<uint8_t>(alpha ? 0 : 255)};
}

Bytes readFile(const std::string& path) {
  std::ifstream in{path, std::ios::binary};
  if (!in) {
    throw std::runtime_error("cannot open " + path);
  }
  return Bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void put16(Bytes& b, uint32_t v, bool big) {
  if (big) {
    b.push_back(static_cast<uint8_t>(v >> 8));
    b.push_back(static_cast<uint8_t>(v));
  } else {
    b.push_back(static_cast<uint8_t>(v));
    b.push_back(static_cast<uint8_t>(v >> 8));
  }
}

void put32(Bytes& b, uint32_t v, bool big) {
  if (big) {
    put16(b, v >> 16, true);
    put16(b, v & 0xFFFF, true);
  } else {
    put16(b, v & 0xFFFF, false);
    put16(b, v >> 16, false);
  }
}

void putStr(Bytes& b, const std::string& s) {
  b.insert(b.end(), s.begin(), s.end());
}

/// TIFF block (no "Exif\0\0" prefix): IFD0 with Make (string), Orientation (optional) and GPSInfo (optional).
Bytes buildTiff(const Options& o) {
  const bool big = o.bigEndian;
  Bytes t;
  putStr(t, big ? "MM" : "II");
  put16(t, 42, big);
  put32(t, 8, big);
  const std::string make = "PhtoTestCam"; // 11 chars + NUL = 12
  const uint32_t entries = 1 + (o.orient > 0 ? 1 : 0) + (o.gps ? 1 : 0);
  const uint32_t ifd0Size = 2 + entries * 12 + 4;
  const uint32_t makeOffset = 8 + ifd0Size;
  const uint32_t gpsIfdOffset = makeOffset + 12;
  put16(t, entries, big);
  put16(t, 0x010F, big); // Make, ASCII
  put16(t, 2, big);
  put32(t, 12, big);
  put32(t, makeOffset, big);
  if (o.orient > 0) {
    put16(t, 0x0112, big); // Orientation, SHORT
    put16(t, 3, big);
    put32(t, 1, big);
    put16(t, static_cast<uint32_t>(o.orient), big);
    put16(t, 0, big);
  }
  if (o.gps) {
    put16(t, 0x8825, big); // GPSInfo, LONG
    put16(t, 4, big);
    put32(t, 1, big);
    put32(t, gpsIfdOffset, big);
  }
  put32(t, 0, big); // next IFD
  putStr(t, make);
  t.push_back(0);
  if (o.gps) {
    const uint32_t ratOffset = gpsIfdOffset + 2 + 2 * 12 + 4;
    put16(t, 2, big);
    put16(t, 0x0001, big); // GPSLatitudeRef = "N"
    put16(t, 2, big);
    put32(t, 2, big);
    t.push_back('N');
    t.push_back(0);
    t.push_back(0);
    t.push_back(0);
    put16(t, 0x0002, big); // GPSLatitude = 3 rationals
    put16(t, 5, big);
    put32(t, 3, big);
    put32(t, ratOffset, big);
    put32(t, 0, big);
    for (const uint32_t v : {51U, 1U, 30U, 1U, 0U, 1U}) {
      put32(t, v, big);
    }
  }
  return t;
}

// ---- ICC ---------------------------------------------------------------------------------------------------------

Bytes buildIcc(const std::string& tag) {
  struct Tag {
    const char* sig;
    Bytes data;
  };

  const auto xyz = [](int32_t x, int32_t y, int32_t z) {
    Bytes b;
    putStr(b, "XYZ ");
    put32(b, 0, true);
    for (const int32_t v : {x, y, z}) {
      put32(b, static_cast<uint32_t>(v), true);
    }
    return b;
  };
  Bytes curv;
  putStr(curv, "curv");
  put32(curv, 0, true);
  put32(curv, 1, true);
  put16(curv, 0x0233, true); // gamma 2.2 as u8Fixed8
  put16(curv, 0, true);      // pad to 4
  Bytes cprt;
  putStr(cprt, "text");
  put32(cprt, 0, true);
  putStr(cprt, "phto-test-profile-" + tag);
  cprt.push_back(0);
  while (cprt.size() % 4 != 0) {
    cprt.push_back(0);
  }
  const std::vector<Tag> tags = {
    {"cprt", cprt},
    {"wtpt", xyz(0x0000F6D6, 0x00010000, 0x0000D32D)},
    {"rXYZ", xyz(0x00006FA2, 0x000038F5, 0x00000390)},
    {"gXYZ", xyz(0x00006299, 0x0000B785, 0x000018DA)},
    {"bXYZ", xyz(0x000024A0, 0x00000F84, 0x0000B6CF)},
    {"rTRC", curv},
  };
  const uint32_t count = static_cast<uint32_t>(tags.size()) + 2; // gTRC, bTRC share rTRC
  uint32_t offset = 128 + 4 + count * 12;
  Bytes table;
  Bytes body;
  uint32_t trcOffset = 0;
  for (const auto& t : tags) {
    putStr(table, t.sig);
    put32(table, offset, true);
    put32(table, static_cast<uint32_t>(t.data.size()), true);
    if (std::strcmp(t.sig, "rTRC") == 0) {
      trcOffset = offset;
    }
    body.insert(body.end(), t.data.begin(), t.data.end());
    offset += static_cast<uint32_t>(t.data.size());
  }
  for (const char* sig : {"gTRC", "bTRC"}) {
    putStr(table, sig);
    put32(table, trcOffset, true);
    put32(table, static_cast<uint32_t>(curv.size()), true);
  }
  Bytes p;
  put32(p, 128 + 4 + static_cast<uint32_t>(table.size() + body.size()), true);
  put32(p, 0, true);          // preferred CMM
  put32(p, 0x02100000, true); // v2.1
  putStr(p, "mntr");
  putStr(p, "RGB ");
  putStr(p, "XYZ ");
  put16(p, 2024, true);
  for (int i = 0; i < 5; ++i) {
    put16(p, i == 0 || i == 1 ? 1 : 0, true); // 2024-01-01 00:00:00
  }
  putStr(p, "acsp");
  put32(p, 0, true); // platform
  put32(p, 0, true); // flags
  put32(p, 0, true); // manufacturer
  put32(p, 0, true); // model
  put32(p, 0, true);
  put32(p, 0, true); // attributes
  put32(p, 0, true); // intent
  put32(p, 0x0000F6D6, true);
  put32(p, 0x00010000, true);
  put32(p, 0x0000D32D, true); // illuminant D50
  put32(p, 0, true);          // creator
  p.resize(128, 0);
  put32(p, count, true);
  p.insert(p.end(), table.begin(), table.end());
  p.insert(p.end(), body.begin(), body.end());
  return p;
}

// ---- JPEG --------------------------------------------------------------------------------------------------------

void writeJpeg(const std::string& path, uint32_t w, uint32_t h, const Options& o) {
  FILE* f = std::fopen(path.c_str(), "wb");
  if (f == nullptr) {
    throw std::runtime_error("cannot create " + path);
  }
  jpeg_compress_struct c{};
  jpeg_error_mgr err{};
  c.err = jpeg_std_error(&err);
  jpeg_create_compress(&c);
  jpeg_stdio_dest(&c, f);
  c.image_width = w;
  c.image_height = h;
  c.input_components = 3;
  c.in_color_space = JCS_RGB;
  jpeg_set_defaults(&c);
  jpeg_set_quality(&c, 92, TRUE);
  if (o.progressive) {
    jpeg_simple_progression(&c);
  }
  jpeg_start_compress(&c, TRUE);
  if (o.orient > 0 || o.gps) {
    Bytes exif;
    putStr(exif, std::string("Exif\0\0", 6));
    const Bytes tiff = buildTiff(o);
    exif.insert(exif.end(), tiff.begin(), tiff.end());
    jpeg_write_marker(&c, JPEG_APP0 + 1, exif.data(), static_cast<unsigned>(exif.size()));
  }
  if (o.xmp) {
    const std::string xmp = std::string("http://ns.adobe.com/xap/1.0/\0", 29) +
                            "<?xpacket begin?><x:xmpmeta>PhtoXmpMarker</x:xmpmeta><?xpacket end?>";
    jpeg_write_marker(
      &c, JPEG_APP0 + 1, reinterpret_cast<const JOCTET*>(xmp.data()), static_cast<unsigned>(xmp.size())
    );
  }
  if (o.com) {
    const std::string com = "PhtoComment";
    jpeg_write_marker(&c, JPEG_COM, reinterpret_cast<const JOCTET*>(com.data()), static_cast<unsigned>(com.size()));
  }
  if (!o.iccFile.empty()) {
    const Bytes icc = readFile(o.iccFile);
    const size_t chunks = (icc.size() + o.iccChunk - 1) / o.iccChunk;
    for (size_t i = 0; i < chunks; ++i) {
      const size_t n = std::min(o.iccChunk, icc.size() - i * o.iccChunk);
      Bytes m;
      putStr(m, std::string("ICC_PROFILE\0", 12));
      m.push_back(static_cast<uint8_t>(i + 1));
      m.push_back(static_cast<uint8_t>(chunks));
      m.insert(
        m.end(), icc.begin() + static_cast<long>(i * o.iccChunk), icc.begin() + static_cast<long>(i * o.iccChunk + n)
      );
      jpeg_write_marker(&c, JPEG_APP0 + 2, m.data(), static_cast<unsigned>(m.size()));
    }
  }
  Bytes row(size_t{w} * 3);
  while (c.next_scanline < h) {
    for (uint32_t x = 0; x < w; ++x) {
      const Rgba px = quadrant(x, c.next_scanline, w, h, false);
      row[size_t{x} * 3] = px.r;
      row[size_t{x} * 3 + 1] = px.g;
      row[size_t{x} * 3 + 2] = px.b;
    }
    JSAMPROW rows[] = {row.data()};
    jpeg_write_scanlines(&c, rows, 1);
  }
  jpeg_finish_compress(&c);
  jpeg_destroy_compress(&c);
  std::fclose(f);
}

// ---- PNG ---------------------------------------------------------------------------------------------------------

void writePng(const std::string& path, uint32_t w, uint32_t h, const Options& o) {
  FILE* f = std::fopen(path.c_str(), "wb");
  if (f == nullptr) {
    throw std::runtime_error("cannot create " + path);
  }
  png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
  png_infop info = png_create_info_struct(png);
  if (setjmp(png_jmpbuf(png)) != 0) { // generator only: a libpng failure aborts it
    std::fclose(f);
    throw std::runtime_error("libpng write failed");
  }
  png_init_io(png, f);
  png_set_IHDR(
    png,
    info,
    w,
    h,
    8,
    o.alpha ? PNG_COLOR_TYPE_RGB_ALPHA : PNG_COLOR_TYPE_RGB,
    o.interlace ? PNG_INTERLACE_ADAM7 : PNG_INTERLACE_NONE,
    PNG_COMPRESSION_TYPE_DEFAULT,
    PNG_FILTER_TYPE_DEFAULT
  );
  Bytes icc;
  if (!o.iccFile.empty()) {
    icc = readFile(o.iccFile);
    png_set_iCCP(png, info, "phto-test", PNG_COMPRESSION_TYPE_BASE, icc.data(), static_cast<png_uint_32>(icc.size()));
  }
  png_text text{};
  char key[] = "Comment";
  char val[] = "PhtoTextMarker";
  if (o.text) {
    text.compression = PNG_TEXT_COMPRESSION_NONE;
    text.key = key;
    text.text = val;
    text.text_length = std::strlen(val);
    png_set_text(png, info, &text, 1);
  }
  Bytes exif;
  if (o.exif) {
    Options eo = o;
    eo.orient = o.orient > 0 ? o.orient : 6;
    eo.gps = true;
    exif = buildTiff(eo);
    png_set_eXIf_1(png, info, static_cast<png_uint_32>(exif.size()), exif.data());
  }
  png_write_info(png, info);
  const int channels = o.alpha ? 4 : 3;
  const int passes = o.interlace ? png_set_interlace_handling(png) : 1;
  Bytes pixels(size_t{w} * h * static_cast<size_t>(channels));
  for (uint32_t y = 0; y < h; ++y) {
    for (uint32_t x = 0; x < w; ++x) {
      const Rgba px = quadrant(x, y, w, h, o.alpha);
      uint8_t* p = &pixels[(size_t{y} * w + x) * static_cast<size_t>(channels)];
      p[0] = px.r;
      p[1] = px.g;
      p[2] = px.b;
      if (o.alpha) {
        p[3] = px.a;
      }
    }
  }
  for (int pass = 0; pass < passes; ++pass) {
    for (uint32_t y = 0; y < h; ++y) {
      png_write_row(png, &pixels[size_t{y} * w * static_cast<size_t>(channels)]);
    }
  }
  png_write_end(png, info);
  png_destroy_write_struct(&png, &info);
  std::fclose(f);
}

int usage() {
  std::cerr << "usage: image_make jpeg|png <out> <w> <h> [options] | icc <out> [--tag TEXT]\n";
  return 2;
}

bool parseOption(const std::string& a, const std::vector<std::string>& args, size_t& i, Options& o) {
  const auto next = [&]() -> const std::string& {
    if (i + 1 >= args.size()) {
      throw std::runtime_error("missing value for " + a);
    }
    return args[++i];
  };
  if (a == "--orient") {
    o.orient = std::stoi(next());
  } else if (a == "--big-endian") {
    o.bigEndian = true;
  } else if (a == "--progressive") {
    o.progressive = true;
  } else if (a == "--gps") {
    o.gps = true;
  } else if (a == "--xmp") {
    o.xmp = true;
  } else if (a == "--com") {
    o.com = true;
  } else if (a == "--alpha") {
    o.alpha = true;
  } else if (a == "--text") {
    o.text = true;
  } else if (a == "--exif") {
    o.exif = true;
  } else if (a == "--interlace") {
    o.interlace = true;
  } else if (a == "--icc") {
    o.iccFile = next();
  } else if (a == "--icc-chunk") {
    o.iccChunk = std::stoul(next());
  } else if (a == "--tag") {
    o.tag = next();
  } else {
    return false;
  }
  return true;
}

} // namespace

int main(int argc, char** argv) {
  if (argc < 3) {
    return usage();
  }
  const std::vector<std::string> args(argv + 1, argv + argc);
  try {
    Options o;
    const std::string& kind = args[0];
    const bool image = kind == "jpeg" || kind == "png";
    size_t i = image ? 4 : 2;
    if (image && args.size() < 4) {
      return usage();
    }
    for (; i < args.size(); ++i) {
      if (!parseOption(args[i], args, i, o)) {
        return usage();
      }
    }
    if (kind == "jpeg") {
      writeJpeg(args[1], static_cast<uint32_t>(std::stoul(args[2])), static_cast<uint32_t>(std::stoul(args[3])), o);
    } else if (kind == "png") {
      writePng(args[1], static_cast<uint32_t>(std::stoul(args[2])), static_cast<uint32_t>(std::stoul(args[3])), o);
    } else if (kind == "icc") {
      const Bytes icc = buildIcc(o.tag);
      std::ofstream out{args[1], std::ios::binary};
      out.write(reinterpret_cast<const char*>(icc.data()), static_cast<std::streamsize>(icc.size()));
    } else {
      return usage();
    }
  } catch (const std::exception& e) {
    std::cerr << "image_make: " << e.what() << '\n';
    return 1;
  }
  return 0;
}
