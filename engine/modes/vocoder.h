// VOCODER (SPEC 6.14, v0.96.4): the channel-level half of the mode.
//
// The mode itself (vocoder.cpp, kVocoderModeOps) renders only the CARRIER of
// one voice. The analysis of the MODULATOR and the synthesis run once per
// channel on the sum of the voices (Engine::processVocoder): `Stage` is that
// state, one per channel. The cost of the filter bank therefore does not grow
// with the number of voices.
#pragma once

#include <array>
#include <cstdint>

namespace og {
namespace vocoder {

inline constexpr int kMaxBands = 20;
inline constexpr int kMaxChunk = 32;  // one control period
// v0.98.2 AUTO GATE: the floor is the lowest level of the last 30 x 0.1 s;
// before the first 0.1 s has been heard, a quiet room (after INPUT GAIN).
inline constexpr int kAutoWindows = 30;
inline constexpr float kAutoStartDb = -60.0f;

// SOURCE values (stored by number: append only).
enum SourceId { kMic, kSample, kChA, kChB, kChC, kSourceCount };

struct Stage {
  // Filter states: two cascaded band-passes per band on each side.
  std::array<float, kMaxBands * 4> aState{};  // analysis
  std::array<float, kMaxBands * 4> sState{};  // synthesis
  std::array<float, kMaxBands> env{};         // band levels (what FREEZE holds)
  std::array<float, kMaxBands> gain{};        // band gains (ramped per sample)
  std::array<float, kMaxBands> dgain{};
  // Coefficients (control()).
  std::array<float, kMaxBands> aA1{}, aA2{}, aA3{}, aK{};
  std::array<float, kMaxBands> sA1{}, sA2{}, sA3{}, sK{};
  std::array<float, kMaxBands> atk{}, rel{};
  std::array<float, kMaxBands> outPeak{};  // synthesized level per band (the screen)
  int bands = 0;
  float lo = 0.0f, hi = 0.0f, formant = 0.0f, q = -1.0f;  // what the coefficients were made for
  float formantTo = 0.0f, qTo = 0.5f;  // FORMANT and Q on their way (about 20 ms)
  float inGain = 1.0f, dInGain = 0.0f;
  float gateThr = 0.0f;      // linear, 0 = no gate
  // v0.98.2 AUTO GATE: the noise floor (dBFS) and the margin above it.
  bool gateAuto = false;
  float autoMarginDb = 0.0f;
  float autoMs = 0.0f;        // mean square, about 20 ms
  float floorDb = kAutoStartDb;
  std::array<float, kAutoWindows> autoMin{};  // lowest level of each 0.1 s (dB)
  int autoIdx = 0, autoFill = 0;
  float autoSubMin = 1e9f, autoSubT = 0.0f;
  float sampleRate = 48000.0f;
  float gateLevel = 0.0f;    // follower of the modulator
  float gateGain = 1.0f;     // smoothed open / closed
  bool gateOpen = true;
  float unvTarget = 0.0f, unvAmount = 0.0f, unv = 0.0f;
  // v0.96.6: the usual share of the modulator above 3 kHz (its own vowels,
  // about 1.5 s), against which breath is judged; the noise's low pass.
  float unvBase = 0.03f;
  float nzB0 = 0.0f, nzB1 = 0.0f, nzA1 = 0.0f, nzA2 = 0.0f;  // 2nd order low pass at 5.5 kHz
  float nzZ1 = 0.0f, nzZ2 = 0.0f;
  // v0.99.14: 1st-order high-shelf pre-emphasis (+6 dB around 1.2 kHz) applied
  // to the modulator after GATE and before the analysis bank.
  float preB0 = 1.0f, preB1 = 0.0f, preA1 = 0.0f;
  float preX1 = 0.0f, preY1 = 0.0f;
  float carLevel = 0.0f;     // follower of the carrier sum
  float coefFast = 0.0f, coefSlow = 0.0f, coefGate = 0.0f;
  uint32_t rng = 0x9E3779B9u;
  bool freeze = false;
  bool fresh = true;
  bool metering = false;     // the screen looks: measure outPeak
};

// Number of bands for the BANDS parameter (0..3 -> 8 / 12 / 16 / 20).
int bandCount(float bandsParam);
// Centre of analysis band k (Hz).
float bandHz(int k, int bands, float lo, float hi);

void reset(Stage& s, double sampleRate);
// Once per control period, with the live (modulated) parameters of the mode
// in layout order; `period` is the number of samples until the next call.
void control(Stage& s, const float* params, double sampleRate, int period);
// In place on the mono carrier sum; `mod` is the modulator. n <= kMaxChunk.
void process(Stage& s, float* carrier, const float* mod, int n);

// Parameter indices the engine reads (layout order of the mode).
int sourceParam();
int sampleParam();
int freezeParam();
int gateParam();  // v0.98.1.2 (tests)
int gateAutoParam();  // v0.98.2

// Cost of the stage in ns per sample on the development PC (og_bench,
// v0.96.4), for the voice estimate.
float stageCost(const float* params);

}  // namespace vocoder
}  // namespace og
