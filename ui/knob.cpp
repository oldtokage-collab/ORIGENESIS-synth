#include "knob.h"

#include <algorithm>
#include <cmath>

#include "widgets.h"

namespace og::ui {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;
// 270-degree sweep in screen coordinates (y downwards):
// 135 deg = 7:30 (bottom-left), 270 deg = 12:00 (top), 405 deg = 4:30 (bottom-right).
constexpr float kArcStart = 135.0f * kPi / 180.0f;
constexpr float kArcSweep = 270.0f * kPi / 180.0f;

float wrapPi(float a) {
  a = std::fmod(a + kPi, kTwoPi);
  if (a < 0.0f) a += kTwoPi;
  return a - kPi;
}

float arcAngle(float norm) { return kArcStart + kArcSweep * std::clamp(norm, 0.0f, 1.0f); }

// 4x4 supersampled anti-aliased circular arc with round end-caps.
// `a0 <= a1` in radians; `radius` is the centre-line radius, `width` the stroke width.
void drawArcAA(Canvas& c, float cx, float cy, float radius, float width, float a0, float a1, Color col, float alpha) {
  if (alpha <= 0.0f || width <= 0.0f || radius <= 0.0f) return;
  if (a1 < a0) std::swap(a0, a1);
  const float span = std::min(kTwoPi, a1 - a0);
  const float halfW = width * 0.5f;
  const float halfSpan = span * 0.5f;
  const float mid = a0 + halfSpan;
  const float x0e = radius * std::cos(a0), y0e = radius * std::sin(a0);
  const float x1e = radius * std::cos(a1), y1e = radius * std::sin(a1);
  const float outer = radius + halfW + 1.0f;
  const float inner = std::max(0.0f, radius - halfW - 1.0f);
  const float outer2 = outer * outer;
  const float inner2 = inner * inner;
  const float halfW2 = halfW * halfW;

  const int minX = static_cast<int>(std::floor(cx - outer));
  const int maxX = static_cast<int>(std::ceil(cx + outer));
  const int minY = static_cast<int>(std::floor(cy - outer));
  const int maxY = static_cast<int>(std::ceil(cy + outer));

  for (int py = minY; py <= maxY; ++py) {
    const float pcy = static_cast<float>(py) + 0.5f - cy;
    for (int px = minX; px <= maxX; ++px) {
      const float pcx = static_cast<float>(px) + 0.5f - cx;
      const float r2c = pcx * pcx + pcy * pcy;
      if (r2c > (outer + 1.0f) * (outer + 1.0f)) continue;
      if (inner > 1.0f && r2c < (inner - 1.0f) * (inner - 1.0f)) continue;
      int in = 0;
      for (int sy = 0; sy < 4; ++sy) {
        const float dy = static_cast<float>(py) + (static_cast<float>(sy) + 0.5f) * 0.25f - cy;
        for (int sx = 0; sx < 4; ++sx) {
          const float dx = static_cast<float>(px) + (static_cast<float>(sx) + 0.5f) * 0.25f - cx;
          const float r2 = dx * dx + dy * dy;
          if (r2 > outer2 || r2 < inner2) continue;
          const float d = std::fabs(wrapPi(std::atan2(dy, dx) - mid));
          if (d <= halfSpan) {
            const float dist = std::fabs(std::sqrt(r2) - radius);
            if (dist <= halfW) ++in;
          } else {
            const float e0 = (dx - x0e) * (dx - x0e) + (dy - y0e) * (dy - y0e);
            const float e1 = (dx - x1e) * (dx - x1e) + (dy - y1e) * (dy - y1e);
            if (std::min(e0, e1) <= halfW2) ++in;
          }
        }
      }
      if (in > 0) c.blend(px, py, col, alpha * (static_cast<float>(in) / 16.0f));
    }
  }
}

void fillCircleAA(Canvas& c, float cx, float cy, float radius, Color col, float alpha) {
  if (alpha <= 0.0f || radius <= 0.0f) return;
  const float r2 = radius * radius;
  const float outer = radius + 1.0f;
  const float inner = std::max(0.0f, radius - 1.0f);
  const int minX = static_cast<int>(std::floor(cx - outer));
  const int maxX = static_cast<int>(std::ceil(cx + outer));
  const int minY = static_cast<int>(std::floor(cy - outer));
  const int maxY = static_cast<int>(std::ceil(cy + outer));

  for (int py = minY; py <= maxY; ++py) {
    const float pcy = static_cast<float>(py) + 0.5f - cy;
    for (int px = minX; px <= maxX; ++px) {
      const float pcx = static_cast<float>(px) + 0.5f - cx;
      const float dc2 = pcx * pcx + pcy * pcy;
      if (dc2 > outer * outer) continue;
      if (dc2 < inner * inner) {
        c.blend(px, py, col, alpha);
        continue;
      }
      int in = 0;
      for (int sy = 0; sy < 4; ++sy) {
        const float dy = static_cast<float>(py) + (static_cast<float>(sy) + 0.5f) * 0.25f - cy;
        for (int sx = 0; sx < 4; ++sx) {
          const float dx = static_cast<float>(px) + (static_cast<float>(sx) + 0.5f) * 0.25f - cx;
          if (dx * dx + dy * dy <= r2) ++in;
        }
      }
      if (in > 0) c.blend(px, py, col, alpha * (static_cast<float>(in) / 16.0f));
    }
  }
}

void strokeCircleAA(Canvas& c, float cx, float cy, float radius, float width, Color col, float alpha) {
  if (alpha <= 0.0f || width <= 0.0f || radius <= 0.0f) return;
  const float halfW = width * 0.5f;
  const float rOut = radius + halfW;
  const float rIn = std::max(0.0f, radius - halfW);
  const float rOut2 = rOut * rOut, rIn2 = rIn * rIn;
  const float outer = rOut + 1.0f;
  const float inner = std::max(0.0f, rIn - 1.0f);
  const int minX = static_cast<int>(std::floor(cx - outer));
  const int maxX = static_cast<int>(std::ceil(cx + outer));
  const int minY = static_cast<int>(std::floor(cy - outer));
  const int maxY = static_cast<int>(std::ceil(cy + outer));

  for (int py = minY; py <= maxY; ++py) {
    const float pcy = static_cast<float>(py) + 0.5f - cy;
    for (int px = minX; px <= maxX; ++px) {
      const float pcx = static_cast<float>(px) + 0.5f - cx;
      const float dc2 = pcx * pcx + pcy * pcy;
      if (dc2 > outer * outer || (inner > 0.0f && dc2 < inner * inner)) continue;
      int in = 0;
      for (int sy = 0; sy < 4; ++sy) {
        const float dy = static_cast<float>(py) + (static_cast<float>(sy) + 0.5f) * 0.25f - cy;
        for (int sx = 0; sx < 4; ++sx) {
          const float dx = static_cast<float>(px) + (static_cast<float>(sx) + 0.5f) * 0.25f - cx;
          const float d2 = dx * dx + dy * dy;
          if (d2 <= rOut2 && d2 >= rIn2) ++in;
        }
      }
      if (in > 0) c.blend(px, py, col, alpha * (static_cast<float>(in) / 16.0f));
    }
  }
}

void drawValueArc(Canvas& c, float cx, float cy, float radius, float width, const KnobSpec& sp, Color litCol,
                  Color glowCol, float glowStrength, float trackAlpha) {
  // Full 270-degree track.
  drawArcAA(c, cx, cy, radius, width, kArcStart, kArcStart + kArcSweep, theme::knobTrack, trackAlpha);

  const float norm = std::clamp(sp.norm, 0.0f, 1.0f);
  float a0 = kArcStart, a1 = kArcStart;
  bool hasLit = false;
  if (sp.bipolar) {
    const float mid = arcAngle(0.5f);
    if (std::fabs(norm - 0.5f) < 0.008f) {
      // Centred at zero: draw a crisp dot at 12 o'clock so zero reads clearly.
      a0 = mid;
      a1 = mid;
      hasLit = true;
    } else {
      const float target = arcAngle(norm);
      a0 = std::min(mid, target);
      a1 = std::max(mid, target);
      hasLit = true;
    }
  } else if (norm > 0.005f) {
    a0 = kArcStart;
    a1 = arcAngle(norm);
    hasLit = true;
  }

  if (!hasLit) return;
  if (glowStrength > 0.0f && theme::glowScale > 0.0f) {
    const float gs = glowStrength * theme::glowScale;
    drawArcAA(c, cx, cy, radius, width + 2.4f, a0, a1, glowCol, 0.22f * gs);
    drawArcAA(c, cx, cy, radius, width + 1.2f, a0, a1, glowCol, 0.36f * gs);
  }
  drawArcAA(c, cx, cy, radius, width, a0, a1, litCol, 1.0f);
}

}  // namespace

