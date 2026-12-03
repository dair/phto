#pragma once

// Deterministic test-image generators and comparison helpers shared by the pixel tests (plan 0023 step 2).

#include <cstdint>
#include <initializer_list>
#include <string>

#include "PixelSupport.h"

namespace pixel_test {

/// Every byte set to `value`.
Img flatImage(int w, int h, int ch, std::uint8_t value);

/// Channel c of every pixel set to `values[c]` (values has `ch` entries).
Img flatChannels(int w, int h, std::initializer_list<std::uint8_t> values);

/// Horizontal ramp `lo` -> `hi` along x (all rows identical, all colour channels equal; alpha, if any, is 255).
Img horizontalRamp(int w, int h, int ch, int lo, int hi);

/// Vertical ramp `lo` -> `hi` along y (all columns identical, all colour channels equal; alpha, if any, is 255).
Img verticalRamp(int w, int h, int ch, int lo, int hi);

/// Black/white checkerboard with square cells of `cell` pixels (alpha, if any, is 255).
Img checkerboard(int w, int h, int ch, int cell);

/// Pseudo-random bytes from a fixed LCG seed (all channels random, including alpha).
Img noise(int w, int h, int ch, std::uint32_t seed);

/// Smooth asymmetric content (gradients plus a few rectangles) with alpha 255; no symmetry in x or y.
Img asymmetricScene(int w, int h, int ch);

/// Left half `left` and right half `right` (w/2 columns each), every channel equal.
Img verticalStep(int w, int h, int ch, std::uint8_t left, std::uint8_t right);

/// Pixel (x, y) channel c gets `10 * y + x + c * 100` (small images only; every value distinct per channel).
Img labelled(int w, int h, int ch);

Img mirrorHorizontal(const Img& src);
Img mirrorVertical(const Img& src);

/// Largest absolute per-byte difference; -1 when the geometry differs.
int maxAbsDiff(const Img& a, const Img& b);

/// Short description (geometry plus the first differing byte) for assertion messages.
std::string describeDiff(const Img& a, const Img& b);

/// "WxHxC" for assertion messages.
std::string geometry(const Img& img);

} // namespace pixel_test
