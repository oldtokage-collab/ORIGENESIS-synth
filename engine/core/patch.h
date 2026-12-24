// Patch: everything that defines a sound (SPEC 5, 16). Fixed-size and
// trivially copyable so it can be prepared off the audio thread and handed
// over by pointer.
//
// Not in the patch (SPEC 16, decision log SPEC 19): pitch-bend range and
// portamento are performance settings (PerformSettings), set through events.
#pragma once

#include <array>
#include <string>
#include <cstdint>

#include "config.h"
#include "core/develop.h"
#include "core/lyrics.h"
#include "core/params.h"
#include "core/resources.h"
#include "core/types.h"
#include "fx/fx_params.h"
#include "mod/envelope.h"
#include "mod/lfo.h"
#include "mod/mod_types.h"
#include "perform/key_chord.h"
#include "proc/curve_shape.h"

namespace og {
struct PatchResources;
}

namespace og {

inline constexpr int kPatchNameMax = 32;
// v0.99.8: 128 (was 64): material in folders ("Samples/Maker/Pack/Drums/x.wav"), 127 bytes.
inline constexpr int kWaveSourceMax = 128;
// kNumSampleSlots: core/resources.h (v0.98.8.6: 48, shared with PatchResources).
inline constexpr int kNumTableSlots = 4;
inline constexpr int kNumSampleGroups = 4;
inline constexpr int kNumImageSlots = 4;
inline constexpr int kGroupNameMax = 24;  // v0.98.8.3

struct ProcSlotPatch {
  ProcType type = ProcType::Off;
  std::array<float, kMaxProcParams> params{};  // layout of procOps(type)
  // v0.99.7: the Image Filter's CURVE (SOURCE CURVE); any slot type keeps
  // one, only the Image Filter reads it. Written to patches only when it
  // differs from the initial flat line.
  SlotCurve curve;

  void setType(ProcType t);  // resets params (and the curve) to the type's defaults
};

// v0.99.7: the Image Filter's parameter numbers the engine and the screens
// need (proc/image_filter.cpp checks them).
inline constexpr int kImgFltPositionParam = 12;  // POSITION, SHIFT with SOURCE CURVE
inline constexpr int kImgFltSourceParam = 13;    // SOURCE: 0 image, 1 curve
inline constexpr int kImgFltDepthParam = 14;     // DEPTH (CURVE)
// True for an Image Filter slot whose SOURCE is CURVE.
inline bool isCurveSource(const ProcSlotPatch& s) {
  return s.type == ProcType::ImageFilter && s.params[static_cast<size_t>(kImgFltSourceParam)] >= 0.5f;
}

struct AmpPatch {
  EnvelopeDef env = envAdsr(5.0f, 300.0f, 0.7f, 300.0f);
  float velSens = 0.5f;  // 0..1
  float pan = 0.0f;      // -1..1
};

std::array<float, kMaxModeParams> defaultModeParams(SynthMode m);

struct ChannelPatch {
  bool enabled = false;
  SynthMode mode = SynthMode::VA;
  std::array<float, kMaxModeParams> params = defaultModeParams(SynthMode::VA);
  float level = 0.8f;     // 0..1 (linear gain)
  float pan = 0.0f;       // -1..1
  bool mute = false;
  int transpose = 0;      // semitones, -48..48
  float fine = 0.0f;      // cents, -100..100
  // v0.99.13: per-channel key / velocity split and fixed pitch (omitted from
  // JSON when equal to these defaults so old patches and cards stay compatible).
  uint8_t keyLow = 0;     // 0..127
  uint8_t keyHigh = 127;  // 0..127
  uint8_t keyFadeLo = 0;  // 0..24 semitones (inward; ignored when keyLow == 0)
  uint8_t keyFadeHi = 0;  // 0..24 semitones (inward; ignored when keyHigh == 127)
  uint8_t velLow = 1;     // 1..127
  uint8_t velHigh = 127;  // 1..127
  uint8_t velFadeLo = 0;  // 0..64 (inward; ignored when velLow == 1)
  uint8_t velFadeHi = 0;  // 0..64 (inward; ignored when velHigh == 127)
  bool keyTrack = true;   // false = fixed pitch at fixedNote
  uint8_t fixedNote = 60; // 0..127 (C4 = 60)
  std::array<ProcSlotPatch, config::kNumProcSlots> slots{};
  AmpPatch amp;