// --- KnobSpec helpers ---------------------------------------------------------

KnobSpec knobLinear(float v, float lo, float hi, bool bipolar, bool dim) {
  KnobSpec s;
  s.shown = true;
  s.bipolar = bipolar;
  s.dim = dim;
  if (!(hi > lo)) {
    s.norm = 0.0f;
    return s;
  }
  if (bipolar && lo < 0.0f && hi > 0.0f) {
    // Keep 0 exactly at 0.5 (12 o'clock) even for asymmetric ranges like -48..+24 dB.
    if (v >= 0.0f)
      s.norm = 0.5f + 0.5f * std::clamp(v / hi, 0.0f, 1.0f);
    else
      s.norm = 0.5f - 0.5f * std::clamp(-v / (-lo), 0.0f, 1.0f);
  } else {
    s.norm = std::clamp((v - lo) / (hi - lo), 0.0f, 1.0f);
  }
  return s;
}

KnobSpec knobLog(float v, float lo, float hi, bool dim) {
  KnobSpec s;
  s.shown = true;
  s.bipolar = false;
  s.dim = dim;
  if (!(lo > 0.0f && hi > lo)) return knobLinear(v, lo, hi, false, dim);
  const float clamped = std::clamp(v, lo, hi);
  s.norm = std::clamp(std::log(clamped / lo) / std::log(hi / lo), 0.0f, 1.0f);
  return s;
}

