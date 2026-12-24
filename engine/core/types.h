// Enumerations stored by number in patches and settings.
//
// RULE: these enums are append-only. Never reorder or delete entries; the
// numbers are written into patch files. Range checks must go through the
// isValid*() helpers below, never through ad-hoc comparisons.
#pragma once

#include <cstdint>

namespace og {

// Synthesis mode of a channel (SPEC 5.2).
enum class SynthMode : uint8_t {
  VA = 0,
  FM = 1,
  Wavetable = 2,
  Additive = 3,
  Granular = 4,
  Sampler = 5,
  Tape = 6,
  ImageSynth = 7,
  Voice = 8,  // v0.79
  Vector = 9,  // v0.96.1
  West = 10,   // v0.96.2
  Modal = 11,  // v0.96.3
  Vocoder = 12,  // v0.96.4
  Grand = 13,
  // append new modes here
};
inline constexpr int kSynthModeCount = 14;
constexpr bool isValidSynthMode(int v) { return v >= 0 && v < kSynthModeCount; }
// v0.98.11.8 (SPEC 19 #148): a fixed output gain per mode (dB, by SynthMode
// number), so one note of each mode at its defaults sounds about as loud as
// VA (one note RMS about -18 dBFS), within a 4-note chord's limiter reduction
// of about 1 - 3 dB. Applied after LEVEL's place in the chain (not to what a
// VOCODER hears from another channel); not saved in patches.
inline constexpr float kModeTrimDb[kSynthModeCount] = {
    0.0f,   // VA
    0.0f,   // FM
    0.0f,   // Wavetable
    0.0f,   // Additive
    9.5f,   // Granular
    6.0f,   // Sampler
    5.5f,   // Tape
    8.0f,   // ImageSynth
    8.5f,   // Voice
    0.0f,   // Vector
    2.0f,   // West
    9.0f,   // Modal
    -4.0f,  // Vocoder
    11.0f,  // Grand
};

// Processing slot type (SPEC 5.3).
enum class ProcType : uint8_t {
  Off = 0,
  Filter = 1,
  Comb = 2,
  Formant = 3,
  Ring = 4,
  Shaper = 5,
  ImageFilter = 6,
  // append new types here
};
inline constexpr int kProcTypeCount = 7;
constexpr bool isValidProcType(int v) { return v >= 0 && v < kProcTypeCount; }
// Image Filter is processed per channel (after summing the voices), not per
// voice (SPEC 6.9).
constexpr bool isChannelLevelProc(ProcType t) { return t == ProcType::ImageFilter; }

// Envelope segment curve (SPEC 7.1).
enum class CurveType : uint8_t {
  Slope = 0,  // curved ramp; curvature in EnvPoint::slope
  Step = 1,   // jump to the point value and hold it for the segment
  Quadratic = 2,  // v0.71: 1 - (1 - x)^2 (MORPHASE envelopes: fast first, eases into the target)
};
inline constexpr int kCurveTypeCount = 3;
constexpr bool isValidCurveType(int v) { return v >= 0 && v < kCurveTypeCount; }

// Envelope loop mode (SPEC 7.1).
enum class LoopMode : uint8_t {
  Off = 0,
  WhileHeld = 1,  // loop only while the key is held
  Always = 2,     // loop regardless of the key
};
inline constexpr int kLoopModeCount = 3;
constexpr bool isValidLoopMode(int v) { return v >= 0 && v < kLoopModeCount; }

// Envelope time unit.
enum class TimeUnit : uint8_t {
  Milliseconds = 0,
  Beats = 1,  // tempo-synced
};
inline constexpr int kTimeUnitCount = 2;
constexpr bool isValidTimeUnit(int v) { return v >= 0 && v < kTimeUnitCount; }

// Master ADSR group a point belongs to (SPEC 7.1).
enum class AdsrGroup : uint8_t {
  None = 0,
  Attack = 1,
  Decay = 2,
  Sustain = 3,
  Release = 4,
};
inline constexpr int kAdsrGroupCount = 5;
constexpr bool isValidAdsrGroup(int v) { return v >= 0 && v < kAdsrGroupCount; }

// Mono behavior (SPEC 5.5).
enum class MonoMode : uint8_t {
  Legato = 0,     // do not retrigger envelopes on overlapping notes
  Retrigger = 1,
};
inline constexpr int kMonoModeCount = 2;
constexpr bool isValidMonoMode(int v) { return v >= 0 && v < kMonoModeCount; }

// Portamento (SPEC 5.5).
enum class PortaMode : uint8_t {
  Off = 0,
  Always = 1,
  LegatoOnly = 2,
};
inline constexpr int kPortaModeCount = 3;
constexpr bool isValidPortaMode(int v) { return v >= 0 && v < kPortaModeCount; }

// Envelope templates (SPEC 7.1). Used by editors and the patch reader; the
// result is always expanded into plain points.
enum class EnvTemplate : uint8_t {
  ADSR = 0,
  Percussive = 1,
  Swell = 2,
  GatePattern = 3,
  RandomSteps = 4,
};
inline constexpr int kEnvTemplateCount = 5;
constexpr bool isValidEnvTemplate(int v) { return v >= 0 && v < kEnvTemplateCount; }

}  // namespace og
