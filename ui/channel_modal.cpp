// The MODAL screen (v0.96.3; devdocs/ui_mockups/Mode_MODAL, UI_SPEC 7.2).
// The heading (material · exciter · resonances), the material chips, the
// resonances as bars over their frequency ratio (log): dark = the level a
// strike gives them, bright = their level now (the newest sounding voice),
// the lowest in white; below, where the sound is picked up (POSITION).
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "channel.h"
#include "core/params.h"
#include "i18n.h"
#include "modes/modal.h"
#include "modes/mode.h"

namespace og::ui {

namespace {

constexpr Rect kModalPanel{66, kHeaderH + 5, 130, 110};
constexpr Rect kModalTable{200, kHeaderH + 5, 113, 110};
constexpr Rect kBars{72, kHeaderH + 31, 118, 50};
constexpr Rect kPos{108, kHeaderH + 96, 80, 5};

Color channelColor(int ch) { return ch == 0 ? theme::chA : ch == 1 ? theme::chB : theme::chC; }

}  // namespace

void ChannelScreen::drawModal(Canvas& c, int ch) {
  const og::ChannelPatch& cp = channel(ch);
  const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  auto idx = [&](const char* key) { return static_cast<size_t>(lay.find(key)); };
  constexpr int kMats = og::kModalMaterialCount;  // v0.99.18: PIANO
  static const char* const kMat[] = {"STRING", "BAR", "PLATE", "BELL", "GLASS", "DRUM", "TUBE", "PIANO"};
  static const char* const kChip[] = {"STR", "BAR", "PLT", "BEL", "GLS", "DRM", "TUB", "PNO"};
  static_assert(std::size(kMat) == kMats && std::size(kChip) == kMats, "a name and a chip for every material");
  static const char* const kExc[3] = {"MALLET", "NOISE", "BOW"};
  const int material = std::clamp(static_cast<int>(std::lround(cp.params[idx("material")])), 0, kMats - 1);
  const int exciter = std::clamp(static_cast<int>(std::lround(cp.params[idx("exciter")])), 0, 2);
  const int modes = 8 * (std::clamp(static_cast<int>(std::lround(cp.params[idx("modes")])), 0, 3) + 1);
  char buf[64];

  c.fillRound(kModalPanel, 4, ac.bg2);
  c.strokeRound(kModalPanel, 4, ac.line);

  std::snprintf(buf, sizeof buf, "%s · %s · %d MODES", kMat[material], kExc[exciter], modes);
  fonts_.draw(c, Face::Mono, theme::kTiny, kModalPanel.x + 5, kModalPanel.y + 9,
              fitText(fonts_, Face::Mono, theme::kTiny, buf, kModalPanel.w - 8), ac.light);

  // The chips: all eight across the panel, the material in the accent.
  {
    int total = 0;
    int w[kMats];
    for (int i = 0; i < kMats; ++i) total += w[i] = fonts_.width(Face::MonoBold, theme::kTiny, kChip[i]);
    const int room = kModalPanel.w - 5 - total;  // shared between the chips as padding
    int x = kModalPanel.x + 3;
    for (int i = 0; i < kMats; ++i) {
      const int pad = std::max(0, (room * (i + 1)) / kMats - (room * i) / kMats);
      const Rect r{x, kModalPanel.y + 13, w[i] + pad, 9};
      if (i == material) c.fillRound(r, 2, ac.main);
      else c.strokeRound(r, 2, ac.line);
      fonts_.draw(c, Face::MonoBold, theme::kTiny, r.x + (pad + 1) / 2, r.y + 7, kChip[i], i == material ? theme::bg : theme::text2);
      x += r.w;
    }
  }

  // The resonances. The picture is for C4 (the ratios do not depend on the
  // key; high keys lose the resonances above the band).
  og::ModeDisplay d;
  const bool live = shown(ch, d);
  std::array<float, og::kMaxModeParams> prm = cp.params;
  if (live) prm[idx("position")] = std::clamp(d.value, 0.0f, 1.0f);  // as modulated (the tilt)
  float ratio[og::kModalMaxModes], gain[og::kModalMaxModes];
  const int n = og::modalPicture(prm.data(), 60.0, 48000.0, ratio, gain);
  const int base = kBars.bottom() - 1;
  c.hline(kBars.x, kBars.right() - 1, base, ac.line);
  if (n > 0) {
    float top = 0.0f;
    for (int k = 0; k < n; ++k) top = std::max(top, std::fabs(gain[k]));
    const float lo = std::log(ratio[0]), span = std::max(std::log(ratio[n - 1]) - lo, 0.7f);
    const float h = static_cast<float>(kBars.h - 3);
    for (int k = 0; k < n; ++k) {
      const int x = kBars.x + 1 + static_cast<int>(std::lround((std::log(ratio[k]) - lo) / span * static_cast<float>(kBars.w - 4)));
      const float full = std::fabs(gain[k]) / std::max(top, 1e-6f);
      const int hd = static_cast<int>(std::lround(full * h));
      if (hd > 0) c.vline(x, base - hd, base - 1, ac.main, 0.3f);
      const float lvl = live ? (k < 16 ? d.grainPos[static_cast<size_t>(k)] : d.grainLen[static_cast<size_t>(k - 16)]) : 0.0f;
      const int hn = static_cast<int>(std::lround(std::min(lvl, 1.0f) * full * h));
      if (hn > 0) {
        const Color col = k == 0 ? theme::highlight : ac.light;
        c.vline(x, base - hn, base - 1, col);
        if (k == 0) c.vline(x + 1, base - hn, base - 1, col);
      } else if (!live && k == 0 && hd > 0) {
        c.vline(x, base - hd, base - 1, theme::highlight, 0.6f);
      }
    }
    std::snprintf(buf, sizeof buf, "×%.3g", static_cast<double>(ratio[0]));
    fonts_.draw(c, Face::Mono, theme::kTiny, kBars.x, base + 8, buf, theme::text3);
    std::snprintf(buf, sizeof buf, "×%.3g", static_cast<double>(ratio[n - 1]));
    fonts_.draw(c, Face::Mono, theme::kTiny, kBars.right() - fonts_.width(Face::Mono, theme::kTiny, buf), base + 8, buf, theme::text3);
  }

  // POSITION: from the edge to the centre.
  {
    const float pos = prm[idx("position")];
    fonts_.draw(c, Face::Mono, theme::kTiny, kModalPanel.x + 5, kPos.y + 5, "POSITION", theme::text2);
    c.fillRound(kPos, 2, theme::bg, 0.6f);
    c.strokeRound(kPos, 2, ac.line);
    for (int i = 0; i <= 4; ++i) c.vline(kPos.x + 2 + i * (kPos.w - 5) / 4, kPos.bottom() + 1, kPos.bottom() + 2, theme::text3);
    const int x = kPos.x + 2 + static_cast<int>(std::lround(pos * static_cast<float>(kPos.w - 5)));
    c.fillRound({x - 2, kPos.y - 2, 5, kPos.h + 4}, 2, theme::highlight);
    const std::string e = tr("ch.modal_edge"), m = tr("ch.modal_centre");
    fonts_.draw(c, Face::Text, theme::kTiny, kPos.x, kPos.bottom() + 10, e, theme::text3);
    fonts_.draw(c, Face::Text, theme::kTiny, kPos.right() - fonts_.width(Face::Text, theme::kTiny, m), kPos.bottom() + 10, m, theme::text3);
  }

  drawRows(c, ch, kModalTable);
}

}  // namespace og::ui
