// Shared rotary arc indicator and active big-knob overlay for value tables
// (V1_CHECKLIST A8, devdocs/ui_mockups/README_knob.md).
//
// - Each value row gets a small 270-degree arc meter (~6 px diameter at 1x) on
//   the left, lit according to the parameter's normalized value (from 7:30 for
//   unipolar / enum values, or from 12:00 left/right for bipolar values).
// - While a value is being edited, a larger knob overlay (~27 px arc diameter)
//   with its name and value appears at the bottom-right of the main graph and
//   auto-hides after kHoldMs of inactivity.
// - All colours come from ui/gfx/theme.h tokens (no hardcoded hex literals).
#pragma once

#include <string>

#include "core/params.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "gfx/theme.h"

namespace og::ui {

// Normalized knob representation for a single value row or the big overlay.
struct KnobSpec {
  bool shown = false;    // false for action rows without a value arc
  float norm = 0.0f;     // 0..1 across the 270-degree sweep (7:30 .. 4:30)
  bool bipolar = false;  // true: centre (0.5 = 12:00) to norm
  bool dim = false;      // inactive / unused parameter
};

// Builders for common parameter types.
KnobSpec knobLinear(float v, float lo, float hi, bool bipolar = false, bool dim = false);
KnobSpec knobLog(float v, float lo, float hi, bool dim = false);
KnobSpec knobChoice(int index, int count, bool dim = false);
KnobSpec knobBool(bool on, bool dim = false);
KnobSpec knobFromParam(const og::ParamDesc& d, float v, bool dim = false);

// Active big-knob overlay state owned by each edit screen.
struct KnobOverlay {
  static constexpr double kHoldMs = 1500.0;

  bool active = false;
  double untilMs = -1.0;
  std::string label;
  std::string value;
  KnobSpec spec;
  Color accentColor = 0;

  void trigger(const std::string& lbl, const std::string& val, const KnobSpec& sp, Color accent, double ms);
  void clear();
  bool visible(double ms) const;
  // Returns true on the frame the overlay expires (caller should redraw).
  bool update(double ms);
};

// Style options for a shared value-table row.
struct ValueRowStyle {
  bool selected = false;
  bool boxed = false;
  bool dim = false;
  bool alert = false;
  bool litValue = false;  // e.g. ON / YES highlighted in accent
  Color accentColor = 0;  // 0 -> theme::accent
  Color valueColor = 0;   // 0 -> automatic from style
  bool showKnob = true;   // false to draw without reserving left arc space
};

// Pixel width reserved on the left of a row when the mini arc is drawn.
inline constexpr int kMiniKnobLeftPad = 11;

// Draws a single 270-degree mini arc centred at (cx, cy).
void drawMiniKnob(Canvas& c, float cx, float cy, const KnobSpec& sp, const theme::Accent& ac, bool selected);

// Draws a shared value-table row: optional frame, mini arc meter on the left,
// label (safely clipped before the value), and bold right-aligned value.
void drawValueRow(Canvas& c, Fonts& f, const Rect& rr, const std::string& label, const std::string& value,
                  const KnobSpec& knob, const ValueRowStyle& st);

// Draws the big knob overlay anchored to the bottom-right inside `graphRect`.
void drawKnobOverlay(Canvas& c, Fonts& f, const Rect& graphRect, const KnobOverlay& ov, double ms);

}  // namespace og::ui
