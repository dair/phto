#pragma once

// Helpers shared by the NEF selection tests (hand-made probes, an independent DCT-scale reference).

#include <cppunit/extensions/HelperMacros.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "HeicNefSupport.h"

namespace nefsel {

using hn_test::Dim;
using hn_test::NefKind;
using hn_test::NefPreviewIn;
using hn_test::NefProbeIn;
using hn_test::NefSel;

inline NefProbeIn probe(Dim raw, std::vector<NefPreviewIn> previews, int orientation = 1) {
  return {raw, orientation, std::move(previews)};
}

/// Probe of the committed Nikon D40 file (independently confirmed with LibRaw, see NefProbeTest).
inline NefProbeIn d40Probe() {
  return probe({3039, 2014}, {{false, {160, 120}}, {true, {3008, 2000}}, {true, {570, 375}}});
}

inline std::string kindName(NefKind k) {
  return k == NefKind::Preview ? "Preview" : (k == NefKind::HalfSize ? "HalfSize" : "Full");
}

inline std::string describe(const NefSel& s) {
  return kindName(s.kind) + (s.kind == NefKind::Preview ? "(" + std::to_string(s.index) + ")" : "");
}

inline void expectKind(const std::string& what, NefKind want, const NefSel& got) {
  CPPUNIT_ASSERT_MESSAGE(what + ": expected " + kindName(want) + ", got " + describe(got), got.kind == want);
}

inline void expectPreview(const std::string& what, int index, const NefSel& got) {
  CPPUNIT_ASSERT_MESSAGE(
    what + ": expected Preview(" + std::to_string(index) + "), got " + describe(got),
    got.kind == NefKind::Preview && got.index == index
  );
}

/// Output size of `raw` at long edge `edge` (rounded, never upscaled), independent of the library.
inline Dim targetOf(Dim raw, long edge) {
  const long longSide = raw.w > raw.h ? raw.w : raw.h;
  if (edge >= longSide) {
    return raw;
  }
  const auto scale = [&](long v) {
    return static_cast<long>(std::floor(static_cast<double>(v) * edge / longSide + 0.5));
  };
  return {std::max(1L, scale(raw.w)), std::max(1L, scale(raw.h))};
}

/// Smallest n in 1..8 with ceil(dim * n / 8) >= dst in both dimensions (plan 0023 §4.1); 8 when none.
inline int refScale(Dim src, Dim dst) {
  for (int n = 1; n <= 8; ++n) {
    if ((src.w * n + 7) / 8 >= dst.w && (src.h * n + 7) / 8 >= dst.h) {
      return n;
    }
  }
  return 8;
}

} // namespace nefsel
