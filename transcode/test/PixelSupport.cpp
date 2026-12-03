#include "PixelSupport.h"

#include <transcode/Exif.h>
#include <transcode/Geometry.h>
#include <transcode/Image.h>
#include <transcode/Orient.h>
#include <transcode/PixelException.h>
#include <transcode/Resampler.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <span>

namespace pixel_test {

namespace {

bool toU32(long long v, std::uint32_t& out) {
  if (v < 0 || v > static_cast<long long>(std::numeric_limits<std::uint32_t>::max())) {
    return false;
  }
  out = static_cast<std::uint32_t>(v);
  return true;
}

transcode::PixelFormat toFormat(int ch) {
  // Unsupported counts are passed through as invalid enum values so that the library has to reject them.
  return static_cast<transcode::PixelFormat>(static_cast<std::uint8_t>(ch));
}

transcode::Image toImage(const Img& src) {
  transcode::Image img(static_cast<std::uint32_t>(src.w), static_cast<std::uint32_t>(src.h), toFormat(src.ch));
  if (!src.px.empty()) {
    std::memcpy(img.data(), src.px.data(), src.px.size());
  }
  return img;
}

Img fromImage(const transcode::Image& img) {
  Img out;
  out.w = static_cast<int>(img.width());
  out.h = static_cast<int>(img.height());
  out.ch = static_cast<int>(img.channels());
  out.px.assign(img.data(), img.data() + img.sizeBytes());
  return out;
}

Status toStatus(transcode::ResampleStatus s) {
  switch (s) {
    case transcode::ResampleStatus::Ok:
      return Status::Ok;
    case transcode::ResampleStatus::Cancelled:
      return Status::Cancelled;
    default:
      return Status::Error;
  }
}

transcode::Extent target(const Img& src, long longEdge) {
  if (longEdge < 0 || longEdge > static_cast<long>(std::numeric_limits<std::uint32_t>::max())) {
    return {};
  }
  return transcode::targetSize(
    static_cast<std::uint32_t>(src.w), static_cast<std::uint32_t>(src.h), static_cast<std::uint32_t>(longEdge)
  );
}

// Streams `src` row by row through a Resampler. Rows are staged `chunk` rows at a time in a scratch buffer, and each
// staged row is overwritten with 0xAA right after its pushRow(): the resampler must not keep the caller's pointer.
ResampleResult stream(const Img& src, long longEdge, const std::vector<int>& chunkRows, long cancelAtPoll) {
  ResampleResult result;
  try {
    const transcode::Extent e = target(src, longEdge);
    long polls = 0;
    transcode::Resampler::CancelCheck cancel = [&polls, cancelAtPoll] {
      ++polls;
      return cancelAtPoll > 0 && polls >= cancelAtPoll;
    };
    transcode::Resampler rs(
      static_cast<std::uint32_t>(src.w), static_cast<std::uint32_t>(src.h), e.width, e.height, toFormat(src.ch), cancel
    );
    const std::size_t rowBytes = static_cast<std::size_t>(src.w) * src.ch;
    std::vector<std::uint8_t> scratch;
    std::size_t chunkIdx = 0;
    int y = 0;
    while (y < src.h) {
      const int want = std::max(1, chunkRows.empty() ? 1 : chunkRows[chunkIdx++ % chunkRows.size()]);
      const int n = std::min(want, src.h - y);
      scratch.assign(
        src.px.begin() + static_cast<std::ptrdiff_t>(y * rowBytes),
        src.px.begin() + static_cast<std::ptrdiff_t>((y + n) * rowBytes)
      );
      for (int i = 0; i < n; ++i) {
        std::uint8_t* row = scratch.data() + i * rowBytes;
        const transcode::ResampleStatus st = rs.pushRow(row);
        std::memset(row, 0xAA, rowBytes);
        if (st != transcode::ResampleStatus::Ok) {
          result.status = toStatus(st);
          result.polls = polls;
          return result;
        }
      }
      y += n;
    }
    result.status = toStatus(rs.finish());
    result.polls = polls;
    if (result.status == Status::Ok) {
      result.image = fromImage(rs.release());
    }
  } catch (const transcode::PixelException&) {
    result.status = Status::Error;
  }
  return result;
}

} // namespace

Dim targetSize(long long w, long long h, long long longEdge) {
  std::uint32_t w32 = 0;
  std::uint32_t h32 = 0;
  std::uint32_t l32 = 0;
  if (!toU32(w, w32) || !toU32(h, h32) || !toU32(longEdge, l32)) {
    return {};
  }
  const transcode::Extent e = transcode::targetSize(w32, h32, l32);
  return {e.width, e.height};
}

ResampleResult resample(const Img& src, long longEdge) {
  ResampleResult result;
  try {
    const transcode::Extent e = target(src, longEdge);
    transcode::Resampler::Result r = transcode::Resampler::resize(toImage(src), e.width, e.height);
    result.status = toStatus(r.status);
    if (result.status == Status::Ok) {
      result.image = fromImage(r.image);
    }
  } catch (const transcode::PixelException&) {
    result.status = Status::Error;
  }
  return result;
}

ResampleResult resampleStreamed(const Img& src, long longEdge, const std::vector<int>& chunkRows) {
  return stream(src, longEdge, chunkRows, 0);
}

ResampleResult resampleCancelAt(const Img& src, long longEdge, long cancelAtPoll) {
  return stream(src, longEdge, {1}, cancelAtPoll);
}

ResampleResult resampleRowCount(int w, int h, int ch, long longEdge, long rowsPushed) {
  ResampleResult result;
  try {
    Img shape;
    shape.w = w;
    shape.h = h;
    const transcode::Extent e = target(shape, longEdge);
    transcode::Resampler rs(
      static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h), e.width, e.height, toFormat(ch)
    );
    const std::vector<std::uint8_t> row(static_cast<std::size_t>(w) * ch, 128);
    for (long i = 0; i < rowsPushed; ++i) {
      const transcode::ResampleStatus st = rs.pushRow(row.data());
      if (st != transcode::ResampleStatus::Ok) {
        result.status = toStatus(st);
        return result;
      }
    }
    result.status = toStatus(rs.finish());
  } catch (const transcode::PixelException&) {
    result.status = Status::Error;
  }
  return result;
}

