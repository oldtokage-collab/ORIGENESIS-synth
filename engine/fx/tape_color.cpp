#include "fx/tape_color.h"

#include <algorithm>

#include "core/dsp_util.h"

namespace og {
namespace {
constexpr double kTwoPiD = 6.283185307179586;
}

float TapeColor::rnd() {
  rng_ ^= rng_ << 13;
  rng_ ^= rng_ >> 17;
  rng_ ^= rng_ << 5;
  return static_cast<float>(rng_ >> 8) * (2.0f / 16777216.0f) - 1.0f;
}

void TapeColor::reset(double sampleRate, uint32_t seed) {
  *this = TapeColor{};
  sr_ = sampleRate;
  rng_ = seed ? seed : 1u;
  // Every machine / key wobbles a little differently.
  wowPh_ = (rnd() + 1.0f) * 0.5f;
  flutPh_ = (rnd() + 1.0f) * 0.5f;
  wowRate_ = 0.55f + 0.3f * (rnd() + 1.0f) * 0.5f;
  flutRate_ = 7.0f + 4.0f * (rnd() + 1.0f) * 0.5f;
}

void TapeColor::setParams(const TapeColorParams& p, float toneOffset) {
  const float age = std::clamp(p.age, 0.0f, 1.0f);
  // Speed deviation: wow up to 0.6 %, flutter up to 0.15 %, x(1 + 1.5 age).
  wowDepth_ = 0.006f * std::clamp(p.wow, 0.0f, 1.0f) * (1.0f + 1.5f * age);
  flutDepth_ = 0.0015f * std::clamp(p.flutter, 0.0f, 1.0f) * (1.0f + 1.5f * age);
  // Tone: 1.5 kHz .. 18 kHz, age makes it duller (two cascaded one-poles).
  const float t = std::clamp(p.tone - 0.4f * age + toneOffset, 0.0f, 1.0f);
  const double fc = 1500.0 * std::pow(12.0, static_cast<double>(t));
  lpCoef_ = static_cast<float>(1.0 - std::exp(-kTwoPiD * std::min(fc, sr_ * 0.45) / sr_));
  const float sat = std::clamp(p.saturation, 0.0f, 1.0f);
  drive_ = 1.0f + 4.0f * sat;
  satMix_ = sat;
  hiss_ = 0.02f * std::clamp(p.hiss, 0.0f, 1.0f);
  // Dropouts: none at age 0, about 3 per second at age 1.
  dropRate_ = static_cast<float>((3.0 * age * age + 40.0 * std::fmin(1.0f, std::fmax(0.0f, p.dropout))) / sr_);
}

float TapeColor::tick() {
  wowPh_ += wowRate_ / sr_;
  flutPh_ += flutRate_ / sr_;
  if (wowPh_ >= 1.0) wowPh_ -= 1.0;
  if (flutPh_ >= 1.0) flutPh_ -= 1.0;
  // A slow random component keeps the wow from sounding like a pure LFO.
  if (--driftCount_ <= 0) {
    driftTarget_ = rnd();
    driftCount_ = static_cast<int>(sr_ * 0.25);
  }
  drift_ += (driftTarget_ - drift_) * 0.00005f;
  // Dropouts: a quick dip to 15-50 % for 5-40 ms.
  if (dropLeft_ > 0) {
    if (--dropLeft_ == 0) dropTarget_ = 1.0f;
  } else if (dropRate_ > 0.0f && (rnd() + 1.0f) * 0.5f < dropRate_) {
    dropTarget_ = 0.15f + 0.35f * (rnd() + 1.0f) * 0.5f;
    dropLeft_ = static_cast<int>(sr_ * (0.005 + 0.035 * (rnd() + 1.0f) * 0.5f));
  }
  dropGain_ += (dropTarget_ - dropGain_) * 0.01f;  // ~2 ms smoothing, no clicks
  const float w = sineLookup(wowPh_) * 0.7f + drift_ * 0.3f;
  const float f = sineLookup(flutPh_);
  return 1.0f + wowDepth_ * w + flutDepth_ * f;
}

float TapeColor::color(float x, int ch) {
  lp_[ch] += (x - lp_[ch]) * lpCoef_;
  lp2_[ch] += (lp_[ch] - lp2_[ch]) * lpCoef_;
  float y = lp2_[ch];
  if (satMix_ > 0.0f) {
    // Rational tanh approximation (Pade 3/2, exact enough for a soft clip).
    float v = y * drive_;
    v = v < -3.0f ? -3.0f : (v > 3.0f ? 3.0f : v);
    const float th = v * (27.0f + v * v) / (27.0f + 9.0f * v * v);
    const float s = th / drive_ * (1.0f + 0.25f * (drive_ - 1.0f));
    y += satMix_ * (s - y);
  }
  if (hiss_ > 0.0f) {
    hissLp_ += (rnd() - hissLp_) * 0.6f;
    y += hiss_ * hissLp_;
  }
  return y * dropGain_;
}

}  // namespace og
