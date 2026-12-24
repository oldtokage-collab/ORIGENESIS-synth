// v0.99.7: the hand-drawn frequency curve of the Image Filter's CURVE source
// (devdocs/v0.99.7/CURVE_PLAN.md). A line of 2..16 points over 20 Hz..20 kHz
// (log axis, x 0..1) in dB (-24..+12), joined by a monotone cubic Hermite
// spline (Fritsch-Carlson): between two points the line never goes above or
// below them, so the range holds and raising one point never dips its
// neighbour. Two points make a straight line.
//
// One place for the shape: the engine, the device's screen and the tests
// call curveDb(); the Web editor mirrors it in assets/web/curve.js.
// Pure functions, real-time safe (no allocation).
#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace og {

inline constexpr int kCurveMaxPoints = 16;
inline constexpr float kCurveMinDb = -24.0f;
inline constexpr float kCurveMaxDb = 12.0f;
inline constexpr float kCurveMinGap = 1.0f / 256.0f;  // between neighbouring points (x)
inline constexpr double kCurveLowHz = 20.0;
inline constexpr double kCurveHighHz = 20000.0;
// SHIFT +-1 moves the line by this many octaves.
inline constexpr double kCurveShiftOctaves = 4.0;

struct EqPoint {
  float x = 0.0f;   // 0..1: 20 Hz..20 kHz (log)
  float db = 0.0f;  // -24..+12, stored to 0.1 dB
};

struct SlotCurve {
  std::array<EqPoint, kCurveMaxPoints> points{{{0.0f, 0.0f}, {1.0f, 0.0f}}};
  int numPoints = 2;  // initially (0, 0) (1, 0): flat
};
inline constexpr SlotCurve kFlatCurve{};

inline bool operator==(const SlotCurve& a, const SlotCurve& b) {
  if (a.numPoints != b.numPoints) return false;
  for (int i = 0; i < a.numPoints && i < kCurveMaxPoints; ++i) {
    const EqPoint& p = a.points[static_cast<size_t>(i)];
    const EqPoint& q = b.points[static_cast<size_t>(i)];
    if (p.x != q.x || p.db != q.db) return false;
  }
  return true;
}
inline bool operator!=(const SlotCurve& a, const SlotCurve& b) { return !(a == b); }

// True for the initial line (two points at 0 dB).
inline bool curveIsDefault(const SlotCurve& c) { return c == SlotCurve{}; }

// x (0..1) <-> Hz on the 20 Hz..20 kHz log axis.
inline double curveXToHz(double x) { return kCurveLowHz * std::pow(kCurveHighHz / kCurveLowHz, x); }
inline double curveHzToX(double hz) {
  return std::log(std::max(hz, 1e-6) / kCurveLowHz) / std::log(kCurveHighHz / kCurveLowHz);
}
// The x shift of SHIFT s (-1..1).
inline double curveShiftX(double shift) { return shift * kCurveShiftOctaves / std::log2(kCurveHighHz / kCurveLowHz); }

inline float curveRoundDb(float db) {
  if (!std::isfinite(db)) return 0.0f;
  return std::clamp(std::round(db * 10.0f) / 10.0f, kCurveMinDb, kCurveMaxDb);
}

