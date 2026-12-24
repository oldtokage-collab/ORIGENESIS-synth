// The device's output volume (v0.98.1, UI_SPEC 5.2): og_zero owns it while it
// runs, because the sound goes to ALSA directly and the system's volume (the
// sound server's) is not in the path. fn + S / fn + D move it 2 dB a press,
// fn + A mutes; the speaker and the headphones have a volume each
// (settings.json). It is the codec's DAC volume, so the engine's samples stay
// as they are (no digital gain, nothing to clip).
//
// Pure arithmetic, no Linux headers: the tests build it everywhere.
#pragma once

#include <algorithm>

namespace og::zero {

inline constexpr int kVolumeMinDb = -60;
inline constexpr int kVolumeMaxDb = 0;   // the DAC's 0 dB; above it the codec would amplify
inline constexpr int kVolumeStepDb = 2;
inline constexpr int kVolumeSpeakerDb = -13;     // M5's own default (sink volume 0.216 = -13.3 dB)
inline constexpr int kVolumeHeadphonesDb = -20;  // ears first

// ES8389 "DACL / DACR Playback Volume": 0 .. 255, 0.5 dB a step, 191 = 0 dB,
// 0 = silent.
inline constexpr int kDacRawZeroDb = 191;
inline int dacRawFromDb(int db, bool muted) {
  if (muted) return 0;
  return std::clamp(kDacRawZeroDb + 2 * std::clamp(db, kVolumeMinDb, kVolumeMaxDb), 0, kDacRawZeroDb);
}
// `steps` presses of fn + D (positive) or fn + S (negative).
inline int stepVolumeDb(int db, int steps) {
  return std::clamp(db + steps * kVolumeStepDb, kVolumeMinDb, kVolumeMaxDb);
}

// v0.98.1.2: the speaker's volume while a patch listens to the microphone
// (the speaker is heard by the microphone: howling). Only then, and only
// without headphones; the saved volume stays as it is. og_zero --mic-limit
// changes it (to measure where the howling starts). v0.98.1.3: -12 dB, 6 dB
// below where the author heard howling start (-6 dB, held in the hand).
// v0.98.11.9 (SPEC 19 #149): measured again with 19 Vocoder Mic Talk held in
// the hand: one note -6 dB, a 3-note chord and speaking at 5 cm -12 dB; 6 dB
// below the lowest: -18 dB. Every scene that opens the microphone
// (Session::micWanted(): VOCODER MIC, Granular LIVE, SMP > REC MIC, the
// looper with MIC) holds the speaker to it.
inline constexpr int kSpeakerMicLimitDb = -18;
inline int outputVolumeDb(int db, bool headphones, bool micPatch, int limitDb = kSpeakerMicLimitDb) {
  return (!headphones && micPatch) ? std::min(db, limitDb) : db;
}

// v0.98.1.2: the microphone gain (SET > AUDIO > MIC GAIN), the codec's
// "ADCL / ADCR PGA Volume": 0 .. 14, 3 dB a step (0 .. 42 dB). M5's saved
// value is 24 dB; 36 dB was chosen by measurement (SPEC 19 #108): a voice at
// 30 cm from the built-in microphone peaks near -21 dBFS, 5 cm near -7 dBFS.
inline constexpr int kMicGainMaxDb = 42;
inline constexpr int kMicGainStepDb = 3;
inline constexpr int kMicGainDefaultDb = 36;
inline constexpr int kMicGainHeadsetDefaultDb = 42;  // v0.98.11.9: the headset's microphone
inline int micPgaRaw(int db) { return std::clamp(db, 0, kMicGainMaxDb) / kMicGainStepDb; }

}  // namespace og::zero
