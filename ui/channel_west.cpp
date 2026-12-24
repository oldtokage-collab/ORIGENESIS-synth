// The WEST screen (v0.96.2; devdocs/ui_mockups/Mode_WEST, UI_SPEC 7.2).
// Top of the panel: the folder's input -> output curve (FOLD, SYMMETRY,
// STAGES as set) and one cycle of the primary wave (grey) with what the
// folder makes of it (white, glowing). Below: the MOD OSC's wave (amber, dark
// while FM and AM are 0) with its ratio or frequency, the gate's decay curve
// with a white line where the last strike is now, and a meter of how far the
// gate is open (the newest sounding voice).
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "channel.h"
#include "core/dsp_util.h"
#include "core/params.h"
#include "i18n.h"
#include "modes/mode.h"
#include "modes/west.h"
#include "viz_data.h"

namespace og::ui {

namespace {

constexpr Rect kWestPanel{66, kHeaderH + 5, 130, 110};
constexpr Rect kWestTable{200, kHeaderH + 5, 113, 110};  // the values (11 rows)
constexpr Rect kCurve{70, kHeaderH + 19, 50, 50};        // input -> output
constexpr Rect kWave{124, kHeaderH + 19, 68, 50};        // one cycle
constexpr Rect kMod{70, kHeaderH + 93, 38, 14};          // the MOD OSC's wave
constexpr Rect kGate{127, kHeaderH + 90, 44, 20};        // the decay curve
constexpr Rect kMeter{177, kHeaderH + 81, 13, 24};       // OPEN + the strike

Color channelColor(int ch) { return ch == 0 ? theme::chA : ch == 1 ? theme::chB : theme::chC; }
float param(const og::ChannelPatch& cp, const char* key) {
  const int i = og::modeOps(cp.mode).layout->find(key);
  return i >= 0 ? cp.params[static_cast<size_t>(i)] : 0.0f;
}

}  // namespace

void ChannelScreen::drawWest(Canvas& c, int ch) {
  const og::ChannelPatch& cp = channel(ch);
  const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  const float fold = param(cp, "fold"), sym = param(cp, "symmetry"), shape = param(cp, "shape");
  const int stages = static_cast<int>(std::lround(param(cp, "stages")));
  const float fm = param(cp, "fm"), am = param(cp, "am");
  const bool fixed = param(cp, "mod_track") >= 0.5f;
  const float open = param(cp, "open"), strike = param(cp, "strike"), decay = param(cp, "decay_ms");
  char buf[64];

  c.fillRound(kWestPanel, 4, ac.bg2);
  c.strokeRound(kWestPanel, 4, ac.line);

  // The heading: FOLD · SYM · ST.
  std::snprintf(buf, sizeof buf, "FOLD %.2f · SYM %+.2f · ST %d", static_cast<double>(fold), static_cast<double>(sym), stages);
  fonts_.draw(c, Face::Mono, theme::kTiny, kWestPanel.x + 5, kWestPanel.y + 9,
              fitText(fonts_, Face::Mono, theme::kTiny, buf, kWestPanel.w - 8), ac.light);

  auto box = [&](const Rect& r) {
    c.fillRound(r, 3, theme::bg, 0.45f);
    c.strokeRound(r, 3, ac.line);
  };
  // Input -> output: the folder's curve over the input -1..1.
  box(kCurve);
  c.hline(kCurve.x + 1, kCurve.right() - 2, kCurve.y + kCurve.h / 2, ac.line, 0.5f);
  c.vline(kCurve.x + kCurve.w / 2, kCurve.y + 1, kCurve.bottom() - 2, ac.line, 0.5f);
  c.setClip(kCurve);
  {
    const float x0 = static_cast<float>(kCurve.x + 2), w = static_cast<float>(kCurve.w - 5);
    const float mid = static_cast<float>(kCurve.y) + static_cast<float>(kCurve.h - 1) * 0.5f, amp = static_cast<float>(kCurve.h - 7) * 0.5f;
    float px = 0.0f, py = 0.0f;
    const int n = 3 * (kCurve.w - 5);
    for (int i = 0; i <= n; ++i) {
      const float t = static_cast<float>(i) / static_cast<float>(n);
      const float x = x0 + w * t, y = mid - amp * og::westFold(t * 2.0f - 1.0f, fold, sym, stages);
      if (i > 0) c.line(px, py, x, y, ac.main);
      px = x;
      py = y;
    }
  }
  // One cycle: the primary wave (grey) and the folded one (white).
  c.setClip(kBody);
  box(kWave);
  c.setClip(kWave);
  {
    const float x0 = static_cast<float>(kWave.x + 2), w = static_cast<float>(kWave.w - 5);
    const float mid = static_cast<float>(kWave.y) + static_cast<float>(kWave.h - 1) * 0.5f, amp = static_cast<float>(kWave.h - 9) * 0.5f;
    const int n = 2 * (kWave.w - 5);
    for (int pass = 0; pass < 3; ++pass) {  // grey, the glow, white
      float px = 0.0f, py = 0.0f;
      for (int i = 0; i <= n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(n);
        const float in = westPrimaryAt(t, shape);
        const float x = x0 + w * t, y = mid - amp * (pass == 0 ? in : og::westFold(in, fold, sym, stages));
        if (i > 0) {
          if (pass == 0) c.line(px, py, x, y, theme::text3, 0.7f);
          else if (pass == 1) c.line(px, py, x, y, theme::text, 0.18f, 2.5f);
          else c.line(px, py, x, y, theme::highlight);
        }
        px = x;
        py = y;
      }
    }
  }
  c.setClip(kBody);
  // The captions under the two pictures.
  fonts_.draw(c, Face::Text, theme::kTiny, kCurve.x + 1, kCurve.bottom() + 8,
              fitText(fonts_, Face::Text, theme::kTiny, tr("ch.west_in_out"), kCurve.w), theme::text3);
  fonts_.draw(c, Face::Text, theme::kTiny, kWave.x + 1, kWave.bottom() + 8,
              fitText(fonts_, Face::Text, theme::kTiny, tr("ch.west_legend"), kWave.w), theme::text3);

  // MOD OSC: its ratio or frequency, two cycles of its wave, what it moves.
  const bool modOn = fm > 0.0f || am > 0.0f;
  const std::string mv = og::formatParam(lay.params[lay.find(fixed ? "mod_freq" : "mod_ratio")], param(cp, fixed ? "mod_freq" : "mod_ratio"));
  std::snprintf(buf, sizeof buf, "MOD %s", mv.c_str());
  fonts_.draw(c, Face::Mono, theme::kTiny, kMod.x, kMod.y - 5, buf, theme::text2);
  {
    const int wave = static_cast<int>(std::lround(param(cp, "mod_wave")));
    const float mid = static_cast<float>(kMod.y) + static_cast<float>(kMod.h - 1) * 0.5f, amp = static_cast<float>(kMod.h - 3) * 0.5f;
    float px = 0.0f, py = 0.0f;
    const int n = 2 * kMod.w;
    for (int i = 0; i <= n; ++i) {
      const float t = static_cast<float>(i) / static_cast<float>(n);
      const float x = static_cast<float>(kMod.x) + static_cast<float>(kMod.w - 1) * t, y = mid - amp * westModAt(wave, t * 2.0f);
      if (i > 0) c.line(px, py, x, y, theme::arp, modOn ? 1.0f : 0.3f);
      px = x;
      py = y;
    }
    fonts_.draw(c, Face::MonoBold, theme::kTiny, kMod.right() + 2, kMod.y + kMod.h / 2 + 3, fm > 0.0f || am <= 0.0f ? "FM→" : "AM→",
                modOn ? theme::arp : theme::text3);
  }

  // The gate: after a strike it falls from OPEN + STRIKE towards OPEN.
  og::ModeDisplay d;
  const bool live = shown(ch, d);
  static const char* const kLpg[3] = {"VCA", "LPF", "BOTH"};
  std::snprintf(buf, sizeof buf, "LPG · %s", kLpg[std::clamp(static_cast<int>(std::lround(param(cp, "lpg_mode"))), 0, 2)]);
  fonts_.draw(c, Face::Mono, theme::kTiny, kGate.x, kGate.y - 2, buf, theme::text2);
  {
    const float top = std::min(1.0f, open + strike), span = decay * 0.0015f;  // 1.5 x DECAY across
    const float base = static_cast<float>(kGate.bottom() - 1), h = static_cast<float>(kGate.h - 3);
    float px = 0.0f, py = 0.0f, v = top;
    for (int i = 0; i < kGate.w; ++i) {
      if (i > 0) v = og::westGateFall(v, std::min(open, top), span / static_cast<float>(kGate.w - 1), decay, 8);  // one column on
      const float x = static_cast<float>(kGate.x + i), y = base - h * v;
      c.vline(kGate.x + i, static_cast<int>(std::lround(y)), kGate.bottom() - 1, ac.main, 0.22f);
      if (i > 0) c.line(px, py, x, y, ac.main);
      px = x;
      py = y;
    }
    c.hline(kGate.x, kGate.right() - 1, kGate.bottom() - 1, ac.line);
    if (live && strike > 0.0f) {  // where the last strike is now
      const int x = kGate.x + static_cast<int>(std::lround(std::min(d.value2 / span, 1.0f) * static_cast<float>(kGate.w - 1)));
      c.vline(x, kGate.y + 1, kGate.bottom() - 1, theme::highlight);
    }
  }
  // The meter: how far the gate is open now (as set while nothing sounds).
  {
    const float v = std::clamp(live ? d.value : open, 0.0f, 1.0f);
    c.fillRound(kMeter, 2, theme::bg, 0.45f);
    const int fill = static_cast<int>(std::lround(v * static_cast<float>(kMeter.h - 2)));
    if (fill > 0) c.fillRect({kMeter.x + 1, kMeter.bottom() - 1 - fill, kMeter.w - 2, fill}, ac.main, live ? 0.95f : 0.6f);
    c.strokeRound(kMeter, 2, ac.line);
    const int w = fonts_.width(Face::Mono, theme::kTiny, "OPEN");
    fonts_.draw(c, Face::Mono, theme::kTiny, kMeter.x + kMeter.w / 2 - w / 2, kMeter.bottom() + 7, "OPEN", theme::text3);
  }

  drawRows(c, ch, kWestTable);
}

}  // namespace og::ui
