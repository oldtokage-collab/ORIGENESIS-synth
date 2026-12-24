// Small DSP helpers shared by the engine.
#pragma once

#include <cmath>
#include <cstdint>

#if defined(__SSE__) || defined(__x86_64__) || defined(_M_X64)
#include <xmmintrin.h>
#define OG_HAVE_SSE_CSR 1
#endif

namespace og {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kTwoPi = 2.0 * kPi;

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

inline float dbToGain(float db) { return std::pow(10.0f, db / 20.0f); }
inline float gainToDb(float g) { return g > 1e-12f ? 20.0f * std::log10(g) : -240.0f; }

inline double noteToHz(double note) { return 440.0 * std::exp2((note - 69.0) / 12.0); }

// Sine table with linear interpolation. Error below -120 dB.
inline constexpr int kSineTableBits = 12;
inline constexpr int kSineTableSize = 1 << kSineTableBits;
extern float gSineTable[kSineTableSize + 1];
void initDspTables();  // idempotent; call before rendering
// v0.98.11.8: kModeTrimDb (core/types.h) as linear gains, filled by initDspTables().
extern float gModeTrimGain[16];
inline float modeTrimGain(int mode) { return mode >= 0 && mode < 16 ? gModeTrimGain[mode] : 1.0f; }

inline float sineLookup(double phase01) {
  const double x = phase01 * kSineTableSize;
  const int i = static_cast<int>(x);
  const float frac = static_cast<float>(x - i);
  const int k = i & (kSineTableSize - 1);
  return gSineTable[k] + (gSineTable[k + 1] - gSineTable[k]) * frac;
}

// Constant-power pan law; pan -1..1.
inline void panGains(float pan, float& l, float& r) {
  const float a = (clampf(pan, -1.0f, 1.0f) + 1.0f) * static_cast<float>(kPi * 0.25);
  l = std::cos(a);
  r = std::sin(a);
}

// Deterministic per-voice random numbers (xorshift32).
struct Rng {
  uint32_t s = 0x12345678u;
  explicit Rng(uint32_t seed = 0x12345678u) : s(seed ? seed : 0x12345678u) {}
  uint32_t next() {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
  }
  float uni() { return static_cast<float>(next() >> 8) * (1.0f / 16777216.0f); }  // 0..1
  float bi() { return uni() * 2.0f - 1.0f; }                                      // -1..1
};

// Flush denormal floats to zero while it is alive (decaying filter states
// otherwise fall into the very slow denormal range). CPU-specific, guarded.
class DenormalGuard {
 public:
  DenormalGuard() {
#if defined(OG_HAVE_SSE_CSR)
    saved_ = _mm_getcsr();
    _mm_setcsr(saved_ | 0x8040u);  // FTZ | DAZ
#elif defined(__aarch64__)
    uint64_t v;
    __asm__ volatile("mrs %0, fpcr" : "=r"(v));
    saved_ = v;
    v |= (1ull << 24);  // FZ
    __asm__ volatile("msr fpcr, %0" : : "r"(v));
#endif
  }
  ~DenormalGuard() {
#if defined(OG_HAVE_SSE_CSR)
    _mm_setcsr(static_cast<unsigned>(saved_));
#elif defined(__aarch64__)
    __asm__ volatile("msr fpcr, %0" : : "r"(saved_));
#endif
  }
  DenormalGuard(const DenormalGuard&) = delete;
  DenormalGuard& operator=(const DenormalGuard&) = delete;

 private:
  uint64_t saved_ = 0;
};

}  // namespace og
