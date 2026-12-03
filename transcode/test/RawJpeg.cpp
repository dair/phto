#include "RawJpeg.h"

#include <jerror.h>
#include <jpeglib.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <stdexcept>

namespace rawcodec {

namespace {

[[noreturn]] void throwingExit(j_common_ptr cinfo) {
  char msg[JMSG_LENGTH_MAX];
  (*cinfo->err->format_message)(cinfo, msg);
  throw std::runtime_error(std::string("libjpeg: ") + msg);
}

void quietMessage(j_common_ptr, int) {}

void setupErr(jpeg_error_mgr& jerr) {
  jerr.error_exit = throwingExit;
  jerr.emit_message = quietMessage;
}

struct Compress {
  jpeg_compress_struct c{};
  jpeg_error_mgr jerr{};
  unsigned char* buf = nullptr;
  unsigned long size = 0;

  Compress() {
    c.err = jpeg_std_error(&jerr);
    setupErr(jerr);
    jpeg_create_compress(&c);
  }

  ~Compress() {
    jpeg_destroy_compress(&c);
    std::free(buf);
  }
};

struct Decompress {
  jpeg_decompress_struct d{};
  jpeg_error_mgr jerr{};

  explicit Decompress(const Bytes& data) {
    d.err = jpeg_std_error(&jerr);
    setupErr(jerr);
    jpeg_create_decompress(&d);
    jpeg_mem_src(&d, data.data(), data.size());
  }

