// Colour tokens for the UI colour presets (v0.99.25: Glow, Off-White, CUD,
// High Contrast; UI_SPEC 2.1) and the type sizes (UI_SPEC 2.2, 1x pixels).
// All UI colours live in the single kPalettes[] table in theme.cpp and are
// switched at runtime via theme::apply(og::UiTheme).
#pragma once

#include "gfx/canvas.h"
#include "settings.h"

namespace og::ui::theme {

struct Palette {
  bool light = false;
  float glowScale = 1.0f;
  float dotDimMix = 0.22f;  // resting channel indicator dot mix on PLAY
  Color bg, surface, surface2, line, line2;
  Color text, text2, text3;
  Color accent, accentLight, accentPale, accentBg, accentBg2, accentLine;
  Color chA, chB, chC, arp, glitch;
  // Shared functional tokens (replaced former hardcoded literals in ui/).
  Color highlight;   // playheads, cursors, active points, slider thumbs
  Color cellOff;     // inactive voice cells, disabled PAD axis
  Color arpBg;       // PLAY ARP active box ground
  Color arpTextOn;   // text inside filled ARP badge
  Color arpStepOff;  // PLAY STEP inactive step cell
  Color keyWhite;    // piano diagram white key fill (never inverts in light mode)
  Color keyBlack;    // piano diagram black key fill
  Color qrLight;     // QR quiet zone & light modules (always white)
  Color qrDark;      // QR dark modules (always black)
  Color tapeRibbon;  // Tape mode magnetic ribbon line
  // Future value-table rotary knob tokens (V1_CHECKLIST A8 / README_knob.md).
  Color knobTrack;    // unlit arc background
  Color knobFace;     // knob body fill
  Color knobEdge;     // knob body outline
  Color knobPointer;  // knob pointer needle
};

const Palette& palette(og::UiTheme t);
const Palette& current();
og::UiTheme currentTheme();
bool isLight();
void apply(og::UiTheme t);

// Live active tokens (updated by apply(); default = Glow).
inline Color bg = 0x07090D;
inline Color surface = 0x0C0F15;
inline Color surface2 = 0x12171F;
inline Color line = 0x1A1F2A;
inline Color line2 = 0x232836;
inline Color text = 0xE9ECF2;
inline Color text2 = 0xC9D0DC;
inline Color text3 = 0x8A93A6;
inline Color accent = 0xFF4D5E;
inline Color accentLight = 0xFF8A94;
inline Color accentPale = 0xFFE0E3;
inline Color accentBg = 0x2A0F14;
inline Color accentBg2 = 0x12080A;
inline Color accentLine = 0x3A1A20;
inline Color chA = 0xFF4D5E;
inline Color chB = 0x3DDC84;
inline Color chC = 0x5B8CFF;
inline Color arp = 0xFFB547;
inline Color glitch = 0xF05FD0;

inline Color highlight = 0xFFFFFF;
inline Color cellOff = 0x161B24;
inline Color arpBg = 0x1C1408;
inline Color arpTextOn = 0x1C1408;
inline Color arpStepOff = 0x3A2A10;
inline Color keyWhite = 0xE9ECF2;
inline Color keyBlack = 0x12171F;
inline Color qrLight = 0xFFFFFF;
inline Color qrDark = 0x000000;
inline Color tapeRibbon = 0x8A5A3A;
inline Color knobTrack = 0x232836;
inline Color knobFace = 0x0E121B;
inline Color knobEdge = 0x2A3244;
inline Color knobPointer = 0xFFFFFF;
inline float glowScale = 1.0f;
inline float dotDimMix = 0.22f;

// The accent family of a colour (UI_SPEC 2.1 [recommended]: the B / C
// screens replace `accent` by their channel colour; knob / knobGlow provide
// the preset-driven lit arc colours for the upcoming value-table knob UI).
struct Accent {
  Color main, light, pale, bg, bg2, line;
  Color knob, knobGlow;
};
Accent accentFor(Color main);

// Type sizes (em, pixels at 1x).
inline constexpr int kTiny = 7;
inline constexpr int kSmall = 8;
inline constexpr int kBody = 10;
inline constexpr int kTitle = 12;

}  // namespace og::ui::theme
