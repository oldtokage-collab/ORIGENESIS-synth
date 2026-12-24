#include "gfx/canvas.h"

#include <algorithm>
#include <cmath>

#include "gfx/theme.h"

namespace og::ui {

Color mix(Color a, Color b, float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  auto ch = [t](Color x, Color y, int s) {
    const float u = static_cast<float>((x >> s) & 255), v = static_cast<float>((y >> s) & 255);
    return static_cast<Color>(std::lround(u + (v - u) * t)) << s;
  };
  return ch(a, b, 16) | ch(a, b, 8) | ch(a, b, 0);
}

Canvas::Canvas(int w, int h) : w_(w), h_(h), px_(static_cast<size_t>(w * h), 0) { resetClip(); }

void Canvas::setClip(const Rect& r) {
  const int x0 = std::max(0, r.x), y0 = std::max(0, r.y);
  const int x1 = std::min(w_, r.x + r.w), y1 = std::min(h_, r.y + r.h);
  clip_ = {x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0)};
}

void Canvas::resetClip() { clip_ = {0, 0, w_, h_}; }

void Canvas::clear(Color c) { std::fill(px_.begin(), px_.end(), c); }

void Canvas::blend(int x, int y, Color c, float a) {
  if (!inClip(x, y) || a <= 0.0f) return;
  Color& d = px_[static_cast<size_t>(y * w_ + x)];
  d = a >= 1.0f ? c : mix(d, c, a);
}

void Canvas::fillRect(const Rect& r, Color c, float a) {
  const int x0 = std::max(r.x, clip_.x), y0 = std::max(r.y, clip_.y);
  const int x1 = std::min(r.x + r.w, clip_.x + clip_.w), y1 = std::min(r.y + r.h, clip_.y + clip_.h);
  for (int y = y0; y < y1; ++y)
    for (int x = x0; x < x1; ++x) blend(x, y, c, a);
}

namespace {
// Coverage of pixel (px, py) by a rounded rectangle, sampled 4 x 4.
float roundCoverage(const Rect& r, float rad, int px, int py) {
  int in = 0;
  for (int sy = 0; sy < 4; ++sy)
    for (int sx = 0; sx < 4; ++sx) {
      const float x = static_cast<float>(px) + (static_cast<float>(sx) + 0.5f) / 4.0f;
      const float y = static_cast<float>(py) + (static_cast<float>(sy) + 0.5f) / 4.0f;
      const float l = static_cast<float>(r.x) + rad, rr = static_cast<float>(r.x + r.w) - rad;
      const float t = static_cast<float>(r.y) + rad, b = static_cast<float>(r.y + r.h) - rad;
      const float cx = std::clamp(x, l, rr), cy = std::clamp(y, t, b);
      const float dx = x - cx, dy = y - cy;
      if (x >= static_cast<float>(r.x) && x <= static_cast<float>(r.x + r.w) && y >= static_cast<float>(r.y) &&
          y <= static_cast<float>(r.y + r.h) && dx * dx + dy * dy <= rad * rad)
        ++in;
    }
  return static_cast<float>(in) / 16.0f;
}
}  // namespace

void Canvas::fillRound(const Rect& r, int radius, Color c, float a) {
  const float rad = static_cast<float>(std::clamp(radius, 0, std::min(r.w, r.h) / 2));
  const int ri = static_cast<int>(rad);
  for (int y = r.y; y < r.y + r.h; ++y)
    for (int x = r.x; x < r.x + r.w; ++x) {
      const bool corner = (x < r.x + ri || x >= r.x + r.w - ri) && (y < r.y + ri || y >= r.y + r.h - ri);
      blend(x, y, c, corner ? a * roundCoverage(r, rad, x, y) : a);
    }
}

void Canvas::strokeRound(const Rect& r, int radius, Color c, float a) {
  if (r.w <= 0 || r.h <= 0) return;
  const float rad = static_cast<float>(std::clamp(radius, 0, std::min(r.w, r.h) / 2));
  const Rect inner{r.x + 1, r.y + 1, r.w - 2, r.h - 2};
  const float rin = std::max(0.0f, rad - 1.0f);
  const int ri = static_cast<int>(rad);
  for (int y = r.y; y < r.y + r.h; ++y)
    for (int x = r.x; x < r.x + r.w; ++x) {
      const bool edge = x == r.x || y == r.y || x == r.x + r.w - 1 || y == r.y + r.h - 1;
      const bool corner = (x < r.x + ri + 1 || x >= r.x + r.w - ri - 1) && (y < r.y + ri + 1 || y >= r.y + r.h - ri - 1);
      if (!corner) {
        if (edge) blend(x, y, c, a);
        continue;
      }
      const float cov = roundCoverage(r, rad, x, y) - roundCoverage(inner, rin, x, y);
      if (cov > 0.0f) blend(x, y, c, a * cov);
    }
}

