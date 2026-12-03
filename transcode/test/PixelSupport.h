#pragma once

// Test-side adapter between the plan 0023 §4.2/§4.4 pixel-primitive spec and the transcode library API
// (Image, Resampler, Orientation, Exif). All pixel test files talk to this header only; PixelSupport.cpp is the
// single place that includes the pixel <transcode/...> headers.

#include <cstdint>
#include <vector>

namespace pixel_test {

/// Plain interleaved 8-bit image owned by the tests: `ch` is 1 (gray), 3 (RGB) or 4 (RGBA, straight alpha).
struct Img {
  int w = 0;
  int h = 0;
  int ch = 0;
  std::vector<std::uint8_t> px; ///< Row-major, interleaved, w*h*ch bytes.

  std::uint8_t& at(int x, int y, int c) {
    return px[(static_cast<std::size_t>(y) * w + x) * ch + c];
  }

  std::uint8_t at(int x, int y, int c) const {
    return px[(static_cast<std::size_t>(y) * w + x) * ch + c];
  }

  bool operator==(const Img& o) const {
    return w == o.w && h == o.h && ch == o.ch && px == o.px;
  }
};

/// Outcome of an operation that can fail without throwing (decisions 7 and 8).
enum class Status {
  Ok,
  Cancelled, ///< Cooperative cancellation was observed (distinguishable from Error).
  Error,     ///< Invalid input reported as an error (zero dims, overflow, wrong row count, bad channel count).
};

/// Output pixel size.
struct Dim {
  long long w = 0;
  long long h = 0;

  bool operator==(const Dim& o) const {
    return w == o.w && h == o.h;
  }
};

struct ResampleResult {
  Status status = Status::Error;
  Img image;      ///< Valid only for Status::Ok.
  long polls = 0; ///< Number of times the cancellation callback was polled.
};

/// Decision 1: output size for a source of w x h and long edge L (never upscales).
Dim targetSize(long long w, long long h, long long longEdge);

/// Whole-image wrapper: resample `src` so that its long edge becomes `longEdge` (decisions 1-4).
ResampleResult resample(const Img& src, long longEdge);

/// Streaming API: push the rows of `src` in groups; `chunkRows` is a cyclic list of rows per push (e.g. {1}, {3},
/// {1, 5, 2}). Rows are pushed in order and the stream is then finished.
ResampleResult resampleStreamed(const Img& src, long longEdge, const std::vector<int>& chunkRows);

/// Whole-image wrapper with a cancellation callback that returns true from its `cancelAtPoll`-th call (1-based).
/// `cancelAtPoll` == 0 means never cancel (the callback only counts). `ResampleResult::polls` reports the count.
ResampleResult resampleCancelAt(const Img& src, long longEdge, long cancelAtPoll);

/// Declares an image of w x h x ch, then pushes exactly `rowsPushed` rows of mid-grey and finishes. Pushing
/// more rows than `h` (the extra pushes are attempted) or fewer than `h` must be reported as Status::Error.
ResampleResult resampleRowCount(int w, int h, int ch, long longEdge, long rowsPushed);

/// Declares an image with the given (possibly invalid) geometry and pushes no row data: Status::Error expected for
/// zero dimensions, negative dimensions, unsupported channel counts and w*h*ch overflow.
ResampleResult resampleGeometry(long long w, long long h, int ch, long longEdge);

/// Creates an `Image` of the given geometry. Status::Ok only for a valid geometry; nothing may be allocated for an
/// invalid one (overflow must be detected before allocation).
Status createImage(long long w, long long h, int ch);

/// Applies EXIF orientation 1..8 to `src` (values 5-8 swap width and height).
Img orient(const Img& src, int orientation);

/// Orientation (1..8) from a raw TIFF stream (`II*\0` / `MM\0*`); 1 for anything malformed. Never throws.
int exifOrientation(const std::vector<std::uint8_t>& tiff);

/// Same for a JPEG APP1 payload that starts with `Exif\0\0` followed by the TIFF stream; 1 when the prefix is
/// missing or the rest is malformed. Never throws.
int exifOrientationFromApp1(const std::vector<std::uint8_t>& app1);

} // namespace pixel_test
