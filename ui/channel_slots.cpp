// The SLOT 1 / SLOT 2 and AMP pages of the channel screens (v0.91,
// UI_SPEC 7.5 / 7.6): the slot type buttons, the slot's curve (the level
// over frequency for Filter / Comb / Formant, the modulator for Ring, the
// transfer curve for Shaper, the picture for Image Filter), the signal flow,
// and the amp envelope. The curves come from the slots' own code
// (ProcOps::responseDb / shape / position); while a note sounds they follow
// its modulated values.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "channel.h"
#include "i18n.h"
#include "core/amp_params.h"
#include "env_graph.h"
#include "mod/envelope.h"
#include "proc/proc.h"

namespace og::ui {

namespace {

Color channelColor(int ch) { return ch == 0 ? theme::chA : ch == 1 ? theme::chB : theme::chC; }

constexpr int kRowH = 10;

void polyline(Canvas& c, const std::vector<float>& ys, int x0, Color col, bool glow) {
  for (size_t i = 1; i < ys.size(); ++i) {
    const float xa = static_cast<float>(x0) + static_cast<float>(i - 1), xb = xa + 1.0f;
    if (glow) c.line(xa, ys[i - 1], xb, ys[i], col, 0.22f, 3.0f);
    c.line(xa, ys[i - 1], xb, ys[i], col);
  }
}

}  // namespace

bool ChannelScreen::view(int ch, og::ChannelView& v) const {
  return synth_ && synth_->engine().display().channelView(ch, v);
}

const og::PatchResources* ChannelScreen::resourcesOrNone() const {
  // Without a patch handed over (or without an engine) the slot curves use
  // their built-in shapes.
  static const og::PatchResources kNone{};
  const og::PatchResources* res = synth_ ? synth_->resources() : nullptr;
  return res ? res : &kNone;
}

// --- SLOT ----------------------------------------------------------------------

void ChannelScreen::drawSlotPage(Canvas& c, int ch, int slot) {
  // Slot_Edit (v0.93): the type buttons on top, the curve, the values on the
  // right under the buttons, the signal flow under the page column.
  const og::ProcSlotPatch& sp = channel(ch).slots[static_cast<size_t>(slot)];
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  drawSlotChips(c, ch, slot, {68, kHeaderH + 5, kScreenW - 68 - 4, 10});
  drawFlow(c, ch, slot, 7, kHeaderH + 5 + 4 * 22 + 6);
  const Rect g{68, kHeaderH + 19, 157, 96};
  c.fillRound(g, 4, ac.bg2);
  c.strokeRound(g, 4, ac.line);
  c.setClip(g);
  switch (sp.type) {
    case og::ProcType::Filter:
    case og::ProcType::Comb:
    case og::ProcType::Formant: drawResponse(c, ch, slot, g); break;
    case og::ProcType::Ring: drawRingGraph(c, ch, slot, g); break;
    case og::ProcType::Shaper: drawShaperGraph(c, ch, slot, g); break;
    case og::ProcType::ImageFilter:
      if (og::isCurveSource(sp))
        drawCurveGraph(c, ch, slot, g);  // v0.99.7
      else
        drawImgFltGraph(c, ch, slot, g);
      break;
    default: fonts_.draw(c, Face::Text, theme::kBody, g.x + 40, g.y + 50, tr("slot.off_through"), theme::text3); break;
  }
  c.setClip(kBody);
  drawRows(c, ch, {229, kHeaderH + 19, kScreenW - 229 - 4, 110});
}

void ChannelScreen::drawSlotChips(Canvas& c, int ch, int slot, const Rect& r) {
  // The type buttons, the slot's type lit (soft key TYPE steps through them).
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  const og::ProcType cur = channel(ch).slots[static_cast<size_t>(slot)].type;
  int widths[og::kProcTypeCount];
  int sum = 0;
  for (int t = 0; t < og::kProcTypeCount; ++t) {
    widths[t] = fonts_.width(Face::MonoBold, theme::kTiny, procShortName(static_cast<og::ProcType>(t))) + 6;
    sum += widths[t];
  }
  const int gap = std::clamp((r.w - sum) / (og::kProcTypeCount - 1), 1, 4);
  int x = r.x;
  for (int t = 0; t < og::kProcTypeCount; ++t) {
    const Rect b{x, r.y, widths[t], r.h};
    const bool on = static_cast<int>(cur) == t;
    if (on) {
      c.glow(b, 2, ac.main, 2, 0.3f);
      c.fillRound(b, 2, ac.main);
    } else {
      c.strokeRound(b, 2, theme::line2);
    }
    fonts_.draw(c, Face::MonoBold, theme::kTiny, b.x + 3, b.y + 8, procShortName(static_cast<og::ProcType>(t)),
                on ? theme::bg : theme::text2);
    x += widths[t] + gap;
  }
}

void ChannelScreen::drawFlow(Canvas& c, int ch, int slot, int x0, int y0) {
  // The signal flow under the page column (Slot_Edit), the slot shown lit,
  // wrapped to the column's width.
  const og::ChannelPatch& cp = channel(ch);
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  const std::string parts[4] = {cp.enabled ? modeShortName(cp.mode) : "OFF", procShortName(cp.slots[0].type),
                                procShortName(cp.slots[1].type), "AMP"};
  int x = x0, y = y0;
  for (int i = 0; i < 4; ++i) {
    const std::string t = parts[i] + (i < 3 ? " →" : "");
    const int w = fonts_.width(Face::MonoBold, theme::kTiny, t);
    if (x > x0 && x + w > x0 + 58) {
      x = x0;
      y += 9;
    }
    Color col = theme::text2;
    if (i == slot + 1) col = ac.light;
    else if ((i == 1 || i == 2) && cp.slots[static_cast<size_t>(i - 1)].type == og::ProcType::Off) col = theme::text3;
    fonts_.draw(c, i == slot + 1 ? Face::MonoBold : Face::Mono, theme::kTiny, x, y, t, col);
    x += w + 3;
  }
}

void ChannelScreen::drawResponse(Canvas& c, int ch, int slot, const Rect& r) {
  // Level over frequency, log 100 Hz .. 10 kHz, +24 .. -36 dB (UI_SPEC 7.5).
  // The patch's values dim, the sounding voice's (modulated) bright, the
  // range between them shaded.
  const og::ProcSlotPatch& sp = channel(ch).slots[static_cast<size_t>(slot)];
  const og::ProcOps& po = og::procOps(sp.type);
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  if (!po.responseDb) return;
  const double sr = synth_ ? synth_->engine().sampleRate() : 48000.0;
  const Rect w{r.x + 2, r.y + 2, r.w - 4, r.h - 4};
  constexpr float kTopDb = 24.0f, kBottomDb = -36.0f;
  auto yOf = [&](float db) {
    return static_cast<float>(w.y) + (kTopDb - std::clamp(db, kBottomDb, kTopDb)) / (kTopDb - kBottomDb) * static_cast<float>(w.h - 1);
  };
  auto xOfHz = [&](double hz) { return w.x + static_cast<int>(std::log10(hz / 100.0) / 2.0 * (w.w - 1)); };
  c.hline(w.x, w.right() - 1, static_cast<int>(yOf(0.0f)), ac.line);
  c.vline(xOfHz(1000.0), w.y, w.bottom() - 1, theme::line2, 0.6f);
  auto curve = [&](const float* p, double pitch) {
    std::vector<float> ys(static_cast<size_t>(w.w));
    for (int x = 0; x < w.w; ++x) {
      const double hz = 100.0 * std::pow(100.0, static_cast<double>(x) / (w.w - 1));
      ys[static_cast<size_t>(x)] = yOf(po.responseDb(p, hz, sr, pitch));
    }
    return ys;
  };
  const std::vector<float> still = curve(sp.params.data(), 60.0);
  og::ChannelView v;
  if (view(ch, v)) {
    const std::vector<float> live = curve(v.slot[static_cast<size_t>(slot)].data(), v.note);
    for (int x = 0; x < w.w; ++x) {
      const float a = still[static_cast<size_t>(x)], b = live[static_cast<size_t>(x)];
      c.vline(w.x + x, static_cast<int>(std::min(a, b)), static_cast<int>(std::max(a, b)), ac.main, 0.25f);
    }
    polyline(c, still, w.x, theme::text3, false);
    polyline(c, live, w.x, ac.light, true);
  } else {
    polyline(c, still, w.x, ac.light, true);
  }
  const og::ParamLayout& lay = *po.layout;
  std::string label;
  if (sp.type == og::ProcType::Filter) {
    const og::ParamDesc& t = lay.params[lay.find("filter_type")];
    label = og::formatParam(t, sp.params[static_cast<size_t>(lay.find("filter_type"))]) + " " +
            og::formatParam(lay.params[lay.find("cutoff")], sp.params[static_cast<size_t>(lay.find("cutoff"))]);
  } else if (sp.type == og::ProcType::Comb) {
    label = og::formatParam(lay.params[lay.find("freq")], sp.params[static_cast<size_t>(lay.find("freq"))]);
  } else {
    static const char* const kVowels[] = {"A", "E", "I", "O", "U"};  // the formant slot's order
    label = std::string("VOWEL ") + kVowels[std::clamp(static_cast<int>(std::lround(sp.params[0] * 4.0f)), 0, 4)];
  }
  fonts_.draw(c, Face::MonoBold, theme::kTiny, w.x + 2, w.y + 7, label, theme::text3);
  fonts_.draw(c, Face::Mono, theme::kTiny, xOfHz(1000.0) + 2, w.bottom() - 1, "1k", theme::text3);
}

void ChannelScreen::drawRingGraph(Canvas& c, int ch, int slot, const Rect& r) {
  // Two periods of the gain the modulator applies (1 - mix + mix x wave).
  const og::ProcSlotPatch& sp = channel(ch).slots[static_cast<size_t>(slot)];
  const og::ProcOps& po = og::procOps(sp.type);
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  const og::PatchResources* res = resourcesOrNone();
  if (!po.shape) return;
  const Rect w{r.x + 2, r.y + 12, r.w - 4, r.h - 14};  // v0.99.35: under the ratio, which the curve's top crossed
  const float cy = static_cast<float>(w.y) + static_cast<float>(w.h) * 0.5f, half = static_cast<float>(w.h) * 0.5f - 1.0f;
  c.hline(w.x, w.right() - 1, static_cast<int>(cy), ac.line);
  og::ChannelView v;
  const float* p = view(ch, v) ? v.slot[static_cast<size_t>(slot)].data() : sp.params.data();
  std::vector<float> ys(static_cast<size_t>(w.w));
  for (int x = 0; x < w.w; ++x) {
    const float ph = 2.0f * static_cast<float>(x) / static_cast<float>(w.w);
    ys[static_cast<size_t>(x)] = cy - po.shape(p, *res, ph - std::floor(ph)) * half;
  }
  polyline(c, ys, w.x, ac.light, true);
  const og::ParamLayout& lay = *po.layout;
  const bool fixed = sp.params[static_cast<size_t>(lay.find("freq_mode"))] >= 0.5f;
  const char* key = fixed ? "freq" : "ratio";
  const std::string label = og::formatParam(lay.params[lay.find(key)], sp.params[static_cast<size_t>(lay.find(key))]);
  fonts_.draw(c, Face::MonoBold, theme::kTiny, w.x + 2, r.y + 9, label, theme::text3);
}

void ChannelScreen::drawShaperGraph(Canvas& c, int ch, int slot, const Rect& r) {
  // Left: the transfer curve (input across, output up) over the straight
  // line; right: one period of a full-scale sine through it.
  const og::ProcSlotPatch& sp = channel(ch).slots[static_cast<size_t>(slot)];
  const og::ProcOps& po = og::procOps(sp.type);
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  const og::PatchResources* res = resourcesOrNone();
  if (!po.shape) return;
  og::ChannelView v;
  const float* p = view(ch, v) ? v.slot[static_cast<size_t>(slot)].data() : sp.params.data();
  // v0.93: the box fits a tall panel as well (the sine keeps >= 40 % of the width).
  const int side = std::min(r.h - 16, r.w * 2 / 5);
  const Rect box{r.x + 4, r.y + (r.h - side) / 2, side, side};
  const float bx = static_cast<float>(box.x), by = static_cast<float>(box.y);
  const float bw = static_cast<float>(box.w - 1), bh = static_cast<float>(box.h - 1);
  c.strokeRound(box, 2, theme::line2);
  c.line(bx, by + bh, bx + bw, by, theme::text3, 0.6f);
  std::vector<float> ys(static_cast<size_t>(box.w));
  for (int x = 0; x < box.w; ++x) {
    const float in = -1.0f + 2.0f * static_cast<float>(x) / bw;
    ys[static_cast<size_t>(x)] = by + bh * 0.5f - std::clamp(po.shape(p, *res, in), -1.0f, 1.0f) * bh * 0.5f;
  }
  polyline(c, ys, box.x, ac.light, true);
  const Rect wv{box.right() + 8, r.y + 2, r.right() - box.right() - 12, r.h - 4};
  const float cy = static_cast<float>(wv.y) + static_cast<float>(wv.h) * 0.5f, half = static_cast<float>(wv.h) * 0.5f - 1.0f;
  c.hline(wv.x, wv.right() - 1, static_cast<int>(cy), ac.line);
  std::vector<float> in(static_cast<size_t>(wv.w)), out(static_cast<size_t>(wv.w));
  for (int x = 0; x < wv.w; ++x) {
    const float s = std::sin(6.2831853f * static_cast<float>(x) / static_cast<float>(wv.w));
    in[static_cast<size_t>(x)] = cy - s * half;
    out[static_cast<size_t>(x)] = cy - std::clamp(po.shape(p, *res, s), -1.0f, 1.0f) * half;
  }
  polyline(c, in, wv.x, theme::text3, false);
  polyline(c, out, wv.x, ac.light, true);
}

void ChannelScreen::drawImgFltGraph(Canvas& c, int ch, int slot, const Rect& r) {
  // The picture the bands read (top = high), with where it reads now.
  const og::ProcSlotPatch& sp = channel(ch).slots[static_cast<size_t>(slot)];
  const og::ParamLayout& lay = *og::procOps(sp.type).layout;
  const og::PatchResources* res = synth_ ? synth_->resources() : nullptr;
  const og::ImageGrid* g = res ? res->image(static_cast<int>(sp.params[static_cast<size_t>(lay.find("image"))])) : nullptr;
  const Rect w{r.x + 2, r.y + 2, r.w - 4, r.h - 4};
  if (!g || g->empty()) {
    fonts_.draw(c, Face::Text, theme::kBody, r.x + 100, r.y + 18, tr("ch.no_image"), theme::text3);
    return;
  }
  drawPicture(c, *g, w);
  og::ChannelView v;
  if (view(ch, v) && v.slotPos[static_cast<size_t>(slot)] >= 0.0f) {
    const int x = w.x + static_cast<int>(std::clamp(v.slotPos[static_cast<size_t>(slot)], 0.0f, 1.0f) * static_cast<float>(w.w - 1));
    c.glow({x, w.y, 1, w.h}, 0, theme::highlight, 1, 0.4f);
    c.vline(x, w.y, w.bottom() - 1, theme::highlight);
  }
}

// --- AMP -----------------------------------------------------------------------

void ChannelScreen::drawAmpGraph(Canvas& c, int ch, const Rect& r) {
  // The amp envelope at full velocity with the master ADSR (UI_SPEC 7.6),
  // with the sounding voice's position (env_graph.h).
  const og::Patch& p = patch();
  EnvGraph g;
  g.env = &p.channels[static_cast<size_t>(ch)].amp.env;
  g.adsr = &p.masterAdsr;
  g.tempo = synth_ ? synth_->tempo() : 120.0;
  g.accent = theme::accentFor(channelColor(ch));
  g.title = "AMP ENV";
  og::ChannelView v;
  if (view(ch, v) && v.envSegment >= 0) {
    g.liveSegment = v.envSegment;
    g.liveFraction = v.envFraction;
    g.liveValue = v.envLevel;
    g.liveSustain = v.envSustain;
  }
  drawEnvelopeGraph(c, fonts_, g, r);
}

}  // namespace og::ui
