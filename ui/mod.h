// The MOD tab (UI_SPEC 8; v0.92): the page column (ENV, LFO, MATRIX) and
// - ENV: the envelope list (the amp envelopes of A / B / C, the free ENV
//   1..16), the envelope with its points and the sounding note's position,
//   and the selected point's / the envelope's values; points added and
//   removed, curve, loop, templates, the master ADSR;
// - LFO: the four LFOs, one cycle of the wave with the position, the values;
// - MATRIX: the 16 slots, source -> destination with the amount as a bar
//   (the direction and colour by its sign) and the via source; destinations
//   named after what they drive in the channel's mode (e.g. `A VOWEL`).
//
// Values change while the sound plays (Synth::setEnvField / setLfoField /
// setMatrixSlot). Works without an engine on a local patch (tests, tools).
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>

#include "core/mod_edit.h"
#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "knob.h"
#include "synth.h"
#include "widgets.h"

namespace og::ui {

// The screen's names of the matrix ends (UI_SPEC 8.3).
std::string modSourceLabel(og::ModSource s, uint8_t cc);
std::string modDestLabel(const og::Patch& p, og::ModDest d);
// False for optional extended mode targets (mode9+) unused by the channel's current mode.
bool modDestVisible(const og::Patch& p, og::ModDest d);
// Visible matrix destinations in display order (active mode9 right after mode8).
std::vector<og::ModDest> modDestOrder(const og::Patch& p);
// False for sources this machine does not have or that are switched off (shown
// in text3, value 0; UI_SPEC 13). `cameraAvailable`: camera present and SET >
// CAMERA AUTO (v0.98.10.2).
bool modSourceAvailable(og::ModSource s, bool cameraAvailable = false);

class ModScreen {
 public:
  ModScreen(Fonts& fonts, Synth* synth);

  void handle(const KeyAction& a);
  void softKey(int index, const KeyAction& a);
  SoftKeys softKeys() const;
  void draw(Canvas& c, double ms = -1.0);
  // Every UI frame while the tab is shown: true if the sounding voice moved.
  bool update(double ms = -1.0);
  void leave() { knobOverlay_.clear(); }
  void setKnobOverlaySuppressed(bool suppressed) { knobSuppressed_ = suppressed; }

  enum class Focus : uint8_t { Pages, List, Graph, Rows };
  // The ENV page's rows (v0.93, Env_Edit): the title (which envelope), the
  // POINT panel (the selected point, then the envelope's sustain / loop /
  // unit), the MASTER ADSR bars.
  enum class EnvRow : uint8_t {
    Title,
    Time, Level, Curve, Group, Slope, VelTime, VelLevel,  // the selected point
    Sustain, Loop, LoopStart, LoopEnd, Unit,             // the envelope
    AdsrA, AdsrD, AdsrS, AdsrR,                          // the master ADSR (the patch)
    kCount
  };
  static constexpr int kEnvRows = static_cast<int>(EnvRow::kCount);
  static constexpr int kEnvCount = og::kEnvIdCount;  // list: AMP A, B, C, ENV 1..16

  struct State {
    int page = 0;  // 0 ENV, 1 LFO, 2 MATRIX
    Focus focus = Focus::Pages;
    int envIndex = 0;  // in the list (0..2 amp A..C, 3.. ENV 1..16)
    int envTop = 0;
    int point = 0;
    int envRow = 0, envRowTop = 0;
    int templ = -1;    // the template last applied (shown on its row)
    int lfo = 0;
    int lfoRow = 0, lfoRowTop = 0;
    int slot = 0, slotTop = 0;
    int column = 0;    // MATRIX: 0 source, 1 destination, 2 amount, 3 via
  };
  const State& state() const { return st_; }
  // v0.98.7 (fn+R / fn+Y): the matrix destination of the value row selected now (None: none).
  og::ModDest selectedDest() const;
  const og::Patch& patch() const;
  const std::string& message() const { return message_; }
  // Envelope id of list entry i (core/mod_edit.h: 0..15 free, 16.. amp).
  // v0.93: open an envelope (FM OP ENV, AMP ENV on the CH screens).
  void openEnvelope(int envId);
  // v0.98.10.2: camera present and SET > CAMERA AUTO (MATRIX shows CAM sources active).
  void setCameraAvailable(bool on) {
    if (on != cameraAvailable_) {
      cameraAvailable_ = on;
      lastShown_ = 0;
    }
  }
  static int envId(int listIndex) { return listIndex < 3 ? og::kAmpEnvId + listIndex : listIndex - 3; }

 private:
  const og::EnvelopeDef& env() const { return *og::envelopeById(patch(), envId(st_.envIndex)); }
  bool envUsed(int listIndex) const;
  bool lfoUsed(int lfo) const;
  void setEnvelope(const og::EnvelopeDef& e);
  void setEnvField(og::EnvField f, float v);
  void setLfo(og::LfoField f, float v);
  void setSlot(int slot, const og::ModSlot& m);
  void changeEnvRow(int dir, bool big);
  void resetEnvRow();
  void changeLfoRowAt(int field, int dir, bool big);
  void changeSlot(int dir, bool big);
  void addPoint();
  void deletePoint();
  std::string envRowLabel(EnvRow r) const;
  std::string envRowValue(EnvRow r) const;
  KnobSpec envRowKnob(EnvRow r) const;
  KnobSpec lfoRowKnob(int row) const;
  void handleEnv(const KeyAction& a, Arrow ar);
  void handleLfo(const KeyAction& a, Arrow ar);
  void handleMatrix(const KeyAction& a, Arrow ar);
  void drawPageChips(Canvas& c, const Rect& r);
  void applyTemplate(int dir);
  void drawEnvPage(Canvas& c);
  void drawLfoPage(Canvas& c);
  void drawMatrixPage(Canvas& c);
  void drawRows(Canvas& c, const Rect& r, int count, int sel, int top, bool focus,
                const std::function<std::string(int)>& label, const std::function<std::string(int)>& value,
                const std::function<bool(int)>& dim, const std::function<KnobSpec(int)>& knob);

  Fonts& fonts_;
  Synth* synth_;
  og::Patch local_;  // without an engine
  State st_;
  std::string message_;
  uint64_t lastShown_ = 0;
  bool cameraAvailable_ = false;  // v0.98.10.2
  KnobOverlay knobOverlay_;
  double nowMs_ = 0.0;
  bool knobSuppressed_ = false;
};

}  // namespace og::ui
