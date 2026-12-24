#include "fx/limiter.h"

#include <algorithm>
#include <cmath>

namespace og {

void Limiter::prepare(double sampleRate, float ceilingDb, double lookaheadMs, double holdMs,
                      double releaseMs) {
  ceiling_ = std::pow(10.0f, ceilingDb / 20.0f);
  window_ = std::max(1, static_cast<int>(std::lround(lookaheadMs * sampleRate / 1000.0)));
  int size = 1;
  while (size < window_ + 1) size <<= 1;
  mask_ = size - 1;
  holdSamples_ = std::max(0, static_cast<int>(std::lround(holdMs * sampleRate / 1000.0)));
  releaseCoef_ =
      releaseMs > 0.0 ? static_cast<float>(1.0 - std::exp(-1.0 / (releaseMs * sampleRate / 1000.0)))
                      : 1.0f;
  delayL_.assign(size, 0.0f);
  delayR_.assign(size, 0.0f);
  req_.assign(size, 1.0f);
  dqIndex_.assign(size, 0);
  held_.assign(size, 1.0f);
  reset();
}

void Limiter::reset() {
  std::fill(delayL_.begin(), delayL_.end(), 0.0f);
  std::fill(delayR_.begin(), delayR_.end(), 0.0f);
  std::fill(req_.begin(), req_.end(), 1.0f);
  std::fill(held_.begin(), held_.end(), 1.0f);
  dqHead_ = dqTail_ = 0;
  n_ = 0;
  sum_ = static_cast<double>(window_);
  onesRun_ = window_;
  cur_ = 1.0f;
  holdLeft_ = 0;
  minGain_ = 1.0f;
  nonFinite_ = 0;
  reduced_ = 0;
}

void Limiter::copyStateFrom(const Limiter& src) {
  if (delayL_.size() != src.delayL_.size()) return;
  std::copy(src.delayL_.begin(), src.delayL_.end(), delayL_.begin());
  std::copy(src.delayR_.begin(), src.delayR_.end(), delayR_.begin());
  std::copy(src.req_.begin(), src.req_.end(), req_.begin());
  std::copy(src.dqIndex_.begin(), src.dqIndex_.end(), dqIndex_.begin());
  std::copy(src.held_.begin(), src.held_.end(), held_.begin());
  dqHead_ = src.dqHead_;
  dqTail_ = src.dqTail_;
  n_ = src.n_;
  sum_ = src.sum_;
  onesRun_ = src.onesRun_;
  cur_ = src.cur_;
  holdLeft_ = src.holdLeft_;
}

float Limiter::takeMinGain() {
  const float g = minGain_;
  minGain_ = 1.0f;
  return g;
}

uint32_t Limiter::takeNonFinite() {
  const uint32_t c = nonFinite_;
  nonFinite_ = 0;
  return c;
}

void Limiter::process(float* l, float* r, int count) {
  const int w = window_;
  const float invW = 1.0f / static_cast<float>(w);
  for (int i = 0; i < count; ++i) {
    float xl = l[i];
    float xr = r[i];
    if (!std::isfinite(xl) || !std::isfinite(xr)) {
      xl = xr = 0.0f;
      ++nonFinite_;
    }
    const int slot = static_cast<int>(n_ & mask_);
    delayL_[slot] = xl;
    delayR_[slot] = xr;

    // 1. Required gain for this sample.
    const float peak = std::max(std::fabs(xl), std::fabs(xr));
    const float g = peak > ceiling_ ? ceiling_ / peak : 1.0f;
    req_[slot] = g;

    // 2. Minimum over the look-ahead window (monotonic deque).
    while (dqTail_ != dqHead_ && req_[dqIndex_[(dqTail_ - 1) & mask_] & mask_] >= g) --dqTail_;
    dqIndex_[dqTail_ & mask_] = n_;
    ++dqTail_;
    while (dqIndex_[dqHead_ & mask_] < n_ - w + 1) ++dqHead_;
    const float h = req_[dqIndex_[dqHead_ & mask_] & mask_];

    // 3. Hold, then slow release (always <= h).
    if (h <= cur_) {
      cur_ = h;
      holdLeft_ = holdSamples_;
    } else if (holdLeft_ > 0) {
      --holdLeft_;
    } else {
      cur_ += (h - cur_) * releaseCoef_;
      if (h - cur_ < 1e-6f) cur_ = h;
    }

    // 4. Moving average over the window (<= every required gain in it).
    const int old = static_cast<int>((n_ - w) & mask_);
    sum_ += static_cast<double>(cur_) - static_cast<double>(held_[old]);
    held_[slot] = cur_;
    onesRun_ = cur_ == 1.0f ? std::min(onesRun_ + 1, w) : 0;
    float s = onesRun_ >= w ? 1.0f : static_cast<float>(sum_) * invW;
    if (s > 1.0f) s = 1.0f;
    if (s < minGain_) minGain_ = s;
    if (s < 0.8912509f) ++reduced_;  // v0.98.3.1: more than 1 dB

    // 5. Output the delayed sample.
    const int out = static_cast<int>((n_ - w + 1) & mask_);
    float yl = delayL_[out] * s;
    float yr = delayR_[out] * s;
    // Float rounding safety only (the gain already guarantees the ceiling).
    if (std::fabs(yl) > ceiling_) yl = std::copysign(ceiling_, yl);
    if (std::fabs(yr) > ceiling_) yr = std::copysign(ceiling_, yr);
    l[i] = yl;
    r[i] = yr;
    ++n_;
  }
}

}  // namespace og