KnobSpec knobChoice(int index, int count, bool dim) {
  KnobSpec s;
  s.shown = true;
  s.bipolar = false;
  s.dim = dim;
  if (count <= 1) {
    s.norm = 0.0f;
    return s;
  }
  s.norm = std::clamp(static_cast<float>(index) / static_cast<float>(count - 1), 0.0f, 1.0f);
  return s;
}

KnobSpec knobBool(bool on, bool dim) { return knobChoice(on ? 1 : 0, 2, dim); }

KnobSpec knobFromParam(const og::ParamDesc& d, float v, bool dim) {
  switch (d.kind) {
    case og::ParamKind::Bool: return knobBool(v >= 0.5f, dim);
    case og::ParamKind::Enum: return knobChoice(static_cast<int>(std::lround(v)), std::max(2, d.nameCount), dim);
    case og::ParamKind::EnvRef: return knobLinear(v, 0.0f, 16.0f, false, dim);
    case og::ParamKind::WaveRef: return knobLinear(v, 0.0f, 8.0f, false, dim);
    case og::ParamKind::Int:
    case og::ParamKind::Float: break;
  }
  if (d.min < 0.0f && d.max > 0.0f) return knobLinear(v, d.min, d.max, true, dim);
  if (d.zeroName && d.zeroGap > 0.0f && d.max > d.zeroGap) {
    KnobSpec s;
    s.shown = true;
    s.dim = dim;
    if (v < d.zeroGap * 0.5f) {
      s.norm = 0.0f;
    } else {
      const float t = std::clamp(std::log(std::clamp(v, d.zeroGap, d.max) / d.zeroGap) / std::log(d.max / d.zeroGap), 0.0f, 1.0f);
      s.norm = 0.12f + 0.88f * t;
    }
    return s;
  }
  const og::ParamUnit unit = og::paramUnit(d);
  const bool logScale = d.scale == og::ParamScale::Log ||
                        (d.min > 0.0f && d.max / d.min >= 10.0f &&
                         (unit == og::ParamUnit::Hz || unit == og::ParamUnit::Ms || unit == og::ParamUnit::Ratio));
  if (logScale && d.min > 0.0f && d.max > d.min) return knobLog(v, d.min, d.max, dim);
  if (d.min == 0.0f && d.max >= 500.0f && unit == og::ParamUnit::Ms) {
    // Quasi-log mapping for wide 0..N ms times so typical 20..500 ms values read clearly.
    KnobSpec s;
    s.shown = true;
    s.dim = dim;
    const float cv = std::clamp(v, 0.0f, d.max);
    s.norm = std::clamp(std::log1p(cv / 20.0f) / std::log1p(d.max / 20.0f), 0.0f, 1.0f);
    return s;
  }
  return knobLinear(v, d.min, d.max, false, dim);
}

// --- KnobOverlay --------------------------------------------------------------

void KnobOverlay::trigger(const std::string& lbl, const std::string& val, const KnobSpec& sp, Color accent, double ms) {
  if (!sp.shown) return;
  active = true;
  untilMs = ms + kHoldMs;
  label = lbl;
  value = val;
  spec = sp;
  accentColor = accent;
}

void KnobOverlay::clear() {
  active = false;
  untilMs = -1.0;
}

bool KnobOverlay::visible(double ms) const { return active && ms < untilMs; }

