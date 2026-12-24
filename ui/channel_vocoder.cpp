// The VOCODER screen (v0.96.4; devdocs/ui_mockups/Mode_VOCODER, UI_SPEC 7.2).
// The heading (bands · FORMANT), the chip of the modulator's source (lit "●"
// while it is above the GATE), the bands twice around a centre line: above,
// the levels the analysis reads from the modulator; below, the levels of the
// synthesized bands, moved sideways by FORMANT. FREEZE in amber while the
// bands are held.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "channel.h"
#include "core/params.h"
#include "i18n.h"
#include "modes/mode.h"
#include "modes/vocoder.h"

namespace og::ui {

namespace {

constexpr Rect kVocPanel{66, kHeaderH + 5, 130, 110};
constexpr Rect kVocTable{200, kHeaderH + 5, 113, 110};
constexpr int kBarsX = 72, kBarsW = 118;
constexpr int kCentreY = kHeaderH + 5 + 60;
constexpr int kUpH = 32, kDownH = 25;

Color channelColor(int ch) { return ch == 0 ? theme::chA : ch == 1 ? theme::chB : theme::chC; }

// -48 .. -6 dB -> 0 .. 1.
float barLevel(float x) { return std::clamp((20.0f * std::log10(std::max(x, 1e-5f)) + 48.0f) / 42.0f, 0.0f, 1.0f); }

std::string hzText(float hz) {
  char b[24];
  if (hz >= 1000.0f) {
    const float k = hz / 1000.0f;
    if (std::fabs(k - std::round(k)) < 0.05f) std::snprintf(b, sizeof b, "%d kHz", static_cast<int>(std::lround(k)));
    else std::snprintf(b, sizeof b, "%.1f kHz", static_cast<double>(k));
  } else {
    std::snprintf(b, sizeof b, "%d Hz", static_cast<int>(std::lround(hz)));
  }
  return b;
}

}  // namespace

void ChannelScreen::drawVocoder(Canvas& c, int ch) {
  const og::ChannelPatch& cp = channel(ch);
  const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  auto idx = [&](const char* key) { return static_cast<size_t>(lay.find(key)); };
  const int src = std::clamp(static_cast<int>(std::lround(cp.params[idx("source")])), 0, og::vocoder::kSourceCount - 1);
  const int bands = og::vocoder::bandCount(cp.params[idx("bands")]);
  const float lo = cp.params[idx("range_lo")], hi = std::max(cp.params[idx("range_hi")], lo * 1.5f);
  const bool frozen = cp.params[idx("freeze")] >= 0.5f;
  og::ModeDisplay d;
  const bool live = shown(ch, d) && d.bands == bands;
  const float formant = live ? d.value : cp.params[idx("formant")];  // as modulated (the tilt)
  char buf[64];

  c.fillRound(kVocPanel, 4, ac.bg2);
  c.strokeRound(kVocPanel, 4, ac.line);

  // The heading.
  {
    const int f = static_cast<int>(std::lround(formant));
    if (f < 0) std::snprintf(buf, sizeof buf, "%d BANDS · FMT −%d", bands, -f);
    else std::snprintf(buf, sizeof buf, "%d BANDS · FMT %s%d", bands, f > 0 ? "+" : "", f);
    fonts_.draw(c, Face::Mono, theme::kTiny, kVocPanel.x + 5, kVocPanel.y + 9, buf, ac.light);
  }
  // The chip: where the modulator comes from; a CH in that channel's colour.
  const bool noMic = src == og::vocoder::kMic && micState_ < 0;
  const Color srcColor = src >= og::vocoder::kChA ? channelColor(src - og::vocoder::kChA) : theme::chB;
  {
    static const char* const kSrc[og::vocoder::kSourceCount] = {"MIC", "SAMPLE", "CH A", "CH B", "CH C"};
    const bool lit = live && d.gateOpen && !noMic;
    std::string text = noMic ? tr("ch.vocoder_no_mic") : std::string(lit ? "● " : "") + kSrc[src];
    const Face face = noMic ? Face::Text : Face::MonoBold;
    const int w = fonts_.width(face, theme::kTiny, text) + 6;
    const Rect r{kVocPanel.right() - 3 - w, kVocPanel.y + 2, w, 9};
    if (noMic) {
      c.strokeRound(r, 2, ac.line);
      fonts_.draw(c, face, theme::kTiny, r.x + 3, r.y + 7, text, theme::text3);
    } else {
      c.fillRound(r, 2, srcColor, lit ? 1.0f : 0.55f);
      fonts_.draw(c, face, theme::kTiny, r.x + 3, r.y + 7, text, theme::bg);
    }
  }
  fonts_.draw(c, Face::Text, theme::kTiny, kVocPanel.x + 5, kVocPanel.y + 20, tr("ch.vocoder_in"), srcColor);
  if (frozen) {
    const int w = fonts_.width(Face::MonoBold, theme::kTiny, "FREEZE");
    fonts_.draw(c, Face::MonoBold, theme::kTiny, kVocPanel.right() - 5 - w, kVocPanel.y + 20, "FREEZE", theme::arp);
  }

  // The bands: left low, right high.
  const float pitch = static_cast<float>(kBarsW) / static_cast<float>(bands);
  const int bw = std::max(2, static_cast<int>(pitch) - 1);
  const float octaves = std::log2(hi / lo);
  const float shift = formant / 12.0f * pitch * static_cast<float>(bands - 1) / std::max(octaves, 0.5f);
  c.hline(kBarsX - 2, kBarsX + kBarsW, kCentreY, ac.line);
  c.setClip({kVocPanel.x + 2, kVocPanel.y + 2, kVocPanel.w - 4, kVocPanel.h - 4});
  for (int k = 0; k < bands; ++k) {
    const int x = kBarsX + static_cast<int>(std::lround(pitch * static_cast<float>(k)));
    const float in = live ? barLevel(d.bandIn[static_cast<size_t>(k)]) : 0.0f;
    const int hu = std::max(1, static_cast<int>(std::lround(in * static_cast<float>(kUpH))));
    c.fillRound({x, kCentreY - 1 - hu, bw, hu}, 1, srcColor, frozen ? 0.9f : 0.35f + 0.65f * in);
    const float out = live ? barLevel(d.bandOut[static_cast<size_t>(k)]) : 0.0f;
    const int hd = std::max(1, static_cast<int>(std::lround(out * static_cast<float>(kDownH))));
    const Rect r{x + static_cast<int>(std::lround(shift)), kCentreY + 2, bw, hd};
    if (hd > 3) c.glow(r, 1, ac.main, 2, 0.25f);
    c.fillRound(r, 1, hd > 1 ? ac.light : ac.main, 0.4f + 0.6f * out);
  }
  c.setClip(kBody);
  fonts_.draw(c, Face::Text, theme::kTiny, kVocPanel.x + 5, kVocPanel.y + 99, tr("ch.vocoder_out"), ac.light);
  const std::string l = hzText(lo), h = hzText(hi);
  fonts_.draw(c, Face::Mono, theme::kTiny, kVocPanel.x + 5, kVocPanel.y + 107, l, theme::text3);
  fonts_.draw(c, Face::Mono, theme::kTiny, kVocPanel.right() - 5 - fonts_.width(Face::Mono, theme::kTiny, h), kVocPanel.y + 107, h,
              theme::text3);

  drawRows(c, ch, kVocTable);
}

}  // namespace og::ui
