#include "gfx/theme.h"

namespace og::ui::theme {

namespace {

og::UiTheme gTheme = og::UiTheme::Glow;

// Single source of truth for all device UI colour presets (v0.99.25).
const Palette kPalettes[og::kUiThemeCount] = {
    // 0: Glow (default dark theme, UI_SPEC 2.1)
    {
        /*light=*/false,
        /*glowScale=*/1.0f,
        /*dotDimMix=*/0.22f,
        /*bg..line2=*/0x07090D, 0x0C0F15, 0x12171F, 0x1A1F2A, 0x232836,
        /*text..text3=*/0xE9ECF2, 0xC9D0DC, 0x8A93A6,
        /*accent..accentLine=*/0xFF4D5E, 0xFF8A94, 0xFFE0E3, 0x2A0F14, 0x12080A, 0x3A1A20,
        /*chA..glitch=*/0xFF4D5E, 0x3DDC84, 0x5B8CFF, 0xFFB547, 0xF05FD0,
        /*highlight=*/0xFFFFFF,
        /*cellOff=*/0x161B24,
        /*arpBg,arpTextOn,arpStepOff=*/0x1C1408, 0x1C1408, 0x3A2A10,
        /*keyWhite,keyBlack=*/0xE9ECF2, 0x12171F,
        /*qrLight,qrDark=*/0xFFFFFF, 0x000000,
        /*tapeRibbon=*/0x8A5A3A,
        /*knobTrack..knobPointer=*/0x232836, 0x0E121B, 0x2A3244, 0xFFFFFF,
    },
    // 1: Off-White (warm studio hardware light theme)
    {
        /*light=*/true,
        /*glowScale=*/0.30f,
        /*dotDimMix=*/0.50f,  // clearly visible resting dots on off-white paper
        /*bg..line2=*/0xF2EFE9, 0xFAF8F4, 0xE6E1D8, 0xD5CFC4, 0xB8B0A2,
        /*text..text3=*/0x191C24, 0x424959, 0x61697A,
        /*accent..accentLine=*/0xCE2233, 0xA81827, 0x6E121D, 0xF5DFE1, 0xFAF2F2, 0xE0A3AA,
        /*chA..glitch=*/0xCE2233, 0x0F7B4E, 0x1D54D4, 0xA35400, 0xAD2294,
        /*highlight=*/0x14171F,
        /*cellOff=*/0xDDD8CE,
        /*arpBg,arpTextOn,arpStepOff=*/0xFBF0DC, 0xFAF8F4, 0xE5CFA6,
        /*keyWhite,keyBlack=*/0xFAF8F4, 0x232732,
        /*qrLight,qrDark=*/0xFFFFFF, 0x000000,
        /*tapeRibbon=*/0x7D4F32,
        /*knobTrack..knobPointer=*/0xD5CFC4, 0xFAF8F4, 0xB8B0A2, 0x191C24,
    },
    // 2: CUD (Color Universal Design, dark base, Okabe-Ito inspired)
    {
        /*light=*/false,
        /*glowScale=*/0.85f,
        /*dotDimMix=*/0.26f,
        /*bg..line2=*/0x090B10, 0x10141D, 0x171D2A, 0x212838, 0x2E374C,
        /*text..text3=*/0xF0F3F8, 0xCDD5E3, 0x939FB5,
        /*accent..accentLine=*/0xFF4B00, 0xFF8852, 0xFFD9C7, 0x2E1308, 0x150A05, 0x4A200E,
        /*chA..glitch=*/0xFF4B00, 0x38E5A2, 0x588CFF, 0xFFE042, 0xEC82D8,
        /*highlight=*/0xFFFFFF,
        /*cellOff=*/0x1B212E,
        /*arpBg,arpTextOn,arpStepOff=*/0x211D08, 0x0A0B0F, 0x423A12,
        /*keyWhite,keyBlack=*/0xF0F3F8, 0x171D2A,
        /*qrLight,qrDark=*/0xFFFFFF, 0x000000,
        /*tapeRibbon=*/0x9C6B43,
        /*knobTrack..knobPointer=*/0x2E374C, 0x111621, 0x364159, 0xFFFFFF,
    },
    // 3: High Contrast (pure black, near-white secondary text, bold borders, no blur)
    {
        /*light=*/false,
        /*glowScale=*/0.0f,
        /*dotDimMix=*/0.52f,  // resting channel dots clearly brighter than Glow
        /*bg..line2=*/0x000000, 0x000000, 0x161A22, 0x7C869B, 0xB4BFD4,
        /*text..text3=*/0xFFFFFF, 0xF5F7FC, 0xE4EAF4,
        /*accent..accentLine=*/0xFF5555, 0xFF9494, 0xFFE5E5, 0x3D1212, 0x000000, 0xC84646,
        /*chA..glitch=*/0xFF5555, 0x38FF8C, 0x66A8FF, 0xFFD43B, 0xFF70EB,
        /*highlight=*/0xFFFFFF,
        /*cellOff=*/0x323A4A,
        /*arpBg,arpTextOn,arpStepOff=*/0x241D00, 0x000000, 0x5E4F00,
        /*keyWhite,keyBlack=*/0xFFFFFF, 0x161A22,
        /*qrLight,qrDark=*/0xFFFFFF, 0x000000,
        /*tapeRibbon=*/0xC4885C,
        /*knobTrack..knobPointer=*/0x5C667A, 0x000000, 0xB4BFD4, 0xFFFFFF,
    },
};

// Per-channel ratio of a dark ground to the red accent (0xFF4D5E), applied
// to another colour: keeps the same darkness and tint on dark themes.
Color scaled(Color c, Color refDark) {
  const float r = static_cast<float>((refDark >> 16) & 255) / 255.0f;
  auto ch = [&](int s) {
    const float v = static_cast<float>((c >> s) & 255) * r;
    return static_cast<Color>(v + 0.5f) << s;
  };
  return ch(16) | ch(8) | ch(0);
}

}  // namespace

const Palette& palette(og::UiTheme t) {
  int i = static_cast<int>(t);
  if (i < 0 || i >= og::kUiThemeCount) i = 0;
  return kPalettes[i];
}

const Palette& current() { return palette(gTheme); }
og::UiTheme currentTheme() { return gTheme; }
bool isLight() { return current().light; }

void apply(og::UiTheme t) {
  const int i = static_cast<int>(t);
  gTheme = (i >= 0 && i < og::kUiThemeCount) ? t : og::UiTheme::Glow;
  const Palette& p = palette(gTheme);
  bg = p.bg;
  surface = p.surface;
  surface2 = p.surface2;
  line = p.line;
  line2 = p.line2;
  text = p.text;
  text2 = p.text2;
  text3 = p.text3;
  accent = p.accent;
  accentLight = p.accentLight;
  accentPale = p.accentPale;
  accentBg = p.accentBg;
  accentBg2 = p.accentBg2;
  accentLine = p.accentLine;
  chA = p.chA;
  chB = p.chB;
  chC = p.chC;
  arp = p.arp;
  glitch = p.glitch;
  highlight = p.highlight;
  cellOff = p.cellOff;
  arpBg = p.arpBg;
  arpTextOn = p.arpTextOn;
  arpStepOff = p.arpStepOff;
  keyWhite = p.keyWhite;
  keyBlack = p.keyBlack;
  qrLight = p.qrLight;
  qrDark = p.qrDark;
  tapeRibbon = p.tapeRibbon;
  knobTrack = p.knobTrack;
  knobFace = p.knobFace;
  knobEdge = p.knobEdge;
  knobPointer = p.knobPointer;
  glowScale = p.glowScale;
  dotDimMix = p.dotDimMix;
}

Accent accentFor(Color main) {
  const Palette& p = current();
  if (main == p.accent) {
    return {p.accent, p.accentLight, p.accentPale, p.accentBg, p.accentBg2, p.accentLine,
            p.accent, p.light ? p.accent : p.accentLight};
  }
  if (p.light) {
    return {
        main,
        mix(main, p.text, 0.14f),
        mix(main, p.text, 0.42f),
        mix(p.surface, main, 0.14f),
        mix(p.surface, main, 0.045f),
        mix(p.surface, main, 0.34f),
        main,
        main,
    };
  }
  if (gTheme == og::UiTheme::HighContrast) {
    return {
        main,
        mix(main, 0xFFFFFF, 0.30f),
        mix(main, 0xFFFFFF, 0.80f),
        mix(0x000000, main, 0.24f),
        0x000000,
        mix(0x000000, main, 0.78f),
        main,
        mix(main, 0xFFFFFF, 0.25f),
    };
  }
  return {
      main,
      mix(main, 0xFFFFFF, 0.35f),
      mix(main, 0xFFFFFF, 0.85f),
      scaled(main, p.accentBg),
      scaled(main, p.accentBg2),
      scaled(main, p.accentLine),
      main,
      mix(main, 0xFFFFFF, 0.25f),
  };
}

}  // namespace og::ui::theme