ResampleResult resampleGeometry(long long w, long long h, int ch, long longEdge) {
  ResampleResult result;
  std::uint32_t w32 = 0;
  std::uint32_t h32 = 0;
  if (!toU32(w, w32) || !toU32(h, h32)) {
    return result; // not representable by the library's uint32 API: rejected by the type itself
  }
  try {
    const transcode::Extent e = transcode::targetSize(w32, h32, static_cast<std::uint32_t>(std::max(0L, longEdge)));
    transcode::Resampler rs(w32, h32, e.width, e.height, toFormat(ch));
    result.status = Status::Ok; // construction accepted the geometry
  } catch (const transcode::PixelException&) {
    result.status = Status::Error;
  }
  return result;
}

Status createImage(long long w, long long h, int ch) {
  std::uint32_t w32 = 0;
  std::uint32_t h32 = 0;
  if (!toU32(w, w32) || !toU32(h, h32)) {
    return Status::Error;
  }
  try {
    transcode::Image img(w32, h32, toFormat(ch));
    return Status::Ok;
  } catch (const transcode::PixelException&) {
    return Status::Error;
  }
}

Img orient(const Img& src, int orientation) {
  return fromImage(transcode::applyOrientation(toImage(src), static_cast<transcode::Orientation>(orientation)));
}

int exifOrientation(const std::vector<std::uint8_t>& tiff) {
  return static_cast<int>(transcode::parseExifOrientation(std::span<const std::uint8_t>(tiff)));
}

int exifOrientationFromApp1(const std::vector<std::uint8_t>& app1) {
  return static_cast<int>(transcode::parseJpegExifOrientation(std::span<const std::uint8_t>(app1)));
}

} // namespace pixel_test