// Brings a curve into its valid form: 2..16 points, ends at x 0 and 1,
// x increasing with at least kCurveMinGap between neighbours, dB rounded to
// 0.1 and clamped. Returns true if anything changed.
inline bool sanitizeCurve(SlotCurve& c) {
  const SlotCurve before = c;
  if (c.numPoints < 2 || c.numPoints > kCurveMaxPoints) {
    c = SlotCurve{};
    return true;
  }
  const int n = c.numPoints;
  for (int i = 0; i < n; ++i) {
    EqPoint& p = c.points[static_cast<size_t>(i)];
    p.db = curveRoundDb(p.db);
    if (!std::isfinite(p.x)) p.x = static_cast<float>(i) / static_cast<float>(n - 1);
  }
  c.points[0].x = 0.0f;
  c.points[static_cast<size_t>(n - 1)].x = 1.0f;
  // Inner points: increasing, kCurveMinGap apart, leaving room for the rest.
  for (int i = 1; i < n - 1; ++i) {
    const float lo = c.points[static_cast<size_t>(i - 1)].x + kCurveMinGap;
    const float hi = 1.0f - static_cast<float>(n - 1 - i) * kCurveMinGap;
    float& x = c.points[static_cast<size_t>(i)].x;
    x = std::clamp(x, lo, hi);
  }
  for (int i = n; i < kCurveMaxPoints; ++i) c.points[static_cast<size_t>(i)] = EqPoint{};
  return before != c;
}

// The line's value in dB at x (any value: outside 0..1 the end points'
// values continue). Points must be valid (sanitizeCurve).
inline float curveDb(const EqPoint* pts, int n, double x) {
  if (n <= 0) return 0.0f;
  if (n == 1 || x <= pts[0].x) return pts[0].db;
  if (x >= pts[n - 1].x) return pts[n - 1].db;
  int k = 0;
  while (k < n - 2 && x > pts[k + 1].x) ++k;  // segment k: pts[k]..pts[k+1]
  // Secant slopes of the segments, and the Fritsch-Carlson tangents at the
  // two ends of segment k.
  auto secant = [&](int i) {
    const double h = static_cast<double>(pts[i + 1].x) - pts[i].x;
    return h > 0.0 ? (static_cast<double>(pts[i + 1].db) - pts[i].db) / h : 0.0;
  };
  auto tangent = [&](int i) -> double {
    if (i == 0) return secant(0);  // the ends: the slope of their segment
    if (i == n - 1) return secant(n - 2);
    const double d0 = secant(i - 1), d1 = secant(i);
    if (d0 * d1 <= 0.0) return 0.0;  // a peak, a dip or a flat: no overshoot
    // Weighted harmonic mean (Fritsch-Butland form of Fritsch-Carlson):
    // always within the monotone region.
    const double h0 = static_cast<double>(pts[i].x) - pts[i - 1].x;
    const double h1 = static_cast<double>(pts[i + 1].x) - pts[i].x;
    const double w1 = 2.0 * h1 + h0, w2 = h1 + 2.0 * h0;
    return (w1 + w2) / (w1 / d0 + w2 / d1);
  };
  const double x0 = pts[k].x, x1 = pts[k + 1].x;
  const double h = x1 - x0;
  if (h <= 0.0) return pts[k + 1].db;
  const double t = (x - x0) / h;
  const double y0 = pts[k].db, y1 = pts[k + 1].db;
  const double m0 = tangent(k), m1 = tangent(k + 1);  // two points: both the secant, a straight line
  const double t2 = t * t, t3 = t2 * t;
  const double v = (2.0 * t3 - 3.0 * t2 + 1.0) * y0 + (t3 - 2.0 * t2 + t) * h * m0 + (-2.0 * t3 + 3.0 * t2) * y1 +
                   (t3 - t2) * h * m1;
  // Keep within the segment's two values (guards rounding).
  const double lo = std::min(y0, y1), hi = std::max(y0, y1);
  return static_cast<float>(std::clamp(v, lo, hi));
}

inline float curveDb(const SlotCurve& c, double x) { return curveDb(c.points.data(), c.numPoints, x); }

// The effective dB of a band centred at `hz` with SHIFT `shift` (-1..1) and
// DEPTH `depth` (0..2): the line moved along the frequency axis, scaled, and
// clamped to the range.
inline float curveBandDb(const SlotCurve& c, double hz, float shift, float depth) {
  const double x = curveHzToX(hz) - curveShiftX(shift);
  return std::clamp(depth * curveDb(c, x), kCurveMinDb, kCurveMaxDb);
}

}  // namespace og