  void setMode(SynthMode m);  // resets params to the mode's defaults
  // Set a mode parameter by key; false if the key is unknown.
  bool setParam(const char* key, float value);
  float param(const char* key) const;  // 0 if unknown
  bool setSlotParam(int slot, const char* key, float value);
};

struct ModSlot {
  ModSource source = ModSource::None;
  ModDest dest = ModDest::None;
  float amount = 0.0f;               // -1..1
  ModSource via = ModSource::None;   // None = no extra scaling
  uint8_t sourceCc = 1;              // used when source == MidiCC
  uint8_t viaCc = 1;                 // used when via == MidiCC
};

struct VoicePatch {
  int voices = 8;                    // 1 = mono
  MonoMode monoMode = MonoMode::Legato;
};

// Shared wave table slot (SPEC 7.4): "builtin:<name>" in v0.2; files and
// images are resolved by the app layer from v0.3 on. Empty = unused.
struct WaveSlot {
  std::array<char, kWaveSourceMax> source{};
  bool set(const char* s);  // v0.99.8: false (left empty) when s is kWaveSourceMax bytes or longer
  bool empty() const { return source[0] == '\0'; }
};

// A sample zone (SPEC 6.6, 6.7): a file plus its key / velocity range.
// Sampler and Tape channels use the zones of one group; Granular uses one
// slot directly.
struct SampleSlot {
  std::array<char, kWaveSourceMax> source{};  // file (relative to the data folder) or "builtin:<name>"
  uint8_t root = 60;     // key at which the sample plays at its own pitch
  uint8_t lowKey = 0;
  uint8_t highKey = 127;
  uint8_t lowVel = 1;
  uint8_t highVel = 127;
  uint8_t group = 0;     // 0..3
  float fine = 0.0f;     // cents
  float gainDb = 0.0f;
  bool set(const char* s);  // v0.99.8: false (left empty) when s is kWaveSourceMax bytes or longer
  bool empty() const { return source[0] == '\0'; }
};

// A multi-frame wave table (SPEC 6.3): "builtin:<name>", a WAV of
// 2048-sample frames, or an image (each row = one frame).
struct TableSlot {
  std::array<char, kWaveSourceMax> source{};
  int rows = 64;          // images: rows taken at equal spacing (1..64)
  bool dcRemove = true;   // images: remove the brightness centre of each row
  TableNormalize normalize = TableNormalize::Row;
  bool set(const char* s);  // v0.99.8: false (left empty) when s is kWaveSourceMax bytes or longer
  bool empty() const { return source[0] == '\0'; }
};

// An image for Image Synth / Image Filter (SPEC 6.8, 6.9): a file
// (PNG / JPEG / BMP) relative to the data folder, with its develop settings
// (v0.76, SPEC 11.1). Wave tables, shared waves and Image Synth exports use
// the developed image through "image:N" sources.
struct ImageSlot {
  std::array<char, kWaveSourceMax> source{};
  DevelopSettings develop;
  bool set(const char* s);  // v0.99.8: false (left empty) when s is kWaveSourceMax bytes or longer
  bool empty() const { return source[0] == '\0'; }
};

struct Patch {
  int format = config::kPatchFormat;
  std::array<char, kPatchNameMax> name{};
  VoicePatch voice;
  MasterAdsr masterAdsr;
  std::array<ChannelPatch, config::kNumChannels> channels{};
  std::array<EnvelopeDef, config::kNumFreeEnvelopes> envelopes{};
  std::array<LfoPatch, config::kNumLfos> lfos{};
  std::array<ModSlot, config::kNumModSlots> matrix{};
  std::array<WaveSlot, config::kNumUserWaves> waves{};
  float gainDb = 0.0f;               // patch output gain, -60..12 dB
  uint32_t seed = 1;                 // per-patch random seed (also the Tape key variation)
  std::array<SampleSlot, kNumSampleSlots> samples{};  // v0.3
  std::array<TableSlot, kNumTableSlots> tables{};     // v0.3
  std::array<ImageSlot, kNumImageSlots> images{};     // v0.4
  FxPatch fx;                                         // v0.6 master FX (SPEC 9)
  Lyrics lyrics;                                      // v0.80 VOICE lyrics (SPEC 6.10)
  KeySettings key;                                    // v0.98.4 scale lock and chord mode (perf.key, SPEC 10.4)
  // v0.98.8.3 (SPEC 19 #127): the names of the sample groups (the tape
  // sets loaded into them). The screens only: the engine never reads them,
  // patch cards leave them out ("sample_groups" in the patch JSON).
  std::array<std::array<char, kGroupNameMax>, kNumSampleGroups> groupNames{};

