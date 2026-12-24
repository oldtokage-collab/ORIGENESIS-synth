// GLITCH (SPEC 10.3), following MORPHASE v1.0 (devdocs/reference/
// MORPHASE_REF_GLITCH.md): a tempo-synced decision grid; at each grid point
// an event may start with the GLITCH probability, either a buffer event
// (Stutter / Reverse / Gate on the output) or a Chaos event (chaos.h).
// One event at a time; grid points during an event are dropped.
//
// Differences from MORPHASE that come from the platform (SPEC 19 decision
// 14): the buffer events read a dedicated recording of the mix (MORPHASE
// reused its 600 ms delay line), 4 s long, so the length guard is 2 s
// instead of 550 ms; events start at the exact sample of the grid point
// (Chaos included: the voices pick it up at their next 32-sample control
// update instead of the next 23 ms block).
#pragma once

#include <atomic>
#include <cstdint>

#include "core/audio_ring.h"
#include "perform/chaos.h"
#include "perform/perform_types.h"

namespace og {

class Glitch {
 public:
  static constexpr int kXfade = 32;  // samples, every crossfade (linear)

  // Allocates the recording (call off the audio thread). v0.99.10: 16-bit
  // samples or float; room for the longest event (2.73 s at 48 kHz), of
  // which only the window the settings need is used (ringNeed()).
  void prepare(double sampleRate, bool samples16 = false);
  void reset();

  void setSettings(const GlitchSettings& s, int64_t now);
  const GlitchSettings& settings() const { return set_; }
  void setHeld(bool held) { held_ = held; }
  bool held() const { return held_; }
  // Tempo of the grid (the effective ARP tempo); the position inside the
  // current grid step is kept.
  void setTempo(double bpm, int64_t now);
  // MIDI Start: the grid restarts at `now`.
  void restartGrid(int64_t now);
  void setSeed(uint32_t seed) { rng_ = seed ? seed : 1u; }

  // Probability without modulation: held ? Hold% : (on ? Prob : 0), 0..1.
  float baseProbability() const;

  // Next grid point (absolute sample).
  int64_t nextTickTime() const;
  // Handle the grid point at `t` (== nextTickTime()). `sounding`: a voice is
  // active; `probability` 0..1 (base + GlitchProb modulation). Starts a
  // buffer event, or fills `chaosOut` with a Chaos event for `patch`.
  // Returns true if an event started.
  bool tick(int64_t t, bool sounding, float probability, const struct Patch& patch, ChaosState& chaosOut);

  // Buffer: record the dry signal and replace it in place while an event runs.
  void process(float* l, float* r, int n);

  bool bufferActive() const { return bufType_ != GlitchBuffer::Off; }
  // Event in progress at `t` (buffer or Chaos).
  bool busy(int64_t t, const ChaosState& chaos) const { return bufferActive() || (chaos.end > t && chaos.start >= 0); }
  uint32_t eventCount() const { return events_; }
  // v0.98.5: a TAPE STOP event just started: its length (samples), once.
  bool takeTapeEvent(int64_t& len) {
    if (tapeLen_ <= 0) return false;
    len = tapeLen_;
    tapeLen_ = 0;
    return true;
  }
  // v0.94 (the screen): the buffer event running and how far it is.
  GlitchBuffer bufferType() const { return bufType_; }
  float bufferProgress() const { return evLen_ > 0 ? static_cast<float>(evPos_) / static_cast<float>(evLen_) : 0.0f; }

  // v0.98.8.6: its buffers, f(pointer, bytes) (Engine::memoryRanges(): what locking the engine's data takes).
  // v0.99.10: the window in use only (the rest of the room is not touched).
  template <typename F>
  void eachBuffer(F&& f) const {
    ring_.eachRange(ring_.cover(), f);
  }

  // v0.99.10: the frames of recording the buffer events of `s` need at
  // `tempo` (0: none, no Stutter / Reverse possible).
  static int64_t ringNeed(const GlitchSettings& s, double tempo, double sampleRate);
  // The longest TAPE STOP event of `s` at `tempo` (0 if it makes none).
  static int64_t tapeEventFrames(const GlitchSettings& s, double tempo, double sampleRate);
  // What the settings and tempo in use on the audio thread need (the app
  // thread grows the window to it), and that tempo.
  int64_t audioNeed() const { return audioNeed_.load(std::memory_order_relaxed); }
  double tempoInUse() const { return tempoPub_.load(std::memory_order_relaxed); }
  AudioRing& ring() { return ring_; }
  const AudioRing& ring() const { return ring_; }

 private:
  double eventLength() const;  // D in samples (before the guard)
  static int segments(int amount);  // N
  void publishNeed();
  // A recorded sample; before the window's history begins, silence (as the
  // cleared recording was).
  float tapeAt(int c, int64_t i) const { return ring_.readAt(c, i, written_); }

  GlitchSettings set_;
  double sampleRate_ = 48000.0;
  double tempo_ = 120.0;
  double lastTick_ = 0.0;
  double nextTick_ = 0.0;
  bool held_ = false;
  uint32_t rng_ = 0x6C8E9CF5u;
  uint32_t events_ = 0;

  // Recording (v0.99.10: AudioRing, its window a power of two).
  AudioRing ring_;
  int64_t written_ = 0;
  std::atomic<int64_t> audioNeed_{0};
  std::atomic<double> tempoPub_{120.0};

  // Buffer event.
  GlitchBuffer bufType_ = GlitchBuffer::Off;
  int64_t evStart_ = 0;  // tape index of the first event sample
  int64_t evLen_ = 0;    // D
  int64_t frag_ = 0;     // F
  int64_t evPos_ = 0;    // samples done
  float gateGain_ = 1.0f;
  int64_t tapeLen_ = 0;  // v0.98.5: a TAPE STOP event to hand to the engine
};

}  // namespace og
