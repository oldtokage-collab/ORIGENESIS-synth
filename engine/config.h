// Engine-wide constants. This is the only place where the product name string
// is written in code.
#pragma once

#include <cstdint>

namespace og {
namespace config {

// Product name (text form, always with the letter O).
inline constexpr const char* kProductName = "ORIGENESIS";

#ifndef OG_VERSION_STRING
#define OG_VERSION_STRING "0.0"
#endif
inline constexpr const char* kVersion = OG_VERSION_STRING;

// Patch file format version (written as "format" at the top of patch JSON).
// 1: v0.1. 2: v0.2 (mode / slot parameters by name, LFOs, shared waves;
// bend range and portamento moved to the settings; fixed -6 dB headroom).
// 3: v0.76 (image slots may carry develop settings; without them: defaults).
inline constexpr int kPatchFormat = 3;

// Voices -------------------------------------------------------------------
// Compile-time maximum. The engine supports up to 16; the real value is
// decided on hardware (SPEC 5.5).
#ifndef OG_MAX_VOICES
#define OG_MAX_VOICES 16
#endif
inline constexpr int kMaxVoices = OG_MAX_VOICES;
static_assert(kMaxVoices >= 1 && kMaxVoices <= 16, "MAX_VOICES must be 1..16");
// GRAND: a note given up for a new one fades over this time (other modes: kStealFadeMs), and a
// note is spared for this long after it was struck.
inline constexpr double kGrandFadeMs = 45.0;
inline constexpr double kGrandYoungMs = 200.0;

inline constexpr int kNumChannels = 3;       // channels A / B / C
inline constexpr int kNumProcSlots = 2;      // processing slots per channel
inline constexpr int kNumFreeEnvelopes = 16; // free envelopes per patch
inline constexpr int kNumLfos = 4;
inline constexpr int kNumModSlots = 16;
inline constexpr int kMaxEnvPoints = 64;
inline constexpr int kNumUserWaves = 8;      // shared wave tables per patch
inline constexpr int kUserWaveSize = 2048;

// v0.99.17: the MIC LEVEL modulation source (SPEC 7.3): the microphone's RMS,
// smoothed, as 0 at kMicLevelFloorDb .. 1 at kMicLevelTopDb (dBFS). A voice at
// 30 cm from the built-in microphone (MIC GAIN 36 dB, RMS about -42 dBFS, SPEC
// 19 #149) reads about 0.5, at 5 cm about 1 (range lowered after the author's trial).
inline constexpr float kMicLevelFloorDb = -55.0f;
inline constexpr float kMicLevelTopDb = -30.0f;
inline constexpr float kMicLevelAttackMs = 30.0f;   // rising
inline constexpr float kMicLevelReleaseMs = 300.0f; // falling (also to 0 when the input stops)

// Audio --------------------------------------------------------------------
inline constexpr double kDefaultSampleRate = 48000.0;
inline constexpr int kControlInterval = 32;  // samples per control update
inline constexpr int kMaxBlockSize = 512;    // largest process() block
inline constexpr int kEventQueueSize = 1024; // app -> engine events

// Voice stealing: fade the stolen voice over this time before restarting.
inline constexpr double kStealFadeMs = 3.0;
inline constexpr double kLyricsChordMs = 60.0;  // v0.96.8 default (was 30): notes this close sing one syllable (SPEC 6.10)

// Patch change: the output fades out over this time, then the voices stop
// and the new patch takes over (SPEC 19 decision 2).
inline constexpr double kPatchFadeMs = 15.0;
// Note events arriving during that fade are kept and applied afterwards.
inline constexpr int kDeferredEventMax = 256;

// Live input (microphone) ring buffer length for Granular (SPEC 6.5).
inline constexpr double kLiveInputSeconds = 4.0;

// Fixed master headroom before the limiter (SPEC 19 decision 1): the
// limiter is an emergency safety device that should rarely work.
inline constexpr double kMasterHeadroomDb = -6.0;

// v0.98.11.8 (SPEC 19 #148): the file preview (SMP > FILES, the material
// picker, TAPESET) is mixed before the limiter at this gain, the master
// headroom and a centred channel's pan and LEVEL together, so a tape heard in
// the preview is about as loud as the same tape played by TAPE.
inline constexpr double kPreviewGainDb = -9.0;

// Output limiter (gain only, never bends the waveform). The hold/release
// values follow the MORPHASE v0.87 lesson: a fast release on chords makes
// the gain wobble with the beats and creates new frequencies.
inline constexpr double kLimiterCeilingDb = -1.0;
inline constexpr double kLimiterLookaheadMs = 1.5;
inline constexpr double kLimiterHoldMs = 250.0;
inline constexpr double kLimiterReleaseMs = 400.0;

// v0.98.3.1 (SPEC 19 #112): the device's speaker path, after the output
// limiter (the screen and resampling keep the stereo output): (L + R) / 2
// (the speaker hangs on the left output alone), the optional SPEAKER EQ
// (SET > AUDIO), this gain, then a second limiter of the same kind.
inline constexpr double kSpeakerGainDb = 3.0;
// SPEAKER EQ: two 2nd-order Butterworth high-passes (24 dB / octave; a small
// speaker does not move air below this, only its cone) and a presence peak.
inline constexpr double kSpeakerHighPassHz = 200.0;
inline constexpr double kSpeakerPeakHz = 2500.0;
inline constexpr double kSpeakerPeakDb = 3.0;
inline constexpr double kSpeakerPeakQ = 1.0;

// Default tempo (shared by ARP / LFO / envelopes / delay; not stored in
// the patch).
inline constexpr double kDefaultTempo = 120.0;

// Benchmark (SPEC 12) -----------------------------------------------------------
// How many times slower the CM0 (Cortex-A53, 1 GHz) is than the machine the
// cost coefficients were measured on. v0.98.2 (SPEC 19 #109): 1, the
// coefficients are measured on the device itself (governor performance).
// Until v0.98.1 the coefficients were a reference PC's, with 12 here.
inline constexpr double kCm0SlowdownFactor = 1.0;
// Real-time budget for the worst case (SPEC 12: 70-80 % of one buffer).
inline constexpr double kCpuBudget = 0.75;

}  // namespace config
}  // namespace og
