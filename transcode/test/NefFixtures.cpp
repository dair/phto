#include "NefFixtures.h"

#include <libraw/libraw.h>

#include <cstring>
#include <fstream>
#include <memory>
#include <stdexcept>

namespace nef_test {

namespace {

constexpr int LIBRAW_JPEG_THUMB = LIBRAW_INTERNAL_THUMBNAIL_JPEG;

struct MemImageDeleter {
  void operator()(libraw_processed_image_t* p) const noexcept {
    LibRaw::dcraw_clear_mem(p);
  }
};

Bytes cut(const std::string& path, std::int64_t off, std::uint32_t len) {
  std::ifstream f(path, std::ios::binary);
  f.seekg(off);
  Bytes b(len);
  f.read(reinterpret_cast<char*>(b.data()), len);
  if (!f) {
    throw std::runtime_error("cannot read preview bytes from " + path);
  }
  return b;
}

} // namespace

std::string committedNefPath() {
  return TRANSCODE_TEST_NEF;
}

std::string committedHeicPath() {
  return TRANSCODE_TEST_HEIC;
}

RawRef inspectNef(const std::string& path) {
  LibRaw lr;
  if (lr.open_file(path.c_str()) != LIBRAW_SUCCESS) {
    throw std::runtime_error("LibRaw cannot open " + path);
  }
  RawRef r;
  r.w = lr.imgdata.sizes.width;
  r.h = lr.imgdata.sizes.height;
  r.flip = lr.imgdata.sizes.flip;
  const auto& list = lr.imgdata.thumbs_list;
  for (int i = 0; i < list.thumbcount; ++i) {
    const auto& t = list.thumblist[i];
    PreviewRef p;
    p.jpeg = t.tformat == LIBRAW_JPEG_THUMB;
    p.w = t.twidth;
    p.h = t.theight;
    if (p.jpeg) {
      p.bytes = cut(path, t.toffset, t.tlength);
    }
    r.previews.push_back(std::move(p));
  }
  return r;
}

Img referenceRender(const std::string& path, bool halfSize) {
  LibRaw lr;
  auto& prm = lr.imgdata.params;
  prm.use_camera_wb = 1;
  prm.output_color = 1;
  prm.output_bps = 8;
  prm.gamm[0] = 1.0 / 2.4;
  prm.gamm[1] = 12.92;
  prm.user_flip = -1;
  prm.half_size = halfSize ? 1 : 0;
  if (lr.open_file(path.c_str()) != LIBRAW_SUCCESS || lr.unpack() != LIBRAW_SUCCESS ||
      lr.dcraw_process() != LIBRAW_SUCCESS) {
    throw std::runtime_error("LibRaw reference render failed for " + path);
  }
  int err = 0;
  std::unique_ptr<libraw_processed_image_t, MemImageDeleter> im{lr.dcraw_make_mem_image(&err)};
  if (!im || im->bits != 8 || im->colors != 3) {
    throw std::runtime_error("LibRaw reference render returned an unexpected image");
  }
  Img out;
  out.w = im->width;
  out.h = im->height;
  out.ch = 3;
  out.px.assign(im->data, im->data + static_cast<std::size_t>(im->data_size));
  return out;
}

} // namespace nef_test
