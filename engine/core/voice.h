// One voice: three channels (mode -> 2 processing slots -> amp), free
// envelopes, poly LFOs and the per-voice modulation matrix (SPEC 5, 7).
#pragma once

#include <array>
#include <cstdint>

#include "config.h"
#include "core/dsp_util.h"
#include "core/prepared_patch.h"
#include "mod/envelope.h"
#include "mod/mod_matrix.h"
#include "modes/mode.h"
#include "perform/chaos.h"
#include "proc/proc.h"

namespace og {

// Global (Mono) LFO clock: phase(t) = phaseAtBase + rate * (t - baseTime).
// Computed analytically so every voice sees the same value at the same
// sample, whatever the block size.
struct LfoClock {
  double phaseAtBase = 0.0;
  int64_t baseTime = 0;
  double ratePerSample = 0.0;
  double phaseAt(int64_t t) const { return phaseAtBase + ratePerSample * static_cast<double>(t - baseTime); }
};

// Engine-wide values the voices read at their control updates.
struct EngineShared {
  double sampleRate = config::kDefaultSampleRate;
  double tempo = config::kDefaultTempo;
  float pitchBend = 0.0f;   // -1..1
  float bendRange = 2.0f;   // semitones (performance setting)
  float modWheel = 0.0f;    // 0..1
  float aftertouch = 0.0f;  // 0..1
  float sustain = 0.0f;     // 0 / 1: the sustain pedal or HOLD down (v0.99.18, the SUSTAIN source)
  std::array<float, 128> cc{};
  std::array<float, kExternalSourceCount> external{};
  std::array<LfoClock, config::kNumLfos> lfo{};
  int64_t blockStart = 0;   // absolute sample index of the current sub-block
  int64_t now = 0;          // absolute sample index of the event being handled
  int heldKeys = 0;         // keys held (or sustained) over all voices
  LiveInput live;           // microphone ring buffer (SPEC 6.5)
  ModeShared* modeShared = nullptr;  // engine-wide mode counters (audio thread)
  const ChaosState* chaos = nullptr; // GLITCH Chaos overrides (v0.5)
  const PatchResources* activeRes = nullptr;  // audio-thread resources (with live wave swaps)
};

// Stereo bus per channel; the voice adds into these.
struct ChannelBuses {
  std::array<float*, config::kNumChannels> l{};
  std::array<float*, config::kNumChannels> r{};
  // v0.96.4: a channel another channel's VOCODER listens to also adds its
  // voices here, mono, after the amp envelope and before LEVEL / PAN / MUTE
  // (nullptr = nobody listens).
  std::array<float*, config::kNumChannels> tap{};
  // v0.99.14: per-sample active voice weight sum for normalizing polyphonic
  // modulator taps (gt^2 when keyTrack is on, gt when fixed-pitch).
  std::array<float*, config::kNumChannels> tapW{};
  // A GRAND channel's third path: what its voices send into the soundboard, mono, after the amp
  // envelope (nullptr = no board; Engine::processGrand).
  std::array<float*, config::kNumChannels> board{};
};

// The syllable a note sings (VOICE lyrics, SPEC 6.10, v0.80).
struct VoiceSyllable {
  bool on = false;         // the patch has lyrics
  Syllable syllable{};
  uint32_t serial = 0;     // changes with every advance of the lyrics cursor
  bool legato = false;     // another key was held at the note-on
};

struct NoteStart {
  int note = 60;
  float velocity = 1.0f;
  double glideFrom = -1.0;  // start pitch (semitones) for portamento, <0 = none
  float glideMs = 0.0f;     // portamento time
  uint32_t seed = 1;        // per-note random seed
  uint64_t age = 0;         // allocation order
  VoiceSyllable syllable;   // v0.80
};

// Scratch memory handed to a voice by the engine (allocated in prepare()).
struct VoiceWork {
  std::array<float*, config::kNumChannels> mode{};
  size_t modeSize = 0;
  std::array<std::array<float*, config::kNumProcSlots>, config::kNumChannels> slot{};
  size_t slotSize = 0;
};

class Voice {
 public:
  enum class State : uint8_t { Idle, Active, Stealing };

  void prepare(double sampleRate, const VoiceWork& work, int index = 0);
  int index() const { return index_; }

