// A bank of sine oscillators for Additive and Image Synth (SPEC 6.4, 6.8).
//
// Each partial runs the 2nd-order recurrence y[n] = c y[n-1] - y[n-2]
// (c = 2 cos w): one multiply and one subtract per sample. Every control
// period the recurrence is re-seeded from an exact 32-bit phase, so neither
// the phase nor the amplitude drifts, and the frequency may change from one
// period to the next. Amplitudes ramp linearly over the period (L / R).
//
// The arrays live in caller memory (ModeVoiceState::work); no allocation.
// Real-time safe.
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/dsp_util.h"

namespace og {

class SineBank {
 public:
  // Floats of memory needed for `capacity` partials (rounded up to 4).
  static size_t floatsFor(int capacity) { return static_cast<size_t>(round4(capacity)) * 9; }

  void attach(float* mem, int capacity) {
    cap_ = round4(capacity);
    y1_ = mem;
    y2_ = y1_ + cap_;
    c_ = y2_ + cap_;
    aL_ = c_ + cap_;
    dL_ = aL_ + cap_;
    aR_ = dL_ + cap_;
    dR_ = aR_ + cap_;
    ph_ = reinterpret_cast<uint32_t*>(dR_ + cap_);
    inc_ = ph_ + cap_;
    for (int i = 0; i < 9 * cap_; ++i) mem[i] = 0.0f;
    count_ = 0;
  }

  int capacity() const { return cap_; }
  int count() const { return count_; }
  // Number of partials rendered (rounded up to 4 internally; unused
  // partials must have zero amplitude).
  void setCount(int n) { count_ = n < 0 ? 0 : (n > cap_ ? cap_ : round4(n)); }

  void setPhase(int k, uint32_t phase) { ph_[k] = phase; }

  // Start of a control period for partial k: advance its phase by the
  // previous period, set the new increment (cycles x 2^32 per sample) and
  // ramp the amplitudes to the targets over `period` samples.
  void update(int k, uint32_t inc, float targetL, float targetR, int period, bool jump) {
    ph_[k] += inc_[k] * static_cast<uint32_t>(lastPeriod_);
    inc_[k] = inc;
    const double w = static_cast<double>(inc) * (1.0 / 4294967296.0);
    const double p = static_cast<double>(ph_[k]) * (1.0 / 4294967296.0);
    // 2 cos(2 pi w): Taylor series for low frequencies (where the precision
    // of c matters most), the sine table otherwise (no libm call).
    const double x = 6.283185307179586 * w;
    if (x < 0.1) {
      const double x2 = x * x;
      c_[k] = static_cast<float>(2.0 - x2 + x2 * x2 / 12.0 - x2 * x2 * x2 / 360.0);
    } else {
      c_[k] = 2.0f * sineLookup(wrap(w + 0.25));
    }
    y1_[k] = sineLookup(wrap(p - w));
    y2_[k] = sineLookup(wrap(p - 2.0 * w));
    if (jump) {
      aL_[k] = targetL;
      aR_[k] = targetR;
      dL_[k] = dR_[k] = 0.0f;
    } else {
      const float inv = 1.0f / static_cast<float>(period);
      dL_[k] = (targetL - aL_[k]) * inv;
      dR_[k] = (targetR - aR_[k]) * inv;
    }
  }
  // Call after all update() calls of a control period.
  void endUpdate(int period) { lastPeriod_ = period; }
  // Reset the phase advance (note start).
  void resetPeriod() { lastPeriod_ = 0; }

  // Adds n samples (n <= the rest of the period, at most 64) into l (and r).
  // Partials are processed 4 at a time as independent lanes; each lane
  // accumulates into its own buffer and the lanes are summed once at the
  // end, so the inner loop has no horizontal additions (it vectorizes with
  // SSE / NEON).
  void render(float* l, float* r, int n) {
    alignas(16) float accL[64][4];
    alignas(16) float accR[64][4];
    for (int i = 0; i < n; ++i) {
      for (int j = 0; j < 4; ++j) accL[i][j] = accR[i][j] = 0.0f;
    }
    for (int k = 0; k < count_; k += 4) {
      alignas(16) float y1[4], y2[4], c[4], aL[4], dL[4], aR[4], dR[4];
      for (int j = 0; j < 4; ++j) {
        y1[j] = y1_[k + j];
        y2[j] = y2_[k + j];
        c[j] = c_[k + j];
        aL[j] = aL_[k + j];
        dL[j] = dL_[k + j];
        aR[j] = aR_[k + j];
        dR[j] = dR_[k + j];
      }
      if (r) {
        for (int i = 0; i < n; ++i) {
          for (int j = 0; j < 4; ++j) {
            const float y0 = c[j] * y1[j] - y2[j];
            y2[j] = y1[j];
            y1[j] = y0;
            accL[i][j] += y0 * aL[j];
            accR[i][j] += y0 * aR[j];
            aL[j] += dL[j];
            aR[j] += dR[j];
          }
        }
      } else {
        for (int i = 0; i < n; ++i) {
          for (int j = 0; j < 4; ++j) {
            const float y0 = c[j] * y1[j] - y2[j];
            y2[j] = y1[j];
            y1[j] = y0;
            accL[i][j] += y0 * aL[j];
            aL[j] += dL[j];
            aR[j] += dR[j];
          }
        }
      }
      for (int j = 0; j < 4; ++j) {
        y1_[k + j] = y1[j];
        y2_[k + j] = y2[j];
        aL_[k + j] = aL[j];
        aR_[k + j] = aR[j];
      }
    }
    for (int i = 0; i < n; ++i) {
      l[i] += (accL[i][0] + accL[i][1]) + (accL[i][2] + accL[i][3]);
      if (r) r[i] += (accR[i][0] + accR[i][1]) + (accR[i][2] + accR[i][3]);
    }
  }

 private:
  static int round4(int n) { return (n + 3) & ~3; }
  static double wrap(double x) { return x - std::floor(x); }

  int cap_ = 0, count_ = 0, lastPeriod_ = 0;
  float *y1_ = nullptr, *y2_ = nullptr, *c_ = nullptr, *aL_ = nullptr, *dL_ = nullptr,
        *aR_ = nullptr, *dR_ = nullptr;
  uint32_t *ph_ = nullptr, *inc_ = nullptr;
};

}  // namespace og
