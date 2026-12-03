#pragma once

// Shared generators and checks for the codec tests. Built on RawJpeg/RawPng only (independence rule).

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

#include "RawJpeg.h"
#include "RawPng.h"

namespace codec_test {

using pixel_test::Img;
using rawcodec::Bytes;

/// Four flat quadrants (TL, TR, BL, BR) with clearly different colours; `ch` is 1, 3 or 4 (alpha 255).
Img quadrants(int w, int h, int ch);
/// Colour at the centre of quadrant 0..3 of quadrants() for `ch` channels.
std::array<std::uint8_t, 4> quadrantColour(int quadrant, int ch);
/// Centre pixel of quadrant 0..3 of an image `w` x `h`.
void quadrantCentre(int w, int h, int quadrant, int& x, int& y);

/// Flat mid-grey RGB JPEG of the given size (rows generated on demand; cheap for large sizes).
Bytes flatJpeg(int w, int h, const rawcodec::JpegOpts& opts = {});

/// Whole file as bytes; throws std::runtime_error when unreadable.
Bytes readFile(const std::string& path);
/// Committed fixtures from validations/{jpeg,png}/test.
Bytes committedJpeg();
Bytes committedPng();

/// Mean absolute per-byte difference over matching geometry; 1e9 for mismatching geometry.
double meanAbsDiff(const Img& a, const Img& b);

/// Mean of the colour channels (alpha excluded) of the (2r+1)^2 block around (cx, cy).
std::array<double, 3> blockMean(const Img& img, int cx, int cy, int r);

/// 8-bit PngSpec holding exactly `img` (1 = gray, 3 = RGB, 4 = RGBA).
rawcodec::PngSpec pngSpecFromImg(const Img& img, bool adam7 = false);

/// Number of open file descriptors of this process (/proc/self/fd).
std::size_t openFdCount();

/// Heap bytes in use (glibc mallinfo2): the leak loops compare it before and after.
std::size_t heapInUse();

/// Offsets of the first byte after SOI and of the SOS marker, for cutting a JPEG inside its header.
std::size_t jpegSosOffset(const Bytes& jpeg);

/// Returns `data` truncated to `n` bytes.
Bytes truncated(const Bytes& data, std::size_t n);

} // namespace codec_test
