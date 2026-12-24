// The interface every synthesis mode implements (SPEC 5.2, 6).
//
// A mode is a set of plain functions plus a parameter table, registered in
// modes/registry.cpp. The voice calls them per channel:
//
//   noteOn()   once when a note starts (or continues legato),
//   control()  once per control period (32 samples): compute targets and
//              per-sample increments from the live parameters,
//   render()   once per chunk (<= one control period): produce audio.
//
// Rules:
//   - control() and render() run on the audio thread: no allocation, locks,
//     I/O or exceptions. Large buffers come from ModeVoiceState::work, which
//     the engine allocates in prepare() using workFloats().
//   - The per-voice state must fit in kModeStateBytes and be trivially
//     copyable (use ModeVoiceState::as<T>()).
//   - render() is called once per channel per chunk (a function-pointer call
//     per block, never per sample).
//   - Values must stay finite and roughly within -1..1 per voice; the amp,
//     channel level and master headroom do the rest.
//   - See docs/adding_a_mode.md.
#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "core/audio_ring.h"
#include "core/lyrics.h"
#include "core/params.h"
#include "core/resources.h"
#include "core/types.h"
#include "core/wavetable.h"

namespace og {

inline constexpr size_t kModeStateBytes = 2048;

// A loaded sample zone (Patch::samples, SPEC 6.6 / 6.7).
struct SampleZone {
  const SampleData* data = nullptr;  // nullptr = empty slot
  int root = 60;
  int lowKey = 0, highKey = 127;
  int lowVel = 1, highVel = 127;
  int group = 0;
  float fine = 0.0f;  // cents
  float gain = 1.0f;  // linear
};

// Data loaded off the audio thread for one patch. Images (v0.4) are added at
// the end.
struct PatchResources {
  std::array<const MipWave*, 8> waves{};  // shared wave table slots, nullptr = empty
  std::array<SampleZone, kNumSampleSlots> samples{};   // v0.3 (v0.98.8.6: kNumSampleSlots, was 16)
  std::array<const WavetableData*, 4> tables{};  // v0.3
  std::array<const ImageGrid*, 4> images{};      // v0.4

  // ref: 1..8 (ParamKind::WaveRef). Returns nullptr for 0 or an empty slot.
  const MipWave* wave(int ref) const {
    return (ref >= 1 && ref <= 8) ? waves[static_cast<size_t>(ref - 1)] : nullptr;
  }
  // ref: 1..kNumSampleSlots. nullptr for 0 or an empty slot.
  const SampleZone* sample(int ref) const {
    return (ref >= 1 && ref <= kNumSampleSlots && samples[static_cast<size_t>(ref - 1)].data)
               ? &samples[static_cast<size_t>(ref - 1)]
               : nullptr;
  }
  // ref: 1..4. nullptr for 0 or an empty slot.
  const WavetableData* table(int ref) const {
    return (ref >= 1 && ref <= 4) ? tables[static_cast<size_t>(ref - 1)] : nullptr;
  }
  // ref: 1..4. nullptr for 0 or an empty slot.
  const ImageGrid* image(int ref) const {
    return (ref >= 1 && ref <= 4) ? images[static_cast<size_t>(ref - 1)] : nullptr;
  }
  // True if any zone of `group` holds a stereo sample (v0.5).
  bool groupHasStereo(int group) const {
    for (const SampleZone& z : samples) {
      if (z.data && z.group == group && z.data->channels() > 1) return true;
    }
    return false;
  }
  // True if `group` has at least one loaded zone.
  bool groupHasZones(int group) const {
    for (const SampleZone& z : samples) {
      if (z.data && z.group == group) return true;
    }
    return false;
  }
  // The zone of `group` for a key / velocity (velocity 1..127). Among the
  // matching zones the one whose root is nearest to the key wins; if none
  // matches the key range, the nearest root of the group is used.
  const SampleZone* findZone(int group, int key, int velocity) const;
};

// Live audio input (microphone): a ring buffer written by the engine before
// the voices of each block are rendered (SPEC 6.5). v0.99.10: written only
// while the input comes (it was written with silence otherwise); what was
// not written reads as silence, as before.
struct LiveInput {
  const AudioRing* ring = nullptr;  // v0.99.10 (was a float buffer); nullptr: silence
  int size = 0;           // power of two
  int64_t written = 0;    // absolute number of samples written so far
  int64_t validFrom = 0;  // v0.99.10: the input's current run began here
  int64_t silentFrom = 0; // v0.99.10: the input stopped here (INT64_MAX while it comes)
  float at(int64_t absIndex) const {
    return ring && absIndex >= validFrom && absIndex < silentFrom ? ring->read(0, absIndex) : 0.0f;
  }
};

// Engine-wide counters shared by the voices on the audio thread.
inline constexpr double kTapeMotorTimeSec = 0.4;  // v0.98.11.7 (was about 42 ms per voice)

struct ModeShared {
  // Grains in use per voice-channel (index ModeContext::slot); Granular
  // keeps the total at or below 256 (SPEC 6.5). The engine clears the
  // entries of idle voices.
  std::array<int16_t, 16 * 3> grains{};
  int totalGrains() const {
    int t = 0;
    for (int16_t g : grains) t += g;
    return t;
  }
  // v0.96.7: the Tape REWIND. Per channel and key: how far the key's tape
  // had run from its head when its sound ended (frames at the engine rate)
  // and when (engine sample index); the voice that owns the tape now (a key
  // played again takes it over). Cleared with every new patch.
  struct TapeKey {
    double offset = 0.0;
    int64_t time = 0;
    uint32_t owner = 0;
  };
  std::array<std::array<TapeKey, 128>, 3> tapeKeys{};
  uint32_t tapeOwners = 0;
  // v0.98.11.7: the Tape motor load, the same for every Tape voice (one
  // motor: a new voice starts at the speed the others run at). The engine
  // moves it sample by sample towards (keys held - 1) with the time constant
  // kTapeMotorTimeSec and writes the segment being rendered into
  // tapeLoadBuf (tapeLoadN values from the engine sample tapeLoadStart); a
  // voice reads the value of its own sample, so the result does not depend
  // on the order the voices are rendered in nor on the block size.
  float tapeLoad = 0.0f;
  float tapeLoadCoef = 1.0f;
  const float* tapeLoadBuf = nullptr;
  int64_t tapeLoadStart = 0;
  int tapeLoadN = 0;
};

struct ModeVoiceState {
  alignas(16) unsigned char bytes[kModeStateBytes];
  float* work = nullptr;  // per voice-channel scratch memory (workFloats())
  size_t workSize = 0;

