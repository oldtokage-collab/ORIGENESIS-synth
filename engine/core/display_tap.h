// What the screen shows of the sound (UI_SPEC 6, 16.1; v0.88): the engine
// writes, the UI reads, without locks.
//
// - Capture: a one-slot mailbox (MORPHASE's output scope). The UI asks for a
//   capture of N frames; the audio thread fills it once (the final output
//   L / R and each channel's mono mix before the master FX) and marks it
//   full; nothing more is captured until the UI has taken it. A screen that
//   does not draw the sound costs nothing. "Trigger" captures start at a
//   rising zero crossing of the mix when one comes within N frames (a still
//   waveform for the scope); otherwise at once.
// - Levels: the peak of each channel (before the master FX) and of the
//   output since the UI last read them.
// - State: the STEP position and the notes held by the keys, the sustain /
//   HOLD / LATCH, or the ARP chord, as of the last block.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

#include "config.h"
#include "modes/mode.h"

namespace og {

// v0.91: what the AMP and SLOT pages show of a channel (UI_SPEC 7.5 / 7.6):
// its newest sounding voice's amp envelope and live (modulated) slot
// parameters, and how far the channel-level slots (Image Filter) have read.
struct ChannelView {
  float note = 60.0f;          // the voice's channel pitch (keytrack)
  int envSegment = -1;         // the point the amp envelope moves to, -1: none
  float envFraction = 0.0f;    // 0..1 through that segment
  float envLevel = 0.0f;       // the envelope's value
  bool envSustain = false;     // held at the sustain point
  std::array<std::array<float, kMaxProcParams>, config::kNumProcSlots> slot{};
  std::array<float, config::kNumProcSlots> slotPos{-1.0f, -1.0f};
};

// v0.92: what the MOD pages show (UI_SPEC 8): the newest sounding voice's
// free envelopes and modulation sources, and the LFO phases (Mono LFOs run
// without a voice).
struct ModView {
  bool voice = false;  // a voice sounds: the envelopes and sources below are its
  std::array<int8_t, config::kNumFreeEnvelopes> envSegment{};  // -1: not running
  std::array<float, config::kNumFreeEnvelopes> envFraction{};
  std::array<float, config::kNumFreeEnvelopes> envValue{};
  std::array<bool, config::kNumFreeEnvelopes> envSustain{};
  std::array<float, config::kNumLfos> lfoPhase{};  // cycles 0..1, -1: not running
  std::array<float, config::kNumLfos> lfoValue{};
  std::array<float, config::kNumModSlots> slotSource{};  // each matrix slot's source value
};

// v0.94: what the PERF and FX pages show (UI_SPEC 9, 10): the notes the
// ARP played, the GLITCH event running and the parameters Chaos is moving,
// the limiter's gain and the output peaks (the peaks and the gain since the
// UI last read them).
struct PerfView {
  static constexpr int kArpNotes = 32;
  uint32_t arpCount = 0;                   // notes played; the newest is at (arpCount - 1) % kArpNotes
  std::array<uint8_t, kArpNotes> arpNote{};
  uint32_t glitchCount = 0;                // GLITCH events so far
  int glitchKind = 0;                      // running: 0 none, 1 stutter, 2 reverse, 3 gate, 4 chaos, 5 tape stop (v0.98.5)
  float glitchProgress = 0.0f;             // 0..1 through it
  int chaosCount = 0;                      // Chaos overrides in effect
  std::array<int8_t, 4> chaosChannel{}, chaosSlot{};
  std::array<int16_t, 4> chaosParam{};
  float limiterGain = 1.0f;                // lowest gain (1 = no reduction)
  float peakL = 0.0f, peakR = 0.0f;
};

class DisplayTap {
 public:
  static constexpr int kMaxCapture = 4096;  // frames
  static constexpr int kChannels = config::kNumChannels;

  void prepare();  // allocates (app thread, before audio starts)

