#pragma once

// Small helpers shared by the HEIC/NEF tests: fixtures built once per process, tolerance checks, file reading.

#include <cppunit/extensions/HelperMacros.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

#include "HeicFixtures.h"
#include "HeicNefSupport.h"

namespace hn_test {

/// Fixture file contents, read once.
Bytes committedHeic();
Bytes committedNef();

/// Centre pixel of quadrant 0..3 (TL TR BL BR) of an image `w` x `h`, channel `c`.
inline int quadrantSample(const Img& img, int quadrant, int c) {
  const int x = (quadrant % 2 == 0) ? img.w / 4 : img.w * 3 / 4;
  const int y = (quadrant / 2 == 0) ? img.h / 4 : img.h * 3 / 4;
  return img.at(x, y, c);
}

/// Asserts every quadrant centre of `img` is within `tol` of the pattern quadrant that `orientation` puts there.
inline void expectQuadrants(const std::string& what, const Img& img, int orientation, int tol = 12) {
  for (int pos = 0; pos < 4; ++pos) {
    std::uint8_t want[3];
    heic_test::quadrantRgb(heic_test::sourceQuadrantAt(orientation, pos), want);
    for (int c = 0; c < 3; ++c) {
      const int got = quadrantSample(img, pos, c);
      CPPUNIT_ASSERT_MESSAGE(
        what + ": quadrant " + std::to_string(pos) + " channel " + std::to_string(c) + " expected " +
          std::to_string(want[c]) + " got " + std::to_string(got),
        std::abs(got - want[c]) <= tol
      );
    }
  }
}

/// Mean absolute per-byte difference; 1e9 when the geometry differs.
inline double meanDiff(const Img& a, const Img& b) {
  if (a.w != b.w || a.h != b.h || a.ch != b.ch || a.px.empty()) {
    return 1e9;
  }
  double sum = 0;
  for (std::size_t i = 0; i < a.px.size(); ++i) {
    sum += std::abs(static_cast<int>(a.px[i]) - static_cast<int>(b.px[i]));
  }
  return sum / static_cast<double>(a.px.size());
}

/// Mean absolute difference over the top-left min(w) x min(h) region (the images may differ by a column or row).
inline double cropDiff(const Img& a, const Img& b) {
  if (a.ch != b.ch || a.px.empty() || b.px.empty()) {
    return 1e9;
  }
  const int w = std::min(a.w, b.w);
  const int h = std::min(a.h, b.h);
  double sum = 0;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      for (int c = 0; c < a.ch; ++c) {
        sum += std::abs(static_cast<int>(a.at(x, y, c)) - static_cast<int>(b.at(x, y, c)));
      }
    }
  }
  return sum / (static_cast<double>(w) * h * a.ch);
}

inline std::string str(long v) {
  return std::to_string(v);
}

inline std::string failText(const Failure& f) {
  return f.failed ? f.code + ": " + f.what : "ok";
}

} // namespace hn_test
