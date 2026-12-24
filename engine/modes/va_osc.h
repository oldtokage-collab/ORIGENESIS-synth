// The VA oscillator waves (v0.2; SHAPE v0.96), shared by the VA and VECTOR
// modes (v0.96.1): Saw / Pulse / Triangle / Sine / Noise (white, pink) / the
// user wave, PolyBLEP / PolyBLAMP band-limiting, the SHAPE phase warp.
#pragma once

#include <cmath>
#include <cstdint>

#include "core/dsp_util.h"
#include "core/wavetable.h"

namespace og {
namespace vaosc {

enum Wave { kSaw, kPulse, kTri, kSine, kNoiseWhite, kNoisePink, kUser, kWaveCount };
inline const char* const kWaveNames[kWaveCount] = {"saw",         "pulse",      "triangle", "sine",
                                                   "noise_white", "noise_pink", "user"};

inline double frac(double x) { return x - std::floor(x); }

inline float polyBlep(double t, double dt) {
  if (t < dt) {
    t /= dt;
    return static_cast<float>(t + t - t * t - 1.0);
  }
  if (t > 1.0 - dt) {
    t = (t - 1.0) / dt;
    return static_cast<float>(t * t + t + t + 1.0);
  }
  return 0.0f;
}

inline float polyBlamp(double t, double dt) {
  if (t < dt) {
    const double x = t / dt - 1.0;
    return static_cast<float>(-x * x * x / 3.0);
  }
  if (t > 1.0 - dt) {
    const double x = (t - 1.0) / dt + 1.0;
    return static_cast<float>(x * x * x / 3.0);
  }
  return 0.0f;
}

inline float rngBi(uint32_t& s) {
  s ^= s << 13;
  s ^= s >> 17;
  s ^= s << 5;
  return static_cast<float>(s >> 8) * (2.0f / 16777216.0f) - 1.0f;
}

// The SHAPE warp of the phase (v0.96): [0, s) -> [0, 0.5), [s, 1) -> [0.5, 1).
inline double warp(double ph, double s) { return ph < s ? 0.5 * ph / s : 0.5 + 0.5 * (ph - s) / (1.0 - s); }

// v0.96 SHAPE: the DC a warped wave has (its halves no longer balance).
inline float shapeDc(int wave, double s, const MipWave* user) {
  switch (wave) {
    case kSaw: return static_cast<float>(0.5 - s);
    case kSine: return static_cast<float>(2.0 / kPi * (2.0 * s - 1.0));
    case kUser: return user ? user->halfMean() * static_cast<float>(2.0 * s - 1.0) : static_cast<float>(2.0 / kPi * (2.0 * s - 1.0));
    default: return 0.0f;
  }
}

inline float naiveAt(int wave, double ph, float pw, const MipWave* user, int mip);

// Non-band-limited value (used for the hard-sync jump).
inline float naive(int wave, double ph, float pw, const MipWave* user, int mip) {
  if (pw != 0.5f && (wave == kSaw || wave == kTri || wave == kSine || wave == kUser))  // v0.96 SHAPE
    return naiveAt(wave, warp(ph, pw), pw, user, mip) - shapeDc(wave, pw, user);
  return naiveAt(wave, ph, pw, user, mip);
}

inline float naiveAt(int wave, double ph, float pw, const MipWave* user, int mip) {
  switch (wave) {
    case kSaw: return static_cast<float>(2.0 * ph - 1.0);
    case kPulse: return (ph < pw ? 1.0f : -1.0f) - (2.0f * pw - 1.0f);
    case kTri: return static_cast<float>(ph < 0.5 ? 4.0 * ph - 1.0 : 3.0 - 4.0 * ph);
    case kSine: return sineLookup(ph);
    case kUser: return user ? user->read(mip, ph) : sineLookup(ph);
    default: return 0.0f;
  }
}

// v0.96 SHAPE away from 50 % on Saw / Triangle / Sine / the user wave: the
// warped wave, its corners band-limited (PolyBLAMP, slope change x inc / 2).
inline float shaped(int wave, double ph, double inc, double s, const MipWave* user, int mip) {
  const double w = warp(ph, s);
  const double atS = frac(ph - s + 1.0);  // the phase since the knee
  switch (wave) {
    case kSaw: {  // two slopes: 1 / s, then 1 / (1 - s) (per cycle, x 2 over the range)
      const double d = 1.0 / s - 1.0 / (1.0 - s);
      // DC: the halves no longer balance; the mean is 0.5 - s.
      return static_cast<float>(2.0 * w - 1.0 - (0.5 - s)) - polyBlep(ph, inc) +
             static_cast<float>(d * inc * 0.5) * (polyBlamp(ph, inc) - polyBlamp(atS, inc));
    }
    case kTri: {  // the peak at s: rising 2 / s, falling 2 / (1 - s)
      const float v = static_cast<float>(w < 0.5 ? 4.0 * w - 1.0 : 3.0 - 4.0 * w);
      const double d = 2.0 / s + 2.0 / (1.0 - s);
      return v + static_cast<float>(d * inc * 0.5) * (polyBlamp(ph, inc) - polyBlamp(atS, inc));
    }
    case kSine: {  // phase distortion: the slope jumps by pi / s - pi / (1 - s) at 0 and at s
      const double d = kPi / s - kPi / (1.0 - s);
      // DC: the positive half lasts s, the negative 1 - s: the mean is (2 / pi)(2s - 1).
      return sineLookup(w) - static_cast<float>(2.0 / kPi * (2.0 * s - 1.0)) +
             static_cast<float>(d * inc * 0.5) * (polyBlamp(ph, inc) + polyBlamp(atS, inc));
    }
    case kUser:  // DC: the first half's mean, weighted 2s - 1 (the halves are opposite)
      if (!user) return sineLookup(w) - static_cast<float>(2.0 / kPi * (2.0 * s - 1.0));
      return user->read(mip, w) - user->halfMean() * static_cast<float>(2.0 * s - 1.0);
    default: return 0.0f;
  }
}

template <class U>  // U: pink0, pink1, pink2 (the pink noise filter)
inline float osc(int wave, double ph, double inc, float pw, const MipWave* user, int mip,
                 uint32_t& rng, U& u) {
  if (pw != 0.5f && (wave == kSaw || wave == kTri || wave == kSine || wave == kUser))
    return shaped(wave, ph, inc, pw, user, mip);  // v0.96 SHAPE
  switch (wave) {
    case kSaw: return static_cast<float>(2.0 * ph - 1.0) - polyBlep(ph, inc);
    case kPulse:
      return (ph < pw ? 1.0f : -1.0f) + polyBlep(ph, inc) - polyBlep(frac(ph - pw + 1.0), inc) -
             (2.0f * pw - 1.0f);
    case kTri: {
      const float v = static_cast<float>(ph < 0.5 ? 4.0 * ph - 1.0 : 3.0 - 4.0 * ph);
      // Slope change 8 per cycle at each corner; with this 2-point polyBLAMP
      // the correction scale that minimizes aliasing is 4 x inc (measured).
      const float k = static_cast<float>(4.0 * inc);
      return v + k * (polyBlamp(ph, inc) - polyBlamp(frac(ph + 0.5), inc));
    }
    case kSine: return sineLookup(ph);
    case kNoiseWhite: return rngBi(rng) * 0.5f;
    case kNoisePink: {
      // Paul Kellett's economy pink filter.
      const float w = rngBi(rng);
      u.pink0 = 0.99765f * u.pink0 + w * 0.0990460f;
      u.pink1 = 0.96300f * u.pink1 + w * 0.2965164f;
      u.pink2 = 0.57000f * u.pink2 + w * 1.0526913f;
      return (u.pink0 + u.pink1 + u.pink2 + w * 0.1848f) * 0.12f;
    }
    case kUser: return user ? user->read(mip, ph) : sineLookup(ph);
    default: return 0.0f;
  }
}

}  // namespace vaosc
}  // namespace og