  // UI ---------------------------------------------------------------------
  // Asks for a capture (ignored while one is pending or not yet taken).
  void request(int frames, bool trigger);
  // True and the buffers when a capture is complete; the UI then calls
  // release() when it has copied what it needs.
  bool ready() const { return full_.load(std::memory_order_acquire); }
  int frames() const { return capFrames_; }
  const float* left() const { return left_.data(); }
  const float* right() const { return right_.data(); }
  const float* channel(int c) const { return chan_[static_cast<size_t>(c)].data(); }
  void release() { full_.store(false, std::memory_order_release); }
  // v0.98.3.1: the newest final output, mono ((L + R) / 2), kept in a ring
  // while the UI meters (PLAY's spectrogram analyses a longer window than a
  // capture, column after column without gaps). historyEnd(): frames written
  // so far. history(): copies the newest `n` (<= kHistoryMax) frames that
  // end at `end` (a historyEnd() value); false if the ring has already moved
  // past them (try again).
  static constexpr int kHistory = 16384;
  static constexpr int kHistoryMax = kHistory / 2;
  uint64_t historyEnd() const { return histEnd_.load(std::memory_order_acquire); }
  bool history(float* out, int n, uint64_t end) const;
  // Peaks since the last call (and resets them). The audio thread measures
  // the peaks only while the UI reads them (within the last half second).
  float takeChannelPeak(int c) {
    uiReads_.fetch_add(1, std::memory_order_relaxed);
    return chanPeak_[static_cast<size_t>(c)].exchange(0.0f, std::memory_order_relaxed);
  }
  float takeOutputPeak() {
    uiReads_.fetch_add(1, std::memory_order_relaxed);
    return outPeak_.exchange(0.0f, std::memory_order_relaxed);
  }
  float peekOutputPeak() const { return outPeak_.load(std::memory_order_relaxed); }
  int stepPosition() const { return step_.load(std::memory_order_relaxed); }
  // v0.98.8.5: the tempo of the MIDI clock while CLK SYNC follows it, else 0
  // (PERF > ARP's TEMPO row shows it, dim).
  double clockTempo() const { return clockTempo_.load(std::memory_order_relaxed); }
  void setClockTempo(double bpm) { clockTempo_.store(bpm, std::memory_order_relaxed); }
  // v0.90: the newest sounding voice of channel `c` as its mode shows it
  // (ModeOps::display); false when none sounds. Measured while the UI reads
  // (touch() keeps the measuring on for screens without meters).
  bool modeDisplay(int c, ModeDisplay& out) const;
  // v0.91: the same for the AMP / SLOT pages; false when no voice sounds.
  bool channelView(int c, ChannelView& out) const;
  // v0.92: the MOD pages; false until the engine has published it.
  bool modView(ModView& out) const;
  // v0.94: the PERF / FX pages; takes the peaks and the limiter gain.
  void perfView(PerfView& out);
  void touch() { uiReads_.fetch_add(1, std::memory_order_relaxed); }
  bool noteSounding(int note) const {
    return (notes_[static_cast<size_t>((note & 127) >> 5)].load(std::memory_order_relaxed) >> (note & 31)) & 1u;
  }

  // Audio thread -------------------------------------------------------------
  // Per sub-block: beginBlock(), the channel mono mixes (pre master FX) of its
  // segments, then writeOutput() with the final output of the whole sub-block.
  // Start of a sub-block of `frames`: a requested capture starts here; the
  // peaks are measured while the UI reads them.
  void beginBlock(int frames);
  bool capturing() const { return active_; }
  bool metering() const { return metering_; }
  void channelPeak(int c, float peak);
  // `n` frames at `offset` in the sub-block.
  void writeChannel(int c, const float* mono, int offset, int n);
  void writeOutput(const float* l, const float* r, int n);
  void setState(int step, const std::array<uint32_t, 4>& notes);
  void setModeDisplay(int c, const ModeDisplay* d);  // nullptr: nothing sounds
  void setChannelView(int c, const ChannelView* v);  // nullptr: nothing sounds
  void setModView(const ModView& v);
  // v0.94 (audio thread, only while metering()).
  void pushArpNote(int note);
  void setGlitchState(uint32_t count, int kind, float progress, int chaosCount, const int8_t* ch, const int8_t* slot,
                      const int16_t* param);
  void limiterGain(float g);

  // v0.98.8.6: its buffers, f(pointer, bytes) (Engine::memoryRanges(): what locking the engine's data takes).
  template <typename F>
  void eachBuffer(F&& f) const {
    if (left_.capacity()) f(static_cast<const void*>(left_.data()), left_.capacity() * sizeof(float));
    if (right_.capacity()) f(static_cast<const void*>(right_.data()), right_.capacity() * sizeof(float));
    if (hist_.capacity()) f(static_cast<const void*>(hist_.data()), hist_.capacity() * sizeof(float));
    for (const auto& v : chan_)
      if (v.capacity()) f(static_cast<const void*>(v.data()), v.capacity() * sizeof(float));
    for (const auto& v : chanTmp_)
      if (v.capacity()) f(static_cast<const void*>(v.data()), v.capacity() * sizeof(float));
  }