  ~Decompress() {
    jpeg_destroy_decompress(&d);
  }
};

Marker makeMarker(int code, const std::string& header, const Bytes& body) {
  Marker m;
  m.code = code;
  m.payload.assign(header.begin(), header.end());
  m.payload.insert(m.payload.end(), body.begin(), body.end());
  return m;
}

const unsigned LUMA_BASE[64] = {16, 11, 10, 16, 24,  40,  51,  61,  12, 12, 14, 19, 26,  58,  60,  55,
                                14, 13, 16, 24, 40,  57,  69,  56,  14, 17, 22, 29, 51,  87,  80,  62,
                                18, 22, 37, 56, 68,  109, 103, 77,  24, 35, 55, 64, 81,  104, 113, 92,
                                49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99};

} // namespace

Bytes writeJpeg(int w, int h, const RowFn& rows, const JpegOpts& o) {
  Compress cs;
  jpeg_compress_struct& c = cs.c;
  jpeg_mem_dest(&c, &cs.buf, &cs.size);
  c.image_width = static_cast<JDIMENSION>(w);
  c.image_height = static_cast<JDIMENSION>(h);
  switch (o.space) {
    case JpegSpace::Gray:
      c.input_components = 1;
      c.in_color_space = JCS_GRAYSCALE;
      break;
    case JpegSpace::Rgb:
      c.input_components = 3;
      c.in_color_space = JCS_RGB;
      break;
    default:
      c.input_components = 4;
      c.in_color_space = JCS_CMYK;
      break;
  }
  jpeg_set_defaults(&c);
  if (o.space == JpegSpace::Cmyk) {
    jpeg_set_colorspace(&c, JCS_CMYK);
  } else if (o.space == JpegSpace::Ycck) {
    jpeg_set_colorspace(&c, JCS_YCCK);
  }
  if (o.space == JpegSpace::Cmyk || o.space == JpegSpace::Ycck) {
    c.write_Adobe_marker = o.adobeMarker ? TRUE : FALSE;
  }
  jpeg_set_quality(&c, o.quality, TRUE);
  if (o.space == JpegSpace::Rgb || o.space == JpegSpace::Ycck) {
    c.comp_info[0].h_samp_factor = o.sampling;
    c.comp_info[0].v_samp_factor = o.sampling;
    if (o.space == JpegSpace::Ycck) {
      c.comp_info[3].h_samp_factor = o.sampling;
      c.comp_info[3].v_samp_factor = o.sampling;
    }
  }
  if (o.progressive) {
    jpeg_simple_progression(&c);
  }
  c.optimize_coding = (o.optimize || o.progressive) ? TRUE : FALSE;
  jpeg_start_compress(&c, TRUE);
  for (const Marker& m : o.markers) {
    jpeg_write_marker(&c, m.code, m.payload.data(), static_cast<unsigned>(m.payload.size()));
  }
  std::vector<std::uint8_t> row(static_cast<std::size_t>(w) * static_cast<std::size_t>(c.input_components));
  for (int y = 0; y < h; ++y) {
    rows(y, row.data());
    JSAMPROW p = row.data();
    jpeg_write_scanlines(&c, &p, 1);
  }
  jpeg_finish_compress(&c);
  return Bytes(cs.buf, cs.buf + cs.size);
}

Bytes writeJpeg(const Img& img, const JpegOpts& opts) {
  return writeJpeg(
    img.w,
    img.h,
    [&img](int y, std::uint8_t* row) {
      std::memcpy(
        row, img.px.data() + static_cast<std::size_t>(y) * img.w * img.ch, static_cast<std::size_t>(img.w) * img.ch
      );
    },
    opts
  );
}

Marker exifMarker(const Bytes& tiff) {
  return makeMarker(0xE1, std::string("Exif\0\0", 6), tiff);
}

Marker xmpMarker(const std::string& xml) {
  return makeMarker(0xE1, std::string("http://ns.adobe.com/xap/1.0/\0", 29), Bytes(xml.begin(), xml.end()));
}

Marker comMarker(const std::string& text) {
  return makeMarker(0xFE, "", Bytes(text.begin(), text.end()));
}

Marker iptcMarker(const std::string& text) {
  return makeMarker(0xED, std::string("Photoshop 3.0\0", 14), Bytes(text.begin(), text.end()));
}

std::vector<Marker> iccMarkers(const Bytes& icc, std::size_t chunkBytes) {
  std::vector<Marker> out;
  const std::size_t count = (icc.size() + chunkBytes - 1) / chunkBytes;
  for (std::size_t i = 0; i < count; ++i) {
    const std::size_t from = i * chunkBytes;
    const std::size_t len = std::min(chunkBytes, icc.size() - from);
    std::string head("ICC_PROFILE\0", 12);
    head.push_back(static_cast<char>(i + 1));
    head.push_back(static_cast<char>(count));
    out.push_back(makeMarker(0xE2, head, Bytes(icc.begin() + from, icc.begin() + from + len)));
  }
  return out;
}

bool scanMarkers(const Bytes& j, std::vector<FoundMarker>& out) {
  out.clear();
  std::size_t p = 0;
  while (p + 1 < j.size()) {
    if (j[p] != 0xFF) {
      return false;
    }
    while (p + 1 < j.size() && j[p + 1] == 0xFF) {
      ++p; // fill bytes
    }
    if (p + 1 >= j.size()) {
      return false;
    }
    const int code = j[p + 1];
    p += 2;
    FoundMarker m;
    m.code = code;
    if (code == 0xD8 || code == 0x01 || (code >= 0xD0 && code <= 0xD7)) {
      out.push_back(m);
      continue;
    }
    if (code == 0xD9) {
      out.push_back(m);
      return true;
    }
    if (p + 2 > j.size()) {
      return false;
    }
    const std::size_t len = (static_cast<std::size_t>(j[p]) << 8) | j[p + 1];
    if (len < 2 || p + len > j.size()) {
      return false;
    }
    m.payload.assign(j.begin() + static_cast<std::ptrdiff_t>(p + 2), j.begin() + static_cast<std::ptrdiff_t>(p + len));
    out.push_back(m);
    p += len;
    if (code == 0xDA) { // skip entropy-coded data up to the next real marker
      while (p + 1 < j.size()) {
        if (j[p] == 0xFF && j[p + 1] != 0x00 && !(j[p + 1] >= 0xD0 && j[p + 1] <= 0xD7)) {
          break;
        }
        ++p;
      }
    }
  }
  return false;
}

Bytes reassembleIcc(const std::vector<FoundMarker>& markers) {
  static const char TAG[] = "ICC_PROFILE";
  std::map<int, Bytes> chunks;
  for (const FoundMarker& m : markers) {
    if (m.code == 0xE2 && m.payload.size() >= 14 && std::memcmp(m.payload.data(), TAG, 12) == 0) {
      chunks[m.payload[12]] = Bytes(m.payload.begin() + 14, m.payload.end());
    }
  }
  Bytes out;
  for (const auto& kv : chunks) {
    out.insert(out.end(), kv.second.begin(), kv.second.end());
  }
  return out;
}

bool inspectJpeg(const Bytes& jpeg, JpegInfo& out) {
  out = JpegInfo{};
  if (!scanMarkers(jpeg, out.markers)) {
    return false;
  }
  out.icc = reassembleIcc(out.markers);
  try {
    Decompress ds(jpeg);
    jpeg_read_header(&ds.d, TRUE);
    out.width = static_cast<int>(ds.d.image_width);
    out.height = static_cast<int>(ds.d.image_height);
    out.components = ds.d.num_components;
    out.progressive = ds.d.progressive_mode != 0;
    out.jfif = ds.d.saw_JFIF_marker != 0;
    out.adobe = ds.d.saw_Adobe_marker != 0;
    for (int i = 0; i < ds.d.num_components; ++i) {
      out.sampling.emplace_back(ds.d.comp_info[i].h_samp_factor, ds.d.comp_info[i].v_samp_factor);
    }
    if (ds.d.quant_tbl_ptrs[0] != nullptr) {
      for (int i = 0; i < 64; ++i) {
        out.lumaQuant[i] = ds.d.quant_tbl_ptrs[0]->quantval[i];
      }
    }
  } catch (const std::runtime_error&) {
    return false;
  }
  return true;
}

Img decodeJpegRaw(const Bytes& jpeg, int scaleNum) {
  Decompress ds(jpeg);
  jpeg_decompress_struct& d = ds.d;
  jpeg_read_header(&d, TRUE);
  d.scale_num = static_cast<unsigned>(scaleNum);
  d.scale_denom = 8;
  if (d.jpeg_color_space == JCS_CMYK || d.jpeg_color_space == JCS_YCCK) {
    d.out_color_space = JCS_CMYK;
  }
  jpeg_start_decompress(&d);
  Img img;
  img.w = static_cast<int>(d.output_width);
  img.h = static_cast<int>(d.output_height);
  img.ch = d.output_components;
  img.px.assign(static_cast<std::size_t>(img.w) * img.h * img.ch, 0);
  while (d.output_scanline < d.output_height) {
    JSAMPROW row = img.px.data() + static_cast<std::size_t>(d.output_scanline) * img.w * img.ch;
    jpeg_read_scanlines(&d, &row, 1);
  }
  jpeg_finish_decompress(&d);
  return img;
}

void scaledSizeRaw(const Bytes& jpeg, int scaleNum, int& w, int& h) {
  Decompress ds(jpeg);
  jpeg_read_header(&ds.d, TRUE);
  ds.d.scale_num = static_cast<unsigned>(scaleNum);
  ds.d.scale_denom = 8;
  jpeg_calc_output_dimensions(&ds.d);
  w = static_cast<int>(ds.d.output_width);
  h = static_cast<int>(ds.d.output_height);
}

int smallestScaleRaw(const Bytes& jpeg, long dstW, long dstH) {
  for (int n = 1; n <= 8; ++n) {
    int w = 0;
    int h = 0;
    scaledSizeRaw(jpeg, n, w, h);
    if (w >= dstW && h >= dstH) {
      return n;
    }
  }
  return 8;
}

void expectedLumaQuant(int quality, unsigned out[64]) {
  const int q = std::clamp(quality, 1, 100);
  const int scale = q < 50 ? 5000 / q : 200 - q * 2;
  for (int i = 0; i < 64; ++i) {
    const long v = (static_cast<long>(LUMA_BASE[i]) * scale + 50) / 100;
    out[i] = static_cast<unsigned>(std::clamp(v, 1L, 255L));
  }
}

} // namespace rawcodec
