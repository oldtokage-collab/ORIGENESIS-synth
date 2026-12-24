#include "splash.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "gfx/font.h"
#include "gfx/theme.h"

namespace og::ui {

namespace {

// The master's own numbers (viewBox units); one unit is kScale pixels.
constexpr float kScale = 0.64f, kLeft = 16.3f, kTop = 57.35f;
constexpr float kLine = 2.35f;  // the letters' width
constexpr float kPeakTop = -8.0f, kPeakBottom = 56.0f;  // the N, over and under the others (0 .. 48)
constexpr int kTextH = 24;  // rows at the bottom with words
constexpr double kPi = 3.14159265358979323846;

struct Letter {
  float x;
  const char* d;
};
constexpr Letter kLetters[] = {
    {57, "M0 48V0H30Q36 0 36 6V18Q36 24 30 24H0M20 24L36 48"},
    {111, "M0 0V48"},
    {129, "M36 6Q36 0 30 0H6Q0 0 0 6V42Q0 48 6 48H30Q36 48 36 42V26H20"},
    {183, "M36 0H0V48H36M0 24H24"},
    {235, "M0 48V-8L36 56V0"},
    {289, "M36 0H0V48H36M0 24H24"},
    {341, "M36 0H6Q0 0 0 6V18Q0 24 6 24H30Q36 24 36 30V42Q36 48 30 48H0"},
    {395, "M0 0V48"},
    {413, "M36 0H6Q0 0 0 6V18Q0 24 6 24H30Q36 24 36 30V42Q36 48 30 48H0"},
};

float ease(double x) {
  const float v = static_cast<float>(std::clamp(x, 0.0, 1.0));
  return v * v * (3.0f - 2.0f * v);
}

}  // namespace

// Points in pixels; `start`: the first point of a line of its own.
struct Splash::Path {
  struct P {
    float x, y;
    bool start;
  };
  std::vector<P> p;
  void to(float x, float y, bool start = false) { p.push_back({kLeft + kScale * x, kTop + kScale * y, start}); }

