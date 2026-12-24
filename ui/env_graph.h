// An envelope drawn on the screen (v0.92): the AMP page (UI_SPEC 7.6) and
// the MOD ENV page (UI_SPEC 8.1). Time across at full velocity with the
// master ADSR, the sustain point dashed, the loop shaded, the points as
// small squares (the selected one larger), the sounding note's position as
// a white point.
#pragma once

#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "gfx/theme.h"

namespace og::ui {

struct EnvGraph {
  const og::EnvelopeDef* env = nullptr;
  const og::MasterAdsr* adsr = nullptr;
  double tempo = 120.0;
  theme::Accent accent{};
  int selected = -1;      // point to show larger (-1: none)
  int liveSegment = -1;   // the sounding note: the point it moves to (-1: none)
  float liveFraction = 0.0f;
  float liveValue = 0.0f;
  bool liveSustain = false;
  const char* title = nullptr;  // top left, before "n PTS  1.20 s"
};

void drawEnvelopeGraph(Canvas& c, Fonts& fonts, const EnvGraph& g, const Rect& r);

// The time (ms) and level of every point as drawn (point 0 at time 0).
void envelopeLayout(const og::EnvelopeDef& env, const og::MasterAdsr& adsr, double tempo, float* timeMs, float* level);

}  // namespace og::ui
