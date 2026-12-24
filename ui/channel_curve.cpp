// v0.99.7: the Image Filter CURVE on the SLOT pages (devdocs/v0.99.7/CURVE_PLAN.md 5):
// the picture (20 Hz .. 20 kHz across, +12 .. -24 dB up, the band centres,
// the bands' gains as bars, the drawn line dim and the line that acts --
// moved by SHIFT, scaled by DEPTH, with their modulation while a note
// sounds -- bright), and the line's editor (as the envelope editor: left /
// right choose a point, up / down its level, Shift + left / right its
// frequency; + PT, − PT, FLAT, ESC).
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "channel.h"
#include "i18n.h"
#include "proc/curve_shape.h"
#include "proc/proc.h"

namespace og::ui {

namespace {

Color channelColor(int ch) { return ch == 0 ? theme::chA : ch == 1 ? theme::chB : theme::chC; }

constexpr float kDbStep = 0.5f, kDbFine = 0.1f;
constexpr float kXStep = 1.0f / 120.0f;  // a twelfth of an octave (the axis spans ~10 octaves)

std::string hzText(double hz) {
  char buf[24];
  if (hz >= 1000.0)
    std::snprintf(buf, sizeof buf, hz >= 10000.0 ? "%.1f kHz" : "%.2f kHz", hz / 1000.0);
  else
    std::snprintf(buf, sizeof buf, "%.0f Hz", hz);
  return buf;
}

}  // namespace

bool ChannelScreen::curveEditing(int ch) const {
  const State& s = st_[static_cast<size_t>(ch)];
  if (!s.curveEdit || (s.page != 1 && s.page != 2)) return false;
  return og::isCurveSource(channel(ch).slots[static_cast<size_t>(s.page - 1)]);
}

void ChannelScreen::setSlotCurve(int ch, int slot, const og::SlotCurve& c) {
  if (synth_) {
    synth_->setSlotCurve(ch, slot, c);
  } else {
    og::SlotCurve v = c;
    og::sanitizeCurve(v);
    local_.channels[static_cast<size_t>(ch)].slots[static_cast<size_t>(slot)].curve = v;
  }
}

bool ChannelScreen::slotRowUnused(int ch, const Row& r) const {
  const State& s = st_[static_cast<size_t>(ch)];
  if (r.kind != Row::SlotParam || (s.page != 1 && s.page != 2)) return false;
  const og::ProcSlotPatch& sp = channel(ch).slots[static_cast<size_t>(s.page - 1)];
  if (sp.type != og::ProcType::ImageFilter) return false;
  if (!og::isCurveSource(sp)) return r.index == og::kImgFltDepthParam;
  const og::ParamLayout& lay = *og::procOps(sp.type).layout;
  static const char* const kUnused[] = {"image", "time_mode", "duration", "beats", "loop", "gamma", "stereo"};
  for (const char* k : kUnused)
    if (lay.find(k) == r.index) return true;
  return false;
}

void ChannelScreen::drawCurveGraph(Canvas& c, int ch, int slot, const Rect& r) {
  const og::ProcSlotPatch& sp = channel(ch).slots[static_cast<size_t>(slot)];
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  const State& s = st_[static_cast<size_t>(ch)];
  const bool edit = curveEditing(ch);
  const Rect w{r.x + 2, r.y + 9, r.w - 4, r.h - 18};
  auto xOf = [&](double x) { return static_cast<float>(w.x) + static_cast<float>(x) * static_cast<float>(w.w - 1); };
  auto yOf = [&](float db) {
    return static_cast<float>(w.y) +
           (og::kCurveMaxDb - std::clamp(db, og::kCurveMinDb, og::kCurveMaxDb)) / (og::kCurveMaxDb - og::kCurveMinDb) *
               static_cast<float>(w.h - 1);
  };
  // Grid: 100 Hz, 1 kHz, 10 kHz; -12 dB lines; 0 dB bright.
  for (double hz : {100.0, 1000.0, 10000.0}) {
    const int x = static_cast<int>(xOf(og::curveHzToX(hz)));
    c.vline(x, w.y, w.bottom() - 1, theme::line2, 0.8f);
  }
  for (float db : {-12.0f, -24.0f}) c.hline(w.x, w.right() - 1, static_cast<int>(yOf(db)), theme::line2, 0.6f);
  c.hline(w.x, w.right() - 1, static_cast<int>(yOf(0.0f)), ac.line);
  // The values that act: the sounding note's modulated SHIFT / DEPTH, else the patch's.
  og::ChannelView v;
  const bool live = view(ch, v);
  const float* p = live ? v.slot[static_cast<size_t>(slot)].data() : sp.params.data();
  const float shift = p[og::kImgFltPositionParam], depth = p[og::kImgFltDepthParam];
  // The bands: their centres (as the filter places them) and their gains as bars.
  const og::ParamLayout& lay = *og::procOps(sp.type).layout;
  const int bands = std::clamp(static_cast<int>(sp.params[static_cast<size_t>(lay.find("bands"))]), 16, 64);
  const float low = sp.params[static_cast<size_t>(lay.find("low_hz"))];
  const float high = std::max(sp.params[static_cast<size_t>(lay.find("high_hz"))], low * 2.0f);
  const double sr = synth_ ? synth_->engine().sampleRate() : 48000.0;
  const double spacing = std::log2(static_cast<double>(high) / low) / (bands - 1);
  const float y0 = yOf(0.0f);
  for (int b = 0; b < bands; ++b) {
    const double fc = std::min(static_cast<double>(low) * std::exp2(spacing * b), sr * 0.45);
    const float x = xOf(og::curveHzToX(fc));
    const float y = yOf(og::curveBandDb(sp.curve, fc, shift, depth));
    c.vline(static_cast<int>(x), static_cast<int>(std::min(y, y0)), static_cast<int>(std::max(y, y0)), ac.main, 0.35f);
  }
  // The drawn line (dim) and the line that acts (bright).
  std::vector<float> drawn(static_cast<size_t>(w.w)), acts(static_cast<size_t>(w.w));
  for (int i = 0; i < w.w; ++i) {
    const double x = static_cast<double>(i) / (w.w - 1);
    drawn[static_cast<size_t>(i)] = yOf(og::curveDb(sp.curve, x));
    acts[static_cast<size_t>(i)] = yOf(og::curveBandDb(sp.curve, og::curveXToHz(x), shift, depth));
  }
  for (int i = 1; i < w.w; ++i) {
    const float xa = static_cast<float>(w.x + i - 1), xb = xa + 1.0f;
    c.line(xa, drawn[static_cast<size_t>(i - 1)], xb, drawn[static_cast<size_t>(i)], theme::text3, 0.8f);
  }
  for (int i = 1; i < w.w; ++i) {
    const float xa = static_cast<float>(w.x + i - 1), xb = xa + 1.0f;
    c.line(xa, acts[static_cast<size_t>(i - 1)], xb, acts[static_cast<size_t>(i)], ac.light, 0.22f, 3.0f);
    c.line(xa, acts[static_cast<size_t>(i - 1)], xb, acts[static_cast<size_t>(i)], ac.light);
  }
  // The points of the drawn line; the chosen one lit while editing.
  const int n = sp.curve.numPoints;
  const int sel = std::clamp(s.curvePoint, 0, n - 1);
  for (int i = 0; i < n; ++i) {
    const og::EqPoint& q = sp.curve.points[static_cast<size_t>(i)];
    const int px = static_cast<int>(std::lround(xOf(q.x))), py = static_cast<int>(std::lround(yOf(q.db)));
    if (edit && i == sel) {
      c.glow({px - 2, py - 2, 5, 5}, 1, theme::highlight, 2, 0.4f);
      c.fillRound({px - 2, py - 2, 5, 5}, 1, theme::highlight);
    } else {
      c.fillRound({px - 1, py - 1, 3, 3}, 1, edit ? ac.light : theme::text2);
    }
  }
  // The scale and the chosen point's values.
  fonts_.draw(c, Face::Mono, theme::kTiny, w.x + 1, r.y + 7, "+12", theme::text3);
  fonts_.draw(c, Face::Mono, theme::kTiny, static_cast<int>(xOf(og::curveHzToX(100.0))) + 2, r.bottom() - 2, "100", theme::text3);
  fonts_.draw(c, Face::Mono, theme::kTiny, static_cast<int>(xOf(og::curveHzToX(1000.0))) + 2, r.bottom() - 2, "1k", theme::text3);
  fonts_.draw(c, Face::Mono, theme::kTiny, static_cast<int>(xOf(og::curveHzToX(10000.0))) + 2, r.bottom() - 2, "10k", theme::text3);
  if (edit) {
    const og::EqPoint& q = sp.curve.points[static_cast<size_t>(sel)];
    char buf[64];
    std::snprintf(buf, sizeof buf, "PT %d/%d · %s · %+.1f dB", sel + 1, n, hzText(og::curveXToHz(q.x)).c_str(),
                  static_cast<double>(q.db));
    const int tw = fonts_.width(Face::MonoBold, theme::kTiny, buf);
    fonts_.draw(c, Face::MonoBold, theme::kTiny, r.right() - 3 - tw, r.y + 7, buf, ac.light);
  } else {
    const std::string t = "CURVE";
    const int tw = fonts_.width(Face::MonoBold, theme::kTiny, t);
    fonts_.draw(c, Face::MonoBold, theme::kTiny, r.right() - 3 - tw, r.y + 7, t, theme::text3);
  }
}

void ChannelScreen::curveKey(int ch, int index) {
  // The editor's soft keys: + PT, − PT, FLAT (twice), -, ESC.
  State& s = st_[static_cast<size_t>(ch)];
  const int slot = s.page - 1;
  og::SlotCurve cv = channel(ch).slots[static_cast<size_t>(slot)].curve;
  const int n = cv.numPoints;
  s.curvePoint = std::clamp(s.curvePoint, 0, n - 1);
  if (index != 2) s.curveFlatAsk = false;
  switch (index) {
    case 0: {  // + PT: halfway between the chosen point and the next (the previous for the last)
      if (n >= og::kCurveMaxPoints) {
        message_ = tr("ch.curve_full");
        return;
      }
      const int a = s.curvePoint < n - 1 ? s.curvePoint : n - 2;
      const og::EqPoint& p = cv.points[static_cast<size_t>(a)];
      const og::EqPoint& q = cv.points[static_cast<size_t>(a + 1)];
      if (q.x - p.x < 2.0f * og::kCurveMinGap) {
        message_ = tr("ch.curve_no_room");
        return;
      }
      og::EqPoint m;
      m.x = (p.x + q.x) * 0.5f;
      m.db = og::curveRoundDb(og::curveDb(cv, m.x));
      for (int i = n; i > a + 1; --i) cv.points[static_cast<size_t>(i)] = cv.points[static_cast<size_t>(i - 1)];
      cv.points[static_cast<size_t>(a + 1)] = m;
      cv.numPoints = n + 1;
      s.curvePoint = a + 1;
      setSlotCurve(ch, slot, cv);
      return;
    }
    case 1: {  // − PT: the chosen point (not the two ends)
      if (s.curvePoint == 0 || s.curvePoint == n - 1 || n <= 2) {
        message_ = tr("ch.curve_ends");
        return;
      }
      for (int i = s.curvePoint; i < n - 1; ++i) cv.points[static_cast<size_t>(i)] = cv.points[static_cast<size_t>(i + 1)];
      cv.numPoints = n - 1;
      s.curvePoint = std::min(s.curvePoint, cv.numPoints - 1);
      setSlotCurve(ch, slot, cv);
      return;
    }
    case 2:  // FLAT: every point to 0 dB, on the second press
      if (!s.curveFlatAsk) {
        s.curveFlatAsk = true;
        message_ = tr("ch.curve_flat_ask");
        return;
      }
      s.curveFlatAsk = false;
      for (int i = 0; i < n; ++i) cv.points[static_cast<size_t>(i)].db = 0.0f;
      setSlotCurve(ch, slot, cv);
      return;
    case 4: s.curveEdit = false; return;  // ESC
    default: return;
  }
}

void ChannelScreen::handleCurve(int ch, const KeyAction& a) {
  // Left / right: the point; up / down: its level (0.5 dB, Shift 0.1 dB);
  // Shift + left / right: its frequency (a twelfth of an octave; the ends
  // stay); DEL: the point to 0 dB; ESC / ENTER: done.
  State& s = st_[static_cast<size_t>(ch)];
  if ((a.key == Key::Esc || a.key == Key::Enter) && a.type == KeyAction::Press) {
    s.curveEdit = false;
    s.curveFlatAsk = false;
    return;
  }
  const int slot = s.page - 1;
  og::SlotCurve cv = channel(ch).slots[static_cast<size_t>(slot)].curve;
  const int n = cv.numPoints;
  s.curvePoint = std::clamp(s.curvePoint, 0, n - 1);
  og::EqPoint& q = cv.points[static_cast<size_t>(s.curvePoint)];
  const Arrow ar = arrowOf(a.key);
  if (ar != Arrow::None) s.curveFlatAsk = false;
  if ((ar == Arrow::Left || ar == Arrow::Right) && !a.shift()) {
    s.curvePoint = std::clamp(s.curvePoint + (ar == Arrow::Left ? -1 : 1), 0, n - 1);
  } else if (ar == Arrow::Left || ar == Arrow::Right) {
    if (s.curvePoint == 0 || s.curvePoint == n - 1) return;  // the ends stay at 20 Hz / 20 kHz
    const float lo = cv.points[static_cast<size_t>(s.curvePoint - 1)].x + og::kCurveMinGap;
    const float hi = cv.points[static_cast<size_t>(s.curvePoint + 1)].x - og::kCurveMinGap;
    q.x = std::clamp(q.x + (ar == Arrow::Left ? -kXStep : kXStep), lo, hi);
    setSlotCurve(ch, slot, cv);
  } else if (ar == Arrow::Up || ar == Arrow::Down) {
    const float step = a.shift() ? kDbFine : kDbStep;
    q.db = og::curveRoundDb(q.db + (ar == Arrow::Up ? step : -step));
    setSlotCurve(ch, slot, cv);
  } else if (a.key == Key::Del && a.type == KeyAction::Press) {
    q.db = 0.0f;
    setSlotCurve(ch, slot, cv);
  }
}

}  // namespace og::ui