  // Start a note. `fromCurrent`: the voice keeps sounding and every envelope
  // restarts from its current value (mono retrigger).
  void start(const PreparedPatch& pp, const EngineShared& sh, const NoteStart& ns,
             bool fromCurrent);
  // Mono legato: move to a new note without retriggering envelopes.
  // v0.99.13: crosses channel split boundaries smoothly (starts newly entered
  // channels; channels leaving range fade out over one control period).
  void legatoTo(const PreparedPatch& pp, const EngineShared& sh, int note, double glideFrom, float glideMs,
                const VoiceSyllable* syllable = nullptr);
  // Fade out quickly, then start `ns` (voice stealing). From this call on,
  // note() / keyHeld() describe the pending note, and release() marks the
  // pending note as released.
  void steal(const NoteStart& ns);
  void release(const PreparedPatch& pp, const EngineShared& sh);
  void kill();
  // GRAND: give the voice up gently, in `periods` control periods, then idle. Until then it is
  // neither held nor sustained; the note is not damped, it only gets quieter.
  void fadeOut(int periods);
  bool dying() const { return dyingLen_ > 0; }
  // Absolute sample of the note start, and how loud the note is now (ModeOps::loudness of its
  // channels with their gains; a channel whose mode cannot tell counts as an even tone).
  int64_t startTime() const { return noteStart_; }
  float loudness(const PreparedPatch& pp) const;

  // Render n samples, adding into the channel buses at `offset` (relative to
  // EngineShared::blockStart).
  void render(const PreparedPatch& pp, const EngineShared& sh, const ChannelBuses& buses,
              int offset, int n);

  State state() const { return state_; }
  bool idle() const { return state_ == State::Idle; }
  // A note that waits for its voice to be free (steal()): note() and this are its own already.
  bool waiting() const { return state_ == State::Stealing; }
  float noteVelocity() const { return waiting() ? pending_.velocity : velocity_; }
  int note() const { return note_; }
  bool keyHeld() const { return keyHeld_; }
  bool releasing() const { return !keyHeld_ && !sustained_; }
  bool sustained() const { return sustained_; }
  void setSustained(bool s) { sustained_ = s; }
  void setKeyHeld(bool h) { keyHeld_ = h; }
  uint64_t age() const { return age_; }
  double currentPitch() const { return pitch_; }
  float ampValue(int channel) const { return ch_[channel].amp.value(); }
  // v0.90: for the screen (ModeOps::display).
  // v0.97.1.4: a channel fading out after a patch morph is not shown (its
  // state belongs to the old patch's mode).
  bool channelSounding(int channel) const {
    return ch_[static_cast<size_t>(channel)].on && !ch_[static_cast<size_t>(channel)].old;
  }
  // v0.97.1.4 (patch morph, SPEC 19 #101): channel `channel` of this voice
  // goes on with the old patch `old` (its mode and resources) and fades out
  // over `periods` control periods, then stops; the next note plays the new
  // patch. True if the channel was sounding.
  bool fadeChannel(int channel, const PreparedPatch* old, int periods);
  // A channel whose LEVEL and PAN the engine applied (GRAND) goes on by itself: by these factors.
  void scaleChannel(int channel, float l, float r);
  // The voice still uses patch `p` (it started with it, or a channel fades with it).
  bool uses(const PreparedPatch* p) const;
  const ModeVoiceState& modeState(int channel) const { return ch_[static_cast<size_t>(channel)].mode; }
  const float* liveParams(int channel) const { return ch_[static_cast<size_t>(channel)].live.data(); }
  // v0.92 (the MOD screen): the free envelopes, the Poly LFO phases, the
  // modulation sources of the last control update.
  const EnvelopeRunner& freeEnv(int i) const { return env_[static_cast<size_t>(i)]; }
  double polyLfoPhase(int i) const { return lfoPhase_[static_cast<size_t>(i)]; }
  const ModSourceValues& modSources() const { return src_; }
  // v0.91: the amp envelope and the live (modulated) slot parameters.
  const EnvelopeRunner& ampRunner(int channel) const { return ch_[static_cast<size_t>(channel)].amp; }
  const float* slotLive(int channel, int slot) const {
    return ch_[static_cast<size_t>(channel)].slotLive[static_cast<size_t>(slot)].data();
  }
  // v0.89: a parameter edited while the voice sounds (the copy the mode and
  // slots read; modulated parameters are rebuilt from the patch anyway).
  void setLiveParam(int channel, int slot, int index, float value) {
    if (slot < 0)
      ch_[static_cast<size_t>(channel)].live[static_cast<size_t>(index)] = value;
    else
      ch_[static_cast<size_t>(channel)].slotLive[static_cast<size_t>(slot)][static_cast<size_t>(index)] = value;
  }

