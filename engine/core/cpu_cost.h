// CPU cost model for the voice limit (SPEC 5.5, SPEC 19 decision 10).
//
// Every mode and processing slot type estimates its cost from its
// parameters, in nanoseconds per sample on the CardputerZero (v0.98.2, SPEC 19
// #109: measured on the device with `og_bench --calibrate`, governor
// performance, 1000 MHz; the coefficients sit next to each cost function).
// The patch's voice count is the number of voices whose summed cost fits in
// the budget:
//
//   voices = floor((budget - idle - channel-level slots) / cost of one voice)
//   cost of one voice = baseline + per free envelope + per LFO
//                       + sum over enabled channels (mode + voice-level slots)
//   budget = kCpuBudget x sample period / kCm0SlowdownFactor
//
// kCm0SlowdownFactor is 1 since v0.98.2: the coefficients are the device's
// own. Until v0.98.1 they were the reference PC's (gcc 13.3 -O2, Xeon 2.8 GHz,
// v0.4) with a provisional factor of 12.
#pragma once

namespace og {
namespace cost {

// og_bench --calibrate on the CardputerZero, governor performance (1000 MHz), v0.98.2,
// run as SCHED_FIFO 20 on core 3 (as the audio thread).
inline constexpr float kIdleNs = 219.8f;         // engine with no voice (master FX off)
inline constexpr float kVoiceBaseNs = 27.4f;     // amp envelopes, gains, control of one voice
inline constexpr float kPerEnvelopeNs = 3.74f;   // per free envelope in use (+ its matrix slot)
inline constexpr float kPerLfoNs = 7.66f;        // per LFO in use
// VOICE with lyrics (v0.86): the consonants (segment control, level estimates
// at every segment, the noise band and its low-pass) on top of the mode's
// cost, per VOICE channel. og_bench on the development PC, v0.85: ARP 1/32 at
// 240 BPM through consonants costs 42 % more than the same playing without
// lyrics ((522.4 - 20) / (374.1 - 20)); a held vowel 23 % more. The worst case
// is taken. v0.98.2, the device: +29 % of a VOICE voice = 92.3 ns.
inline constexpr float kVoiceLyricsNs = 92.3f;
// VA SHAPE away from 50 % (v0.96.1): the phase warp with its PolyBLAMP
// corners, per oscillator (and unison voice). og_bench, development PC,
// v0.96.1: VA saw 24.2 ns, SHAPE 30 % 35.5 ns, sine SHAPE 15 % 36.7 ns
// (+11.3 / +12.5 ns). v0.98.2, the device: SHAPE 30 % on the main saw +98.5 ns.
inline constexpr float kShapeNs = 98.5f;
// v0.98.2 (SPEC 19 #109): the start of a voice. The call in which voices
// start costs more (the mode's note-on work: VOICE's resonators, WEST's
// strike and gate); when a chord, LATCH or MIDI starts every voice in one
// call, that call must fit too. ns per voice started, in a call of
// kOnsetFrames (the device's period), per synthesis mode (SynthMode order).
// og_bench --calibrate on the device: 8 voices started at once against the
// same 8 sounding, the median of 15 tries.
inline constexpr int kOnsetFrames = 128;
inline constexpr float kNoteOnNs[14] = {
    6400.0f,    // VA
    8400.0f,    // FM
    5800.0f,    // Wavetable
    25600.0f,   // Additive
    7600.0f,    // Granular
    6600.0f,    // Sampler
    0.0f,       // Tape (no more than the call that follows)
    37000.0f,   // Image Synth
    114000.0f,  // VOICE (its resonators set up)
    7000.0f,    // VECTOR
    6200.0f,    // WEST
    18900.0f,   // MODAL
    6000.0f,    // VOCODER (a carrier)
    58500.0f,   // GRAND (the resonances of up to 128 partials set up)
};
// Safety margin on the estimate: on the shared cloud machine the model was
// within about +-10..20 % of the measurement and the measurements themselves
// moved up to +-20 % between runs (docs/benchmarks.md).
inline constexpr float kModelMargin = 1.15f;

}  // namespace cost
}  // namespace og
