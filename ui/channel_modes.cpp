// The CH screens of WT, ADD, GRAN, SAMP, TAPE, IMG and VOICE (v0.90,
// UI_SPEC 7.2 / 7.3): their graphs, which follow the sounding voice, and the
// VOICE screen with the lyrics band, the vowel chart and the lyrics entry.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "channel.h"
#include "i18n.h"
#include "core/lyrics.h"
#include "core/resources.h"
#include "modes/additive.h"
#include "modes/mode.h"
#include "viz_data.h"

namespace og::ui {

namespace {

Color channelColor(int ch) { return ch == 0 ? theme::chA : ch == 1 ? theme::chB : theme::chC; }
const og::ParamLayout& layoutOf(const og::ChannelPatch& cp) { return *og::modeOps(cp.mode).layout; }
float param(const og::ChannelPatch& cp, const char* key) {
  const int i = layoutOf(cp).find(key);
  return i >= 0 ? cp.params[static_cast<size_t>(i)] : 0.0f;
}

// Japanese vowels a i u e o: F1 / F2 in Hz (the VOICE vowel table, voice.cpp).
constexpr float kVowelF1[5] = {800.0f, 300.0f, 330.0f, 500.0f, 500.0f};
constexpr float kVowelF2[5] = {1200.0f, 2300.0f, 1400.0f, 1900.0f, 850.0f};
const char* const kVowelKana[5] = {"あ", "い", "う", "え", "お"};
const char* const kVowelRomaji[5] = {"a", "i", "u", "e", "o"};  // v0.95: outside Japanese

std::vector<std::string> splitKana(const og::Lyrics& l) {
  std::vector<std::string> out;
  // v0.95 (SPEC 19 #81): kana in Japanese, romaji in the other languages.
  for (int i = 0; i < l.count; ++i) {
    const og::Syllable& s = l.syllables[static_cast<size_t>(i)];
    out.push_back(japanese() ? og::syllableKana(s) : og::syllableRomaji(s));
  }
  return out;
}

void dashed(Canvas& c, float x0, float y0, float x1, float y1, Color col) {
  const float len = std::hypot(x1 - x0, y1 - y0);
  const int n = std::max(1, static_cast<int>(len / 3.0f));
  for (int i = 0; i < n; i += 2) {
    const float a = static_cast<float>(i) / n, b = static_cast<float>(std::min(i + 1, n)) / n;
    c.line(x0 + (x1 - x0) * a, y0 + (y1 - y0) * a, x0 + (x1 - x0) * b, y0 + (y1 - y0) * b, col, 0.7f);
  }
}

}  // namespace

// --- Sounding voice ------------------------------------------------------------

bool ChannelScreen::shown(int ch, og::ModeDisplay& d) const {
  return synth_ && synth_->engine().display().modeDisplay(ch, d);
}

const std::vector<std::pair<float, float>>& ChannelScreen::overview(const og::SampleData* d, int width) {
  // v0.99.9.1: and the material revision: a sample loaded later may be given
  // the address of one freed before it.
  const uint64_t rev = synth_ ? synth_->resourcesRevision() : 0;
  if (d == ovData_ && width == ovWidth_ && rev == ovRev_) return ov_;
  ovData_ = d;
  ovWidth_ = width;
  ovRev_ = rev;
  computeSampleOverview(d, width, ov_);
  return ov_;
}

void ChannelScreen::drawPicture(Canvas& c, const og::ImageGrid& g, const Rect& w) {
  // A developed picture scaled into `w` (Image Synth, Image Filter).
  const int cols = g.cols();
  for (int x = 0; x < w.w; ++x) {
    const int col = x * cols / w.w;
    for (int y = 0; y < w.h; ++y) {
      const int row = y * og::ImageGrid::kRows / w.h;
      float rr, gg, bb;
      if (g.color()) {
        rr = g.at(og::ImageGrid::Red, row, col);
        gg = g.at(og::ImageGrid::Green, row, col);
        bb = g.at(og::ImageGrid::Blue, row, col);
      } else {
        rr = gg = bb = g.at(og::ImageGrid::Luma, row, col);
      }
      auto u8 = [](float v) { return static_cast<int>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
      c.blend(w.x + x, w.y + y, rgbColor(u8(rr), u8(gg), u8(bb)));
    }
  }
}

// --- VOICE -----------------------------------------------------------------------

void ChannelScreen::setLyricsLoop(bool loop) {
  if (synth_)
    synth_->setLyricsLoop(loop);
  else
    local_.lyrics.end = loop ? og::LyricsEnd::Loop : og::LyricsEnd::Stop;
}

void ChannelScreen::beginLyrics(int ch) {
  (void)ch;
  lyrics_.begin(patch().lyrics.text.data());
}

void ChannelScreen::handleText(int ch, const KeyAction& a) {
  if (nameEntry_) {  // v0.98.8.3: a tape set's name
    handleSetName(ch, a);
    return;
  }
  if (lyrics_.handle(a) != LyricsEntry::Result::Done) return;
  // Enter: sung from the next note, without a fade (UI_SPEC 7.3).
  if (synth_) {
    synth_->setLyricsText(lyrics_.text());
  } else {
    local_.lyrics.setText(lyrics_.text().c_str());
  }
  if (!og::parseLyricsDetailed(lyrics_.text().c_str()).skipped.empty()) message_ = tr("ch.lyrics_skipped");
}

void ChannelScreen::drawLyrics(Canvas& c, int ch, const Rect& r) {
  // The lyrics band (UI_SPEC 7.3): the syllables as chips (sung: dim; now:
  // lit; to come: outlined), the count, the end mode and the romaji.
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  c.fillRound(r, 4, ac.bg2);
  c.strokeRound(r, 4, ac.line);
  const og::Lyrics& shownLyrics = patch().lyrics;
  const std::vector<std::string> kana = splitKana(shownLyrics);
  const int cur = !synth_ ? -1 : synth_->lyricSyllable();
  char buf[64];
  std::snprintf(buf, sizeof buf, "LYRICS %d · %s", static_cast<int>(kana.size()),
                shownLyrics.end == og::LyricsEnd::Loop ? "LOOP" : "STOP");
  const int lw = fonts_.draw(c, Face::MonoBold, theme::kTiny, r.x + 4, r.y + 8, buf, theme::text3);
  // Romaji on the right (typed in LyricsEntry, over the page).
  const std::string roman = shownLyrics.text.data();
  const int room = r.w - lw - 14;
  const Rect rr{r.right() - 4 - room, r.y + 1, room, 10};
  c.setClip(rr);
  const int fullW = fonts_.width(Face::Mono, theme::kTiny, roman);
  const int rx = fullW > room ? rr.right() - fullW : rr.x;  // the end stays visible
  fonts_.draw(c, Face::Mono, theme::kTiny, rx, r.y + 8, roman, theme::text3);
  c.setClip(kBody);
  // Chips, scrolled so the current one shows.
  const int ky = r.y + 12, kh = 12;
  std::vector<int> xs, ws;
  int x = 0;
  for (const std::string& k : kana) {
    const int w = fonts_.width(Face::Text, theme::kBody, k) + 6;
    xs.push_back(x);
    ws.push_back(w);
    x += w + 2;
  }
  int scroll = 0;
  const int focus = std::max(cur, 0);
  if (focus >= 0 && focus < static_cast<int>(kana.size()))
    scroll = std::max(0, xs[static_cast<size_t>(focus)] + ws[static_cast<size_t>(focus)] - (r.w - 8));
  c.setClip({r.x + 3, ky - 1, r.w - 6, kh + 2});
  if (kana.empty()) {
    // v0.99.24: short one-line romaji guidance inside the empty lyrics band.
    fonts_.draw(c, Face::Text, theme::kTiny, r.x + 4, ky + 9,
                fitText(fonts_, Face::Text, theme::kTiny, tr("ch.lyrics_hint"), r.w - 8), theme::text3);
  }
  for (int i = 0; i < static_cast<int>(kana.size()); ++i) {
    const Rect k{r.x + 4 + xs[static_cast<size_t>(i)] - scroll, ky, ws[static_cast<size_t>(i)], kh};
    if (k.right() < r.x || k.x > r.right()) continue;
    Color ink;
    if (i == cur) {
      c.glow(k, 2, ac.main, 1, 0.45f);
      c.fillRound(k, 2, ac.main);
      ink = theme::bg;
    } else if (cur >= 0 && i < cur) {
      ink = theme::text3;
    } else {
      c.strokeRound(k, 2, ac.line);
      ink = ac.pale;
    }
    fonts_.draw(c, Face::Text, theme::kBody, k.x + 3, k.y + 10, kana[static_cast<size_t>(i)], ink);
  }
  c.setClip(kBody);
}

void ChannelScreen::drawVoiceMouth(Canvas& c, int ch, const Rect& r) {
  // Smooth Bezier human side-profile vocal tract cross-section (v0.99.1.2):
  // strict 1:1 uniform aspect ratio (zero vertical squash!), cropped cleanly from
  // under the nose down to the chin on the wide 100x38 device box.
  const og::ChannelPatch& cp = channel(ch);
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  c.fillRound(r, 4, ac.bg2);
  c.strokeRound(r, 4, ac.line);

  const size_t ci = static_cast<size_t>(ch);
  VoiceMouthViz mv;
  if (mouthInit_[ci]) {
    buildVoiceMouthFromPose(mouthPose_[ci], mouthDotX_[ci], mouthDotY_[ci], mv);
  } else {
    og::ModeDisplay d;
    const bool sounding = shown(ch, d);
    og::ChannelView cv;
    const bool hasView = view(ch, cv);
    const float level = (sounding && hasView) ? std::clamp(cv.envLevel, 0.0f, 1.0f) : 0.0f;
    const int consonant = sounding ? std::clamp(static_cast<int>(std::lround(d.pos)), 0, og::kConsonantCount - 1) : 0;
    const float ageMs = sounding ? std::max(0.0f, d.value2) : 1000.0f;
    const bool nasalN = sounding && d.value < 0.0f;
    const float vowel = nasalN ? 0.0f : std::clamp(sounding ? d.value : param(cp, "vowel"), 0.0f, 4.0f);
    VoiceMouthPose basePose, dynPose;
    float dx = 0.5f, dy = 0.5f, ef1 = 500.0f, ef2 = 1500.0f;
    voiceMouthTargetPose(vowel, param(cp, "f1_trim"), param(cp, "f2_trim"), nasalN, basePose, dx, dy, &ef1, &ef2);
    applyVoiceMouthDynamics(basePose, level, consonant, ageMs, dynPose);
    buildVoiceMouthFromPose(dynPose, dx, dy, mv, ef1, ef2);
  }

  // Strict 1:1 uniform scale (scaleX == scaleY): close-up crop from just below nose tip
  // (y=0.235) down to bottom of chin (y=0.885), centered horizontally in `r`.
  const Rect inner{r.x + 1, r.y + 1, r.w - 2, r.h - 2};
  c.setClip(inner);
  const float viewY0 = 0.235f;
  const float viewY1 = 0.885f;
  const float scale = static_cast<float>(inner.h) / (viewY1 - viewY0);
  const float cx = static_cast<float>(inner.x) + static_cast<float>(inner.w) * 0.5f;
  auto mx = [&](float nx) { return cx + (nx - 0.50f) * scale; };
  auto my = [&](float ny) { return static_cast<float>(inner.y) + (ny - viewY0) * scale; };
  auto drawPoly = [&](const std::vector<std::pair<float, float>>& pts, Color col, float w = 1.0f) {
    for (size_t i = 1; i < pts.size(); ++i)
      c.line(mx(pts[i - 1].first), my(pts[i - 1].second), mx(pts[i].first), my(pts[i].second), col, w);
  };

  // Nasal cavity above hard palate (dim when oral, glows smoothly by pose.nasal during ん / m / n).
  const float nasW = std::clamp(mv.pose.nasal, 0.0f, 1.0f);
  const Color nasalCol = mix(ac.line, ac.main, nasW);
  drawPoly(mv.nasalP, nasalCol, 1.0f + nasW * 0.8f);
  if (nasW > 0.35f) {
    const Rect nDot1{static_cast<int>(mx(0.45f)) - 1, static_cast<int>(my(0.275f)) - 1, 3, 3};
    const Rect nDot2{static_cast<int>(mx(0.61f)) - 1, static_cast<int>(my(0.275f)) - 1, 3, 3};
    c.glow(nDot1, 1, ac.main, 2, 0.55f * nasW);
    c.fillRound(nDot1, 1, ac.main);
    c.fillRound(nDot2, 1, ac.pale);
    fonts_.draw(c, Face::Text, theme::kTiny, r.right() - 12, r.y + 8, japanese() ? "ん" : "N", ac.main);
  }

  // Tongue mass: fill STRICTLY between tongue dorsal curve and inner oral floor (never outside jaw!).
  const Color fillCol = mix(ac.bg2, ac.main, 0.46f);
  const size_t nT = std::min(mv.tongue.size(), mv.floor.size());
  for (size_t i = 1; i < nT; ++i) {
    const int x0 = static_cast<int>(std::lround(mx(mv.tongue[i - 1].first)));
    const int x1 = static_cast<int>(std::lround(mx(mv.tongue[i].first)));
    const int yt0 = static_cast<int>(std::lround(my(mv.tongue[i - 1].second)));
    const int yt1 = static_cast<int>(std::lround(my(mv.tongue[i].second)));
    const int yb0 = static_cast<int>(std::lround(my(mv.floor[i - 1].second)));
    const int yb1 = static_cast<int>(std::lround(my(mv.floor[i].second)));
    const int dx = std::max(1, x1 - x0);
    for (int x = x0; x <= x1; ++x) {
      const int yt = yt0 + (yt1 - yt0) * (x - x0) / dx;
      const int yb = yb0 + (yb1 - yb0) * (x - x0) / dx;
      if (yt < yb) c.vline(x, yt, yb, fillCol);
    }
  }
  drawPoly(mv.tongue, ac.main, 1.8f);

  // Internal palate roof + pharynx wall.
  drawPoly(mv.roof, ac.pale, 1.3f);

  // Smooth human side-profile silhouette (clipped cleanly to under-nose..chin close-up).
  drawPoly(mv.nose, theme::text, 1.5f);
  drawPoly(mv.jaw, theme::text, 1.5f);

  // Small white upper-teeth landmark strictly behind upper lip.
  {
    const int tx = static_cast<int>(std::lround(mx(mv.toothX))) - 1;
    const int ty0 = static_cast<int>(std::lround(my(mv.toothY0)));
    const int ty1 = static_cast<int>(std::lround(my(mv.toothY1)));
    c.fillRect({tx, ty0, 2, std::max(2, ty1 - ty0)}, theme::highlight);
  }

  // Closed-lip seam highlight strictly along the sealed lips during syllabic ん / bilabial m.
  if (nasW > 0.45f && mv.pose.open < 0.06f) {
    const float seamY = (mv.upperLipY + mv.lowerLipY) * 0.5f;
    c.line(mx(mv.lipX), my(seamY), mx(mv.lipX + 0.058f), my(seamY), ac.main, 1.6f);
  }
  c.setClip(kBody);
}

void ChannelScreen::drawVowels(Canvas& c, int ch, const Rect& r) {
  // F2 across (FRONT on the left, BACK on the right), F1 down (OPEN down);
  // the five vowels, dashed a-i-u-e-o, and the sounding VOWEL + TRIM as a white dot.
  const og::ChannelPatch& cp = channel(ch);
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  c.fillRound(r, 4, ac.bg2);
  c.strokeRound(r, 4, ac.line);
  const float padX = 7.0f, padTop = 5.0f, padBot = 10.0f;
  auto px = [&](float f2) { return static_cast<float>(r.x) + padX + (2500.0f - f2) / 1750.0f * (static_cast<float>(r.w) - padX * 2.0f); };
  auto py = [&](float f1) { return static_cast<float>(r.y) + padTop + (f1 - 250.0f) / 600.0f * (static_cast<float>(r.h) - padTop - padBot); };
  for (int v = 0; v < 4; ++v) dashed(c, px(kVowelF2[v]), py(kVowelF1[v]), px(kVowelF2[v + 1]), py(kVowelF1[v + 1]), ac.line);
  for (int v = 0; v < 5; ++v) {
    const float x = px(kVowelF2[v]), y = py(kVowelF1[v]);
    c.fillRect({static_cast<int>(x) - 1, static_cast<int>(y) - 1, 3, 3}, ac.main);
    fonts_.draw(c, Face::Text, theme::kTiny, static_cast<int>(x) + 3, static_cast<int>(y) + 2, japanese() ? kVowelKana[v] : kVowelRomaji[v], theme::text2);
  }
  fonts_.draw(c, Face::Text, theme::kTiny, r.x + 3, r.bottom() - 2, tr("ch.voice_axis_short"), theme::text3);

  const size_t ci = static_cast<size_t>(ch);
  float dotX = 0.5f, dotY = 0.5f;
  if (mouthInit_[ci]) {
    if (mouthPose_[ci].nasal > 0.5f) return;  // syllabic ん: hide vowel dot
    dotX = mouthDotX_[ci];
    dotY = mouthDotY_[ci];
  } else {
    og::ModeDisplay d;
    const bool sounding = shown(ch, d);
    if (sounding && d.value < 0.0f) return;  // the syllabic ん: no vowel dot
    const float vowel = std::clamp(sounding ? d.value : param(cp, "vowel"), 0.0f, 4.0f);
    VoiceMouthViz mv;
    computeVoiceMouth(vowel, param(cp, "f1_trim"), param(cp, "f2_trim"), false, mv);
    dotX = mv.dotX;
    dotY = mv.dotY;
  }
  const float dx = static_cast<float>(r.x) + padX + dotX * (static_cast<float>(r.w) - padX * 2.0f);
  const float dy = static_cast<float>(r.y) + padTop + dotY * (static_cast<float>(r.h) - padTop - padBot);
  const Rect pt{static_cast<int>(std::lround(dx)) - 2, static_cast<int>(std::lround(dy)) - 2, 5, 5};
  c.glow(pt, 2, theme::highlight, 2, 0.5f);
  c.fillRound(pt, 2, theme::highlight);
}

void ChannelScreen::drawVoiceTable(Canvas& c, int ch, const Rect& r) {
  // MODE, the VOICE parameters and END as a grid of framed cells, two in a
  // row in reading order (Mode_VOICE, v0.93; UI_SPEC 7.3).
  const State& s = st_[static_cast<size_t>(ch)];
  const std::vector<Row> rs = rows(ch);
  const int colW = r.w / 2;
  for (int i = 0; i < static_cast<int>(rs.size()) && i < 14; ++i) {
    const Rect cell{r.x + (i % 2) * colW, r.y + (i / 2) * 11, colW - 3, 10};
    drawRow(c, ch, cell, rs[static_cast<size_t>(i)], s.focus == Focus::Body && i == s.row, true);
  }
}

void ChannelScreen::drawVoice(Canvas& c, int ch) {
  // Mode_VOICE (v0.93, updated v0.99.1.2): lyrics band across, vertical stack of
  // articulatory mouth cross-section (top) + vowel plane (bottom), and param grid.
  drawLyrics(c, ch, {68, 21, 245, 28});
  drawVoiceMouth(c, ch, {68, 53, 96, 38});
  drawVowels(c, ch, {68, 93, 96, 38});
  drawVoiceTable(c, ch, {168, 53, 148, 78});
}

}  // namespace og::ui
