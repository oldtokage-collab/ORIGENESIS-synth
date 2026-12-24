// Single-cycle wave tables with per-octave band-limited mipmaps (SPEC 6.3,
// 7.4), and the library of built-in waves.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace og {

// v0.98.2.1 (SPEC 19 #110): reads one float in every page (4 KB) of `n`
// floats, so that pages pushed out to swap come back now, on the thread that
// hands a patch over, and not in the audio thread's first call that uses
// them. Read only: material shared with the patch that plays is safe to touch.
inline void touchPages(const float* p, size_t n) {
  if (!p || n == 0) return;
  volatile float sink = 0.0f;
  constexpr size_t kStep = 4096 / sizeof(float);
  for (size_t i = 0; i < n; i += kStep) sink = sink + p[i];
  sink = sink + p[n - 1];
}

inline constexpr int kWaveSize = 2048;  // samples per cycle
inline constexpr int kWaveLevels = 11;  // level L keeps harmonics <= 1024 >> L

class MipWave {
 public:
  // Build from one cycle of `kWaveSize` samples. DC is removed and the
  // result is normalized so that the full-band level peaks at 1.
  // Allocates; call off the audio thread.
  void build(const float* cycle);

  // Mip level for a phase increment (cycles per sample): the highest
  // harmonic stays below Nyquist.
  static int levelFor(double inc);

  // Linear-interpolated read; phase in [0, 1).
  float read(int level, double phase) const {
    const float* t = &data_[static_cast<size_t>(level) * (kWaveSize + 1)];
    const double x = phase * kWaveSize;
    int i = static_cast<int>(x);
    const float f = static_cast<float>(x - i);
    i &= kWaveSize - 1;
    return t[i] + (t[i + 1] - t[i]) * f;
  }
  // The table of one level (kWaveSize + 1 samples, last = first).
  const float* level(int l) const { return &data_[static_cast<size_t>(l) * (kWaveSize + 1)]; }
  // The unfiltered (but DC-free, normalized) cycle; used as a transfer curve
  // by the Shaper and by LFOs.
  const float* raw() const { return raw_.data(); }
  // v0.98.2.1: every page read once (touchPages).
  void touch() const {
    touchPages(data_.data(), data_.size());
    touchPages(raw_.data(), raw_.size());
  }
  // v0.98.2.1: every buffer (start, floats), e.g. for og_zero --block-log.
  template <typename F>
  void eachBuffer(F&& f) const {
    f(data_.data(), data_.size());
    f(raw_.data(), raw_.size());
  }
  float readRaw(double phase) const {
    const double x = phase * kWaveSize;
    int i = static_cast<int>(x);
    const float f = static_cast<float>(x - i);
    i &= kWaveSize - 1;
    return raw_[i] + (raw_[i + 1] - raw_[i]) * f;
  }
  bool empty() const { return data_.empty(); }
  // v0.96: the mean of the first half of the cycle (the second half has the
  // opposite one): VA SHAPE warps the halves apart and removes this DC.
  float halfMean() const { return halfMean_; }

 private:
  std::vector<float> data_;  // kWaveLevels x (kWaveSize + 1)
  std::vector<float> raw_;   // kWaveSize + 1
  float halfMean_ = 0.0f;
};

// The 8 MORPHASE-style FM waveforms in brightness order (SPEC 6.2):
// Sine, Squeeze, HalfSine, Parabolic, ESquare, Saw2, ESaw, Square2.
inline constexpr int kMorphWaveCount = 8;

// Built-in shared waves, addressed in patches as "builtin:<name>".
// Append-only list (names are stored in patches).
inline constexpr int kBuiltinWaveCount = 10;
const char* builtinWaveName(int i);

// VOICE glottal pulses (v0.79): Rosenberg pulses with lip radiation (the flow
// derivative), from soft (index 0: long open phase, gentle closure) to tense
// (last: short open phase, abrupt closure, brighter).
inline constexpr int kGlottalWaveCount = 8;

struct WaveLibrary {
  std::array<MipWave, kMorphWaveCount> morph;
  std::array<MipWave, kBuiltinWaveCount> builtin;
  MipWave sine;  // fallback
  std::array<MipWave, kGlottalWaveCount> glottal;  // v0.79
  // Harmonic amplitudes 1..64 of each glottal pulse (v0.81: the VOICE level
  // estimates for consonants use the real source spectrum).
  std::array<std::array<float, 64>, kGlottalWaveCount> glottalHarmonics{};
};

// Built once (idempotent, not real-time safe). initDspTables() calls it.
const WaveLibrary& waveLibrary();
// nullptr if the name is unknown.
const MipWave* findBuiltinWave(const std::string& name);

// Generators used by the library and tests: fill kWaveSize samples.
void generateGlottalWave(int index, float* out);
void generateMorphWave(int index, float* out);
bool generateBuiltinWave(int index, float* out);

}  // namespace og
