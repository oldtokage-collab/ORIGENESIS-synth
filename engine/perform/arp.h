// Arpeggiator with STEP patterns and ARP glitch (SPEC 10.2), following
// MORPHASE v1.0 (devdocs/reference/MORPHASE_REF_ARP.md).
//
// The arpeggiator runs inside the engine on the audio thread, on the sample
// clock: every action (step, gate end, ratchet hit) has an exact sample time,
// so the output does not depend on the block size. The engine asks for
// nextEventTime(), splits its rendering there and calls advanceTo().
// Step times are kept as fractional samples and added from the scheduled
// time (no rounding drift; MORPHASE rounded to whole milliseconds).
//
// No allocation, locks or I/O: all state is fixed-size.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "perform/perform_types.h"

namespace og {

// Receives the notes the arpeggiator plays.
class ArpSink {
 public:
  virtual ~ArpSink() = default;
  virtual void arpNoteOn(int note, float velocity) = 0;
  virtual void arpNoteOff(int note) = 0;
};

class Arp {
 public:
  static constexpr int64_t kNever = INT64_MAX;
  static constexpr int kMaxGateNotes = 24;

  void prepare(double sampleRate);
  void setSink(ArpSink* sink) { sink_ = sink; }

  // Settings. Changing `on` resets the arpeggiator (gate notes stop; held,
  // latched and hold state are cleared): the engine also stops every voice.
  // Latch on: the held keys become the latched chord; latch off: the latched
  // chord is dropped.
  void setSettings(const ArpSettings& s, int64_t now);
  const ArpSettings& settings() const { return set_; }
  void setPattern(const StepPattern& p);  // steps, length, wrap (position kept)
  const StepPattern& pattern() const { return pat_; }
  void setTempo(double bpm) { tempo_ = bpm > 1.0 ? bpm : 120.0; }
  // Keyboard octave / transpose added to the output (OctTrn = Output).
  void setOutputTranspose(int semitones) { outTranspose_ = semitones; }
  // ARP glitch: type, amount 0..100 and the current probability 0..1.
  void setGlitch(ArpGlitch type, int amount, float probability);
  void setSeed(uint32_t seed) { rng_ = seed ? seed : 1u; }

  // Keys (after the keyboard transpose when OctTrn = Input).
  void keyOn(int note, float velocity, int64_t now);
  void keyOff(int note, int64_t now);
  // Sustain pedal OR note hold: released keys stay in the chord.
  void setHold(bool on, int64_t now);
  // Stop the gate notes, clear held / latched keys and the hold state.
  void panic(int64_t now);
  // MIDI Start / Continue: back to the first step, played at once.
  void restart(int64_t now);

  // Time.
  int64_t nextEventTime() const;
  void advanceTo(int64_t t);

  bool running() const { return running_; }
  int chordSize() const { return chordN_; }
  int chordNote(int i) const { return chord_[static_cast<size_t>(i)]; }
  int position() const { return pos_; }

 private:
  struct Key {
    uint8_t note;
    float vel;
    bool marked;  // released while hold was on
  };
  struct GateNote {
    int note;
    double off;
  };

  void clearAll(int64_t now);
  void rebuild(int64_t now);
  void doStep(double t);
  void play(int note, float vel, double start, double gateLen);
  void stopNote(int index);
  int cycleLength() const;
  int reverseLength() const;

  ArpSettings set_;
  StepPattern pat_;
  ArpSink* sink_ = nullptr;
  double sampleRate_ = 48000.0;
  double tempo_ = 120.0;
  int outTranspose_ = 0;
  ArpGlitch glitchType_ = ArpGlitch::Off;
  int glitchAmount_ = 50;
  float glitchProb_ = 0.0f;
  uint32_t rng_ = 0x9E3779B9u;

  std::array<Key, kArpMaxChord> held_{};
  int heldN_ = 0;
  std::array<Key, kArpMaxChord> latched_{};
  int latchedN_ = 0;
  bool hold_ = false;
  bool allReleased_ = true;  // LatchMode::Chord: next key starts a new chord

  std::array<int, kArpMaxChord> chord_{};
  std::array<float, kArpMaxChord> chordVel_{};
  int chordN_ = 0;

  bool running_ = false;
  int pos_ = 0;
  uint32_t stepCount_ = 0;   // steps since the start (swing parity)
  double nextStep_ = 0.0;
  int reverseLeft_ = 0;

  // Ratchet: remaining hits of the current step.
  int ratchetNext_ = 0, ratchetCount_ = 0;
  double ratchetStart_ = 0.0, ratchetSub_ = 0.0, ratchetGate_ = 0.0;
  int ratchetNote_ = 0;
  float ratchetVel_ = 0.0f;

  std::array<GateNote, kMaxGateNotes> gates_{};
  int gateN_ = 0;
  int tiedNote_ = -1;  // v0.99.28: STEP note tied into the next step (-1 = none)
};

}  // namespace og
