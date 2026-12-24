// MODAL mode (SPEC 6.13): what the screen and the tests need of it.
#pragma once

namespace og {

inline constexpr int kModalMaxModes = 32;
inline constexpr int kModalMaterialCount = 8;  // of MATERIAL (append-only); a screen with a list of its own checks it

// Cost of one voice for the voice estimate, as measured on the development
// PC (not converted to reference-PC units, like WEST; SPEC 19 #87 / #88).
// og_bench v0.96.3 (docs/benchmarks.md), one voice: 8 / 16 / 24 / 32
// resonances 33.0 / 45.2 / 57.6 / 70.0 ns (SPACE 0.3, mallet), mono (SPACE 0)
// 40.8 ns with 16 and 63.6 ns with 32, the bow 50.7 .. 59.9 ns with 16 and
// 77.3 .. 80.8 ns with 32 (two runs); less the margin (x 1.15) and the
// voice's base (1.9 ns).
// v0.98.2 (SPEC 19 #109): measured on the device (og_bench --calibrate on the CardputerZero, governor performance (1000 MHz), v0.98.2).
inline constexpr float kModalBaseNs = 110.7f;        // the exciter, the control work
inline constexpr float kModalPerModeNs = 12.67f;     // per resonance
inline constexpr float kModalStereoNs = 6.6f;        // SPACE above 0
inline constexpr float kModalStereoModeNs = 3.46f;   // and per resonance
inline constexpr float kModalBowNs = 56.8f;          // the bow (noise all the time, every resonance stays excited)
inline constexpr float kModalBowModeNs = 0.84f;      // and per resonance

// The resonances as the mode computes them for these parameters at `pitch`
// (semitones, 69 = 440 Hz): their frequency ratios to the pitch (ascending)
// and their output levels (signed, the squares sum to 1). Returns how many
// sound (those below the top of the band), at most kModalMaxModes.
int modalPicture(const float* params, double pitch, double sampleRate, float* ratio, float* gain);

}  // namespace og