  static Path letter(const Letter& l) {
    Path o;
    float x = 0, y = 0;
    char cmd = 0;
    const char* s = l.d;
    auto num = [&] {
      char* e = nullptr;
      const float v = std::strtof(s, &e);
      s = e;
      return v;
    };
    while (*s) {
      cmd = *s++;
      if (cmd == 'M' || cmd == 'L') {
        x = num();
        y = num();
      } else if (cmd == 'H') {
        x = num();
      } else if (cmd == 'V') {
        y = num();
      } else {  // Q
        const float cx = num(), cy = num(), ex = num(), ey = num();
        for (int i = 1; i < 6; ++i) {
          const float t = static_cast<float>(i) / 6.0f, u = 1.0f - t;
          o.to(l.x + u * u * x + 2 * u * t * cx + t * t * ex, u * u * y + 2 * u * t * cy + t * t * ey);
        }
        x = ex;
        y = ey;
      }
      o.to(l.x + x, y, cmd == 'M');
    }
    return o;
  }
  static Path ellipse(float cx, float cy, float rx, float ry, float degrees) {
    Path o;
    const double a = degrees * kPi / 180.0;
    constexpr int kN = 64;
    for (int i = 0; i <= kN; ++i) {
      const double t = 2.0 * kPi * i / kN, u = rx * std::cos(t), v = ry * std::sin(t);
      o.to(static_cast<float>(cx + u * std::cos(a) - v * std::sin(a)), static_cast<float>(cy + u * std::sin(a) + v * std::cos(a)), i == 0);
    }
    return o;
  }
};

// `half`: half the line's width, `hollow`: half the gap inside it (the
// striped zero), both in viewBox units. Square ends, pointed corners.
void Splash::add(const Path& path, float half, float hollow, double from, double to, Color color, bool peak) {
  half *= kScale;
  hollow *= kScale;
  const std::vector<Path::P>& p = path.p;
  float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f, total = 0.0f;
  for (size_t i = 0; i < p.size(); ++i) {
    x0 = std::min(x0, p[i].x);
    x1 = std::max(x1, p[i].x);
    y0 = std::min(y0, p[i].y);
    y1 = std::max(y1, p[i].y);
    if (!p[i].start) total += std::hypot(p[i].x - p[i - 1].x, p[i].y - p[i - 1].y);
  }
  const float pad = peak ? half * 4.2f + 1.0f : half + 1.0f;  // the N's peaks: 3.9 half widths
  Shape s;
  s.x0 = static_cast<int>(std::floor(x0 - pad));
  s.y0 = static_cast<int>(std::floor(y0 - pad));
  s.w = static_cast<int>(std::ceil(x1 + pad)) - s.x0;
  s.h = static_cast<int>(std::ceil(y1 + pad)) - s.y0;
  s.at = cov_.size();
  s.from = from;
  s.to = to;
  s.color = color;
  s.peak = peak;
  cov_.resize(s.at + static_cast<size_t>(s.w * s.h) * 16, 255);
  uint8_t* cov = cov_.data() + s.at;
  // Every point of the grid inside the box (pixels), given to `f`.
  auto points = [&](float ax, float ay, float bx, float by, auto&& f) {
    const int gx0 = std::max(0, static_cast<int>((ax - static_cast<float>(s.x0)) * 4.0f) - 1), gx1 = std::min(s.w * 4 - 1, static_cast<int>((bx - static_cast<float>(s.x0)) * 4.0f) + 1);
    const int gy0 = std::max(0, static_cast<int>((ay - static_cast<float>(s.y0)) * 4.0f) - 1), gy1 = std::min(s.h * 4 - 1, static_cast<int>((by - static_cast<float>(s.y0)) * 4.0f) + 1);
    for (int gy = gy0; gy <= gy1; ++gy)
      for (int gx = gx0; gx <= gx1; ++gx) {
        const float len = f(static_cast<float>(s.x0) + (static_cast<float>(gx) + 0.5f) * 0.25f, static_cast<float>(s.y0) + (static_cast<float>(gy) + 0.5f) * 0.25f);
        if (len < 0.0f) continue;
        uint8_t& o = cov[static_cast<size_t>((gy / 4) * s.w + gx / 4) * 16 + static_cast<size_t>((gy & 3) * 4 + (gx & 3))];
        o = std::min(o, static_cast<uint8_t>(std::min(254.0f, 254.0f * len / total)));
      }
  };
  float at = 0.0f;
  for (size_t i = 1; i < p.size(); ++i) {
    if (p[i].start) continue;
    const float dx = p[i].x - p[i - 1].x, dy = p[i].y - p[i - 1].y, len = std::hypot(dx, dy);
    if (len <= 0.0f) continue;
    const float ux = dx / len, uy = dy / len;
    const bool first = p[i - 1].start, last = i + 1 == p.size() || p[i + 1].start;
    const float ex0 = first && hollow <= 0.0f ? half : 0.0f, ex1 = last && hollow <= 0.0f ? half : 0.0f;
    points(std::min(p[i].x, p[i - 1].x) - 2 * half, std::min(p[i].y, p[i - 1].y) - 2 * half, std::max(p[i].x, p[i - 1].x) + 2 * half,
           std::max(p[i].y, p[i - 1].y) + 2 * half, [&](float x, float y) {
             const float a = (x - p[i - 1].x) * ux + (y - p[i - 1].y) * uy, d = std::fabs((y - p[i - 1].y) * ux - (x - p[i - 1].x) * uy);
             if (a < -ex0 || a > len + ex1 || d > half || d < hollow) return -1.0f;
             return at + std::clamp(a, 0.0f, len);
           });
    at += len;
    if (last) continue;
    // The corner: what both lines, made longer, share beyond their ends.
    const float ex = p[i + 1].x - p[i].x, ey = p[i + 1].y - p[i].y, el = std::hypot(ex, ey);
    if (el <= 0.0f) continue;
    const float vx = ex / el, vy = ey / el, reach = peak ? half * 4.2f : half * 1.6f;
    points(p[i].x - reach, p[i].y - reach, p[i].x + reach, p[i].y + reach, [&](float x, float y) {
      const float qx = x - p[i].x, qy = y - p[i].y;
      if (qx * ux + qy * uy < 0.0f || qx * vx + qy * vy > 0.0f) return -1.0f;
      const float d0 = std::fabs(qy * ux - qx * uy), d1 = std::fabs(qy * vx - qx * vy);
      if (d0 > half || d1 > half || (d0 < hollow && d1 < hollow)) return -1.0f;
      return at;
    });
  }
  s.all = all_.size();
  all_.resize(s.all + static_cast<size_t>(s.w * s.h), 0);
  for (int i = 0; i < s.w * s.h; ++i)
    for (int k = 0; k < 16; ++k) all_[s.all + static_cast<size_t>(i)] += cov[i * 16 + k] < 255;
  shapes_.push_back(s);
}

void Splash::prepareLogo() {
  cov_.clear();
  shapes_.clear();
  all_.clear();
  cov_.reserve(400 * 1024);  // one block, given back whole
  add(Path::ellipse(18, 24, 16.5f, 23, 0), 2.7f, 0.95f, 0.0, 0.45, kRed);
  add(Path::ellipse(18, 24, 31, 8, -58), 0.575f, 0.0f, 0.15, 0.6, kWhite);
  int i = 0;
  for (const Letter& l : kLetters) {
    const double t = 0.55 + 0.1 * i;
    add(Path::letter(l), kLine * 0.5f, 0.0f, t, t + 0.22, kWhite, i == 4);
    ++i;
  }
}

void Splash::prepareText(Fonts& f, const std::string& version) {
  text_.assign(static_cast<size_t>(2 * kScreenW * kTextH), 0);
  const std::string words[2] = {version, "ANY KEY"};
  for (int k = 0; k < 2; ++k) {
    Canvas c(kScreenW, kTextH);
    c.clear(0);
    const int px = k == 0 ? theme::kSmall : theme::kTiny, w = f.width(Face::Mono, px, words[k]);
    f.draw(c, Face::Mono, px, k == 0 ? (kScreenW - w) / 2 : kScreenW - 7 - w, k == 0 ? 11 : 17, words[k], 0xFFFFFF);
    for (int n = 0; n < kScreenW * kTextH; ++n)
      text_[static_cast<size_t>(k * kScreenW * kTextH + n)] = static_cast<uint8_t>(c.pixels()[static_cast<size_t>(n)] & 255);
  }
}

void Splash::release() {
  cov_ = {};
  all_ = {};
  shapes_ = {};
  text_ = {};
}

float Splash::left(double sec, double fadeAt) { return 1.0f - ease((sec - fadeAt) / kFadeSec); }

void Splash::draw(Canvas& c, double sec) const {
  c.resetClip();
  c.clear(kGround);
  const float peakX[2] = {kLeft + kScale * 235, kLeft + kScale * 271}, peakY[2] = {kTop + kScale * kPeakTop, kTop + kScale * kPeakBottom};
  const double sincePeak = sec - 1.6;
  const float flash = sincePeak < 0.0 ? 0.0f : static_cast<float>(std::exp(-sincePeak / 0.12)) * ease(1.0 - sincePeak / 0.45);
  for (const Shape& s : shapes_) {
    if (sec < s.from) continue;
    const int upTo = static_cast<int>(254.0f * ease((sec - s.from) / (s.to - s.from)));
    const bool whole = sec >= s.to;
    const uint8_t *p = cov_.data() + s.at, *all = all_.data() + s.all;
    for (int y = 0; y < s.h; ++y) {
      for (int x = 0; x < s.w; ++x, p += 16) {
        int n = *all++;
        if (!n) continue;
        if (!whole) {
          n = 0;
          for (int k = 0; k < 16; ++k) n += p[k] <= upTo;
        }
        if (!n) continue;
        Color col = s.color;
        if (s.peak && flash > 0.0f) {
          float d = 1e9f;
          for (int k = 0; k < 2; ++k) d = std::min(d, std::hypot(static_cast<float>(s.x0 + x) - peakX[k], static_cast<float>(s.y0 + y) - peakY[k]));
          col = mix(kWhite, kRed, flash * std::clamp(1.6f - d / 9.0f, 0.0f, 1.0f));
        }
        c.blend(s.x0 + x, s.y0 + y, col, static_cast<float>(n) / 16.0f);
      }
    }
  }
  if (sec >= 0.55 && !shapes_.empty()) {  // the planet
    const float r = kScale * 2.9f * ease((sec - 0.55) / 0.12), px = kLeft + kScale * 35, py = kTop + kScale * -1;
    for (int y = static_cast<int>(py - 3); y <= static_cast<int>(py + 3); ++y)
      for (int x = static_cast<int>(px - 3); x <= static_cast<int>(px + 3); ++x) {
        const float d = std::hypot(static_cast<float>(x) + 0.5f - px, static_cast<float>(y) + 0.5f - py);
        const float a = std::clamp(r - d + 0.5f, 0.0f, 1.0f);
        if (a > 0.0f) c.blend(x, y, kWhite, a);
      }
  }
  if (flash > 0.02f) {  // a little light around the two peaks
    for (int k = 0; k < 2; ++k)
      for (int y = -9; y <= 9; ++y)
        for (int x = -9; x <= 9; ++x) {
          const float d = std::hypot(static_cast<float>(x), static_cast<float>(y)) / 9.0f;
          if (d < 1.0f) c.blend(static_cast<int>(peakX[k]) + x, static_cast<int>(peakY[k]) + y, kRed, 0.4f * flash * (1.0f - d) * (1.0f - d));
        }
  }
  if (sec >= 1.6) {  // the wave under the logo, flowing to the left
    const float in = ease((sec - 1.6) / 0.3), x0 = kLeft, x1 = kLeft + kScale * 449.0f, t = static_cast<float>(sec);
    float px = 0, py = 0;
    for (int i = 0; static_cast<float>(i) <= x1 - x0; ++i) {
      const float x = x0 + static_cast<float>(i), u = static_cast<float>(i) / (x1 - x0), env = std::sin(3.14159f * u);
      const float y = 119.0f + 4.5f * env * (0.6f * std::sin(0.075f * x + 5.0f * t) + 0.4f * std::sin(0.19f * x + 8.2f * t + 1.3f) * std::sin(0.021f * x + 0.9f * t));
      if (i) c.line(px, py, x, y, kRed, 0.85f * in * std::min(1.0f, 6.0f * std::min(u, 1.0f - u)), 1.0f);
      px = x;
      py = y;
    }
  }
  if (text_.empty()) return;
  const float a[2] = {ease((sec - 1.7) / 0.2), 0.8f * ease((sec - 2.2) / 0.3)};
  for (int k = 0; k < 2; ++k) {
    if (a[k] <= 0.0f) continue;
    c.mask(0, kScreenH - kTextH, kScreenW, kTextH, text_.data() + k * kScreenW * kTextH, kScreenW, 0x8A93A6, a[k]);
  }
}

}  // namespace og::ui
