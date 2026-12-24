// The PERF tab (UI_SPEC 9; v0.94, the mockups Perf_ARP / Perf_STEP /
// Perf_GLITCH): the picture on the left, the values on the right, the
// ARP / STEP / GLITCH buttons at the bottom right (ESC goes up to them).
// - ARP: the notes as a roll (a cycle of the pattern over the held chord,
//   the note now white), the held notes and LATCH; the arpeggiator's values.
// - STEP: the 16 steps (on, the chord note and octave as height from the
//   centre line, velocity), the selected step framed in amber, the step
//   playing in white; the selected step's values and the pattern's (slot,
//   length, wrap). The pattern is saved to its slot file as it changes;
//   RAND and CLEAR act on a second press within 2 s (SPEC 19 #78).
// - GLITCH: the output scrolling with the events on it, the Chaos pool of
//   each channel (the values moving now lit); GLITCH's values.
// - KEY (v0.98.4): the keys as the scale lock plays them, the chords of the
//   scale (or the shape); scale lock and chord mode values.
// ARP / STEP / GLITCH are device settings (Synth: settings.json); KEY is the
// patch's (perf.key).
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>

#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "input/text_input.h"
#include "job.h"
#include "knob.h"
#include "play.h"
#include "synth.h"
#include "widgets.h"

namespace og::ui {

class PerfScreen {
 public:
  PerfScreen(Fonts& fonts, Synth* synth, PlayScreen* play);
  ~PerfScreen();

  void handle(const KeyAction& a, double ms);
  void softKey(int index, const KeyAction& a, double ms);
  SoftKeys softKeys() const;
  void draw(Canvas& c, double ms);
  bool update(double ms);  // true when the picture moved
  void leave() { knobOverlay_.clear(); }
  void setKnobOverlaySuppressed(bool suppressed) { knobSuppressed_ = suppressed; }
  // v0.98.4: MIDI notes, for KEY > LEARN (the keys come from PLAY's keys).
  void midiNote(int note, bool on);
  bool learning() const { return learning_; }
  void stopLearning() {  // v0.98.5
    learning_ = false;
    learnNotes_.clear();
  }

  enum class Focus : uint8_t { Pages, Rows };
  // STEP rows: the step itself (←→ chooses it, Enter switches it), its
  // values (including v0.99.28 TIE / PROB), the preset loader, and pattern settings.
  enum class StepRow : uint8_t { Step, On, Note, Oct, Vel, Gate, Tie, Prob, Preset, Slot, Length, Wrap, kCount };
  static constexpr int kArpRows = 12;  // v0.98.8.5: TEMPO (row 1)
  static constexpr int kGlitchRows = 10;
  static constexpr int kKeyRows = 12;  // v0.98.4: KEY (scale lock, chord mode)
  static constexpr int kTapeRows = 6;  // v0.98.5: TAPE (Tape Stop); v0.98.7: TILT
  static constexpr int kLoopRows = 11; // v0.98.9 .. v0.98.9.4: LOOP (phrase looper, click & count-in, TEMPO)
  static constexpr int kPages = 6;     // ARP STEP GLITCH KEY TAPE LOOP
  struct State {
    int page = 0;  // 0 ARP, 1 STEP, 2 GLITCH, 3 KEY, 4 TAPE, 5 LOOP
    Focus focus = Focus::Pages;
    int arpRow = 0, stepRow = 0, glitchRow = 0, keyRow = 0, tapeRow = 0, loopRow = 0;
    int step = 0;  // the selected step 0..15
    int stepPreset = 0;  // v0.99.28: selected built-in STEP preset (0..15)
  };
  const State& state() const { return st_; }
  bool textActive() const { return loopText_.active(); }
  bool micWanted(bool shownOnPerf) const;
  void setOutput(bool headphones) { headphones_ = headphones; }
  bool takeSavedLoop(std::string& rel);
  void waitJobs();
  // v0.98.7 (fn+R / fn+Y): the matrix destination of the value row selected now (None: none).
  og::ModDest selectedDest() const;
  const std::string& message() const { return message_; }