  template <typename T>
  T& as() {
    static_assert(sizeof(T) <= kModeStateBytes, "mode state too large");
    static_assert(std::is_trivially_copyable<T>::value, "mode state must be trivially copyable");
    static_assert(alignof(T) <= 16, "mode state alignment");
    return *reinterpret_cast<T*>(bytes);
  }
  template <typename T>
  const T& as() const {
    return *reinterpret_cast<const T*>(bytes);
  }
};

struct ModeContext {
  double sampleRate = 48000.0;
  double tempo = 120.0;
  int note = 60;
  float velocity = 1.0f;
  // Channel pitch in semitones (C4 = 60) including transpose, fine, bend,
  // portamento and pitch modulation, at the END of the control period.
  double pitch = 60.0;
  // GRAND: the pitch the note is meant to reach: the key with transpose and fine (or the fixed
  // note), without portamento, bend and modulation. The strings of that key are struck.
  double keyPitch = 60.0;
  int period = 32;                 // control period length in samples
  const float* params = nullptr;   // live parameters (layout order, modulated)
  const float* env = nullptr;      // 16 free envelope values (end of period)
  const PatchResources* res = nullptr;
  uint32_t seed = 1;               // per-note random seed
  bool legato = false;             // noteOn only: the voice keeps sounding
  // v0.3
  bool held = true;                // key (or sustain pedal) still down
  int heldKeys = 0;                // keys held over all voices (Tape motor load)
  int64_t time = 0;                // absolute sample index of the period start
  uint32_t patchSeed = 1;          // Patch::seed (per-key variation)
  const LiveInput* live = nullptr; // microphone ring buffer
  ModeShared* shared = nullptr;    // engine-wide counters
  int slot = 0;                    // voice * 3 + channel (index into ModeShared)
  // v0.80: the syllable this voice sings (VOICE lyrics, SPEC 6.10). Set in
  // noteOn and in every control period; a new syllableSerial during a note
  // means the engine moved on (mono legato).
  bool hasSyllable = false;        // the patch has lyrics
  Syllable syllable{};
  uint32_t syllableSerial = 0;
  bool syllableLegato = false;     // another key was held: shorten the consonant
};

// What the CH screen shows of a sounding voice (v0.90, UI_SPEC 7.2), read
// at the block rate while the screen looks (Engine::display()).
struct ModeDisplay {
  static constexpr int kMaxGrains = 16;
  float pos = -1.0f;    // play position 0..1 in the source (sample, tape, picture), -1 = none
  float value2 = 0.0f;  // v0.96.1: a second value (VECTOR: Y; value is X)
  float value = 0.0f;   // the modulated main value (WT position, ADD morph, VOICE vowel:
                        // the syllable's with lyrics, -1 for the syllabic ん)
  int grains = 0;       // Granular: grains shown
  std::array<float, kMaxGrains> grainPos{};  // 0..1
  std::array<float, kMaxGrains> grainLen{};  // 0..1 of the source
  // v0.93: every sounding voice of the channel (the tape heads, UI_SPEC 7.2):
  // its note and play position (filled by the engine, not by the mode).
  static constexpr int kMaxHeads = 8;
  int heads = 0;
  std::array<float, kMaxHeads> headPos{};
  std::array<uint8_t, kMaxHeads> headNote{};
  // v0.96.4 VOCODER (filled by the engine from the channel's stage): the
  // level of each analysis band, the level of each synthesized band, whether
  // the modulator is above the GATE, FREEZE. `value` is the modulated FORMANT.
  static constexpr int kMaxBands = 20;
  int bands = 0;
  std::array<float, kMaxBands> bandIn{};
  std::array<float, kMaxBands> bandOut{};
  bool gateOpen = false;
  bool frozen = false;
  // GRAND: what its picture needs of every sounding voice. `level` and `age` come from the
  // mode's display() (one voice), the heads from the engine.
  float level = 0.0f;                     // how loud, 0..1 over 54 dB
  float age = 0.0f;                       // seconds since the strike
  std::array<float, kMaxHeads> headLevel{}, headAge{};
  std::array<float, kMaxHeads> headVel{};  // 0..1, the velocity of the strike
  std::array<bool, kMaxHeads> headHeld{};  // the key is down (or the pedal holds the note)
};

struct ModeOps {
  const char* name;
  const ParamLayout* layout;
  // Estimated cost of one voice-channel for these parameters, in ns per
  // sample on the CardputerZero (v0.98.2; see core/cpu_cost.h). Used for the voice
  // limit (sum over the channels, SPEC 19 decision 10). `res` may be nullptr
  // (resources unknown): then count the expensive case.
  float (*cpuCost)(const float* params, const PatchResources* res);
  bool implemented;          // false = not implemented yet (tools warn)
  size_t (*workFloats)(double sampleRate);
  void (*noteOn)(ModeVoiceState& st, const ModeContext& ctx);
  void (*control)(ModeVoiceState& st, const ModeContext& ctx);
  // Writes n samples to l (and r). Returns true if the output is stereo;
  // false means mono in `l` only (r is untouched).
  bool (*render)(ModeVoiceState& st, const PatchResources& res, float* l, float* r, int n);
  // Whether render() will usually be stereo for these parameters (the
  // voice-level slots then process two channels: their cost counts twice
  // in the voice limit).
  bool (*stereoOut)(const float* params, const PatchResources* res);
  // v0.90 (optional): fills `out` for the screen from a voice's state and
  // its modulated parameters. Audio thread; no allocation.
  void (*display)(const ModeVoiceState& st, const float* params, const PatchResources& res, ModeDisplay& out) = nullptr;
  // GRAND (all optional; nullptr = as every mode before it):
  // The note has died away and render() gives silence from here on: the voice is free for
  // another note even while the key is held and the amp envelope is up.
  bool (*finished)(const ModeVoiceState& st) = nullptr;
  // The same as render() with a third output for a part of the sound that all voices of the
  // channel share (the soundboard); written to `send`, not contained in l / r. A mode with
  // this output has its channel processed by the engine (Engine::processGrand).
  void (*renderSend)(ModeVoiceState& st, const PatchResources& res, float* l, float* r, float* send, int n) = nullptr;
  // How loud the note is now (mean square, falling slowly): the voice to give up is the quietest.
  float (*loudness)(const ModeVoiceState& st) = nullptr;
};

// Registry (modes/registry.cpp). Always returns a valid entry.
const ModeOps& modeOps(SynthMode m);

// Helpers for mode code ---------------------------------------------------
inline double modeNoteToInc(double semitones, double sampleRate) {
  return 440.0 * std::exp2((semitones - 69.0) / 12.0) / sampleRate;
}

}  // namespace og
