#include "tilt.h"

#include <algorithm>
#include <cmath>

namespace og::ui {

float shapeTilt(float deg, float sens, int deadPct, bool exp) {
  if (!std::isfinite(deg)) return 0.0f;
  float v = deg * std::max(sens, 0.01f) / kTiltFullDeg;
  const float a = std::min(std::fabs(v), 1.0f);
  const float dead = std::clamp(static_cast<float>(deadPct) / 100.0f, 0.0f, 0.9f);
  float m = a <= dead ? 0.0f : (a - dead) / (1.0f - dead);
  if (exp) m *= m;
  return v < 0.0f ? -m : m;
}

void Tilt::setOn(int axis, bool on, double ms) {
  Axis& a = ax_[axis & 1];
  if (on == a.on) return;
  a.on = on;
  a.from = a.v;
  a.rampStart = ms;
}

void Tilt::setHold(int axis, bool hold, double ms) {
  Axis& a = ax_[axis & 1];
  if (hold == a.hold) return;
  a.hold = hold;
  a.held = a.v;
  if (!hold) {  // let go: from the held value to the live one
    a.from = a.v;
    a.rampStart = ms;
  }
}

void Tilt::Axis::update(float live, double ms) {
  float t = std::clamp(live, -1.0f, 1.0f);
  if (!on) t = 0.0f;
  const bool held = hold && on;
  if (held) t = this->held;
  const double r = (ms - rampStart) / kRampMs;
  v = r >= 0.0 && r < 1.0 && !held ? from + (t - from) * static_cast<float>(r) : t;
}

void Tilt::update(float liveX, float liveY, double ms) {
  ax_[0].update(liveX, ms);
  ax_[1].update(liveY, ms);
}

// --- TiltFilter ---------------------------------------------------------------

namespace {
constexpr float kRadToDeg = 57.29578f;
constexpr float kG = 9.80665f;
}  // namespace

void TiltFilter::setSmooth(int level) {
  static const float kAlpha[3] = {0.90f, 0.96f, 0.985f};
  alpha_ = kAlpha[std::clamp(level, 0, 2)];
}

void TiltFilter::reset() {
  const float a = alpha_;
  *this = TiltFilter();
  alpha_ = a;
}

void TiltFilter::accelAngles(const ImuSample& s, float& x, float& y) {
  // The author's test (v0.98.7): the right side down makes the chip's ay
  // negative, the far side down its ax positive.
  x = -std::atan2(s.ay, std::sqrt(s.ax * s.ax + s.az * s.az)) * kRadToDeg;
  y = std::atan2(s.ax, std::sqrt(s.ay * s.ay + s.az * s.az)) * kRadToDeg;
}

void TiltFilter::step(const ImuSample& s, float dt) {
  if (!(dt > 0.0f) || dt > 0.5f) dt = 0.01f;
  float accX = 0.0f, accY = 0.0f;
  accelAngles(s, accX, accY);
  const float mag = std::sqrt(s.ax * s.ax + s.ay * s.ay + s.az * s.az);
  if (!started_) {
    x_ = prevAx_ = accX;
    y_ = prevAy_ = accY;
    lax_ = s.ax;
    lay_ = s.ay;
    laz_ = s.az;
    bx_ = s.gx;
    by_ = s.gy;
    started_ = true;
    warm_ = 1;
    return;
  }
  // The gyroscope's bias: the first half second averaged, then followed
  // slowly while the device is still (the gyroscope near 0, gravity alone).
  const bool still = std::fabs(s.gx - bx_) < 0.07f && std::fabs(s.gy - by_) < 0.07f && std::fabs(mag - kG) < 0.05f * kG;
  if (warm_ < 50) {
    ++warm_;
    bx_ += (s.gx - bx_) / static_cast<float>(warm_);
    by_ += (s.gy - by_) / static_cast<float>(warm_);
  } else if (still) {
    bx_ += 0.002f * (s.gx - bx_);
    by_ += 0.002f * (s.gy - by_);
  }
  // Derived (body frame): d(tilt X)/dt = -gx, d(tilt Y)/dt = -gy.
  const float rx = -(s.gx - bx_) * kRadToDeg * static_cast<float>(gyroSign_);
  const float ry = -(s.gy - by_) * kRadToDeg * static_cast<float>(gyroSign_);
  // The sign checked against the accelerometer while the device turns
  // steadily (|rate| over 20 deg/s, the acceleration near gravity).
  if (!signSure_ && std::fabs(mag - kG) < 0.15f * kG) {
    const float ax = (accX - prevAx_) / dt, ay = (accY - prevAy_) / dt;
    if (std::fabs(rx) > 20.0f) agree_ += static_cast<double>(rx * ax);
    if (std::fabs(ry) > 20.0f) agree_ += static_cast<double>(ry * ay);
    if (agree_ > 2.0e5) signSure_ = true;
    if (agree_ < -2.0e5) {
      gyroSign_ = -gyroSign_;
      agree_ = 0.0;
      signSure_ = true;
    }
  }
  prevAx_ = accX;
  prevAy_ = accY;
  // Complementary: the gyroscope's turn, pulled toward the accelerometer's
  // angle; not while the device is shaken (the acceleration is not gravity).
  const float a = std::fabs(mag - kG) < 0.15f * kG ? alpha_ : 1.0f;
  x_ = a * (x_ + rx * dt) + (1.0f - a) * accX;
  y_ = a * (y_ + ry * dt) + (1.0f - a) * accY;
  x_ = std::clamp(x_, -90.0f, 90.0f);
  y_ = std::clamp(y_, -90.0f, 90.0f);
  // The shake: how far the acceleration is from its slow average (0.3 s).
  const float k = 1.0f - std::exp(-dt / 0.3f);
  lax_ += k * (s.ax - lax_);
  lay_ += k * (s.ay - lay_);
  laz_ += k * (s.az - laz_);
  const float dx = s.ax - lax_, dy = s.ay - lay_, dz = s.az - laz_;
  const float sh = std::clamp(std::sqrt(dx * dx + dy * dy + dz * dz) / (2.0f * kG), 0.0f, 1.0f);
  shake_ = sh > shake_ ? sh : shake_ + (1.0f - std::exp(-dt / 0.15f)) * (sh - shake_);
}

}  // namespace og::ui
