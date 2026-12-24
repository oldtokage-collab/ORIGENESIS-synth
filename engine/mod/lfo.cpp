#include "mod/lfo.h"

#include <cmath>
#include <cstring>

#include "core/dsp_util.h"
#include "core/wavetable.h"

namespace og {
namespace {

const char* const kNames[kLfoWaveCount] = {"sine",   "triangle", "saw",   "square",
                                           "sample_hold", "smooth_random", "user"};

float hashBi(int64_t step, uint32_t salt) {
  uint64_t x = static_cast<uint64_t>(step) * 0x9E3779B97F4A7C15ull ^ (static_cast<uint64_t>(salt) << 17);
  x ^= x >> 31;
  x *= 0xBF58476D1CE4E5B9ull;
  x ^= x >> 27;
  x *= 0x94D049BB133111EBull;
  x ^= x >> 31;
  return static_cast<float>(x >> 40) * (2.0f / 16777216.0f) - 1.0f;
}

inline float clampRange(float v, float lo, float hi, float d) {
  if (!std::isfinite(v)) return d;
  return v < lo ? lo : (v > hi ? hi : v);
}

}  // namespace

const char* lfoWaveName(LfoWave w) {
  const int i = static_cast<int>(w);
  return isValidLfoWave(i) ? kNames[i] : "?";
}

bool lfoWaveFromName(const char* name, LfoWave& out) {
  for (int i = 0; i < kLfoWaveCount; ++i) {
    if (std::strcmp(kNames[i], name) == 0) {
      out = static_cast<LfoWave>(i);
      return true;
    }
  }
  return false;
}

void sanitize(LfoPatch& l) {
  if (!isValidLfoWave(static_cast<int>(l.wave))) l.wave = LfoWave::Sine;
  l.userWave = l.userWave < 0 ? 0 : (l.userWave > 8 ? 8 : l.userWave);
  l.rateHz = clampRange(l.rateHz, 0.01f, 50.0f, 2.0f);
  l.syncBeats = clampRange(l.syncBeats, 0.0625f, 64.0f, 1.0f);
  l.phase = clampRange(l.phase, 0.0f, 1.0f, 0.0f);
  l.fadeMs = clampRange(l.fadeMs, 0.0f, 10000.0f, 0.0f);
}

double lfoRate(const LfoPatch& l, double tempo) {
  if (l.sync) return (tempo / 60.0) / l.syncBeats;
  return l.rateHz;
}

float lfoValue(const LfoPatch& l, double phase, uint32_t salt, const MipWave* user) {
  const double fl = std::floor(phase);
  const double p = phase - fl;
  switch (l.wave) {
    case LfoWave::Sine: return sineLookup(p);
    case LfoWave::Triangle: {
      // Starts at 0 and rises (like the sine).
      const double q = p + 0.25 - std::floor(p + 0.25);
      return static_cast<float>(1.0 - 4.0 * std::fabs(q - 0.5));
    }
    case LfoWave::Saw: {
      const double q = p + 0.5 - std::floor(p + 0.5);
      return static_cast<float>(2.0 * q - 1.0);
    }
    case LfoWave::Square: return p < 0.5 ? 1.0f : -1.0f;
    case LfoWave::SampleHold: return hashBi(static_cast<int64_t>(fl), salt);
    case LfoWave::SmoothRandom: {
      const float a = hashBi(static_cast<int64_t>(fl), salt);
      const float b = hashBi(static_cast<int64_t>(fl) + 1, salt);
      const float t = static_cast<float>(0.5 - 0.5 * std::cos(kPi * p));
      return a + (b - a) * t;
    }
    case LfoWave::User: return user ? user->readRaw(p) : sineLookup(p);
  }
  return 0.0f;
}

}  // namespace og
