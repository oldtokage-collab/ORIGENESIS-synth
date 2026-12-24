// The GRAND screen: the piano from above. The strings run from the keyboard to the bridge on
// the soundboard, long in the bass, short in the treble. A key that is played lights with the
// strength of its strike, the hammer shows for a moment, the string swings as loud as it sounds
// (every sounding voice, ModeDisplay::headLevel), and the soundboard moves in rings from where
// the string meets it. Below, what the selected knob does.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <string>

#include "channel.h"
#include "core/params.h"
#include "i18n.h"
#include "modes/grand.h"
#include "modes/mode.h"
#include "viz_data.h"
#include "widgets.h"

namespace og::ui {

namespace {

constexpr Rect kGrandPanel{66, kHeaderH + 5, 130, 110};
constexpr Rect kGrandTable{200, kHeaderH + 5, 113, 110};
constexpr Rect kPlan{70, kHeaderH + 18, 122, 61};             // the case, the keyboard below it
constexpr Rect kKeyboard{70, kHeaderH + 18 + 61, 122, 11};
constexpr float kTwoPi = 6.2831853f;

Color channelColor(int ch) { return ch == 0 ? theme::chA : ch == 1 ? theme::chB : theme::chC; }

// One sounding string, in pixels.
struct Struck {
  float x, y;        // where it meets the soundboard
  float level, vel, age, high;  // high: 0 at A0, 1 at C8
  int key;
  bool held;
};

}  // namespace

void ChannelScreen::drawGrand(Canvas& c, int ch) {
  const og::ChannelPatch& cp = channel(ch);
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  const GrandPlan& plan = grandPlan();
  const float bright = cp.params[og::grand::kBright], hammer = cp.params[og::grand::kHammer], body = cp.params[og::grand::kBody];
  const float t = static_cast<float>(std::fmod(nowMs_, 1.0e6) * 0.001);
  const auto px = [](float x) { return static_cast<float>(kPlan.x) + x * static_cast<float>(kPlan.w - 1); };
  const auto py = [](float y) { return static_cast<float>(kPlan.y) + y * static_cast<float>(kPlan.h - 1); };

  c.fillRound(kGrandPanel, 4, ac.bg2);
  c.strokeRound(kGrandPanel, 4, ac.line);

  og::ModeDisplay d;
  Struck on[og::ModeDisplay::kMaxHeads];
  int n = 0;
  std::string names;
  if (shown(ch, d)) {
    for (int i = 0; i < std::min(d.heads, og::ModeDisplay::kMaxHeads); ++i) {
      const size_t k = static_cast<size_t>(i);
      const int key = std::clamp(d.headNote[k] + cp.transpose, og::grand::kFirstKey, og::grand::kLastKey) - og::grand::kFirstKey;
      const Struck s{px(plan.x[static_cast<size_t>(key)]), py(plan.end[static_cast<size_t>(key)]), std::clamp(d.headLevel[k], 0.0f, 1.0f),
                 std::clamp(d.headVel[k], 0.0f, 1.0f), d.headAge[k], static_cast<float>(key) / 87.0f, key, d.headHeld[k]};
      int at = n++;  // by key, for the names
      for (; at > 0 && on[at - 1].key > key; --at) on[at] = on[at - 1];
      on[at] = s;
    }
    for (int i = 0; i < n; ++i)
      if (i == 0 || on[i].key != on[i - 1].key) names += (names.empty() ? "" : " ") + noteName(on[i].key + og::grand::kFirstKey);
  }

  // The heading: what sounds, and how many of the voices.
  {
    char buf[24];
    std::snprintf(buf, sizeof buf, "%d/%d", n, std::min(synth_ ? synth_->maxVoices() : patch().voice.voices, og::grand::kMaxVoices));
    const int w = fonts_.width(Face::Mono, theme::kTiny, buf);
    fonts_.draw(c, Face::Mono, theme::kTiny, kGrandPanel.right() - 5 - w, kGrandPanel.y + 9, buf, n > 0 ? ac.light : theme::text3);
    fonts_.draw(c, Face::Mono, theme::kTiny, kGrandPanel.x + 5, kGrandPanel.y + 9,
                fitText(fonts_, Face::Mono, theme::kTiny, names.empty() ? std::string("GRAND PIANO") : names, kGrandPanel.w - 14 - w),
                names.empty() ? theme::text2 : ac.light);
  }

  // The soundboard: rings from every sounding string's bridge, slow and wide from the bass.
  for (int gy = kPlan.y + 3; gy < kPlan.bottom() - 2; gy += 5) {
    for (int gx = kPlan.x + 3; gx < kPlan.right() - 2; gx += 5) {
      const float u = static_cast<float>(gx - kPlan.x) / static_cast<float>(kPlan.w - 1);
      if (static_cast<float>(gy) < py(grandRimY(u)) + 2.0f) continue;
      float v = 0.0f;
      for (int i = 0; i < n; ++i) {
        const Struck& s = on[i];
        if (s.level <= 0.02f) continue;
        const float dx = static_cast<float>(gx) - s.x, dy = static_cast<float>(gy) - s.y;
        const float dist = std::sqrt(dx * dx + dy * dy);
        const float wave = 34.0f - 24.0f * s.high, hz = 1.0f + 1.4f * s.high;
        v += s.level * std::exp(-dist * (1.0f / 26.0f)) * std::cos(kTwoPi * (dist / wave - hz * t));
      }
      v *= 0.6f + 0.8f * body;
      const float a = std::min(1.0f, std::fabs(v) * 1.5f);
      c.blend(gx, gy, ac.line, 0.9f);
      if (a > 0.06f) {
        c.blend(gx, gy, ac.light, a);
        if (v > 0.18f) c.blend(gx + 1, gy, ac.main, a * 0.8f), c.blend(gx, gy + 1, ac.main, a * 0.8f), c.blend(gx + 1, gy + 1, ac.main, a * 0.5f);
      }
    }
  }

  // The strings at rest: every fourth, and the bridge they end on.
  for (int k = 0; k < GrandPlan::kKeys; k += 4) {
    const float x = px(plan.x[static_cast<size_t>(k)]);
    c.line(x, py(plan.end[static_cast<size_t>(k)]), x, static_cast<float>(kPlan.bottom() - 1), theme::text3, 0.28f);
  }
  for (int k = 4; k < GrandPlan::kKeys; k += 4)
    c.line(px(plan.x[static_cast<size_t>(k - 4)]), py(plan.end[static_cast<size_t>(k - 4)]), px(plan.x[static_cast<size_t>(k)]),
           py(plan.end[static_cast<size_t>(k)]), ac.main, 0.45f);

  // The case.
  for (size_t i = 1; i < plan.rim.size(); ++i)
    c.line(px(plan.rim[i - 1].first), py(plan.rim[i - 1].second), px(plan.rim[i].first), py(plan.rim[i].second), theme::text2, 0.8f);

  // The struck strings.
  for (int i = 0; i < n; ++i) {
    const Struck& s = on[i];
    const float y1 = static_cast<float>(kPlan.bottom() - 1), len = y1 - s.y;
    const float amp = s.level * (4.6f - 2.6f * s.high);
    const float third = 0.5f * bright;  // BRIGHT: more of the higher partials
    const float w = kTwoPi * (5.0f + 3.0f * s.high) * t;
    constexpr int kSeg = 12;
    float lastX = s.x, lastE = 0.0f, lastY = s.y;
    for (int q = 1; q <= kSeg; ++q) {
      const float f = static_cast<float>(q) / kSeg, y = s.y + f * len;
      const float e = amp * std::sin(3.14159265f * f);
      const float x = s.x + e * std::cos(w) + third * amp * 0.6f * std::sin(9.42477796f * f) * std::cos(2.7f * w);
      if (amp > 0.5f) {  // how far it swings
        c.line(s.x - lastE, lastY, s.x - e, y, ac.main, 0.35f);
        c.line(s.x + lastE, lastY, s.x + e, y, ac.main, 0.35f);
      }
      c.line(lastX, lastY, x, y, s.level > 0.55f ? theme::highlight : ac.light, 0.45f + 0.55f * s.level);
      lastX = x, lastY = y, lastE = e;
    }
    c.fillRect({static_cast<int>(std::lround(s.x)) - 1, static_cast<int>(std::lround(s.y)) - 1, 3, 2}, ac.light, 0.4f + 0.6f * s.level);
    // The hammer, falling back within 0.2 s: broad and soft, or small and hard.
    const float gone = s.age * 5.0f;
    if (gone < 1.0f) {
      const int hw = hammer < 0.34f ? 7 : hammer < 0.67f ? 5 : 3;
      const Rect h{static_cast<int>(std::lround(s.x)) - hw / 2, static_cast<int>(std::lround(y1 - 0.12f * len)) - 1, hw, 3};
      const float a = (1.0f - gone) * (0.4f + 0.6f * s.vel);
      c.fillRound(h, 1, theme::highlight, a);
      c.glow(h, 1, ac.light, 2, 0.5f * a);
    }
  }

  // The keyboard.
  c.fillRect(kKeyboard, theme::keyWhite, 0.9f);
  const float whiteW = static_cast<float>(kKeyboard.w) / 52.0f;
  const auto whiteLeft = [&](float x) { return kKeyboard.x + static_cast<int>(std::lround((x - 0.5f / 52.0f) * static_cast<float>(kKeyboard.w))); };
  for (int k = 0; k < GrandPlan::kKeys; ++k)  // the octaves: a line before every C
    if ((k + og::grand::kFirstKey) % 12 == 0) c.vline(whiteLeft(plan.x[static_cast<size_t>(k)]), kKeyboard.y, kKeyboard.bottom() - 1, theme::keyBlack, 0.3f);
  for (int pass = 0; pass < 2; ++pass) {  // the white keys that are down below the black ones
    if (pass == 1)
      for (int k = 0; k < GrandPlan::kKeys; ++k)
        if (plan.black[static_cast<size_t>(k)])
          c.vline(static_cast<int>(px(plan.x[static_cast<size_t>(k)])), kKeyboard.y, kKeyboard.y + 6, theme::keyBlack);
    for (int i = 0; i < n; ++i) {
      const Struck& s = on[i];
      if (!s.held || plan.black[static_cast<size_t>(s.key)] != (pass == 1)) continue;
      const Rect r = pass == 1 ? Rect{static_cast<int>(px(plan.x[static_cast<size_t>(s.key)])) - 1, kKeyboard.y, 3, 7}
                               : Rect{whiteLeft(plan.x[static_cast<size_t>(s.key)]), kKeyboard.y, static_cast<int>(std::ceil(whiteW)), kKeyboard.h};
      c.fillRect(r, ac.main, 0.55f + 0.45f * s.vel);
    }
  }
  c.strokeRound({kKeyboard.x - 1, kKeyboard.y - 1, kKeyboard.w + 2, kKeyboard.h + 2}, 1, ac.line);

  // What the selected knob does (and since when: some act from the next strike).
  {
    static const char* const kHelp[] = {"ch.grand_bright", "ch.grand_hammer", "ch.grand_decay", "ch.grand_body",
                                        "ch.grand_motion", "ch.grand_noise", "ch.grand_width"};
    static_assert(std::size(kHelp) == og::grand::kParamCount, "a text for every knob");
    const State& s = st_[static_cast<size_t>(ch)];
    const char* key = "ch.grand_play";
    if (s.focus == Focus::Body) {
      const std::vector<Row> rs = rows(ch);
      if (s.row >= 0 && s.row < static_cast<int>(rs.size()) && rs[static_cast<size_t>(s.row)].kind == Row::Param &&
          rs[static_cast<size_t>(s.row)].index >= 0 && rs[static_cast<size_t>(s.row)].index < og::grand::kParamCount)
        key = kHelp[rs[static_cast<size_t>(s.row)].index];
    }
    int y = kKeyboard.bottom() + 9;
    for (const std::string& l : wrapText(fonts_, Face::Text, theme::kTiny, tr(key), kGrandPanel.w - 8, 2)) {
      fonts_.draw(c, Face::Text, theme::kTiny, kGrandPanel.x + 4, y, l, theme::text2);
      y += 9;
    }
  }

  drawRows(c, ch, kGrandTable);
}

}  // namespace og::ui
