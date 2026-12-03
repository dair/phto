#include "PipelineHeicDamage.h"

#include <libheif/heif.h>

#include <algorithm>
#include <memory>
#include <stdexcept>
#include <string>

namespace pipe_test {

namespace {

struct Reader {
  const Bytes& b;
  std::size_t pos;

  std::uint64_t be(int n) {
    if (pos + static_cast<std::size_t>(n) > b.size()) {
      throw std::runtime_error("iloc: truncated");
    }
    std::uint64_t v = 0;
    for (int i = 0; i < n; ++i) {
      v = (v << 8) | b[pos++];
    }
    return v;
  }
};

struct Box {
  std::size_t payload = 0;
  std::size_t end = 0;
  std::uint32_t type = 0;
};

std::uint32_t fourcc(const char* s) {
  return (std::uint32_t{static_cast<std::uint8_t>(s[0])} << 24) |
         (std::uint32_t{static_cast<std::uint8_t>(s[1])} << 16) |
         (std::uint32_t{static_cast<std::uint8_t>(s[2])} << 8) | std::uint32_t{static_cast<std::uint8_t>(s[3])};
}

bool nextBox(const Bytes& b, std::size_t pos, std::size_t limit, Box& out) {
  if (pos + 8 > limit) {
    return false;
  }
  Reader r{b, pos};
  std::uint64_t size = r.be(4);
  const auto type = static_cast<std::uint32_t>(r.be(4));
  std::size_t header = 8;
  if (size == 1) {
    size = r.be(8);
    header = 16;
  } else if (size == 0) {
    size = limit - pos;
  }
  if (size < header || pos + size > limit) {
    return false;
  }
  out = {pos + header, static_cast<std::size_t>(pos + size), type};
  return true;
}

std::vector<ItemExtent> parseIloc(const Bytes& file, const Box& iloc, std::uint32_t id) {
  Reader r{file, iloc.payload};
  const auto version = static_cast<unsigned>(r.be(1));
  r.be(3); // flags
  const std::uint64_t sizes = r.be(2);
  const int offsetSize = static_cast<int>(sizes >> 12);
  const int lengthSize = static_cast<int>((sizes >> 8) & 15);
  const int baseSize = static_cast<int>((sizes >> 4) & 15);
  const int indexSize = static_cast<int>(sizes & 15);
  const std::uint64_t count = version < 2 ? r.be(2) : r.be(4);
  for (std::uint64_t i = 0; i < count; ++i) {
    const auto item = static_cast<std::uint32_t>(version < 2 ? r.be(2) : r.be(4));
    unsigned method = 0;
    if (version == 1 || version == 2) {
      method = static_cast<unsigned>(r.be(2) & 15);
    }
    r.be(2); // data reference index
    const std::uint64_t base = r.be(baseSize);
    const std::uint64_t extents = r.be(2);
    std::vector<ItemExtent> out;
    for (std::uint64_t e = 0; e < extents; ++e) {
      if ((version == 1 || version == 2) && indexSize > 0) {
        r.be(indexSize);
      }
      const std::uint64_t off = r.be(offsetSize);
      const std::uint64_t len = r.be(lengthSize);
      out.push_back({base + off, len});
    }
    if (item == id) {
      if (method != 0) {
        throw std::runtime_error("iloc: item is not stored by file offset");
      }
      return out;
    }
  }
  throw std::runtime_error("iloc: item not listed");
}

struct ContextDeleter {
  void operator()(heif_context* c) const noexcept {
    heif_context_free(c);
  }
};

struct HandleDeleter {
  void operator()(heif_image_handle* h) const noexcept {
    heif_image_handle_release(h);
  }
};

using CtxPtr = std::unique_ptr<heif_context, ContextDeleter>;
using HandlePtr = std::unique_ptr<heif_image_handle, HandleDeleter>;

CtxPtr openCtx(const Bytes& file) {
  CtxPtr ctx{heif_context_alloc()};
  const heif_error e = heif_context_read_from_memory_without_copy(ctx.get(), file.data(), file.size(), nullptr);
  if (e.code != heif_error_Ok) {
    throw std::runtime_error(std::string("libheif cannot read the file: ") + e.message);
  }
  return ctx;
}

HandlePtr primaryHandle(heif_context* ctx) {
  heif_image_handle* h = nullptr;
  const heif_error e = heif_context_get_primary_image_handle(ctx, &h);
  if (e.code != heif_error_Ok) {
    throw std::runtime_error(std::string("libheif has no primary image: ") + e.message);
  }
  return HandlePtr{h};
}

} // namespace

std::vector<ItemExtent> locateItem(const Bytes& file, std::uint32_t id) {
  Box meta;
  bool found = false;
  for (std::size_t pos = 0; pos < file.size();) {
    Box b;
    if (!nextBox(file, pos, file.size(), b)) {
      break;
    }
    if (b.type == fourcc("meta")) {
      meta = b;
      found = true;
      break;
    }
    pos = b.end;
  }
  if (!found) {
    throw std::runtime_error("no meta box");
  }
  // meta is a FullBox: four bytes of version and flags precede its children.
  for (std::size_t pos = meta.payload + 4; pos < meta.end;) {
    Box b;
    if (!nextBox(file, pos, meta.end, b)) {
      break;
    }
    if (b.type == fourcc("iloc")) {
      return parseIloc(file, b, id);
    }
    pos = b.end;
  }
  throw std::runtime_error("no iloc box");
}

HeicItems heicItems(const Bytes& file) {
  const CtxPtr ctx = openCtx(file);
  const HandlePtr primary = primaryHandle(ctx.get());
  HeicItems items;
  items.primary = heif_image_handle_get_item_id(primary.get());
  const int n = heif_image_handle_get_number_of_thumbnails(primary.get());
  std::vector<heif_item_id> ids(static_cast<std::size_t>(n));
  if (n > 0) {
    heif_image_handle_get_list_of_thumbnail_IDs(primary.get(), ids.data(), n);
  }
  items.thumbnails.assign(ids.begin(), ids.end());
  return items;
}

Bytes damageItem(Bytes file, std::uint32_t id) {
  for (const ItemExtent& e : locateItem(file, id)) {
    if (e.length >= 16 && e.offset + 16 <= file.size()) {
      std::fill_n(file.begin() + static_cast<std::ptrdiff_t>(e.offset), 16, std::uint8_t{0xFF});
      return file;
    }
  }
  throw std::runtime_error("item has no extent of at least 16 bytes");
}

bool strictDecodeSucceeds(const Bytes& file, int thumbIndex) {
  const CtxPtr ctx = openCtx(file);
  const HandlePtr primary = primaryHandle(ctx.get());
  HandlePtr thumb;
  if (thumbIndex >= 0) {
    const HeicItems items = heicItems(file);
    heif_image_handle* t = nullptr;
    if (heif_image_handle_get_thumbnail(primary.get(), items.thumbnails.at(static_cast<std::size_t>(thumbIndex)), &t)
          .code != heif_error_Ok) {
      return false;
    }
    thumb.reset(t);
  }
  heif_decoding_options* opts = heif_decoding_options_alloc();
  opts->strict_decoding = 1;
  heif_image* img = nullptr;
  const heif_error e = heif_decode_image(
    thumbIndex < 0 ? primary.get() : thumb.get(), &img, heif_colorspace_RGB, heif_chroma_interleaved_RGB, opts
  );
  heif_decoding_options_free(opts);
  if (e.code != heif_error_Ok) {
    return false;
  }
  heif_image_release(img);
  return true;
}

} // namespace pipe_test
