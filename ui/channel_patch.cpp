// The AMP page's last rows (v0.99.35, UI_SPEC 7.6): VOICES, MONO and GAIN of
// the whole patch, the same from A, B and C. The values, their steps and
// names are the Web Editor's (assets/web/panel.js, buildPatchCommonBar) and
// go through the same Synth functions.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "channel.h"
#include "i18n.h"
#include "modes/grand.h"

namespace og::ui {

namespace {

constexpr Rect kPanel{68, kHeaderH + 5, 150, 100};

const char* const kMonoNames[] = {"LEGATO", "RETRIGGER"};

const og::ParamDesc kDescs[] = {
    og::labelled(og::pInt("voices", 1.0f, static_cast<float>(og::config::kMaxVoices), 8.0f), "VOICES"),
    og::labelled(og::pEnum("mono_mode", kMonoNames, 2, 0.0f), "MONO"),
    og::labelled(og::pFloat("gain_db", -60.0f, 12.0f, 0.0f), "GAIN", og::ParamUnit::Db, 0.5f, 3.0f),
};

}  // namespace

const og::ParamDesc& ChannelScreen::patchDesc(int index) { return kDescs[std::clamp(index, 0, PatchFieldCount - 1)]; }

float ChannelScreen::patchValue(int index) const {
  const og::Patch& p = patch();
  if (index == PatchVoices) return static_cast<float>(p.voice.voices);
  if (index == PatchMono) return static_cast<float>(p.voice.monoMode);
  return p.gainDb;
}

bool ChannelScreen::patchRowUnused(const Row& r) const {
  return r.kind == Row::PatchCommon && r.index == PatchMono && patch().voice.voices != 1;
}

void ChannelScreen::setPatchValue(int index, float v) {
  if (patchRowUnused({Row::PatchCommon, index})) return;  // MONO with two voices or more: the picture says why
  const og::ParamDesc& d = patchDesc(index);
  v = std::clamp(v, d.min, d.max);
  if (index == PatchVoices) {
    if (synth_) synth_->setPatchVoices(static_cast<int>(std::lround(v)));
    else local_.voice.voices = static_cast<int>(std::lround(v));
  } else if (index == PatchMono) {
    const og::MonoMode m = v >= 0.5f ? og::MonoMode::Retrigger : og::MonoMode::Legato;
    if (synth_) synth_->setPatchMonoMode(m);
    else local_.voice.monoMode = m;
  } else {
    if (synth_) synth_->setPatchGainDb(v);
    else local_.gainDb = v;
  }
}

bool ChannelScreen::patchRowSelected(int ch, int* index) const {
  const State& s = st_[static_cast<size_t>(ch)];
  if (s.page != 3 || s.focus != Focus::Body) return false;
  const std::vector<Row> rs = rows(ch);
  if (s.row < 0 || s.row >= static_cast<int>(rs.size()) || rs[static_cast<size_t>(s.row)].kind != Row::PatchCommon) return false;
  if (index) *index = rs[static_cast<size_t>(s.row)].index;
  return true;
}

void ChannelScreen::drawPatchGraph(Canvas& c, int ch, const Rect& r) {
  // The voices asked for and the voices that sound, side by side, and what
  // the chosen value does.
  int sel = 0;
  patchRowSelected(ch, &sel);
  const theme::Accent ac = theme::accentFor(ch == 0 ? theme::chA : ch == 1 ? theme::chB : theme::chC);
  const int tw = fonts_.draw(c, Face::MonoBold, theme::kTiny, r.x + 5, r.y + 9, "PATCH", ac.light);
  fonts_.draw(c, Face::Text, theme::kTiny, r.x + 5 + tw + 4, r.y + 9, tr("ch.pc_all"), theme::text2);

  const int want = patch().voice.voices;
  const int got = synth_ ? synth_->voiceCount() : want;
  const bool less = got < want;
  bool grand = false;  // GRAND's own limit, not the weight
  for (const og::ChannelPatch& cp : patch().channels) grand |= cp.enabled && cp.mode == og::SynthMode::Grand;
  grand = grand && got == og::grand::kMaxVoices;
  auto number = [&](int x, int w, const char* label, const std::string& what, int v, Color col) {
    fonts_.draw(c, Face::Mono, theme::kTiny, x, r.y + 22, label, theme::text2);
    const std::string n = std::to_string(v);
    const int nw = fonts_.draw(c, Face::MonoBold, theme::kBody, x, r.y + 35, n, col);
    fonts_.draw(c, Face::Text, theme::kTiny, x + nw + 4, r.y + 35, fitText(fonts_, Face::Text, theme::kTiny, what, w - nw - 4), theme::text3);
  };
  number(r.x + 5, 66, "VOICES", tr("ch.pc_wanted"), want, theme::text);
  number(r.x + 76, 70, "MAX VOICES", tr("ch.pc_sounding"), got, less ? theme::arp : theme::text);
  // Sixteen cells: filled = sound, framed = asked for but not to be had.
  for (int i = 0; i < og::config::kMaxVoices; ++i) {
    const Rect b{r.x + 5 + i * 9 - i / 4, r.y + 40, 7, 6};
    if (i < got) c.fillRect(b, ac.main);
    else if (i < want) c.strokeRound(b, 1, theme::arp);
    else c.strokeRound(b, 1, theme::line2);
  }
  std::string t;
  if (sel == PatchVoices)
    t = !less ? tr("ch.pc_voices") : grand ? tr("ch.pc_grand") : trf("ch.pc_heavy", {std::to_string(got)});
  else if (sel == PatchMono)
    t = want != 1 ? tr("ch.pc_mono_needs") : tr(patch().voice.monoMode == og::MonoMode::Legato ? "ch.pc_legato" : "ch.pc_retrig");
  else
    t = tr("ch.pc_gain");
  int y = r.y + 60;
  for (const std::string& l : wrapText(fonts_, Face::Text, theme::kSmall, t, r.w - 10, 4)) {
    fonts_.draw(c, Face::Text, theme::kSmall, r.x + 5, y, l,
                (less && sel == PatchVoices) || (want != 1 && sel == PatchMono) ? theme::arp : theme::text);
    y += 11;
  }
}

}  // namespace og::ui
