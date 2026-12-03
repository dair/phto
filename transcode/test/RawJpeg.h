#pragma once

// Independent libjpeg helpers for the codec tests (plan 0027 §3 independence rule): build fixtures, decode a
// reference and inspect output files with libjpeg called directly. Nothing here includes a <transcode/...> header.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "PixelSupport.h"

namespace rawcodec {

using Bytes = std::vector<std::uint8_t>;
using pixel_test::Img;

/// Colour model of the *file* written by writeJpeg(). Cmyk/Ycck rows have 4 bytes per pixel and are stored as given
/// (no inversion); the caller decides whether the values are ink amounts or Adobe-inverted.
enum class JpegSpace {
  Gray,
  Rgb,
  Cmyk,
  Ycck,
};

struct Marker {
  int code = 0; ///< 0xE0 + n for APPn, 0xFE for COM.
  Bytes payload;
};

struct JpegOpts {
  int quality = 95;
  bool progressive = false;
  bool optimize = false; ///< Optimised Huffman tables (always on for progressive).
  int sampling = 1;      ///< Luma h = v sampling factor: 1 = 4:4:4, 2 = 4:2:0.
  JpegSpace space = JpegSpace::Rgb;
  bool adobeMarker = true;     ///< Cmyk/Ycck only: write the Adobe APP14 marker.
  std::vector<Marker> markers; ///< Written in order right after the tables, before the first scan.
};

using RowFn = std::function<void(int y, std::uint8_t* row)>;

/// Row-callback writer (rows are produced on demand, so big flat fixtures need no full image).
Bytes writeJpeg(int w, int h, const RowFn& rows, const JpegOpts& opts);
/// Img writer: channels must match opts.space (1 gray, 3 rgb, 4 cmyk/ycck).
Bytes writeJpeg(const Img& img, const JpegOpts& opts);

// Marker builders.
Marker exifMarker(const Bytes& tiff);       ///< APP1 "Exif\0\0" + tiff.
Marker xmpMarker(const std::string& xml);   ///< APP1 with the XMP namespace header.
Marker comMarker(const std::string& text);  ///< COM.
Marker iptcMarker(const std::string& text); ///< APP13 "Photoshop 3.0\0" + text.
/// ICC_PROFILE APP2 chunks of at most `chunkBytes` profile bytes each (max 65519).
std::vector<Marker> iccMarkers(const Bytes& icc, std::size_t chunkBytes = 65519);

/// One marker found by scanMarkers(); SOS keeps only its header, entropy data is skipped.
struct FoundMarker {
  int code = 0;
  Bytes payload;
};

/// Walks the file marker by marker (SOI .. EOI). Returns false when the structure is broken.
bool scanMarkers(const Bytes& jpeg, std::vector<FoundMarker>& out);
/// Concatenated ICC bytes from the APP2 "ICC_PROFILE" chunks (ordered by sequence number); empty if none.
Bytes reassembleIcc(const std::vector<FoundMarker>& markers);

struct JpegInfo {
  int width = 0;
  int height = 0;
  int components = 0;
  bool progressive = false;
  bool jfif = false;
  bool adobe = false;
  std::vector<std::pair<int, int>> sampling; ///< (h, v) per component.
  unsigned lumaQuant[64] = {};               ///< Table 0, natural order, as libjpeg reports it.
  std::vector<FoundMarker> markers;
  Bytes icc;
};

/// libjpeg header read plus the marker scan. Returns false for an unreadable file.
bool inspectJpeg(const Bytes& jpeg, JpegInfo& out);

/// Reference decode at scale `scaleNum`/8 with libjpeg defaults: gray -> 1 channel, YCbCr/RGB -> 3 channels,
/// CMYK/YCCK -> 4 channels of stored CMYK values. Throws std::runtime_error on failure.
Img decodeJpegRaw(const Bytes& jpeg, int scaleNum);
/// libjpeg's output size for scale `scaleNum`/8.
void scaledSizeRaw(const Bytes& jpeg, int scaleNum, int& w, int& h);
/// Reference for decision 1: the smallest scale_num in 1..8 whose libjpeg output is >= dstW x dstH in both dimensions.
int smallestScaleRaw(const Bytes& jpeg, long dstW, long dstH);

/// The libjpeg luminance table (Annex K) scaled for `quality` the way jpeg_set_quality(..., TRUE) does.
void expectedLumaQuant(int quality, unsigned out[64]);

} // namespace rawcodec
