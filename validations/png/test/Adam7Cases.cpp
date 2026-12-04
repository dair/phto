#include <png.h>

#include <string>
#include <utility>

#include "Adam7Fixtures.h"

namespace adam7 {

namespace {

using Dim = std::pair<uint32_t, uint32_t>;

constexpr size_t MIN_REMOVED_BYTES = 12; // damage must remove at least this much of the zlib stream

Spec spec(uint32_t w, uint32_t h, int colorType, int bitDepth, bool trns = false) {
  return Spec{w, h, colorType, bitDepth, trns};
}

/// Every colour type / bit depth combination PNG allows.
std::vector<Spec> colourMatrix(uint32_t w, uint32_t h) {
  std::vector<Spec> v;
  for (int bd : {1, 2, 4, 8, 16}) {
    v.push_back(spec(w, h, PNG_COLOR_TYPE_GRAY, bd));
  }
  for (int bd : {8, 16}) {
    v.push_back(spec(w, h, PNG_COLOR_TYPE_GRAY_ALPHA, bd));
    v.push_back(spec(w, h, PNG_COLOR_TYPE_RGB, bd));
    v.push_back(spec(w, h, PNG_COLOR_TYPE_RGBA, bd));
  }
  for (int bd : {1, 2, 4, 8}) {
    v.push_back(spec(w, h, PNG_COLOR_TYPE_PALETTE, bd, false));
    v.push_back(spec(w, h, PNG_COLOR_TYPE_PALETTE, bd, true));
  }
  return v;
}

/// Images used for the damage cases: a mix of colour types, sizes where passes are empty or
/// tiny, and sizes large enough that the first `height` rows of the pass stream stop well
/// before the last passes.
std::vector<Spec> damageSpecs() {
  return {
    spec(64, 64, PNG_COLOR_TYPE_RGB, 8),
    spec(37, 29, PNG_COLOR_TYPE_GRAY, 1),
    spec(33, 17, PNG_COLOR_TYPE_GRAY, 16),
    spec(40, 40, PNG_COLOR_TYPE_PALETTE, 4, true),
    spec(31, 31, PNG_COLOR_TYPE_RGBA, 8),
    spec(25, 13, PNG_COLOR_TYPE_GRAY_ALPHA, 16),
    spec(7, 7, PNG_COLOR_TYPE_GRAY, 8),
    spec(3, 5, PNG_COLOR_TYPE_RGB, 8),
    spec(8, 8, PNG_COLOR_TYPE_GRAY, 2),
    spec(1, 9, PNG_COLOR_TYPE_GRAY, 8),
    spec(9, 1, PNG_COLOR_TYPE_RGB, 8),
    spec(21, 21, PNG_COLOR_TYPE_PALETTE, 8),
  };
}

void addCase(std::vector<Case>& out, const std::string& label, Bytes png, Expect expect, bool interlaced) {
  out.push_back({label, std::move(png), expect, interlaced});
}

/// Damage in the compressed domain: cut the zlib stream (CRC and chunk length are recomputed)
/// or flip a byte near its end.
void addStreamDamage(std::vector<Case>& out, const Spec& s, const Bytes& png, bool interlaced) {
  const std::string base = (interlaced ? "il " : "plain ") + s.label();
  const Bytes stream = idatStream(png);
  const size_t dataEnd = stream.size() >= 4 ? stream.size() - 4 : 0; // without the Adler-32
  auto cut = [&](const std::string& name, size_t keep) {
    if (keep >= stream.size() || stream.size() - keep < MIN_REMOVED_BYTES) {
      return; // would only remove checksum / end-of-block bits, not pixel data
    }
    addCase(
      out,
      base + " idat-cut " + name,
      withIdatStream(png, Bytes(stream.begin(), stream.begin() + keep)),
      Expect::Invalid,
      interlaced
    );
  };
  cut("50%", dataEnd / 2);
  cut("75%", dataEnd * 3 / 4);
  cut("90%", dataEnd * 9 / 10);
  cut("end-16", dataEnd >= 16 ? dataEnd - 16 : 0);
  if (stream.size() > 40) {
    for (size_t fromEnd : {size_t{5}, size_t{12}, size_t{30}}) {
      Bytes damaged = stream;
      damaged[damaged.size() - fromEnd] ^= 0xFF;
      addCase(
        out,
        base + " idat-flip@end-" + std::to_string(fromEnd),
        withIdatStream(png, damaged),
        Expect::Either,
        interlaced
      );
    }
  }
}

} // namespace

std::vector<Case> validCases() {
  std::vector<Case> out;
  uint32_t seed = 100;
  auto add = [&](const Spec& s) {
    addCase(out, "il " + s.label(), makeWithLibpng(s, true, ++seed), Expect::Valid, true);
  };
  for (const auto& s : colourMatrix(37, 29)) {
    add(s);
  }
  // Odd sizes: several passes empty (1x1 has only pass 1; 1xN and Nx1 skip the odd-column passes).
  for (auto [w, h] : std::vector<Dim>{{1, 1}, {1, 9}, {9, 1}, {3, 5}, {5, 3}, {8, 8}, {2, 2}, {4, 4}}) {
    for (const auto& s : colourMatrix(w, h)) {
      add(s);
    }
  }
  add(spec(130, 70, PNG_COLOR_TYPE_RGB, 8));
  add(spec(1, 64, PNG_COLOR_TYPE_RGBA, 16));
  add(spec(64, 1, PNG_COLOR_TYPE_GRAY, 1));
  return out;
}

std::vector<Case> corruptCases() {
  std::vector<Case> out;
  uint32_t seed = 500;
  for (const auto& s : damageSpecs()) {
    // Compressed-domain damage on a real libpng-encoded file.
    Bytes encoded = makeWithLibpng(s, true, ++seed);
    addCase(out, "il " + s.label() + " libpng baseline", encoded, Expect::Valid, true);
    addStreamDamage(out, s, encoded, true);

    // Raw-domain damage: the scanline stream is damaged before it is deflated, so the zlib stream and
    // every CRC are intact and only a decoder that reads the passes in question can notice.
    const Bytes raw = makeRaw(s, ++seed);
    const auto g = geometry(s);
    const std::string base = "il " + s.label();
    addCase(out, base + " hand-built baseline", makeHandBuilt(s, raw), Expect::Valid, true);
    addCase(out, base + " rawcut end-1", makeHandBuilt(s, Bytes(raw.begin(), raw.end() - 1)), Expect::Invalid, true);
    for (size_t i = 0; i < 7; ++i) {
      if (g[i].rawSize == 0) {
        continue;
      }
      const std::string pass = " pass" + std::to_string(i + 1);
      auto cutAt = [&](const std::string& name, size_t keep) {
        addCase(
          out,
          base + " rawcut" + pass + "-" + name,
          makeHandBuilt(s, Bytes(raw.begin(), raw.begin() + keep)),
          Expect::Invalid,
          true
        );
      };
      cutAt("start", g[i].rawOffset);
      cutAt("mid", g[i].rawOffset + g[i].rawSize / 2);
      auto badFilter = [&](const std::string& name, size_t at) {
        Bytes damaged = raw;
        damaged[at] = 9; // not a PNG filter type (0..4)
        addCase(out, base + " badfilter" + pass + "-" + name, makeHandBuilt(s, damaged), Expect::Invalid, true);
      };
      badFilter("first-row", g[i].rawOffset);
      badFilter("last-row", g[i].rawOffset + g[i].rawSize - (g[i].rowBytes + 1));
    }
  }
  return out;
}

std::vector<Case> controlCases() {
  std::vector<Case> out;
  uint32_t seed = 900;
  for (auto [w, h] : std::vector<Dim>{{37, 29}, {1, 1}, {3, 5}, {9, 1}}) {
    for (const auto& s : colourMatrix(w, h)) {
      addCase(out, "plain " + s.label(), makeWithLibpng(s, false, ++seed), Expect::Valid, false);
    }
  }
  for (const auto& s : damageSpecs()) {
    Bytes encoded = makeWithLibpng(s, false, ++seed);
    addCase(out, "plain " + s.label() + " baseline", encoded, Expect::Valid, false);
    addStreamDamage(out, s, encoded, false);
  }
  return out;
}

} // namespace adam7