 private:
  struct ChannelVoice {
    ModeVoiceState mode;
    std::array<ProcState, config::kNumProcSlots> slot;
    EnvelopeRunner amp;
    std::array<float, kMaxModeParams> live;  // modulated mode parameters
    std::array<std::array<float, kMaxProcParams>, config::kNumProcSlots> slotLive;
    bool on = false;
    // v0.97.1.4: fading out with the old patch after a morph (nullptr: no).
    const PreparedPatch* old = nullptr;
    int fadeLeft = 0;
    // GLITCH Chaos overrides applied at the last control update (restored
    // to the patch value at the next one).
    std::array<int16_t, ChaosState::kMax> chaosParam{};
    std::array<int8_t, ChaosState::kMax> chaosSlot{};
    int chaosN = 0;
    float gL = 0.0f, gR = 0.0f;    // current gains
    float dgL = 0.0f, dgR = 0.0f;  // per-sample increments
    // v0.96.4: the gain without LEVEL / PAN / MUTE (the VOCODER modulator tap).
    float gT = 0.0f, dgT = 0.0f, gTEnd = 0.0f;
    bool atOnce = false;  // GRAND: the gains of the first period from its first sample (the strike begins at 0)
  };

  void control(const PreparedPatch& pp, const EngineShared& sh, int64_t now);
  void startChannel(const PreparedPatch& pp, const EngineShared& sh, int c, bool keep, int64_t now);
  void startNow(const PreparedPatch& pp, const EngineShared& sh, const NoteStart& ns,
                bool fromCurrent, int64_t now);
  EnvelopeRunner::Context envContext(const PreparedPatch& pp, const EngineShared& sh) const;

  State state_ = State::Idle;
  int index_ = 0;
  double sampleRate_ = config::kDefaultSampleRate;
  int note_ = 60;
  float velocity_ = 1.0f;
  float random_ = 0.0f;
  uint32_t seed_ = 1;
  bool keyHeld_ = false;
  bool sustained_ = false;
  uint64_t age_ = 0;
  int ctrlLeft_ = 0;
  bool finishing_ = false;  // all amp envelopes finished at the last update
  int64_t noteStart_ = 0;   // absolute sample of the note start (LFO fade-in)
  const PreparedPatch* startedWith_ = nullptr;  // v0.97.1.4: its mode states may point into its resources
  VoiceSyllable syllable_;  // v0.80: the syllable being sung

  // Pitch / portamento (semitones).
  double pitch_ = 60.0;
  double pitchTarget_ = 60.0;
  double glidePerSample_ = 0.0;

  // Voice stealing.
  NoteStart pending_;
  bool pendingReleased_ = false;
  float stealGain_ = 1.0f;     // gain at the start of the current period
  float stealTarget_ = 1.0f;   // gain at the end of the current period
  float stealStep_ = 0.0f;     // drop per control period
  int dyingLen_ = 0, dyingLeft_ = 0;  // fadeOut(), in control periods

  std::array<ChannelVoice, config::kNumChannels> ch_{};
  std::array<EnvelopeRunner, config::kNumFreeEnvelopes> env_{};
  std::array<float, config::kNumFreeEnvelopes> envValue_{};
  std::array<double, config::kNumLfos> lfoPhase_{};  // poly LFOs
  ModSourceValues src_;
  ModDestValues mod_;
  alignas(16) std::array<float, config::kControlInterval> bufL_{};
  alignas(16) std::array<float, config::kControlInterval> bufR_{};
  alignas(16) std::array<float, config::kControlInterval> bufS_{};  // GRAND: to the board
};

}  // namespace og