bool KnobOverlay::update(double ms) {
  if (active && ms >= untilMs) {
    active = false;
    untilMs = -1.0;
    return true;
  }
  return false;
}

// --- Drawing ------------------------------------------------------------------

void drawMiniKnob(Canvas& c, float cx, float cy, const KnobSpec& sp, const theme::Accent& ac, bool selected) {
  if (!sp.shown) return;
  const Color litCol = sp.dim ? theme::text3 : (selected ? theme::knobPointer : ac.knob);
  const float trackAlpha = sp.dim ? 0.55f : 1.0f;
  // ~6 px outer diameter at 1x (radius 2.65 + stroke 1.15 -> 6.45 px outer).
  drawValueArc(c, cx, cy, 2.65f, 1.15f, sp, litCol, ac.knobGlow, 0.0f, trackAlpha);
}

void drawValueRow(Canvas& c, Fonts& f, const Rect& rr, const std::string& label, const std::string& value,
                  const KnobSpec& knob, const ValueRowStyle& st) {
  const Color baseAccent = st.accentColor ? st.accentColor : theme::accent;
  const theme::Accent ac = theme::accentFor(baseAccent);
  if (st.selected) {
    c.fillRound(rr, 2, ac.bg);
    c.strokeRound(rr, 2, ac.main);
  } else if (st.boxed) {
    c.strokeRound(rr, 2, theme::line2);
  }

  const bool hasArc = st.showKnob && knob.shown;
  if (hasArc) {
    const float cx = static_cast<float>(rr.x) + 5.5f;
    const float cy = static_cast<float>(rr.y) + static_cast<float>(rr.h) * 0.5f;
    drawMiniKnob(c, cx, cy, knob, ac, st.selected);
  }

  const int labelX = rr.x + (hasArc ? kMiniKnobLeftPad : 3);
  const int vw = f.width(Face::MonoBold, theme::kTiny, value);
  const int valX = rr.right() - 3 - vw;
  const int maxLabelW = std::max(0, valX - labelX - 3);
  std::string lbl = label;
  if (f.width(Face::Mono, theme::kTiny, lbl) > maxLabelW && maxLabelW > 0) {
    lbl = fitText(f, Face::Mono, theme::kTiny, lbl, maxLabelW);
  }

  const Color labelCol = st.dim ? theme::text3 : (st.selected ? theme::text : theme::text2);
  Color valCol = st.valueColor;
  if (valCol == 0) {
    valCol = st.alert ? theme::accentLight : (st.dim ? theme::text3 : (st.litValue ? ac.main : theme::text));
  }

  const int base = rr.y + 7;
  if (maxLabelW > 0) f.draw(c, Face::Mono, theme::kTiny, labelX, base, lbl, labelCol);
  f.draw(c, Face::MonoBold, theme::kTiny, valX, base, value, valCol);
}