 private:
  static void maxInto(std::atomic<float>& a, float v);

  std::vector<float> left_, right_;
  std::vector<float> hist_;                // v0.98.3.1: kHistory frames, mono
  std::atomic<uint64_t> histEnd_{0};
  std::array<std::vector<float>, kChannels> chan_;
  std::array<std::vector<float>, kChannels> chanTmp_;  // channel frames waiting for writeOutput()
  int chanTmpN_ = 0;
  std::atomic<int> want_{0};       // frames asked for (0 = no request); sign bit unused
  std::atomic<bool> wantTrigger_{false};
  std::atomic<bool> full_{false};
  // Audio-thread state of the capture in progress.
  bool active_ = false;
  bool armed_ = false;     // waiting for the trigger
  int waited_ = 0;         // frames waited for the trigger
  int pos_ = 0;
  int capFrames_ = 0;
  float prev_ = 0.0f;      // last mix sample (zero-crossing search)
  std::atomic<uint32_t> uiReads_{0};
  uint32_t seenReads_ = 0;
  int idleFrames_ = 1 << 30;  // frames since the UI last read a peak
  bool metering_ = false;

  std::array<std::atomic<float>, kChannels> chanPeak_{};
  std::atomic<float> outPeak_{0.0f};
  std::atomic<int> step_{-1};
  std::atomic<double> clockTempo_{0.0};  // v0.98.8.5
  std::array<std::atomic<uint32_t>, 4> notes_{};
  struct ChannelShown {
    std::atomic<bool> valid{false};
    std::atomic<float> pos{-1.0f}, value{0.0f}, value2{0.0f};
    std::atomic<int> grains{0};
    std::array<std::atomic<float>, ModeDisplay::kMaxGrains> grainPos{}, grainLen{};
    std::atomic<int> heads{0};  // v0.93
    std::array<std::atomic<float>, ModeDisplay::kMaxHeads> headPos{};
    std::array<std::atomic<int>, ModeDisplay::kMaxHeads> headNote{};
    std::array<std::atomic<float>, ModeDisplay::kMaxHeads> headLevel{}, headAge{}, headVel{};  // GRAND
    std::array<std::atomic<bool>, ModeDisplay::kMaxHeads> headHeld{};
    // v0.96.4 VOCODER
    std::atomic<int> bands{0};
    std::array<std::atomic<float>, ModeDisplay::kMaxBands> bandIn{}, bandOut{};
    std::atomic<bool> gateOpen{false}, frozen{false};
    // v0.91 (ChannelView)
    std::atomic<bool> viewValid{false}, envSustain{false};
    std::atomic<float> note{60.0f}, envFraction{0.0f}, envLevel{0.0f};
    std::atomic<int> envSegment{-1};
    std::array<std::array<std::atomic<float>, kMaxProcParams>, config::kNumProcSlots> slot{};
    std::array<std::atomic<float>, config::kNumProcSlots> slotPos{};
  };
  std::array<ChannelShown, kChannels> shown_{};
  struct ModShown {
    std::atomic<bool> valid{false}, voice{false};
    std::array<std::atomic<int>, config::kNumFreeEnvelopes> envSegment{};
    std::array<std::atomic<float>, config::kNumFreeEnvelopes> envFraction{}, envValue{};
    std::array<std::atomic<bool>, config::kNumFreeEnvelopes> envSustain{};
    std::array<std::atomic<float>, config::kNumLfos> lfoPhase{}, lfoValue{};
    std::array<std::atomic<float>, config::kNumModSlots> slotSource{};
  };
  ModShown mod_{};
  struct PerfShown {
    std::atomic<uint32_t> arpCount{0}, glitchCount{0};
    std::array<std::atomic<int>, PerfView::kArpNotes> arpNote{};
    std::atomic<int> glitchKind{0}, chaosCount{0};
    std::atomic<float> glitchProgress{0.0f}, limiterGain{1.0f}, peakL{0.0f}, peakR{0.0f};
    std::array<std::atomic<int>, 4> chaosChannel{}, chaosSlot{}, chaosParam{};
  };
  PerfShown perf_{};
};

}  // namespace og