void Canvas::hline(int x0, int x1, int y, Color c, float a) {
  if (x1 < x0) std::swap(x0, x1);
  for (int x = x0; x <= x1; ++x) blend(x, y, c, a);
}

void Canvas::vline(int x, int y0, int y1, Color c, float a) {
  if (y1 < y0) std::swap(y0, y1);
  for (int y = y0; y <= y1; ++y) blend(x, y, c, a);
}

void Canvas::line(float x0, float y0, float x1, float y1, Color c, float a, float width) {
  if (width > 1.0f) {
    // Parallel strokes across the normal.
    const float dx = x1 - x0, dy = y1 - y0, len = std::sqrt(dx * dx + dy * dy);
    if (len <= 0.0f) return;
    const float nx = -dy / len, ny = dx / len;
    const int n = static_cast<int>(std::ceil(width));
    for (int i = 0; i < n; ++i) {
      const float o = (static_cast<float>(i) - static_cast<float>(n - 1) * 0.5f) * (width / static_cast<float>(n));
      line(x0 + nx * o, y0 + ny * o, x1 + nx * o, y1 + ny * o, c, a, 1.0f);
    }
    return;
  }
  // Xiaolin Wu.
  const bool steep = std::fabs(y1 - y0) > std::fabs(x1 - x0);
  if (steep) {
    std::swap(x0, y0);
    std::swap(x1, y1);
  }
  if (x0 > x1) {
    std::swap(x0, x1);
    std::swap(y0, y1);
  }
  const float dx = x1 - x0, grad = dx == 0.0f ? 1.0f : (y1 - y0) / dx;
  auto plot = [&](int x, int y, float cov) {
    if (steep)
      blend(y, x, c, a * cov);
    else
      blend(x, y, c, a * cov);
  };
  const int xs = static_cast<int>(std::lround(x0)), xe = static_cast<int>(std::lround(x1));
  float y = y0 + grad * (static_cast<float>(xs) - x0);
  for (int x = xs; x <= xe; ++x) {
    const float fy = std::floor(y), f = y - fy;
    plot(x, static_cast<int>(fy), 1.0f - f);
    plot(x, static_cast<int>(fy) + 1, f);
    y += grad;
  }
}

void Canvas::glow(const Rect& r, int radius, Color c, int spread, float strength) {
  if (theme::glowScale <= 0.0f) return;
  strength *= theme::glowScale;
  for (int i = spread; i >= 1; --i) {
    const float t = static_cast<float>(i) / static_cast<float>(spread + 1);
    const Rect g{r.x - i, r.y - i, r.w + 2 * i, r.h + 2 * i};
    strokeRound(g, radius + i, c, strength * (1.0f - t) * (1.0f - t));
  }
}

void Canvas::mask(int x, int y, int w, int h, const uint8_t* cov, int stride, Color c, float a) {
  for (int j = 0; j < h; ++j)
    for (int i = 0; i < w; ++i) {
      const uint8_t v = cov[j * stride + i];
      if (v) blend(x + i, y + j, c, a * static_cast<float>(v) / 255.0f);
    }
}

std::vector<uint8_t> Canvas::rgb(int scale) const {
  scale = std::max(1, scale);
  const int W = w_ * scale, H = h_ * scale;
  std::vector<uint8_t> out(static_cast<size_t>(W * H * 3));
  for (int y = 0; y < H; ++y)
    for (int x = 0; x < W; ++x) {
      const Color c = px_[static_cast<size_t>((y / scale) * w_ + x / scale)];
      uint8_t* p = &out[static_cast<size_t>((y * W + x) * 3)];
      p[0] = static_cast<uint8_t>(c >> 16);
      p[1] = static_cast<uint8_t>(c >> 8);
      p[2] = static_cast<uint8_t>(c);
    }
  return out;
}

void Canvas::mixOver(const Canvas& over, float a) {
  const uint32_t t = static_cast<uint32_t>(std::clamp(a, 0.0f, 1.0f) * 256.0f), u = 256 - t;
  const size_t n = std::min(px_.size(), over.px_.size());
  for (size_t i = 0; i < n; ++i) {
    const uint32_t p = px_[i], q = over.px_[i];
    px_[i] = ((((p & 0xFF00FFu) * u + (q & 0xFF00FFu) * t) >> 8) & 0xFF00FFu) | ((((p & 0x00FF00u) * u + (q & 0x00FF00u) * t) >> 8) & 0x00FF00u);
  }
}

}  // namespace og::ui