 private:
  void changeArp(int row, int dir, bool big);
  void changeStep(int row, int dir, bool big);
  void changeGlitch(int row, int dir, bool big);
  void changeKey(int row, int dir, bool big);
  void changeTape(int row, int dir, bool big);
  std::string tapeLabel(int row) const;
  std::string tapeValue(int row) const;
  void drawTape(Canvas& c);
  void changeLoop(int row, int dir, bool big);
  std::string loopLabel(int row) const;
  std::string loopValue(int row) const;
  bool loopRowDim(int row) const;
  bool loopExceedsLimit() const;
  double loopEffectiveBpm() const;
  void startLoopSave();
  void finishLoopSave(const std::string& stem);
  void drawLoop(Canvas& c);
  std::string keyLabel(int row) const;
  std::string keyValue(int row) const;
  bool keyRowDim(int row) const;
  std::string arpLabel(int row) const;
  std::string arpValue(int row) const;
  std::string tempoValue() const;  // v0.98.8.5: the TEMPO row
  void tapTempo(double ms);        // v0.98.8.5: ENTER on TEMPO
  std::array<double, 4> taps_{};
  int tapCount_ = 0;
  std::string stepLabel(int row) const;
  std::string stepValue(int row) const;
  std::string glitchLabel(int row) const;
  std::string glitchValue(int row) const;
  KnobSpec arpKnob(int row) const;
  KnobSpec stepKnob(int row) const;
  KnobSpec glitchKnob(int row) const;
  KnobSpec keyKnob(int row) const;
  KnobSpec tapeKnob(int row) const;
  KnobSpec loopKnob(int row) const;
  void triggerKnobOverlay(int page, int row, double ms);
  void toggleStep();
  bool confirm(int action, double ms, const char* text);  // RAND / CLEAR: true on the second press
  void drawArp(Canvas& c);
  void drawStep(Canvas& c);
  void drawGlitch(Canvas& c);
  void drawKey(Canvas& c);
  void drawPageChips(Canvas& c, const Rect& r);
  void drawTable(Canvas& c, const Rect& r, int count, int sel, const std::function<std::string(int)>& label,
                 const std::function<std::string(int)>& value, const theme::Accent& ac,
                 const std::function<bool(int)>& dim = nullptr, const std::function<bool(int)>& warn = nullptr,
                 const std::function<KnobSpec(int)>& knob = nullptr);
  theme::Accent accent() const;

  Fonts& fonts_;
  Synth* synth_;
  PlayScreen* play_;
  State st_;
  std::string message_;
  int pending_ = -1;          // RAND (0) / CLEAR (1) / LOOP CLEAR (2) / a preset (3) waiting for the second press
  static constexpr int kAskPreset = 3;
  double pendingUntil_ = 0.0;
  bool learning_ = false;     // v0.98.4: KEY > LEARN waits for a chord (MEMORY)
  std::array<bool, 128> midiHeld_{};
  std::vector<int> learnNotes_;  // the notes of the chord being learnt
  void learnStep();
  // GLITCH: the output, one column per frame, and the events on it.
  static constexpr int kCols = 96;
  std::array<float, kCols> wave_{};
  std::array<uint8_t, kCols> kind_{};
  std::array<uint32_t, kCols> event_{};
  int head_ = 0;
  uint64_t lastShown_ = 0;
  og::PerfView lastView_;  // read once a frame by update()
  // v0.98.9: LOOP (WAV export, smoothed meters).
  struct LoopSaveResult {
    bool notCopied = false;  // v0.98.9.1: the loop was not in PLAY / STOP when the worker copied it
    std::string rel;
    uint32_t serial = 0;
  };
  TextInput loopText_;
  std::shared_ptr<LoopSaveResult> loopSave_;  // v0.99.29 (S1): running (Synth::startSave())
  bool loopSaved_ = false;                    // its result came: draw again
  SaveOwner saveOwner_;
  std::string savedLoopRel_;
  float loopOutMeter_ = 0.0f, loopInMeter_ = 0.0f;
  bool headphones_ = false;
  KnobOverlay knobOverlay_;
  bool knobSuppressed_ = false;
};

}  // namespace og::ui
