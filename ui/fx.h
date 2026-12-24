// The FX tab (UI_SPEC 10; v0.94, the mockups FX_Pads / FX_Delay /
// FX_Limiter).
// - The pads: the 8 units (4 x 2) with a small picture, the F key and the
//   main value; bypassed dim with BYPASS, MIX 0 dim with MIX 0 (v0.94.1). Soft keys
//   BYPASS, EDIT, DRY (while held every unit but the limiter is bypassed;
//   released, the bypass states come back). Enter opens the unit.
// - A unit: the pad's picture large on the left, its values on the right
//   (STATE = bypass). Delay: the echoes (L up / R down when ping-pong) and the
//   time since the last note as a white line; TIME is a note value with SYNC.
// - The limiter: fixed (SPEC 19 #78; its values dim), the gain reduction of
//   the last 4 s, the output L / R meters with the ceiling; RESET clears the
//   peak held.
// ESC goes back from a unit to the pads.
#pragma once

#include <array>
#include <cstdint>
#include <string>

#include "core/display_tap.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "knob.h"
#include "synth.h"
#include "widgets.h"

namespace og::ui {

// The unit's name as its page shows it ("MULTICOMB"), 0 .. 7.
const char* fxUnitName(int unit);

class FxScreen {
 public:
  FxScreen(Fonts& fonts, Synth* synth);

  void handle(const KeyAction& a, double ms);
  void softKey(int index, const KeyAction& a, double ms);
  SoftKeys softKeys() const;
  void draw(Canvas& c, double ms);
  bool update(double ms);  // true when the picture moved
  void leave() { knobOverlay_.clear(); }
  void setKnobOverlaySuppressed(bool suppressed) { knobSuppressed_ = suppressed; }

  static constexpr int kLimiter = 7;  // the 8th pad
  struct State {
    int pad = 0;          // 0..7 (FxType, then the limiter)
    bool open = false;    // a unit's page
    std::array<int, 8> row{};  // the row of each unit's page
  };
  const State& state() const { return st_; }
  // v0.98.7 (fn+R / fn+Y): the matrix destination of the value row selected now (None: none).
  og::ModDest selectedDest() const;
  const std::string& message() const { return message_; }
  // The rows of a unit's page (Delay: TIME stands for time_ms / beats).
  int rowCount(int unit) const;

  // Delay with SYNC: the note values TIME steps through (in beats).
  static const char* beatsName(float beats);  // "1/8D"; nullptr when not one of them
  static float stepBeats(float beats, int dir);

 private:
  int rowParam(int unit, int row) const;  // the layout index; -1 = STATE
  std::string rowLabel(int unit, int row) const;
  std::string rowValue(int unit, int row) const;
  KnobSpec rowKnob(int unit, int row) const;
  void changeRow(int unit, int row, int dir, bool big);
  std::string mainValue(int unit) const;
  std::string delayTime() const;
  float param(int unit, const char* key) const;
  void toggleBypass(int unit);
  void drawPads(Canvas& c);
  void drawPicture(Canvas& c, int unit, const Rect& r, bool large, Color col, float alpha);
  void drawUnit(Canvas& c, double ms);
  void drawLimiter(Canvas& c, double ms);

  Fonts& fonts_;
  Synth* synth_;
  State st_;
  std::string message_;
  // The limiter's gain reduction (dB) and the output peaks, with their times.
  static constexpr int kHist = 256;
  std::array<float, kHist> grDb_{}, peak_{};
  std::array<double, kHist> grMs_{};
  int histHead_ = 0, histCount_ = 0;
  float peakL_ = 0.0f, peakR_ = 0.0f;  // the meters (falling)
  float grNow_ = 0.0f;
  float holdPeak_ = 0.0f;              // since RESET
  double now_ = 0.0;
  double lastNoteMs_ = -1e9;           // the white line on Delay
  std::array<uint32_t, 4> notesPrev_{};  // the notes sounding at the last update
  uint64_t lastShown_ = 0;
  KnobOverlay knobOverlay_;
  bool knobSuppressed_ = false;
};

}  // namespace og::ui
