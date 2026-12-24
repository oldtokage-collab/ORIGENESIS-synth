// Tape character (SPEC 6.7): wow / flutter speed modulation, high-frequency
// loss, saturation, hiss and dropouts, with one "age" control that raises
// the wobble, the dropouts and the dullness together.
//
// Used by the Tape mode (per voice) and meant to be reused by the master
// FX "Tape" in v0.5 (SPEC 9), which turns speedMod() into a modulated delay.
// Trivially copyable; real-time safe.
#pragma once

#include <cmath>
#include <cstdint>

namespace og {

struct TapeColorParams {
  float wow = 0.3f;         // 0..1 slow speed wobble (~0.7 Hz)
  float flutter = 0.3f;     // 0..1 fast speed wobble (~9 Hz)
  float tone = 0.6f;        // 0..1 brightness (low-pass 1.5 kHz .. 18 kHz)
  float saturation = 0.3f;  // 0..1 soft clipping amount
  float hiss = 0.1f;        // 0..1 noise level
  float age = 0.2f;         // 0..1 more wobble, dropouts and dullness
  float dropout = 0.0f;     // 0..1 extra dropouts (v0.5, GLITCH Chaos target)
};

class TapeColor {
 public:
  void reset(double sampleRate, uint32_t seed);
  // Call once per control period; values are smoothed internally.
  void setParams(const TapeColorParams& p, float toneOffset = 0.0f);
  // Per sample: advance the wobble and the dropout state. Returns the speed
  // factor (1 = nominal).
  float tick();
  // Per sample and channel (0 / 1): filter, saturate, add hiss, apply the
  // current dropout gain. Call after tick().
  float color(float x, int ch);

 private:
  float rnd();  // -1..1

  double sr_ = 48000.0;
  uint32_t rng_ = 1;
  // wobble
  double wowPh_ = 0.0, flutPh_ = 0.0;
  float wowRate_ = 0.7f, flutRate_ = 9.0f;
  float drift_ = 0.0f, driftTarget_ = 0.0f;
  int driftCount_ = 0;
  float wowDepth_ = 0.0f, flutDepth_ = 0.0f;
  // tone
  float lpCoef_ = 0.5f;
  float lp_[2] = {0.0f, 0.0f};
  float lp2_[2] = {0.0f, 0.0f};
  // saturation / hiss
  float drive_ = 1.0f;
  float satMix_ = 0.0f;
  float hiss_ = 0.0f;
  float hissLp_ = 0.0f;
  // dropouts
  float dropRate_ = 0.0f;  // probability per sample
  float dropGain_ = 1.0f;
  float dropTarget_ = 1.0f;
  int dropLeft_ = 0;
};

}  // namespace og