void drawKnobOverlay(Canvas& c, Fonts& f, const Rect& graphRect, const KnobOverlay& ov, double ms) {
  if (!ov.visible(ms) || !ov.spec.shown) return;
  const Color baseAccent = ov.accentColor ? ov.accentColor : theme::accent;
  const theme::Accent ac = theme::accentFor(baseAccent);

  // Compact horizontal layout when the available graph strip is shallow (e.g.
  // VA oscillator waveform strip, h = 31 px) so the overlay never covers any
  // value-table row underneath.
  if (graphRect.h < 46) {
    constexpr int kBoxH = 29;
    constexpr int kKnobAreaW = 29;
    constexpr int kMarginX = 2;
    const int maxW = std::max(56, graphRect.w - kMarginX * 2);
    const int maxTextW = std::max(8, maxW - kKnobAreaW - 5);
    std::string val = ov.value;
    if (f.width(Face::MonoBold, theme::kTiny, val) > maxTextW) {
      val = fitText(f, Face::MonoBold, theme::kTiny, val, maxTextW);
    }
    const int vw = f.width(Face::MonoBold, theme::kTiny, val);
    std::string lbl = ov.label;
    if (f.width(Face::Mono, theme::kTiny, lbl) > maxTextW) {
      lbl = fitText(f, Face::Mono, theme::kTiny, lbl, maxTextW);
    }
    const int lw = f.width(Face::Mono, theme::kTiny, lbl);
    const int textColW = std::max(lw, vw);
    const int boxW = std::clamp(kKnobAreaW + textColW + 5, 56, maxW);
    const int boxY = graphRect.y + std::max(0, (graphRect.h - kBoxH) / 2);
    const Rect box{graphRect.right() - kMarginX - boxW, boxY, boxW, kBoxH};

    c.glow(box, 4, ac.main, 2, 0.35f);
    c.fillRound(box, 4, theme::isLight() ? theme::surface : theme::bg, theme::isLight() ? 0.98f : 0.97f);
    c.strokeRound(box, 4, ac.main);

    const float cx = static_cast<float>(box.x) + 15.0f;
    const float cy = static_cast<float>(box.y) + 14.5f;
    drawValueArc(c, cx, cy, 10.0f, 2.0f, ov.spec, ac.knob, ac.knobGlow, 1.0f, 1.0f);
    fillCircleAA(c, cx, cy, 6.5f, theme::knobFace, 1.0f);
    strokeCircleAA(c, cx, cy, 6.5f, 1.0f, theme::knobEdge, 1.0f);
    const float ang = arcAngle(ov.spec.norm);
    c.line(cx, cy, cx + 5.2f * std::cos(ang), cy + 5.2f * std::sin(ang), theme::knobPointer, 1.0f, 1.2f);

    const int tx = box.x + kKnobAreaW;
    if (!lbl.empty()) f.draw(c, Face::Mono, theme::kTiny, tx, box.y + 12, lbl, theme::text2);
    f.draw(c, Face::MonoBold, theme::kTiny, tx, box.y + 22, val, theme::text);
    return;
  }

  // Standard vertical layout matching Knob_VA.dc.html / 3 (~42 px tall); width
  // expands smoothly for longer labels while staying inside `graphRect`.
  constexpr int kBoxH = 42;
  constexpr int kMargin = 3;
  const int maxW = std::max(44, std::min(96, graphRect.w - kMargin * 2));
  std::string val = ov.value;
  if (f.width(Face::MonoBold, theme::kTiny, val) > maxW - 8) {
    val = fitText(f, Face::MonoBold, theme::kTiny, val, maxW - 8);
  }
  const int vw = f.width(Face::MonoBold, theme::kTiny, val);
  std::string lbl = ov.label;
  const int gap = lbl.empty() ? 0 : 3;
  int lw = f.width(Face::Mono, theme::kTiny, lbl);
  int textW = lw + gap + vw;
  if (textW + 8 > maxW && !lbl.empty()) {
    const int availLbl = std::max(0, maxW - 8 - vw - gap);
    lbl = availLbl >= 18 ? fitText(f, Face::Mono, theme::kTiny, lbl, availLbl) : std::string();
    lw = lbl.empty() ? 0 : f.width(Face::Mono, theme::kTiny, lbl);
    textW = lw + (lbl.empty() ? 0 : gap) + vw;
  }
  const int boxW = std::clamp(textW + 8, 44, maxW);
  const Rect box{graphRect.right() - kMargin - boxW, graphRect.bottom() - kMargin - kBoxH, boxW, kBoxH};

  // Frame with glow (automatically scaled by theme::glowScale).
  c.glow(box, 4, ac.main, 3, 0.35f);
  c.fillRound(box, 4, theme::isLight() ? theme::surface : theme::bg, theme::isLight() ? 0.98f : 0.97f);
  c.strokeRound(box, 4, ac.main);

  // Rotary knob (~27 px arc diameter, ~17 px body, pointer needle).
  const float cx = static_cast<float>(box.x) + static_cast<float>(box.w) * 0.5f;
  const float cy = static_cast<float>(box.y) + 17.5f;
  drawValueArc(c, cx, cy, 13.0f, 2.3f, ov.spec, ac.knob, ac.knobGlow, 1.0f, 1.0f);
  fillCircleAA(c, cx, cy, 8.5f, theme::knobFace, 1.0f);
  strokeCircleAA(c, cx, cy, 8.5f, 1.0f, theme::knobEdge, 1.0f);

  const float ang = arcAngle(ov.spec.norm);
  const float px = cx + 6.8f * std::cos(ang);
  const float py = cy + 6.8f * std::sin(ang);
  c.line(cx, cy, px, py, theme::knobPointer, 1.0f, 1.3f);

  // Bottom readout: label + bold value, centred in the box.
  const int tx = box.x + (box.w - textW) / 2;
  const int base = box.y + 38;
  if (!lbl.empty()) {
    f.draw(c, Face::Mono, theme::kTiny, tx, base, lbl, theme::text2);
    f.draw(c, Face::MonoBold, theme::kTiny, tx + lw + gap, base, val, theme::text);
  } else {
    f.draw(c, Face::MonoBold, theme::kTiny, tx, base, val, theme::text);
  }
}

}  // namespace og::ui
