#include "core/develop.h"

#include <algorithm>
#include <cmath>

namespace og {
namespace {

constexpr int kH = ImageGrid::kRows;
constexpr float kPi = 3.14159265358979f;

float clampRange(float v, float lo, float hi, float def) {
  if (!std::isfinite(v)) return def;
  return std::clamp(v, lo, hi);
}

float smoothstep(float e0, float e1, float x) {
  const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

float srgbToLinearExact(float v) {
  if (v <= 0.04045f) return v / 12.92f;
  return std::pow((v + 0.055f) / 1.055f, 2.4f);
}

float linearToSrgbExact(float v) {
  if (v <= 0.0031308f) return v * 12.92f;
  return 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
}

// Table lookups (linear interpolation) for 0..1; exact outside.
template <int N, float (*F)(float)>
struct CurveTable {
  std::array<float, N + 1> t;
  CurveTable() {
    for (int i = 0; i <= N; ++i) t[static_cast<size_t>(i)] = F(static_cast<float>(i) / N);
  }
  float operator()(float v) const {
    if (!(v >= 0.0f) || v > 1.0f) return F(v);
    const float x = v * N;
    const int i = std::min(static_cast<int>(x), N - 1);
    return t[static_cast<size_t>(i)] + (t[static_cast<size_t>(i + 1)] - t[static_cast<size_t>(i)]) * (x - i);
  }
};

float srgbToLinear(float v) {
  static const CurveTable<4096, srgbToLinearExact> table;
  return table(v);
}

float linearToSrgb(float v) {
  static const CurveTable<16384, linearToSrgbExact> table;
  return table(v);
}

float lumaOf(float r, float g, float b) { return 0.299f * r + 0.587f * g + 0.114f * b; }

uint32_t hash3(uint32_t x, uint32_t y, uint32_t s) {
  uint32_t h = x * 0x8DA6B343u ^ y * 0xD8163841u ^ s * 0xCB1AB31Fu;
  h ^= h >> 13;
  h *= 0x5BD1E995u;
  h ^= h >> 15;
  return h;
}

// -1..1
float hashUnit(uint32_t x, uint32_t y, uint32_t s) {
  return static_cast<float>(hash3(x, y, s) & 0xFFFFFFu) / static_cast<float>(0xFFFFFF) * 2.0f - 1.0f;
}

// Separable Gaussian blur of one plane (w x kH), edges clamped. A sigma of
// 0 skips that axis.
void gaussian(std::vector<float>& p, int w, float sx, float sy, std::vector<float>& tmp, std::vector<float>& k) {
  auto kernel = [&k](float s) {
    const int r = std::max(1, static_cast<int>(std::ceil(3.0f * s)));
    k.resize(static_cast<size_t>(2 * r + 1));
    float sum = 0.0f;
    for (int i = -r; i <= r; ++i) {
      const float v = std::exp(-0.5f * static_cast<float>(i * i) / (s * s));
      k[static_cast<size_t>(i + r)] = v;
      sum += v;
    }
    for (float& v : k) v /= sum;
    return r;
  };
  const size_t n = static_cast<size_t>(w) * kH;
  tmp.resize(n);
  if (sx > 0.0f && w > 1) {
    const int r = kernel(sx);
    const float* kc = k.data() + r;  // kc[-r..r]
    for (int y = 0; y < kH; ++y) {
      const float* row = &p[static_cast<size_t>(y) * w];
      float* o = &tmp[static_cast<size_t>(y) * w];
      for (int x = 0; x < w; ++x) {
        float acc = 0.0f;
        if (x >= r && x < w - r) {
          const float* s = row + x;
          for (int i = -r; i <= r; ++i) acc += kc[i] * s[i];
        } else {
          for (int i = -r; i <= r; ++i) acc += kc[i] * row[std::clamp(x + i, 0, w - 1)];
        }
        o[x] = acc;
      }
    }
    std::copy(tmp.begin(), tmp.begin() + static_cast<std::ptrdiff_t>(n), p.begin());
  }
  if (sy > 0.0f) {
    const int r = kernel(sy);
    for (int y = 0; y < kH; ++y) {
      float* o = &tmp[static_cast<size_t>(y) * w];
      std::fill(o, o + w, 0.0f);
      for (int i = -r; i <= r; ++i) {
        const float kk = k[static_cast<size_t>(i + r)];
        const float* s = &p[static_cast<size_t>(std::clamp(y + i, 0, kH - 1)) * w];
        for (int x = 0; x < w; ++x) o[x] += kk * s[x];
      }
    }
    std::copy(tmp.begin(), tmp.begin() + static_cast<std::ptrdiff_t>(n), p.begin());
  }
}

void directionSigmas(DevelopDirection dir, float s, float& sx, float& sy) {
  sx = dir == DevelopDirection::Vertical ? 0.0f : s;
  sy = dir == DevelopDirection::Horizontal ? 0.0f : s;
}

// Tone curve as a table over 0..1 (monotone cubic through the points, so the
// curve does not overshoot between them; flat outside the end points).
void buildCurveLut(const DevelopSettings& d, std::array<float, 1025>& lut) {
  const int n = d.curvePoints;
  float xs[kToneCurveMaxPoints]{}, ys[kToneCurveMaxPoints]{}, m[kToneCurveMaxPoints]{}, dk[kToneCurveMaxPoints]{};
  for (int i = 0; i < n; ++i) {
    xs[i] = d.curve[static_cast<size_t>(i)].x / 255.0f;
    ys[i] = d.curve[static_cast<size_t>(i)].y / 255.0f;
  }
  for (int i = 0; i + 1 < n; ++i) dk[i] = (ys[i + 1] - ys[i]) / (xs[i + 1] - xs[i]);
  m[0] = dk[0];
  m[n - 1] = dk[n - 2];
  for (int i = 1; i + 1 < n; ++i) m[i] = dk[i - 1] * dk[i] <= 0.0f ? 0.0f : 0.5f * (dk[i - 1] + dk[i]);
  for (int i = 0; i + 1 < n; ++i) {
    if (dk[i] == 0.0f) {
      m[i] = m[i + 1] = 0.0f;
      continue;
    }
    const float a = m[i] / dk[i], b = m[i + 1] / dk[i];
    const float s = a * a + b * b;
    if (s > 9.0f) {
      const float t = 3.0f / std::sqrt(s);
      m[i] = t * a * dk[i];
      m[i + 1] = t * b * dk[i];
    }
  }
  for (size_t j = 0; j < lut.size(); ++j) {
    const float x = static_cast<float>(j) / static_cast<float>(lut.size() - 1);
    float y;
    if (x <= xs[0]) {
      y = ys[0];
    } else if (x >= xs[n - 1]) {
      y = ys[n - 1];
    } else {
      int i = 0;
      while (i + 2 < n && x > xs[i + 1]) ++i;
      const float h = xs[i + 1] - xs[i], t = (x - xs[i]) / h;
      const float t2 = t * t, t3 = t2 * t;
      y = (2 * t3 - 3 * t2 + 1) * ys[i] + (t3 - 2 * t2 + t) * h * m[i] + (-2 * t3 + 3 * t2) * ys[i + 1] +
          (t3 - t2) * h * m[i + 1];
    }
    lut[j] = std::clamp(y, 0.0f, 1.0f);
  }
}

// Brightness after the Basic tone controls (perceptual values, 0..1 and
// above for highlights that exposure pushed past white).
float toneMap(float l, const DevelopSettings& d) {
  const float wh = d.whites / 100.0f, bl = d.blacks / 100.0f;
  const float wp = 1.0f - 0.3f * wh;   // white point: + clips more, - lowers the ceiling
  const float bp = -0.15f * bl;        // black point: - cuts the darkest values (a gate)
  float v = std::max(0.0f, (l - bp) / (wp - bp));
  const float h = d.highlights / 100.0f;
  if (h != 0.0f) v += 0.35f * h * std::max(0.0f, v - 0.4f) / 0.6f;
  const float s = d.shadows / 100.0f;
  if (s != 0.0f && v < 0.6f) {
    const float u = v / 0.6f;
    v += 0.12f * s * 4.0f * u * (1.0f - u);
  }
  const float c = d.contrast / 100.0f;
  if (c > 0.0f && v <= 1.0f) {
    v += c * (0.5f - 0.5f * std::cos(kPi * v) - v);  // S-curve around the middle
  } else if (c < 0.0f) {
    v += -c * (0.5f + (v - 0.5f) * 0.4f - v);  // flatten towards the middle
  }
  return std::max(0.0f, v);
}

}  // namespace

void toneCurveTable(const DevelopSettings& d, std::array<float, 1025>& lut) { buildCurveLut(d, lut); }

bool DevelopSettings::operator==(const DevelopSettings& o) const {
  if (curvePoints != o.curvePoints) return false;
  for (int i = 0; i < curvePoints; ++i) {
    if (curve[static_cast<size_t>(i)].x != o.curve[static_cast<size_t>(i)].x ||
        curve[static_cast<size_t>(i)].y != o.curve[static_cast<size_t>(i)].y)
      return false;
  }
  return temp == o.temp && tint == o.tint && exposure == o.exposure && contrast == o.contrast &&
         highlights == o.highlights && shadows == o.shadows && whites == o.whites && blacks == o.blacks &&
         texture == o.texture && clarity == o.clarity && dehaze == o.dehaze && vibrance == o.vibrance &&
         saturation == o.saturation && sharpenAmount == o.sharpenAmount && sharpenRadius == o.sharpenRadius &&
         sharpenDetail == o.sharpenDetail && sharpenMasking == o.sharpenMasking &&
         sharpenDirection == o.sharpenDirection && noiseLuminance == o.noiseLuminance &&
         noiseColor == o.noiseColor && vignetteAmount == o.vignetteAmount &&
         vignetteMidpoint == o.vignetteMidpoint && vignetteFeather == o.vignetteFeather &&
         grainAmount == o.grainAmount && grainSize == o.grainSize && grainRoughness == o.grainRoughness &&
         cropLeft == o.cropLeft && cropRight == o.cropRight && cropTop == o.cropTop &&
         cropBottom == o.cropBottom && flipHorizontal == o.flipHorizontal && flipVertical == o.flipVertical &&
         blur == o.blur && blurDirection == o.blurDirection;
}

void sanitize(DevelopSettings& d) {
  const DevelopSettings def;
  for (float* v : {&d.temp, &d.tint, &d.contrast, &d.highlights, &d.shadows, &d.whites, &d.blacks, &d.texture,
                   &d.clarity, &d.dehaze, &d.vibrance, &d.saturation, &d.vignetteAmount}) {
    *v = clampRange(*v, -100.0f, 100.0f, 0.0f);
  }
  d.exposure = clampRange(d.exposure, -5.0f, 5.0f, 0.0f);
  d.sharpenAmount = clampRange(d.sharpenAmount, 0.0f, 150.0f, 0.0f);
  d.sharpenRadius = clampRange(d.sharpenRadius, 0.5f, 3.0f, def.sharpenRadius);
  d.sharpenDetail = clampRange(d.sharpenDetail, 0.0f, 100.0f, def.sharpenDetail);
  d.vignetteMidpoint = clampRange(d.vignetteMidpoint, 0.0f, 100.0f, def.vignetteMidpoint);
  d.vignetteFeather = clampRange(d.vignetteFeather, 0.0f, 100.0f, def.vignetteFeather);
  d.grainSize = clampRange(d.grainSize, 0.0f, 100.0f, def.grainSize);
  d.grainRoughness = clampRange(d.grainRoughness, 0.0f, 100.0f, def.grainRoughness);
  for (float* v : {&d.sharpenMasking, &d.noiseLuminance, &d.noiseColor, &d.grainAmount, &d.cropLeft, &d.cropRight,
                   &d.cropTop, &d.cropBottom, &d.blur}) {
    *v = clampRange(*v, 0.0f, 100.0f, 0.0f);
  }
  if (!isValidDevelopDirection(static_cast<int>(d.sharpenDirection))) d.sharpenDirection = DevelopDirection::Both;
  if (!isValidDevelopDirection(static_cast<int>(d.blurDirection))) d.blurDirection = DevelopDirection::Both;
  // Curve: clamped, sorted by x, one point per x, 2..16 points.
  int n = std::clamp(d.curvePoints, 0, kToneCurveMaxPoints);
  for (int i = 0; i < n; ++i) {
    CurvePoint& p = d.curve[static_cast<size_t>(i)];
    p.x = clampRange(p.x, 0.0f, 255.0f, 0.0f);
    p.y = clampRange(p.y, 0.0f, 255.0f, p.x);
  }
  std::stable_sort(d.curve.begin(), d.curve.begin() + n,
                   [](const CurvePoint& a, const CurvePoint& b) { return a.x < b.x; });
  int k = 0;
  for (int i = 0; i < n; ++i) {
    if (k > 0 && d.curve[static_cast<size_t>(i)].x <= d.curve[static_cast<size_t>(k - 1)].x) {
      d.curve[static_cast<size_t>(k - 1)] = d.curve[static_cast<size_t>(i)];  // same x: the later point wins
      continue;
    }
    d.curve[static_cast<size_t>(k++)] = d.curve[static_cast<size_t>(i)];
  }
  if (k < 2) {
    d.curve = def.curve;
    k = def.curvePoints;
  }
  for (int i = k; i < kToneCurveMaxPoints; ++i) d.curve[static_cast<size_t>(i)] = CurvePoint{};
  d.curvePoints = k;
}

bool toneCurveIsIdentity(const DevelopSettings& d) {
  if (d.curvePoints < 2) return true;
  if (d.curve[0].x != 0.0f || d.curve[static_cast<size_t>(d.curvePoints - 1)].x != 255.0f) return false;
  for (int i = 0; i < d.curvePoints; ++i) {
    if (d.curve[static_cast<size_t>(i)].x != d.curve[static_cast<size_t>(i)].y) return false;
  }
  return true;
}

bool isIdentity(const DevelopSettings& d) {
  return d.temp == 0.0f && d.tint == 0.0f && d.exposure == 0.0f && d.contrast == 0.0f && d.highlights == 0.0f &&
         d.shadows == 0.0f && d.whites == 0.0f && d.blacks == 0.0f && d.texture == 0.0f && d.clarity == 0.0f &&
         d.dehaze == 0.0f && d.vibrance == 0.0f && d.saturation == 0.0f && toneCurveIsIdentity(d) &&
         d.sharpenAmount == 0.0f && d.noiseLuminance == 0.0f && d.noiseColor == 0.0f &&
         d.vignetteAmount == 0.0f && d.grainAmount == 0.0f && d.cropLeft == 0.0f && d.cropRight == 0.0f &&
         d.cropTop == 0.0f && d.cropBottom == 0.0f && !d.flipHorizontal && !d.flipVertical && d.blur == 0.0f;
}

uint32_t developSeed(uint32_t patchSeed, int slot) {
  return patchSeed * 0x9E3779B1u + static_cast<uint32_t>(slot + 1) * 0x85EBCA77u;
}

DevelopFrame developFrame(const DevelopSettings& d, int srcCols) {
  DevelopFrame f;
  const int sw = std::max(1, srcCols);
  // At least one column and one row remain.
  float x0 = sw * d.cropLeft / 100.0f, x1 = sw * (1.0f - d.cropRight / 100.0f);
  float y0 = kH * d.cropTop / 100.0f, y1 = kH * (1.0f - d.cropBottom / 100.0f);
  auto atLeastOne = [](float& a, float& b, float size) {
    if (b - a >= 1.0f) return;
    const float c = std::clamp(0.5f * (a + b), 0.5f, size - 0.5f);
    a = c - 0.5f;
    b = c + 0.5f;
  };
  atLeastOne(x0, x1, static_cast<float>(sw));
  atLeastOne(y0, y1, static_cast<float>(kH));
  f.x0 = x0;
  f.x1 = x1;
  f.y0 = y0;
  f.y1 = y1;
  f.flipH = d.flipHorizontal;
  f.flipV = d.flipVertical;
  f.cropped = x0 != 0.0f || x1 != static_cast<float>(sw) || y0 != 0.0f || y1 != static_cast<float>(kH);
  return f;
}

void ImageDeveloper::run(const ImageGrid& src, const DevelopSettings& d, uint32_t seed, ImageGrid& out) {
  const int sw = src.cols();
  if (sw <= 0) {
    out = ImageGrid();
    return;
  }
  // 1. Crop and flip (on the grid; at least one column and one row remain).
  const DevelopFrame frame = developFrame(d, sw);
  const float x0 = frame.x0, x1 = frame.x1, y0 = frame.y0, y1 = frame.y1;
  const bool cropped = frame.cropped;
  const int w = cropped ? std::max(1, static_cast<int>(std::lround(x1 - x0))) : sw;
  const size_t n = static_cast<size_t>(w) * kH;
  for (auto& p : rgb_) p.resize(n);
  const float sxs = (x1 - x0) / w, sys = (y1 - y0) / kH;
  for (int c = 0; c < 3; ++c) {
    const int plane = ImageGrid::Red + c;
    float* dst = rgb_[static_cast<size_t>(c)].data();
    for (int y = 0; y < kH; ++y) {
      const int oy = d.flipVertical ? kH - 1 - y : y;
      for (int x = 0; x < w; ++x) {
        const int ox = d.flipHorizontal ? w - 1 - x : x;
        float v;
        if (!cropped) {
          v = src.at(plane, y, x);
        } else {
          const float fx = std::clamp(x0 + (x + 0.5f) * sxs - 0.5f, 0.0f, static_cast<float>(sw - 1));
          const float fy = std::clamp(y0 + (y + 0.5f) * sys - 0.5f, 0.0f, static_cast<float>(kH - 1));
          const int ix = static_cast<int>(fx), iy = static_cast<int>(fy);
          const int jx = std::min(ix + 1, sw - 1), jy = std::min(iy + 1, kH - 1);
          const float tx = fx - ix, ty = fy - iy;
          const float top = src.at(plane, iy, ix) + (src.at(plane, iy, jx) - src.at(plane, iy, ix)) * tx;
          const float bot = src.at(plane, jy, ix) + (src.at(plane, jy, jx) - src.at(plane, jy, ix)) * tx;
          v = top + (bot - top) * ty;
        }
        dst[static_cast<size_t>(oy) * w + ox] = v;
      }
    }
  }
  float* R = rgb_[0].data();
  float* G = rgb_[1].data();
  float* B = rgb_[2].data();
  luma_.resize(n);
  a_.resize(n);
  b_.resize(n);
  auto computeLuma = [&] {
    for (size_t i = 0; i < n; ++i) luma_[i] = lumaOf(R[i], G[i], B[i]);
  };
  // Scales each pixel so its brightness goes from luma_[i] to `target[i]`
  // (keeps the colour ratios, i.e. the left / right balance).
  auto applyLuma = [&](const std::vector<float>& target) {
    for (size_t i = 0; i < n; ++i) {
      const float l = luma_[i], t = target[i];
      if (l > 1e-5f) {
        const float k = t / l;
        R[i] *= k;
        G[i] *= k;
        B[i] *= k;
      } else {
        R[i] += t - l;
        G[i] += t - l;
        B[i] += t - l;
      }
    }
  };

  // 2. White balance and exposure (linear light).
  if (d.temp != 0.0f || d.tint != 0.0f || d.exposure != 0.0f) {
    const float t = d.temp / 100.0f, m = d.tint / 100.0f;
    float gr = std::exp2(1.0f * t + 0.4f * m), gg = std::exp2(-0.8f * m), gb = std::exp2(-1.0f * t + 0.4f * m);
    const float norm = std::exp2(d.exposure) / lumaOf(gr, gg, gb);  // white balance keeps grey's brightness
    gr *= norm;
    gg *= norm;
    gb *= norm;
    for (size_t i = 0; i < n; ++i) {
      R[i] = linearToSrgb(srgbToLinear(R[i]) * gr);
      G[i] = linearToSrgb(srgbToLinear(G[i]) * gg);
      B[i] = linearToSrgb(srgbToLinear(B[i]) * gb);
    }
  }
  // 3. Tone: whites / blacks, highlights / shadows, contrast (on brightness).
  if (d.contrast != 0.0f || d.highlights != 0.0f || d.shadows != 0.0f || d.whites != 0.0f || d.blacks != 0.0f) {
    computeLuma();
    for (size_t i = 0; i < n; ++i) a_[i] = toneMap(luma_[i], d);
    applyLuma(a_);
  }
  // 4. Tone curve (each channel).
  if (!toneCurveIsIdentity(d)) {
    std::array<float, 1025> lut;
    buildCurveLut(d, lut);
    for (int c = 0; c < 3; ++c) {
      float* p = rgb_[static_cast<size_t>(c)].data();
      for (size_t i = 0; i < n; ++i) {
        const float x = std::clamp(p[i], 0.0f, 1.0f) * 1024.0f;
        const int j = std::min(static_cast<int>(x), 1023);
        p[i] = lut[static_cast<size_t>(j)] + (lut[static_cast<size_t>(j + 1)] - lut[static_cast<size_t>(j)]) * (x - j);
      }
    }
  }
  // 5. Texture (fine detail), clarity (mid-tone local contrast), dehaze.
  if (d.texture != 0.0f || d.clarity != 0.0f) {
    computeLuma();
    std::copy(luma_.begin(), luma_.end(), b_.begin());  // the new brightness
    if (d.texture != 0.0f) {
      std::copy(b_.begin(), b_.end(), a_.begin());
      gaussian(a_, w, 1.0f, 1.0f, tmp_, kernel_);
      const float k = d.texture / 100.0f;
      const float gain = k > 0.0f ? 1.5f : 1.0f;  // -100 = fully smoothed
      for (size_t i = 0; i < n; ++i) b_[i] += gain * k * (b_[i] - a_[i]);
    }
    if (d.clarity != 0.0f) {
      std::copy(b_.begin(), b_.end(), a_.begin());
      gaussian(a_, w, 6.0f, 6.0f, tmp_, kernel_);
      const float k = d.clarity / 100.0f;
      for (size_t i = 0; i < n; ++i) {
        const float mid = std::clamp(4.0f * b_[i] * (1.0f - b_[i]), 0.0f, 1.0f);
        b_[i] += k * (b_[i] - a_[i]) * mid;
      }
    }
    for (float& v : b_) v = std::max(0.0f, v);
    applyLuma(b_);
  }
  if (d.dehaze != 0.0f) {
    // Haze = the local floor of the darkest channel.
    for (size_t i = 0; i < n; ++i) a_[i] = std::max(0.0f, std::min({R[i], G[i], B[i]}));
    gaussian(a_, w, 4.0f, 4.0f, tmp_, kernel_);
    const float k = d.dehaze / 100.0f;
    for (int c = 0; c < 3; ++c) {
      float* p = rgb_[static_cast<size_t>(c)].data();
      for (size_t i = 0; i < n; ++i) {
        if (k > 0.0f) {
          const float h = 0.85f * k * std::min(a_[i], 1.0f);
          p[i] = (p[i] - h) / (1.0f - h);
        } else {
          p[i] += -k * 0.5f * (0.85f - p[i]);
        }
      }
    }
  }
  // 6. Vibrance and saturation (colour difference = left / right difference).
  if (d.vibrance != 0.0f || d.saturation != 0.0f) {
    const float s = 1.0f + d.saturation / 100.0f, v = d.vibrance / 100.0f;
    for (size_t i = 0; i < n; ++i) {
      const float l = lumaOf(R[i], G[i], B[i]);
      const float chroma = std::max({R[i], G[i], B[i]}) - std::min({R[i], G[i], B[i]});
      const float f = s * (1.0f + v * (1.0f - std::clamp(chroma / 0.5f, 0.0f, 1.0f)));
      R[i] = std::max(0.0f, l + (R[i] - l) * f);
      G[i] = std::max(0.0f, l + (G[i] - l) * f);
      B[i] = std::max(0.0f, l + (B[i] - l) * f);
    }
  }
  // 7. Noise reduction: edge-preserving smoothing of the brightness, blur of
  // the colour difference.
  if (d.noiseLuminance > 0.0f) {
    computeLuma();
    const float amt = d.noiseLuminance / 100.0f;
    const float rs = 0.02f + 0.2f * amt;
    // Bilateral filter, 5 x 5: spatial weights and a table for the range weight.
    float spatial[25];
    for (int dy = -2; dy <= 2; ++dy)
      for (int dx = -2; dx <= 2; ++dx) spatial[(dy + 2) * 5 + dx + 2] = std::exp(-0.5f * (dx * dx + dy * dy) / 2.25f);
    constexpr int kRangeSteps = 256;  // |diff| / rs in 0..4
    float range[kRangeSteps + 1];
    for (int i = 0; i <= kRangeSteps; ++i) {
      const float t = 4.0f * i / kRangeSteps;
      range[i] = std::exp(-0.5f * t * t);
    }
    const float toIndex = kRangeSteps / (4.0f * rs);
    for (int y = 0; y < kH; ++y) {
      for (int x = 0; x < w; ++x) {
        const float c = luma_[static_cast<size_t>(y) * w + x];
        float acc = 0.0f, wsum = 0.0f;
        for (int dy = -2; dy <= 2; ++dy) {
          const float* row = &luma_[static_cast<size_t>(std::clamp(y + dy, 0, kH - 1)) * w];
          for (int dx = -2; dx <= 2; ++dx) {
            const float v = row[std::clamp(x + dx, 0, w - 1)];
            const int ri = static_cast<int>(std::fabs(v - c) * toIndex);
            if (ri > kRangeSteps) continue;
            const float wt = spatial[(dy + 2) * 5 + dx + 2] * range[ri];
            acc += wt * v;
            wsum += wt;
          }
        }
        a_[static_cast<size_t>(y) * w + x] = c + amt * (acc / wsum - c);
      }
    }
    applyLuma(a_);
  }
  if (d.noiseColor > 0.0f) {
    computeLuma();
    const float amt = d.noiseColor / 100.0f;
    for (int c = 0; c < 3; ++c) {
      float* p = rgb_[static_cast<size_t>(c)].data();
      for (size_t i = 0; i < n; ++i) a_[i] = p[i] - luma_[i];
      gaussian(a_, w, 0.5f + 3.0f * amt, 0.5f + 3.0f * amt, tmp_, kernel_);
      for (size_t i = 0; i < n; ++i) {
        const float chroma = p[i] - luma_[i];
        p[i] = std::max(0.0f, luma_[i] + chroma + amt * (a_[i] - chroma));
      }
    }
  }
  // 8. Sharpening (unsharp mask on the brightness).
  if (d.sharpenAmount > 0.0f) {
    computeLuma();
    float sx, sy;
    directionSigmas(d.sharpenDirection, d.sharpenRadius, sx, sy);
    std::copy(luma_.begin(), luma_.end(), a_.begin());
    gaussian(a_, w, sx, sy, tmp_, kernel_);
    const float detail = d.sharpenDetail / 100.0f, amt = d.sharpenAmount / 100.0f;
    const bool masking = d.sharpenMasking > 0.0f;
    if (masking) {
      std::copy(luma_.begin(), luma_.end(), b_.begin());
      gaussian(b_, w, 1.0f, 1.0f, tmp_, kernel_);
    }
    // Edge threshold: masking 100 keeps only steps of about 0.1 or more.
    const float t0 = d.sharpenMasking / 100.0f * 0.03f;
    for (int y = 0; y < kH; ++y) {
      for (int x = 0; x < w; ++x) {
        const size_t i = static_cast<size_t>(y) * w + x;
        float high = luma_[i] - a_[i];
        high *= detail + (1.0f - detail) / (1.0f + 30.0f * std::fabs(high));  // low detail: fewer halos
        float mask = 1.0f;
        if (masking) {
          const float gx = b_[static_cast<size_t>(y) * w + std::min(x + 1, w - 1)] -
                           b_[static_cast<size_t>(y) * w + std::max(x - 1, 0)];
          const float gy = b_[static_cast<size_t>(std::min(y + 1, kH - 1)) * w + x] -
                           b_[static_cast<size_t>(std::max(y - 1, 0)) * w + x];
          mask = smoothstep(t0, 2.0f * t0, 0.5f * (std::fabs(gx) + std::fabs(gy)));
        }
        a_[i] = std::max(0.0f, luma_[i] + amt * high * mask);  // a_[i] is not read again
      }
    }
    applyLuma(a_);
  }
  // 9. Blur (ORIGENESIS): smear along time and / or frequency.
  if (d.blur > 0.0f) {
    float sx, sy;
    directionSigmas(d.blurDirection, d.blur / 100.0f * 8.0f, sx, sy);
    for (auto& p : rgb_) gaussian(p, w, sx, sy, tmp_, kernel_);
  }
  // 10. Vignette (start / end of the sound, lowest / highest rows).
  if (d.vignetteAmount != 0.0f) {
    const float a = d.vignetteAmount / 100.0f;
    const float r0 = d.vignetteMidpoint / 100.0f * 0.8f;
    const float width = 0.05f + d.vignetteFeather / 100.0f * 0.9f;
    for (int y = 0; y < kH; ++y) {
      const float v = (y + 0.5f) / kH * 2.0f - 1.0f;
      for (int x = 0; x < w; ++x) {
        const float u = (x + 0.5f) / w * 2.0f - 1.0f;
        const float t = smoothstep(r0, r0 + width, std::sqrt(0.5f * (u * u + v * v)));
        const size_t i = static_cast<size_t>(y) * w + x;
        for (int c = 0; c < 3; ++c) {
          float& p = rgb_[static_cast<size_t>(c)][i];
          p = a < 0.0f ? p * (1.0f + a * t) : p + a * t * std::max(0.0f, 1.0f - p);
        }
      }
    }
  }
  // 11. Grain (monochrome, repeatable from the seed).
  if (d.grainAmount > 0.0f) {
    const float amt = d.grainAmount / 100.0f;
    const float cell = 1.0f + d.grainSize / 100.0f * 4.0f;
    const float rough = 0.7f * d.grainRoughness / 100.0f;
    for (int y = 0; y < kH; ++y) {
      const float gy = y / cell;
      const int iy = static_cast<int>(gy);
      const float fy = smoothstep(0.0f, 1.0f, gy - iy);
      for (int x = 0; x < w; ++x) {
        const float gx = x / cell;
        const int ix = static_cast<int>(gx);
        const float fx = smoothstep(0.0f, 1.0f, gx - ix);
        const uint32_t ux = static_cast<uint32_t>(ix), uy = static_cast<uint32_t>(iy);
        const float n00 = hashUnit(ux, uy, seed), n10 = hashUnit(ux + 1, uy, seed);
        const float n01 = hashUnit(ux, uy + 1, seed), n11 = hashUnit(ux + 1, uy + 1, seed);
        const float smooth = (n00 + (n10 - n00) * fx) + ((n01 + (n11 - n01) * fx) - (n00 + (n10 - n00) * fx)) * fy;
        const float white = hashUnit(static_cast<uint32_t>(x), static_cast<uint32_t>(y), seed ^ 0x5BD1E995u);
        const float noise = (1.0f - rough) * smooth + rough * white;
        const size_t i = static_cast<size_t>(y) * w + x;
        const float l = std::clamp(lumaOf(R[i], G[i], B[i]), 0.0f, 1.0f);
        const float add = amt * 0.15f * noise * (0.3f + 2.8f * l * (1.0f - l));
        R[i] += add;
        G[i] += add;
        B[i] += add;
      }
    }
  }
  for (auto& p : rgb_) {
    for (float& v : p) v = std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 0.0f;
  }
  const bool color = src.color() || d.temp != 0.0f || d.tint != 0.0f;
  out.buildFromRgb(w, color, R, G, B);
  // v0.98.8.6.1 (SPEC 19 #133): what the crop keeps of the picture.
  const float keptW = (x1 - x0) / static_cast<float>(sw), keptH = (y1 - y0) / static_cast<float>(kH);
  out.setShape(src.aspect() > 0.0f ? src.aspect() * keptW / keptH : 0.0f, src.widthShare() * keptW);
}

}  // namespace og
