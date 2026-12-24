// WEST mode (SPEC 6.12, v0.96.2): what the screen and the tools need.
#pragma once

namespace og {

// Cost of one voice for the voice estimate (core/cpu_cost.h). og_bench,
// development PC, v0.96.2: WEST 94.5 ns a voice at FOLD 0, 101.6 ns at FOLD 1
// with six stages, 114.3 ns with FM + AM, 126.9 ns with SHAPE 1 (triangle +
// saw) on top.
// v0.96.3 (author decision, SPEC 19 #87): the estimate follows these measured
// values as they are, NOT converted to reference-PC units (x 16.4 / 23.6, the
// 59.5 / 7.7 / 7.6 ns of v0.96.2, which gave 16 voices where the measurement
// gives 10 to 13). Each is the measured value less the margin (x 1.15) and,
// for the base, the voice's base (1.9 ns), so that the estimate of one voice
// is 101.7 / 114.3 / 127.0 ns: 12 voices, 11 with the MOD OSC, 10 with SHAPE
// too. To be measured again on the hardware (v0.99.x).
// v0.98.2 (SPEC 19 #109): measured on the device (og_bench --calibrate on the CardputerZero, governor performance (1000 MHz), v0.98.2),
// the margin is applied by estimateVoices() like for every mode.
inline constexpr float kWestBaseNs = 694.5f;
inline constexpr float kWestModNs = 80.2f;    // the MOD OSC in use (FM or AM above 0, also by the matrix)
inline constexpr float kWestShapeNs = 76.0f;  // SHAPE above 0 (triangle / saw with their corrections)

// The folder's curve as the mode computes it (input -1..1), for the screen.
float westFold(float x, float fold, float symmetry, int stages);

// The gate's level `seconds` after it stood at `c`, falling towards `open`
// (the DECAY curve), for the screen.
float westGateFall(float c, float open, float seconds, float decayMs, int steps = 400);

// Measurements only (tests, og_bench): the oversampling factor (1, 2 or 4)
// and whether the folder uses antiderivative anti-aliasing. The product runs
// 2 with ADAA; this is a process-wide switch, never stored.
void westSetQuality(int oversample, bool adaa);

}  // namespace og
