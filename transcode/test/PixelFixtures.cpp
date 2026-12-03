#include "PixelFixtures.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace pixel_test {

namespace {

Img blank(int w, int h, int ch) {
  Img img;
  img.w = w;
  img.h = h;
  img.ch = ch;
  img.px.assign(static_cast<std::size_t>(w) * h * ch, 0);
  return img;
}

std::uint8_t lerp(int lo, int hi, int pos, int span) {
  if (span <= 0) {
    return static_cast<std::uint8_t>(lo);
  }
  return static_cast<std::uint8_t>(lo + (hi - lo) * pos / span);
}

// Sets the colour channels of (x, y) to v and the alpha channel (if any) to 255.
void setColour(Img& img, int x, int y, std::uint8_t v) {
  const int colour = img.ch == 4 ? 3 : img.ch;
  for (int c = 0; c < colour; ++c) {
    img.at(x, y, c) = v;
  }
  if (img.ch == 4) {
    img.at(x, y, 3) = 255;
  }
}

} // namespace

Img flatImage(int w, int h, int ch, std::uint8_t value) {
  Img img = blank(w, h, ch);
  std::fill(img.px.begin(), img.px.end(), value);
  return img;
}

Img flatChannels(int w, int h, std::initializer_list<std::uint8_t> values) {
  Img img = blank(w, h, static_cast<int>(values.size()));
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      int c = 0;
      for (std::uint8_t v : values) {
        img.at(x, y, c++) = v;
      }
    }
  }
  return img;
}

Img horizontalRamp(int w, int h, int ch, int lo, int hi) {
  Img img = blank(w, h, ch);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      setColour(img, x, y, lerp(lo, hi, x, w - 1));
    }
  }
  return img;
}

Img verticalRamp(int w, int h, int ch, int lo, int hi) {
  Img img = blank(w, h, ch);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      setColour(img, x, y, lerp(lo, hi, y, h - 1));
    }
  }
  return img;
}

Img checkerboard(int w, int h, int ch, int cell) {
  Img img = blank(w, h, ch);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      setColour(img, x, y, ((x / cell + y / cell) % 2 == 0) ? 255 : 0);
    }
  }
  return img;
}

Img noise(int w, int h, int ch, std::uint32_t seed) {
  Img img = blank(w, h, ch);
  std::uint32_t state = seed * 2654435761u + 12345u;
  for (auto& b : img.px) {
    state = state * 1664525u + 1013904223u;
    b = static_cast<std::uint8_t>(state >> 24);
  }
  return img;
}

Img asymmetricScene(int w, int h, int ch) {
  Img img = blank(w, h, ch);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      int v = 30 + 120 * x / std::max(1, w - 1) + 60 * y / std::max(1, h - 1);
      // A bright block in the upper-left third and a dark one in the lower-right quarter.
      if (x > w / 8 && x < w / 3 && y > h / 10 && y < h / 4) {
        v = 235;
      }
      if (x > 2 * w / 3 && x < 7 * w / 8 && y > 3 * h / 5 && y < 4 * h / 5) {
        v = 15;
      }
      setColour(img, x, y, static_cast<std::uint8_t>(std::clamp(v, 0, 255)));
      if (ch >= 3) {
        img.at(x, y, 1) = static_cast<std::uint8_t>(std::clamp(v / 2 + x * 90 / std::max(1, w), 0, 255));
        img.at(x, y, 2) = static_cast<std::uint8_t>(std::clamp(255 - v / 2, 0, 255));
      }
    }
  }
  return img;
}

Img verticalStep(int w, int h, int ch, std::uint8_t left, std::uint8_t right) {
  Img img = blank(w, h, ch);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      setColour(img, x, y, x < w / 2 ? left : right);
    }
  }
  return img;
}

Img labelled(int w, int h, int ch) {
  Img img = blank(w, h, ch);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      for (int c = 0; c < ch; ++c) {
        img.at(x, y, c) = static_cast<std::uint8_t>(10 * y + x + c * 100);
      }
    }
  }
  return img;
}

Img mirrorHorizontal(const Img& src) {
  Img out = src;
  for (int y = 0; y < src.h; ++y) {
    for (int x = 0; x < src.w; ++x) {
      for (int c = 0; c < src.ch; ++c) {
        out.at(x, y, c) = src.at(src.w - 1 - x, y, c);
      }
    }
  }
  return out;
}

Img mirrorVertical(const Img& src) {
  Img out = src;
  for (int y = 0; y < src.h; ++y) {
    for (int x = 0; x < src.w; ++x) {
      for (int c = 0; c < src.ch; ++c) {
        out.at(x, y, c) = src.at(x, src.h - 1 - y, c);
      }
    }
  }
  return out;
}

int maxAbsDiff(const Img& a, const Img& b) {
  if (a.w != b.w || a.h != b.h || a.ch != b.ch || a.px.size() != b.px.size()) {
    return -1;
  }
  int worst = 0;
  for (std::size_t i = 0; i < a.px.size(); ++i) {
    worst = std::max(worst, std::abs(static_cast<int>(a.px[i]) - static_cast<int>(b.px[i])));
  }
  return worst;
}

std::string geometry(const Img& img) {
  return std::to_string(img.w) + "x" + std::to_string(img.h) + "x" + std::to_string(img.ch);
}

std::string describeDiff(const Img& a, const Img& b) {
  std::string s = geometry(a) + " vs " + geometry(b);
  if (a.w == b.w && a.h == b.h && a.ch == b.ch) {
    for (std::size_t i = 0; i < a.px.size(); ++i) {
      if (a.px[i] != b.px[i]) {
        s += ", first diff at byte " + std::to_string(i) + ": " + std::to_string(a.px[i]) + " vs " +
             std::to_string(b.px[i]);
        break;
      }
    }
  }
  return s;
}

} // namespace pixel_test