  void setName(const char* s);
  void setGroupName(int group, const char* s);
  std::string groupName(int group) const;
};

// The default ("init") patch: channel A enabled (VA saw), ADSR amp envelope.
Patch makeInitPatch();

// Clamp every field into its valid range; invalid enum numbers fall back to
// their defaults.
void sanitize(Patch& p);

// v0.99.13: channel key / velocity split gain in [0, 1] (inward equal-power
// crossfade; domain edges 0 / 127 for key and 1 / 127 for velocity do not fade).
float channelKeyGain(const ChannelPatch& ch, int note);
float channelVelGain(const ChannelPatch& ch, int vel127);
float channelSplitGain(const ChannelPatch& ch, int note, float velocity);

// v0.99.24: copy one channel layer (ChannelPatch + matrix routes targeting src)
// to another channel, retargeting those routes to dst (after clearing existing
// routes targeting dst).
struct ChannelCopyResult {
  bool copied = false;
  int modCopied = 0;   // matrix rows copied and retargeted to dst
  int modSkipped = 0;  // matrix rows omitted because all 16 slots were full
};
ModDest remapModDestChannel(ModDest d, int dstChannel);
ChannelCopyResult copyChannel(Patch& p, int srcChannel, int dstChannel);

const char* synthModeName(SynthMode m);
bool synthModeFromName(const char* name, SynthMode& out);
const char* procTypeName(ProcType t);
bool procTypeFromName(const char* name, ProcType& out);

// Voice limit from the summed CPU costs (SPEC 5.5, SPEC 19 decision 10; see
// core/cpu_cost.h). All costs in ns per sample on the CardputerZero (v0.98.2).
struct VoiceEstimate {
  float idleNs = 0.0f;     // engine without voices
  float channelNs = 0.0f;  // channel-level slots (Image Filter), once per channel
  float voiceNs = 0.0f;    // one voice: baseline + envelopes + LFOs + all enabled channels
  float budgetNs = 0.0f;   // the budget per sample
  // v0.98.2: the start of one voice (ns, once, in the call of
  // cost::kOnsetFrames where it starts), all enabled channels' modes.
  float noteOnNs = 0.0f;
  int fitSteady = 0;       // voices that fit while they sound
  int fitOnset = 0;        // voices that fit when they all start in one call
  int fit = 0;             // voices that fit in the budget (the smaller; before the caps)
  int voices = 1;          // effective voice count: min(fit, patch voices, MAX_VOICES), >= 1
};
// `res`: the patch's loaded resources (mono samples cost less), nullptr =
// unknown (counted as stereo).
VoiceEstimate estimateVoices(const Patch& p, double sampleRate = config::kDefaultSampleRate,
                             const PatchResources* res = nullptr);

// Effective voice count of a patch (estimateVoices().voices).
// v0.96.4: true if an enabled channel listens to the microphone (VOCODER
// with SOURCE MIC, Granular with the live source): the platform opens the
// microphone only then.
bool usesLiveInput(const Patch& p);
// v0.99.17: true if a matrix row reads the MIC LEVEL source (as source or via,
// with a destination and an amount): the platform opens the microphone too.
bool usesMicLevel(const Patch& p);

int effectiveVoiceCount(const Patch& p, double sampleRate = config::kDefaultSampleRate,
                        const PatchResources* res = nullptr);

}  // namespace og
