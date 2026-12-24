// og_icon (v0.98.3): the launcher icon of the Cardputer Zero (M5's APPLaunch:
// a PNG, 100 x 100 like most of its own apps). The logo's slashed zero, big,
// in the Glow style: the dark background, the zero in `accent` with a glow
// around it, the slash in the logo's pale accent.
//
//   og_icon [--fonts DIR] [--size N] OUT.png
//
// The icon in the repository (assets/launcher/origenesis_100.png) is made by
// this tool; the launcher entry is scripts/zero/origenesis.desktop.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "gfx/font.h"
#include "gfx/theme.h"
#include "image_write.h"

using namespace og::ui;

namespace {

float channel(Color c, int shift) { return static_cast<float>((c >> shift) & 0xFF) / 255.0f; }

// A box blur, `passes` times (close to a Gaussian), of one plane.
void blur(std::vector<float>& p, int w, int h, int radius, int passes) {
  std::vector<float> t(p.size());
  for (int pass = 0; pass < passes; ++pass) {
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x) {
        float s = 0.0f;
        int n = 0;
        for (int k = -radius; k <= radius; ++k) {
          const int xx = x + k;
          if (xx < 0 || xx >= w) continue;
          s += p[static_cast<size_t>(y) * w + xx];
          ++n;
        }
        t[static_cast<size_t>(y) * w + x] = s / static_cast<float>(n);
      }
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x) {
        float s = 0.0f;
        int n = 0;
        for (int k = -radius; k <= radius; ++k) {
          const int yy = y + k;
          if (yy < 0 || yy >= h) continue;
          s += t[static_cast<size_t>(yy) * w + x];
          ++n;
        }
        p[static_cast<size_t>(y) * w + x] = s / static_cast<float>(n);
      }
  }
}

}  // namespace

int main(int argc, char** argv) {
#ifdef OG_SOURCE_ROOT
  std::string fontsDir = std::string(OG_SOURCE_ROOT) + "/assets/fonts";
#else
  std::string fontsDir = "assets/fonts";
#endif
  std::string out;
  int size = 100;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--fonts" && i + 1 < argc) fontsDir = argv[++i];
    else if (a == "--size" && i + 1 < argc) size = std::clamp(std::atoi(argv[++i]), 32, 512);
    else if (out.empty() && a[0] != '-') out = a;
    else {
      std::fprintf(stderr, "usage: og_icon [--fonts DIR] [--size N] OUT.png\n");
      return 2;
    }
  }
  if (out.empty()) {
    std::fprintf(stderr, "usage: og_icon [--fonts DIR] [--size N] OUT.png\n");
    return 2;
  }
  Fonts fonts;
  if (!fonts.load(fontsDir)) {
    std::fprintf(stderr, "og_icon: no fonts in %s\n", fontsDir.c_str());
    return 1;
  }
  const int w = size, h = size;
  // The zero alone (white on black) for its shape: the glyph centred, the
  // slash from its bottom left to its top right as in the logo.
  Canvas shape(w, h);
  shape.clear(0x000000);
  const int px = size * 9 / 10;
  const int gw = fonts.width(Face::Display, px, "0");
  const int asc = fonts.ascent(Face::Display, px);
  const int capH = asc * 7 / 10;  // the logo's slash top
  const int x0 = (w - gw) / 2;  // the advance box centred
  const int base = (h + capH) / 2 + size / 50;
  fonts.draw(shape, Face::Display, px, x0, base, "0", 0xFFFFFF);
  std::vector<float> zero(static_cast<size_t>(w) * h), cut(zero.size());
  int bx0 = w, by0 = h, bx1 = 0, by1 = 0;  // the glyph's inked box
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const float v = channel(shape.pixels()[static_cast<size_t>(y) * w + x], 16);
      zero[static_cast<size_t>(y) * w + x] = v;
      if (v > 0.5f) {
        bx0 = std::min(bx0, x), by0 = std::min(by0, y);
        bx1 = std::max(bx1, x + 1), by1 = std::max(by1, y + 1);
      }
    }
  // The slash (as the logo: from the bottom left to the top right of the
  // glyph), a round-ended stroke with an antialiased edge.
  const float sw = static_cast<float>(size) / 20.0f;
  const float inset = static_cast<float>(bx1 - bx0) * 0.08f;
  const float ax = static_cast<float>(bx0) + inset, ay = static_cast<float>(by1) - inset * 1.2f;
  const float qx = static_cast<float>(bx1) - inset, qy = static_cast<float>(by0) + inset * 1.2f;
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const float px0 = static_cast<float>(x) + 0.5f - ax, py0 = static_cast<float>(y) + 0.5f - ay;
      const float vx = qx - ax, vy = qy - ay;
      const float t = std::clamp((px0 * vx + py0 * vy) / (vx * vx + vy * vy), 0.0f, 1.0f);
      const float d = std::hypot(px0 - vx * t, py0 - vy * t);
      cut[static_cast<size_t>(y) * w + x] = std::clamp(sw * 0.5f - d + 0.5f, 0.0f, 1.0f);
    }
  std::vector<float> glow = zero, glowWide = zero;
  for (size_t i = 0; i < glow.size(); ++i) glow[i] = std::max(glow[i], cut[i]);
  glowWide = glow;
  blur(glow, w, h, std::max(1, size / 40), 3);
  blur(glowWide, w, h, std::max(2, size / 14), 3);

  std::vector<uint8_t> rgb(static_cast<size_t>(w) * h * 3);
  const Color bg = theme::bg, acc = theme::accent, pale = theme::accentPale;
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const size_t i = static_cast<size_t>(y) * w + x;
      // A faint lift toward the centre (not a flat black square).
      const float dx = (static_cast<float>(x) + 0.5f) / static_cast<float>(w) - 0.5f;
      const float dy = (static_cast<float>(y) + 0.5f) / static_cast<float>(h) - 0.5f;
      const float lift = std::max(0.0f, 1.0f - std::sqrt(dx * dx + dy * dy) * 1.6f) * 0.05f;
      const float g = std::min(1.0f, glow[i] * 0.55f + glowWide[i] * 0.45f);
      for (int ch = 0; ch < 3; ++ch) {
        const int shift = 16 - 8 * ch;
        float v = channel(bg, shift) + lift * channel(acc, shift);
        v += g * channel(acc, shift) * 0.85f;                     // the glow
        v = v * (1.0f - zero[i]) + channel(acc, shift) * zero[i];  // the zero
        v = v * (1.0f - cut[i]) + channel(pale, shift) * cut[i];   // the slash over it
        rgb[i * 3 + static_cast<size_t>(ch)] = static_cast<uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f));
      }
    }
  std::string err;
  if (!og::writePngRgb(out, w, h, rgb, &err)) {
    std::fprintf(stderr, "og_icon: %s\n", err.c_str());
    return 1;
  }
  std::printf("og_icon: %s (%d x %d)\n", out.c_str(), w, h);
  return 0;
}
