// The channel screens drawn as the design mockups (v0.93,
// devdocs/ui_mockups: Mode_*, Ch_Edit, Op_Edit, Slot_Edit; UI_SPEC 7). The
// mockups are 3x; their coordinates / 3 give the layout here. The text keeps
// UI_SPEC's sizes (the mockups' text would be 4-5 px at 1x), so long names
// are shortened and long tables scroll.
//
// Layout at 1x: the page column x 7..63 (boxes 19 high, every 22 px), the
// main panel x 68..225 (the moving picture), the value table x 229..313.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "channel.h"
#include "i18n.h"
#include "core/amp_params.h"
#include "core/lyrics.h"
#include "core/resources.h"
#include "core/wavetable.h"
#include "env_graph.h"
#include "viz_data.h"
#include "modes/additive.h"
#include "modes/fm.h"
#include "modes/mode.h"
#include "proc/proc.h"

namespace og::ui {

namespace {

const char* const kPageNames[] = {"SOURCE", "SLOT 1", "SLOT 2", "AMP"};
constexpr int kRowH = 10;
constexpr Rect kPanel{68, kHeaderH + 5, 150, 100};      // the main picture (-7 px so kTable fits mini knobs without truncation)
constexpr Rect kTable{222, kHeaderH + 5, 94, 110};      // the values (11 rows, right edge 316, row width 90 px)
constexpr int kTop = kHeaderH + 5;                       // 21

Color channelColor(int ch) { return ch == 0 ? theme::chA : ch == 1 ? theme::chB : theme::chC; }
const og::ParamLayout& layoutOf(const og::ChannelPatch& cp) { return *og::modeOps(cp.mode).layout; }
float param(const og::ChannelPatch& cp, const char* key) {
  const int i = layoutOf(cp).find(key);
  return i >= 0 ? cp.params[static_cast<size_t>(i)] : 0.0f;
}

// Shorter names where a table is narrow (the mockup's rule: shorten first).
std::string shortLabel(const std::string& s) {
  static const std::pair<const char*, const char*> kShort[] = {
      {"SATURATION", "SAT"},     {"TAPE LENGTH", "LENGTH"}, {"MOTOR", "MOTOR"},      {"KEY VAR", "KEY VAR"},
      {"PITCH JITTER", "P.JIT"}, {"REVERSE PROB", "REVERSE"}, {"LOOP XFADE", "X-FADE"}, {"LOOP START", "LOOP S"},
      {"LOOP END", "LOOP E"},    {"PLAY MODE", "MODE"},     {"RELEASE MODE", "RELEASE"}, {"ONSET", "ONSET"},
      {"RANDOM PHASE", "RND PH"}, {"ODD EVEN", "ODD/EVEN"}, {"FILTER TYPE", "TYPE"},   {"LEVEL CURVE", "CURVE"},
      {"KEYTRACK", "KEY TRACK"}, {"UNISON DETUNE", "DETUNE"}, {"UNISON SPREAD", "SPREAD"}, {"BASE KEY", "BASE"},
      {"MAPPING", "MAP"},       {"NORMALIZE", "NORM"},     {"VIB RATE", "V.RATE"},   {"VIB DELAY", "V.DEL"},
      {"VIB DEPTH", "V.DEP"},   {"OPEN TRIM", "OPEN"},     {"TONGUE TRIM", "TONGUE"}, {"TONE TRIM", "TONE"},
      {"KEY FADE LO", "K.FADE L"}, {"KEY FADE HI", "K.FADE H"}, {"VEL FADE LO", "V.FADE L"}, {"VEL FADE HI", "V.FADE H"},
      {"FIXED NOTE", "FIX NOTE"},
  };
  for (const auto& p : kShort)
    if (s == p.first) return p.second;
  return s;
}

void panel(Canvas& c, const Rect& r, const theme::Accent& ac, bool hot = false) {
  c.fillRound(r, 4, ac.bg2);
  c.strokeRound(r, 4, hot ? ac.main : ac.line);
}

const char* const kFmWaves[og::kMorphWaveCount] = {"SIN", "SQZ", "HSIN", "PAR", "ESQ", "SAW2", "ESAW", "SQR2"};

}  // namespace

// --- Shared parts ----------------------------------------------------------------

void ChannelScreen::drawMaxVoices(Canvas& c) {
  // v0.98.2 (UI_SPEC 7.1): under the page column of SOURCE, the most voices
  // that sound (amber when the patch's VOICES asks for more). v0.99.34: the
  // number PLAY shows: its weight, its VOICES and GRAND's own limit together
  // (it was the weight's alone).
  if (!synth_) return;
  const int fit = synth_->voiceCount(), want = synth_->patch().voice.voices;
  const int y = kTop + 4 * 22 + 1;
  fonts_.draw(c, Face::Mono, theme::kTiny, 9, y + 7, "MAX VOICES", theme::text3);
  char buf[16];
  std::snprintf(buf, sizeof buf, "%d", fit);
  const Color col = fit < want ? theme::arp : theme::text;
  const int w = fonts_.draw(c, Face::MonoBold, theme::kBody, 9, y + 21, buf, col);
  if (fit < want) {
    std::snprintf(buf, sizeof buf, "of %d", want);
    fonts_.draw(c, Face::Mono, theme::kTiny, 9 + w + 4, y + 21, buf, theme::arp);
  }
  // v0.98.4 (SPEC 10.4): a chord of the chord mode with more notes than the
  // voices loses its top notes: CHORD 4→3.
  const og::KeySettings& k = synth_->patch().key;
  const int size = og::chordSize(k), voices = synth_->voiceCount();
  if (k.chord != og::ChordMode::Off && size > voices) {
    char cb[48];
    std::snprintf(cb, sizeof cb, "CHORD %d→%d", size, voices);
    fonts_.draw(c, Face::Mono, theme::kTiny, 9, y + 31, cb, theme::arp);
  }
}

void ChannelScreen::drawPages(Canvas& c, int ch) {
  // The page column (UI_SPEC 3.3, the mockups): the page shown filled in the
  // channel's colour (glowing while the column has the focus), the others
  // framed; under each, what it holds.
  const State& s = st_[static_cast<size_t>(ch)];
  const og::ChannelPatch& cp = channel(ch);
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  for (int i = 0; i < 4; ++i) {
    const Rect r{7, kTop + i * 22, 56, 19};
    const bool cur = i == s.page;
    if (cur) {
      if (s.focus == Focus::Pages) c.glow(r, 3, ac.main, 2, 0.35f);
      c.fillRound(r, 3, ac.main);
    } else {
      c.strokeRound(r, 3, theme::line2);
    }
    char buf[32];
    if (i == 0)
      std::snprintf(buf, sizeof buf, "%s", cp.enabled ? (cp.mode == og::SynthMode::Vector ? "VECTOR" : modeShortName(cp.mode)) : "OFF");
    else if (i < 3)
      std::snprintf(buf, sizeof buf, "%s", procShortName(cp.slots[static_cast<size_t>(i - 1)].type));
    else if (cp.keyLow > 0 || cp.keyHigh < 127)
      std::snprintf(buf, sizeof buf, "%s-%s", noteName(cp.keyLow).c_str(), noteName(cp.keyHigh).c_str());
    else if (!cp.keyTrack)
      std::snprintf(buf, sizeof buf, "FIX %s", noteName(cp.fixedNote).c_str());
    else if (cp.velLow > 1 || cp.velHigh < 127)
      std::snprintf(buf, sizeof buf, "V%d-%d", cp.velLow, cp.velHigh);
    else
      std::snprintf(buf, sizeof buf, "LVL %.1f", static_cast<double>(cp.level));
    fonts_.draw(c, cur ? Face::MonoBold : Face::Mono, theme::kSmall, r.x + 4, r.y + 8, kPageNames[i], cur ? theme::bg : theme::text);
    fonts_.draw(c, cur ? Face::MonoBold : Face::Mono, theme::kTiny, r.x + 4, r.y + 16, buf, cur ? theme::bg : theme::text3);
  }
}

void ChannelScreen::drawRow(Canvas& c, int ch, const Rect& rr, const Row& row, bool selected, bool boxed) {
  // Shared value-table row with rotary mini arc on the left (v0.99.26).
  if (row.kind == Row::Heading) {  // v0.99.35: what follows belongs to the whole patch
    const theme::Accent ac = theme::accentFor(channelColor(ch));
    const int w = fonts_.draw(c, Face::MonoBold, theme::kTiny, rr.x + 3, rr.y + 7, rowLabel(ch, row), ac.light);
    const std::string all = rowValue(ch, row);
    const int aw = fonts_.width(Face::MonoBold, theme::kTiny, all), ax = rr.right() - 3 - aw;
    fonts_.draw(c, Face::MonoBold, theme::kTiny, ax, rr.y + 7, all, theme::text2);
    c.fillRect({rr.x + 3 + w + 4, rr.y + 4, std::max(0, ax - rr.x - w - 11), 1}, ac.line);
    return;
  }
  const std::string label = shortLabel(rowLabel(ch, row));
  const std::string v = rowValue(ch, row);
  const KnobSpec knob = rowKnob(ch, row);
  const bool unused = slotRowUnused(ch, row) || ampOrSplitUnused(ch, row) || patchRowUnused(row);  // v0.99.7 / v0.99.13 / v0.99.35
  const bool dim = ((row.kind == Row::RouteSrc || row.kind == Row::RouteBoth) && routeSlot(ch, row.index) < 0) || unused;
  ValueRowStyle st;
  st.selected = selected;
  st.boxed = boxed;
  st.dim = unused;
  st.accentColor = channelColor(ch);
  st.valueColor = dim ? theme::text3 : theme::text;
  drawValueRow(c, fonts_, rr, label, v, knob, st);
}

void ChannelScreen::drawRows(Canvas& c, int ch, const Rect& area) {
  // The value table, scrolled to keep the selected row in view.
  const State& s = st_[static_cast<size_t>(ch)];
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  const std::vector<Row> rs = rows(ch);
  const int n = static_cast<int>(rs.size());
  const int shown = std::min(n, area.h / kRowH);
  const int top = std::clamp(s.top, 0, std::max(0, n - shown));
  for (int k = 0; k < shown; ++k) {
    const int i = top + k;
    drawRow(c, ch, {area.x, area.y + k * kRowH, area.w - 4, kRowH - 1}, rs[static_cast<size_t>(i)],
            s.focus == Focus::Body && i == s.row && !pathEditing(ch) && !curveEditing(ch));
  }
  if (n > shown) {  // scroll bar
    const int h = shown * kRowH;
    const int bh = std::max(4, h * shown / n), by = area.y + (h - bh) * top / std::max(1, n - shown);
    c.fillRect({area.right() - 2, area.y, 2, h}, theme::line2);
    c.fillRect({area.right() - 2, by, 2, bh}, ac.main);
  }
}

void ChannelScreen::drawSlider(Canvas& c, int ch, const Rect& r, float value, const char* left, const char* right) {
  // A position bar under a picture (WT position, ADD morph): the part up to
  // the value in the channel colour, a white knob.
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  int x0 = r.x, x1 = r.right();
  if (left) {
    fonts_.draw(c, Face::MonoBold, theme::kTiny, r.x, r.y + 5, left, ac.light);
    x0 += fonts_.width(Face::MonoBold, theme::kTiny, left) + 4;
  }
  if (right) {
    const int w = fonts_.width(Face::MonoBold, theme::kTiny, right);
    fonts_.draw(c, Face::MonoBold, theme::kTiny, r.right() - w, r.y + 5, right, theme::text2);
    x1 -= w + 4;
  }
  const int y = r.y + 2;
  c.fillRect({x0, y, x1 - x0, 2}, theme::line2);
  const int k = x0 + static_cast<int>(std::clamp(value, 0.0f, 1.0f) * static_cast<float>(x1 - x0 - 1));
  c.fillRect({x0, y, k - x0, 2}, ac.main);
  c.fillRound({k - 2, y - 2, 4, 6}, 1, theme::highlight);
}

bool ChannelScreen::update(int ch, double ms) {
  nowMs_ = ms;
  const bool knobExpired = knobOverlay_.update(ms);
  if (!synth_) return knobExpired;
  // v0.98.8.5.1 (review #5): nothing below is skipped when the preview ends.
  bool early = knobExpired || (setPreview_ && setPreview_->update());  // v0.98.8.3: the chooser's SPACE
  {  // v0.98.8.5: "loading the material..." comes and goes
    const bool slow = synth_->preparingSlowly();
    if (slow != loadingShown_) {
      loadingShown_ = slow;
      early = true;
    }
  }
  if (picker_ && picker_->update(ms)) early = true;  // v0.98.8.1: the picker's file, pitch and preview
  if (octave_.job.valid() && octave_.job.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    const og::OctaveCheck r = octave_.job.get();  // v0.98.8.6: AUTO's octave check is done
    if (octave_.checking) {
      octave_.checking = false;
      octave_.levelDb = r.levelDb;
      if (r.shift != 0) {
        octave_.shift = r.shift;
        octave_.asking = true;
      } else {
        finishAuto(octave_.ch, octave_.folder, 0);
      }
    }
    early = true;
  }
  if (early) {
    lastMs_ = ms;
    return true;
  }
  og::DisplayTap& tap = synth_->engine().display();
  tap.touch();  // keeps the engine measuring while this screen looks
  const double dt = lastMs_ < 0.0 ? 0.0 : std::clamp(ms - lastMs_, 0.0, 200.0);
  lastMs_ = ms;
  og::ModeDisplay d;
  uint64_t h = 1469598103934665603ull;
  auto mixIn = [&h](float v) {
    uint32_t b;
    std::memcpy(&b, &v, 4);
    h = (h ^ b) * 1099511628211ull;
  };
  const State& s = st_[static_cast<size_t>(ch)];
  const og::ChannelPatch& cp = channel(ch);
  if (s.page == 0 && shown(ch, d)) {
    mixIn(d.pos);
    mixIn(d.value);
    mixIn(d.value2);
    for (int i = 0; i < d.grains; ++i) mixIn(d.grainPos[static_cast<size_t>(i)]);
    for (int i = 0; i < d.heads; ++i) mixIn(d.headPos[static_cast<size_t>(i)]);
    if (cp.mode == og::SynthMode::Tape) {
      // The reels turn with the tape speed, wavering with wow and flutter
      // (the mockup's rule: the picture moves with the sound).
      const double t = ms / 1000.0;
      const double wob = 1.0 + param(cp, "wow") * 0.35 * std::sin(t * 2.0 * 3.14159 * 0.6) +
                         param(cp, "flutter") * 0.12 * std::sin(t * 2.0 * 3.14159 * 7.0);
      reelAngle_ += dt / 1000.0 * 120.0 * std::max(0.05f, param(cp, "speed")) * wob;
      mixIn(static_cast<float>(reelAngle_));
    }
  }
  // v0.99.1.2: smooth VOICE articulatory pose & vowel dot (envelope-driven opening + initial consonant).
  if (s.page == 0 && cp.enabled && cp.mode == og::SynthMode::Voice) {
    const int pIdx = synth_->patchIndex();
    if (pIdx != mouthPatchIdx_) {
      mouthPatchIdx_ = pIdx;
      mouthInit_.fill(false);
    }
    const size_t ci = static_cast<size_t>(ch);
    og::ModeDisplay vd;
    const bool sounding = shown(ch, vd);
    og::ChannelView cv;
    const bool hasView = view(ch, cv);
    const float level = (sounding && hasView) ? std::clamp(cv.envLevel, 0.0f, 1.0f) : 0.0f;
    const int consonant = sounding ? std::clamp(static_cast<int>(std::lround(vd.pos)), 0, og::kConsonantCount - 1) : 0;
    const float ageMs = sounding ? std::max(0.0f, vd.value2) : 1000.0f;
    const bool nasalN = sounding && vd.value < 0.0f;
    const float vowel = nasalN ? 0.0f : std::clamp(sounding ? vd.value : param(cp, "vowel"), 0.0f, 4.0f);
    VoiceMouthPose basePose, target;
    float tdx = 0.5f, tdy = 0.5f;
    voiceMouthTargetPose(vowel, param(cp, "f1_trim"), param(cp, "f2_trim"), nasalN, basePose, tdx, tdy);
    applyVoiceMouthDynamics(basePose, level, consonant, ageMs, target);
    const float tauMs = (sounding && consonant > 0 && ageMs < 130.0f) ? 26.0f : 60.0f;
    if (!mouthInit_[ci]) {
      mouthPose_[ci] = target;
      mouthDotX_[ci] = tdx;
      mouthDotY_[ci] = tdy;
      mouthInit_[ci] = true;
    } else if (dt > 0.0) {
      stepVoiceMouthPose(mouthPose_[ci], target, static_cast<float>(dt), tauMs);
      const float alpha = 1.0f - std::exp(-static_cast<float>(dt) / 60.0f);
      if (std::fabs(tdx - mouthDotX_[ci]) < 0.002f) mouthDotX_[ci] = tdx;
      else mouthDotX_[ci] += (tdx - mouthDotX_[ci]) * alpha;
      if (std::fabs(tdy - mouthDotY_[ci]) < 0.002f) mouthDotY_[ci] = tdy;
      else mouthDotY_[ci] += (tdy - mouthDotY_[ci]) * alpha;
    }
    auto mixQ = [&mixIn](float v) { mixIn(std::round(v * 200.0f)); };
    mixQ(mouthPose_[ci].open);
    mixQ(mouthPose_[ci].tongueFront);
    mixQ(mouthPose_[ci].tongueHigh);
    mixQ(mouthPose_[ci].lipRound);
    mixQ(mouthPose_[ci].nasal);
    mixQ(mouthDotX_[ci]);
    mixQ(mouthDotY_[ci]);
  } else {
    mouthInit_[static_cast<size_t>(ch)] = false;
  }
  og::ChannelView v;
  if (s.page > 0 && view(ch, v)) {  // SLOT / AMP follow the voice too
    if (s.page == 3) {
      mixIn(static_cast<float>(v.envSegment));
      mixIn(v.envFraction);
      mixIn(v.envLevel);
    } else {
      for (float x : v.slot[static_cast<size_t>(s.page - 1)]) mixIn(x);
      mixIn(v.slotPos[static_cast<size_t>(s.page - 1)]);
    }
  } else if (s.page > 0) {
    mixIn(-2.0f);
  }
  const int syl = synth_->lyricSyllable();
  const bool changed = h != lastShown_[static_cast<size_t>(ch)] || syl != lastSyllable_[static_cast<size_t>(ch)];
  lastShown_[static_cast<size_t>(ch)] = h;
  lastSyllable_[static_cast<size_t>(ch)] = syl;
  return changed;
}

// --- Mode pictures (Mode_WT, Mode_ADD, Mode_GRAN, Mode_SAMP, Mode_TAPE, Mode_IMG) ---

void ChannelScreen::drawWtGraph(Canvas& c, int ch, const Rect& r) {
  // The frames as a slanted stack, the one at the position lit white
  // (Mode_WT), and the position bar under the panel.
  const og::ChannelPatch& cp = channel(ch);
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  og::ModeDisplay d;
  const float pos = std::clamp(shown(ch, d) ? d.value : param(cp, "position"), 0.0f, 1.0f);
  const og::PatchResources* res = synth_ ? synth_->resources() : nullptr;
  const og::WavetableData* t = res ? res->table(static_cast<int>(param(cp, "table"))) : nullptr;
  panel(c, r, ac);
  drawSlider(c, ch, {r.x, r.bottom() + 3, r.w, 6}, pos, nullptr, nullptr);
  if (!t || t->frameCount() <= 0) {
    fonts_.draw(c, Face::Text, theme::kBody, r.x + 50, r.y + 50, tr("ch.no_table"), theme::text3);
    return;
  }
  const int count = t->frameCount();
  const int cur = static_cast<int>(std::lround(pos * static_cast<float>(count - 1)));
  char buf[32];
  std::snprintf(buf, sizeof buf, "FRAME %d / %d", cur + 1, count);
  fonts_.draw(c, Face::MonoBold, theme::kTiny, r.x + 5, r.y + 8, buf, ac.light);
  const int m = std::min(count, 14);
  const int size = og::WavetableData::levelSize(0);
  const float w = static_cast<float>(r.w) - 61.0f, amp = 11.0f;
  const float bx = static_cast<float>(r.x + 8), by = static_cast<float>(r.bottom() - 16);
  auto plot = [&](int frame, float ox, float oy, Color col, float a, bool glow) {
    const float* fr = t->frame(0, frame);
    float px = 0.0f, py = 0.0f;
    for (int i = 0; i <= 48; ++i) {
      const float v = fr[static_cast<size_t>(i * size / 48) % static_cast<size_t>(size)];
      const float x = ox + w * static_cast<float>(i) / 48.0f, y = oy - v * amp;
      if (i > 0) {
        if (glow) c.line(px, py, x, y, col, 0.3f, 3.0f);
        c.line(px, py, x, y, col, a);
      }
      px = x;
      py = y;
    }
  };
  for (int k = m - 1; k >= 0; --k) {  // back to front
    const int f = m > 1 ? static_cast<int>(std::lround(static_cast<double>(k) * (count - 1) / (m - 1))) : 0;
    plot(f, bx + 3.6f * static_cast<float>(k), by - 4.2f * static_cast<float>(k), ac.main, 0.55f, false);
  }
  const float kc = m > 1 ? pos * static_cast<float>(m - 1) : 0.0f;
  plot(cur, bx + 3.6f * kc, by - 4.2f * kc, theme::highlight, 1.0f, true);
}

void ChannelScreen::drawAddGraph(Canvas& c, int ch, const Rect& r) {
  // The partials now (bars), and where spectra A and B put them (Mode_ADD),
  // with the morph bar A <-> B under the panel.
  const og::ChannelPatch& cp = channel(ch);
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  og::ModeDisplay d;
  const float morph = shown(ch, d) ? d.value : param(cp, "morph");
  float now[og::kAdditiveMaxPartials], a[og::kAdditiveMaxPartials], b[og::kAdditiveMaxPartials];
  const int n = og::additivePartials(cp.params.data(), morph, now);
  og::additivePartials(cp.params.data(), 0.0f, a);
  og::additivePartials(cp.params.data(), 1.0f, b);
  panel(c, r, ac);
  char buf[32];
  std::snprintf(buf, sizeof buf, "PARTIALS %d", n);
  fonts_.draw(c, Face::MonoBold, theme::kTiny, r.x + 5, r.y + 8, buf, ac.light);
  fonts_.draw(c, Face::Mono, theme::kTiny, r.right() - 46, r.y + 8, "A", theme::text);
  fonts_.draw(c, Face::Mono, theme::kTiny, r.right() - 26, r.y + 8, "B", ac.main);
  const int shownN = std::min(n, 32);
  const float x0 = static_cast<float>(r.x + 5), bw = static_cast<float>(r.w - 10) / static_cast<float>(shownN);
  const int base = r.bottom() - 3, hMax = r.h - 16;
  auto height = [&](float v) { return static_cast<int>(std::sqrt(std::max(0.0f, v)) * static_cast<float>(hMax) + 0.5f); };
  for (int k = 0; k < shownN; ++k) {
    const int x = static_cast<int>(x0 + bw * static_cast<float>(k));
    const int wv = std::max(1, static_cast<int>(bw) - 1);
    const int h = height(now[k]);
    if (h > 0) c.fillRect({x, base - h, wv, h}, ac.main);
    c.hline(x, x + wv - 1, base - height(a[k]) - 2, theme::text);       // A: white dash
    c.hline(x, x + wv - 1, base - height(b[k]) - 2, ac.main, 0.6f);     // B: dim dash
  }
  const og::ParamLayout& lay = layoutOf(cp);
  auto shortShape = [](std::string s) {  // the mockup: "A SAW", "B SQR"
    if (s == "SQUARE") return std::string("SQR");
    if (s == "TRIANGLE") return std::string("TRI");
    return s.substr(0, 4);
  };
  const std::string sa = "A " + shortShape(og::formatParam(lay.params[lay.find("shape_a")], param(cp, "shape_a")));
  const std::string sb = "B " + shortShape(og::formatParam(lay.params[lay.find("shape_b")], param(cp, "shape_b")));
  drawSlider(c, ch, {r.x, r.bottom() + 3, r.w, 6}, morph, sa.c_str(), sb.c_str());
}

void ChannelScreen::drawGranGraph(Canvas& c, int ch, const Rect& r) {
  // The source, the window (position +- jitter, dashed), the play line and
  // the grains as points (Mode_GRAN); SAMPLE / LIVE and the grain count under it.
  const og::ChannelPatch& cp = channel(ch);
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  const og::PatchResources* res = synth_ ? synth_->resources() : nullptr;
  const bool live = param(cp, "source") >= 0.5f;
  const og::SampleData* data = nullptr;
  const int sampleRef = static_cast<int>(param(cp, "sample"));
  if (!live && res) {
    const og::SampleZone* z = res->sample(sampleRef);
    data = z ? z->data : nullptr;
  }
  panel(c, r, ac);
  const Rect w{r.x + 4, r.y + 12, r.w - 8, r.h - 22};
  const float cy = static_cast<float>(w.y) + static_cast<float>(w.h) * 0.5f, half = static_cast<float>(w.h) * 0.5f;
  if (data) {
    char secBuf[32];
    const og::SampleSlot& slot = patch().samples[static_cast<size_t>(std::clamp(sampleRef - 1, 0, og::kNumSampleSlots - 1))];
    std::string name = slot.source.data();
    const size_t sl = name.find_last_of('/');
    if (sl != std::string::npos) name = name.substr(sl + 1);
    std::snprintf(secBuf, sizeof secBuf, " · %.1f s",
                  static_cast<double>(data->frames()) / (synth_ ? synth_->engine().sampleRate() : 48000.0));
    fonts_.draw(c, Face::Mono, theme::kTiny, r.x + 5, r.y + 8,
                fitText(fonts_, Face::Mono, theme::kTiny, name + secBuf, r.w - 10), ac.light);
    const auto& ov = overview(data, w.w / 2);
    float peak = 1e-6f;
    for (const auto& p : ov) peak = std::max(peak, std::max(-p.first, p.second));
    for (int x = 0; x < static_cast<int>(ov.size()); ++x) {  // bars every 2 px (the mockup)
      const auto& p = ov[static_cast<size_t>(x)];
      const float a = std::max(-p.first, p.second) / peak * half * 0.95f;
      c.vline(w.x + 2 * x, static_cast<int>(cy - a), static_cast<int>(cy + a), ac.main, 0.6f);
    }
  } else {
    fonts_.draw(c, Face::MonoBold, theme::kTiny, r.x + 5, r.y + 8, live ? "LIVE INPUT" : "--", ac.light);
    if (!live) fonts_.draw(c, Face::Text, theme::kBody, r.x + 55, r.y + 52, tr("ch.no_material"), theme::text3);
  }
  og::ModeDisplay d;
  const bool on = shown(ch, d);
  const float pos = std::clamp(on ? d.pos : param(cp, "position"), 0.0f, 1.0f);
  const float jit = param(cp, "jitter");
  auto xOf = [&](float u) { return w.x + static_cast<int>(std::clamp(u, 0.0f, 1.0f) * static_cast<float>(w.w - 1)); };
  const int xa = xOf(pos - jit), xb = xOf(pos + jit), xp = xOf(pos);
  c.fillRect({xa, w.y, std::max(1, xb - xa), w.h}, ac.main, 0.12f);
  for (int y = w.y; y < w.bottom(); y += 3) {
    c.blend(xa, y, ac.light);
    c.blend(xb, y, ac.light);
  }
  if (on) {
    for (int i = 0; i < d.grains; ++i) {  // each grain where it reads, its height by its number
      const int gx = xOf(d.grainPos[static_cast<size_t>(i)]);
      const int gy = w.y + 3 + static_cast<int>((static_cast<unsigned>(i) * 37u) % static_cast<unsigned>(std::max(1, w.h - 8)));
      const Rect g{gx - 2, gy, 4, 5};
      c.glow(g, 2, theme::highlight, 1, 0.3f);
      c.fillRound(g, 2, theme::highlight, 0.85f);
    }
  }
  c.vline(xp, w.y, w.bottom() - 1, theme::highlight);
  char buf[40];
  std::snprintf(buf, sizeof buf, "POS %.2f ± JITTER", static_cast<double>(pos));
  fonts_.draw(c, Face::Mono, theme::kTiny, std::min(xp - 30, r.right() - 76), r.bottom() - 3, buf, theme::text2);
  // SAMPLE / LIVE and the grain count.
  const int y = r.bottom() + 2;
  auto chip = [&](int x, const char* t, bool sel) {
    const int cw = fonts_.width(Face::MonoBold, theme::kTiny, t) + 6;
    if (sel) c.fillRound({x, y, cw, 9}, 2, theme::text);
    else c.strokeRound({x, y, cw, 9}, 2, theme::line2);
    fonts_.draw(c, Face::MonoBold, theme::kTiny, x + 3, y + 7, t, sel ? theme::bg : theme::text2);
    return cw;
  };
  const int cw = chip(r.x, "SAMPLE", !live);
  chip(r.x + cw + 3, "LIVE", live);
  std::snprintf(buf, sizeof buf, "GRAINS %d / %d", on ? d.grains : 0, og::ModeDisplay::kMaxGrains);
  fonts_.draw(c, Face::Mono, theme::kTiny, r.right() - fonts_.width(Face::Mono, theme::kTiny, buf), y + 7, buf, theme::text3);
}

void ChannelScreen::drawSampGraph(Canvas& c, int ch, const Rect& r) {
  // The zones over a keyboard (the one shown lit) and the zone's sample with
  // start S, end E, the loop and the play heads (Mode_SAMP).
  const og::ChannelPatch& cp = channel(ch);
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  const og::Patch& p = patch();
  const std::vector<int> zs = zones(ch);
  const int cur = zone(ch);
  const Rect zr{r.x, r.y, r.w, 36};
  panel(c, zr, ac);
  char buf[64];
  std::snprintf(buf, sizeof buf, "ZONES %d", static_cast<int>(zs.size()));
  fonts_.draw(c, Face::Mono, theme::kTiny, zr.x + 5, zr.y + 8, buf, theme::text2);
  // The keyboard: the octaves of the zones' root notes (at least three; the
  // zones reaching beyond are cut at its ends).
  int lo = 127, hi = 0;
  for (int i : zs) {
    lo = std::min<int>(lo, p.samples[static_cast<size_t>(i)].root);
    hi = std::max<int>(hi, p.samples[static_cast<size_t>(i)].root);
  }
  if (zs.empty()) {
    lo = 48;
    hi = 72;
  }
  lo = std::max(0, lo / 12 * 12);
  hi = std::min(127, std::max(lo + 35, (hi / 12 + 1) * 12 - 1));
  int whites = 0;
  for (int n = lo; n <= hi; ++n) whites += !((0x54Au >> (n % 12)) & 1u);
  const Rect kb{zr.x + 4, zr.y + 22, zr.w - 8, 11};
  const float kw = static_cast<float>(kb.w) / static_cast<float>(std::max(1, whites));
  auto keyX = [&](int note) {  // left edge of a white key / centre of a black one
    int wi = 0;
    for (int n = lo; n < note; ++n) wi += !((0x54Au >> (n % 12)) & 1u);
    return static_cast<float>(kb.x) + kw * static_cast<float>(wi);
  };
  for (int n = lo, wi = 0; n <= hi; ++n) {
    if ((0x54Au >> (n % 12)) & 1u) continue;
    c.fillRect({kb.x + static_cast<int>(kw * static_cast<float>(wi)), kb.y, std::max(1, static_cast<int>(kw) - 1), kb.h}, theme::text2);
    ++wi;
  }
  for (int n = lo; n <= hi; ++n)
    if ((0x54Au >> (n % 12)) & 1u) c.fillRect({static_cast<int>(keyX(n) - kw * 0.3f), kb.y, std::max(1, static_cast<int>(kw * 0.6f)), 7}, theme::keyBlack);
  for (int i : zs) {  // the zone bars over the keys
    const og::SampleSlot& z = p.samples[static_cast<size_t>(i)];
    const int x0 = static_cast<int>(keyX(std::max<int>(z.lowKey, lo))), x1 = static_cast<int>(keyX(std::min(hi + 1, z.highKey + 1)));
    const Rect b{x0, zr.y + 12, std::max(2, x1 - x0 - 1), 8};
    const bool sel = i == cur;
    c.fillRound(b, 2, sel ? ac.main : ac.bg);
    std::string t = noteName(z.root) + (sel ? " ◀" : "");
    fonts_.draw(c, Face::MonoBold, theme::kTiny, b.x + 2, b.y + 7, t, sel ? theme::text : ac.light);
  }
  // The zone's sample.
  const Rect wr{r.x, zr.bottom() + 4, r.w, r.h - zr.h - 4};
  panel(c, wr, ac);
  const og::PatchResources* res = synth_ ? synth_->resources() : nullptr;
  const og::SampleData* data = nullptr;
  if (res && cur >= 0) {
    const og::SampleZone* z = res->sample(cur + 1);
    data = z ? z->data : nullptr;
  }
  std::string name = cur >= 0 ? p.samples[static_cast<size_t>(cur)].source.data() : "--";
  const size_t sl = name.find_last_of('/');
  if (sl != std::string::npos) name = name.substr(sl + 1);
  const bool loop = param(cp, "play_mode") >= 0.5f;
  name += loop ? " · LOOP" : "";
  fonts_.draw(c, Face::Mono, theme::kTiny, wr.x + 5, wr.y + 8,
              fitText(fonts_, Face::Mono, theme::kTiny, name, wr.w - 10), ac.light);
  const Rect w{wr.x + 4, wr.y + 11, wr.w - 8, wr.h - 14};
  const float cy = static_cast<float>(w.y) + static_cast<float>(w.h) * 0.5f, half = static_cast<float>(w.h) * 0.5f;
  auto xOf = [&](float u) { return w.x + static_cast<int>(std::clamp(u, 0.0f, 1.0f) * static_cast<float>(w.w - 1)); };
  if (loop) {
    const int a = xOf(param(cp, "loop_start")), b = xOf(param(cp, "loop_end"));
    c.fillRect({std::min(a, b), w.y, std::abs(b - a), w.h}, theme::arp, 0.12f);
    for (int y = w.y; y < w.bottom(); y += 3) {
      c.blend(a, y, theme::arp);
      c.blend(b, y, theme::arp);
    }
    fonts_.draw(c, Face::Mono, theme::kTiny, std::min(a, b) + 2, w.bottom() - 1, "LOOP", theme::arp);
  }
  if (data) {
    const auto& ov = overview(data, w.w / 2);
    float peak = 1e-6f;
    for (const auto& q : ov) peak = std::max(peak, std::max(-q.first, q.second));
    for (int x = 0; x < static_cast<int>(ov.size()); ++x) {
      const auto& q = ov[static_cast<size_t>(x)];
      const float a = std::max(-q.first, q.second) / peak * half * 0.95f;
      c.vline(w.x + 2 * x, static_cast<int>(cy - a), static_cast<int>(cy + a), ac.main, 0.65f);
    }
  } else {
    fonts_.draw(c, Face::Text, theme::kBody, w.x + 50, w.y + w.h / 2 + 4, tr("ch.no_material"), theme::text3);
  }
  const int xs = xOf(param(cp, "start")), xe = xOf(param(cp, "end"));
  c.vline(xs, w.y, w.bottom() - 1, theme::chB);
  fonts_.draw(c, Face::Mono, theme::kTiny, xs + 2, w.y + 6, "S", theme::chB);
  c.vline(xe, w.y, w.bottom() - 1, theme::text);
  fonts_.draw(c, Face::Mono, theme::kTiny, xe - 6, w.y + 6, "E", theme::text);
  og::ModeDisplay d;
  if (shown(ch, d))
    for (int i = 0; i < d.heads; ++i) {
      if (d.headPos[static_cast<size_t>(i)] < 0.0f) continue;
      const int x = xOf(d.headPos[static_cast<size_t>(i)]);
      c.glow({x, w.y, 1, w.h}, 0, theme::highlight, 1, 0.4f);
      c.vline(x, w.y, w.bottom() - 1, theme::highlight);
    }
}

void ChannelScreen::drawTapeGraph(Canvas& c, int ch, const Rect& r) {
  // Two reels turning with the tape speed (wow and flutter make them waver),
  // the tape over the head; below, the tape with one head per held key and
  // its note (Mode_TAPE).
  const og::ChannelPatch& cp = channel(ch);
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  const Rect top{r.x, r.y, r.w, 63};
  panel(c, top, ac);
  const std::vector<int> zs = zones(ch);
  char buf[64];
  {  // v0.98.8.3: with the set's name ("TAPE SET 1 · Flute · 12")
    const int g = static_cast<int>(std::lround(param(cp, "group")));
    const std::string name = patch().groupName(g);
    if (name.empty())
      std::snprintf(buf, sizeof buf, "TAPE SET %d · %d", g + 1, static_cast<int>(zs.size()));
    else
      std::snprintf(buf, sizeof buf, "TAPE SET %d · %.12s · %d", g + 1, name.c_str(), static_cast<int>(zs.size()));
  }
  int x = top.x + 5 + fonts_.draw(c, Face::Mono, theme::kTiny, top.x + 5, top.y + 8, buf, ac.light);
  fonts_.draw(c, Face::Text, theme::kTiny + 1, x + 2, top.y + 8, tr("ch.tapes_unit"), ac.light);
  auto reel = [&](float cx, float cy, float rad, double angleDeg) {
    c.glow({static_cast<int>(cx - rad), static_cast<int>(cy - rad), static_cast<int>(2 * rad), static_cast<int>(2 * rad)},
           static_cast<int>(rad), ac.main, 2, 0.25f);
    for (float rr = rad * 0.32f; rr < rad * 0.72f; rr += 1.0f)  // the wound tape
      for (int k = 0; k < 64; ++k) {
        const float t = static_cast<float>(k) / 64.0f * 6.2831853f;
        c.blend(static_cast<int>(cx + rr * std::cos(t)), static_cast<int>(cy + rr * std::sin(t)), ac.bg, 0.9f);
      }
    float px = cx + rad, py = cy;
    for (int k = 1; k <= 48; ++k) {
      const float t = static_cast<float>(k) / 48.0f * 6.2831853f;
      const float nx = cx + rad * std::cos(t), ny = cy + rad * std::sin(t);
      c.line(px, py, nx, ny, ac.main, 1.0f, 1.5f);
      px = nx;
      py = ny;
    }
    for (int k = 0; k < 3; ++k) {  // three spokes
      const float t = static_cast<float>((angleDeg + k * 120.0) * 3.14159265 / 180.0);
      c.line(cx, cy, cx + rad * 0.6f * std::sin(t), cy - rad * 0.6f * std::cos(t), ac.light, 1.0f, 1.5f);
    }
    c.fillRound({static_cast<int>(cx) - 3, static_cast<int>(cy) - 3, 7, 7}, 3, ac.light);
  };
  const float ly = static_cast<float>(top.y) + 34.0f;
  reel(static_cast<float>(top.x) + 35.0f, ly, 20.0f, reelAngle_);
  reel(static_cast<float>(top.x) + 115.0f, ly, 16.0f, reelAngle_ * 1.25);
  c.hline(top.x + 34, top.x + 115, top.y + 55, theme::tapeRibbon);
  c.fillRound({top.x + 65, top.y + 50, 20, 6}, 1, theme::surface2);
  c.strokeRound({top.x + 65, top.y + 50, 20, 6}, 1, theme::line2);
  fonts_.draw(c, Face::Mono, theme::kTiny, top.x + 67, top.y + 47, "HEAD", theme::text2);
  // The tape and the heads.
  const Rect bot{r.x, top.bottom() + 4, r.w, r.h - top.h - 4};
  c.fillRound(bot, 4, theme::surface);
  c.strokeRound(bot, 4, theme::line2);
  og::ModeDisplay d;
  const bool on = shown(ch, d);
  const float len = param(cp, "tape_length");
  x = bot.x + 5 + fonts_.draw(c, Face::Mono, theme::kTiny, bot.x + 5, bot.y + 8,
                              (std::to_string(static_cast<int>(len)) + "." + std::to_string(static_cast<int>(len * 10) % 10) +
                               " s · ").insert(0, "TAPE "),
                              theme::text2);
  fonts_.draw(c, Face::Text, theme::kTiny + 1, x, bot.y + 8, trf("ch.keys_held", {std::to_string(on ? d.heads : 0)}), theme::text2);
  const Rect tr{bot.x + 5, bot.y + 12, bot.w - 10, 4};
  c.fillRound(tr, 2, theme::line2);
  if (on)
    for (int i = 0; i < d.heads; ++i) {
      const float u = std::clamp(d.headPos[static_cast<size_t>(i)], 0.0f, 1.0f);
      const int hx = tr.x + static_cast<int>(u * static_cast<float>(tr.w));
      c.fillRound({tr.x, tr.y, std::max(2, hx - tr.x), tr.h}, 2, ac.main, 0.35f);
      fonts_.draw(c, Face::MonoBold, theme::kTiny, hx - 5, tr.bottom() + 7, noteName(d.headNote[static_cast<size_t>(i)]),
                  ac.pale);
    }
  fonts_.draw(c, Face::Mono, theme::kTiny, bot.x + 5, bot.bottom() - 2, "0 s", theme::text3);
  std::snprintf(buf, sizeof buf, "%.0f s", static_cast<double>(len));
  fonts_.draw(c, Face::Mono, theme::kTiny, bot.right() - 5 - fonts_.width(Face::Mono, theme::kTiny, buf), bot.bottom() - 2, buf,
              theme::text3);
}

void ChannelScreen::drawImageGraph(Canvas& c, int ch, const Rect& r) {
  // The developed picture itself with the octave lines, the loop range and
  // the column being played (Mode_IMG).
  const og::ChannelPatch& cp = channel(ch);
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  const og::PatchResources* res = synth_ ? synth_->resources() : nullptr;
  const og::ImageGrid* g = res ? res->image(static_cast<int>(param(cp, "image"))) : nullptr;
  c.fillRound(r, 4, theme::bg);
  c.strokeRound(r, 4, ac.line);
  const Rect box{r.x + 2, r.y + 2, r.w - 4, r.h - 4};
  if (!g || g->empty()) {
    fonts_.draw(c, Face::Text, theme::kBody, r.x + 55, r.y + 52, tr("ch.no_image"), theme::text3);
    return;
  }
  // v0.98.8.6.1 (SPEC 19 #133): the picture at its own ratio (a crop keeps
  // its shape), centred in the frame; the lines and marks on the picture.
  Rect w = box;
  if (g->aspect() > 0.0f) {
    const float a = g->aspect();
    if (static_cast<float>(box.w) / static_cast<float>(box.h) > a) {
      w.w = std::max(2, static_cast<int>(std::lround(static_cast<float>(box.h) * a)));
      w.x = box.x + (box.w - w.w) / 2;
    } else {
      w.h = std::max(2, static_cast<int>(std::lround(static_cast<float>(box.w) / a)));
      w.y = box.y + (box.h - w.h) / 2;
    }
  }
  drawPicture(c, *g, w);
  // v0.99.4: the octave lines where Image Synth plays each C (shared with the
  // Web PAINT, ui/viz_data), labelled at the left.
  {
    const og::ui::ImageGuides gd =
        og::ui::imageGuides(patch(), og::ui::ImageGuideUser{ch, -1, ""},
                            synth_ ? synth_->tempo() : 120.0, g);
    for (const auto& oc : gd.octaves) {
      const int y = w.y + static_cast<int>(std::lround(oc.first * static_cast<float>(w.h - 1)));
      if (y <= w.y || y >= w.bottom() - 1) continue;
      c.hline(w.x, w.right() - 1, y, theme::line2, 0.6f);
      if (w.h >= 40 && y - 8 >= w.y && y <= w.bottom() - 10) {
        // A small dark band under the name, so it reads over a bright photo
        // (the line itself stays visible below the band). No name in the
        // bottom text row, where LOOP is written.
        char lb[8];
        std::snprintf(lb, sizeof lb, "C%d", oc.second);
        const int tw = fonts_.width(Face::Mono, theme::kTiny, lb);
        c.fillRound({w.x + 1, y - 8, tw + 4, 8}, 2, theme::bg, 0.78f);
        fonts_.draw(c, Face::Mono, theme::kTiny, w.x + 3, y - 1, lb, theme::text2);
      }
    }
  }
  auto mark = [&](float u) {
    c.vline(w.x + static_cast<int>(std::clamp(u, 0.0f, 1.0f) * static_cast<float>(w.w - 1)), w.y, w.bottom() - 1, theme::arp);
  };
  mark(param(cp, "start"));
  mark(param(cp, "end"));
  fonts_.draw(c, Face::Mono, theme::kTiny, w.x + static_cast<int>(param(cp, "start") * static_cast<float>(w.w)) + 2, w.bottom() - 2,
              "LOOP", theme::arp);
  char buf[24];
  std::snprintf(buf, sizeof buf, "image:%d", static_cast<int>(param(cp, "image")));
  const int bw = fonts_.width(Face::Mono, theme::kTiny, buf) + 6;
  c.fillRound({box.right() - bw - 2, box.y + 2, bw, 9}, 2, theme::bg, 0.8f);
  fonts_.draw(c, Face::Mono, theme::kTiny, box.right() - bw + 1, box.y + 9, buf, theme::text2);
  og::ModeDisplay d;
  if (shown(ch, d) && d.pos >= 0.0f) {
    const int x = w.x + static_cast<int>(std::clamp(d.pos, 0.0f, 1.0f) * static_cast<float>(w.w - 1));
    c.glow({x, w.y, 1, w.h}, 0, theme::highlight, 1, 0.4f);
    c.vline(x, w.y, w.bottom() - 1, theme::highlight);
  }
}

// --- VA (Mode_VA) ----------------------------------------------------------------

void ChannelScreen::drawVaPage(Canvas& c, int ch) {
  // The configuration as buttons, MAIN and MOD each with its wave and its
  // values, the unison values as chips; MODE on the right of the buttons.
  const State& s = st_[static_cast<size_t>(ch)];
  const og::ChannelPatch& cp = channel(ch);
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  const std::vector<Row> rs = rows(ch);
  const og::ParamLayout& lay = layoutOf(cp);
  auto rowOf = [&](const char* key) {
    const int idx = key ? lay.find(key) : -1;
    for (int i = 0; i < static_cast<int>(rs.size()); ++i)
      if ((key ? rs[static_cast<size_t>(i)].kind == Row::Param && rs[static_cast<size_t>(i)].index == idx
               : rs[static_cast<size_t>(i)].kind == Row::Mode))
        return i;
    return -1;
  };
  auto sel = [&](int i) { return s.focus == Focus::Body && i == s.row; };
  // The configuration buttons (the CONFIG row) and MODE.
  static const char* const kCfg[] = {"SINGLE", "DOUBLE", "FM", "RING"};
  const int cfg = static_cast<int>(param(cp, "config"));
  const int cfgRow = rowOf("config");
  int x = 68;
  for (int k = 0; k < 4; ++k) {
    const int w = fonts_.width(Face::MonoBold, theme::kTiny, kCfg[k]) + 8;
    const Rect b{x, kTop, w, 10};
    if (k == cfg) {
      if (sel(cfgRow)) c.glow(b, 2, ac.main, 2, 0.4f);
      c.fillRound(b, 2, ac.main);
    } else {
      c.strokeRound(b, 2, theme::line2);
    }
    fonts_.draw(c, Face::MonoBold, theme::kTiny, b.x + 4, b.y + 8, kCfg[k], k == cfg ? theme::bg : theme::text2);
    x += w + 3;
  }
  const int modeRow = rowOf(nullptr);
  drawRow(c, ch, {x + 6, kTop, kScreenW - 4 - x - 6, 10}, rs[static_cast<size_t>(modeRow)], sel(modeRow), true);
  // MAIN and MOD.
  struct Side {
    const char* name;
    const char* wave;
    const char* pw;
    std::vector<const char*> keys;
    Rect r;
  };
  const std::vector<Side> sides = {
      {"MAIN", "main_wave", "main_pw", {"main_wave", "main_pw", "main_user"}, {68, kTop + 13, 120, 76}},
      {"MOD", "mod_wave", "mod_pw",
       {"mod_wave", "mod_ratio_mode", "mod_ratio", "mod_freq", "mod_detune", "mod_level", "mod_pw", "mod_user"},
       {192, kTop + 13, 121, 76}}};
  for (const Side& sd : sides) {
    bool hot = false;
    for (const char* k : sd.keys) hot = hot || sel(rowOf(k));
    panel(c, sd.r, ac, hot);
    fonts_.draw(c, Face::MonoBold, theme::kTiny, sd.r.x + 5, sd.r.y + 8, sd.name, ac.light);
    const og::ParamDesc& wd = lay.params[lay.find(sd.wave)];
    const int wave = static_cast<int>(param(cp, sd.wave));
    std::string wn = og::formatParam(wd, static_cast<float>(wave));
    // v0.96: SHAPE (the pulse width, or the phase warp of the other waves; noise has none).
    const float shape = param(cp, sd.pw);
    if (wave == 1 || (wave != 4 && wave != 5 && shape != 0.5f))
      wn += " " + std::to_string(static_cast<int>(std::lround(shape * 100.0f))) + "%";
    const og::PatchResources* res = synth_ ? synth_->resources() : nullptr;
    const int userRef = static_cast<int>(std::lround(param(cp, sd.pw[1] == 'a' ? "main_user" : "mod_user")));
    const og::MipWave* user = wave == 6 && res && userRef >= 1 && userRef <= 8 ? res->waves[static_cast<size_t>(userRef - 1)] : nullptr;
    fonts_.draw(c, Face::Mono, theme::kTiny, sd.r.right() - 5 - fonts_.width(Face::Mono, theme::kTiny, wn), sd.r.y + 8, wn,
                theme::text2);
    // Three periods of the wave (shared with Web PANEL via viz_data).
    const float cy = static_cast<float>(sd.r.y) + 20.0f, half = 7.0f;
    const int nPts = std::max(2, sd.r.w - 9);
    std::vector<float> waveBuf(static_cast<size_t>(nPts));
    sampleVaWave(wave, shape, user, 3, nPts, waveBuf.data(), 1u, false);
    float px = 0.0f, py = 0.0f;
    for (int i = 0; i < nPts; ++i) {
      const float xx = static_cast<float>(sd.r.x + 5 + i), yy = cy - waveBuf[static_cast<size_t>(i)] * half;
      if (i > 0) {
        c.line(px, py, xx, yy, ac.light, 0.22f, 3.0f);
        c.line(px, py, xx, yy, ac.light);
      }
      px = xx;
      py = yy;
    }
    // Its rows (4 at a time, scrolled to the selected one).
    std::vector<int> idx;
    for (const char* k : sd.keys) {
      const int i = rowOf(k);
      if (i >= 0) idx.push_back(i);
    }
    int first = 0;
    for (int k = 0; k < static_cast<int>(idx.size()); ++k)
      if (sel(idx[static_cast<size_t>(k)])) first = std::max(0, std::min(k - 3, static_cast<int>(idx.size()) - 4));
    for (int k = 0; k < 4 && first + k < static_cast<int>(idx.size()); ++k) {
      const int i = idx[static_cast<size_t>(first + k)];
      drawRow(c, ch, {sd.r.x + 3, sd.r.y + 32 + k * kRowH, sd.r.w - 6, kRowH - 1}, rs[static_cast<size_t>(i)], sel(i));
    }
  }
  // The unison chips (and what is left of the layout after them).
  std::vector<int> rest;
  for (const char* k : {"unison", "unison_detune", "unison_spread", "sync", "drift"}) {
    const int i = rowOf(k);
    if (i >= 0) rest.push_back(i);
  }
  for (int i = 0; i < static_cast<int>(rs.size()); ++i) {
    if (rs[static_cast<size_t>(i)].kind != Row::Param) continue;
    bool placed = std::find(rest.begin(), rest.end(), i) != rest.end();
    for (const Side& sd : sides)
      for (const char* k : sd.keys) placed = placed || rowOf(k) == i;
    placed = placed || i == cfgRow;
    if (!placed) rest.push_back(i);
  }
  static const std::pair<const char*, const char*> kChip[] = {
      {"unison", "UNI"}, {"unison_detune", "DET"}, {"unison_spread", "SPR"}, {"sync", "SYNC"}, {"drift", "DRIFT"}};
  x = 68;
  for (int i : rest) {
    const Row& row = rs[static_cast<size_t>(i)];
    std::string label = shortLabel(rowLabel(ch, row));
    for (const auto& kc : kChip)
      if (lay.find(kc.first) == row.index) label = kc.second;
    const std::string v = rowValue(ch, row);
    const int w = fonts_.width(Face::Mono, theme::kTiny, label) + fonts_.width(Face::MonoBold, theme::kTiny, v) + 10;
    if (x + w > kScreenW - 4) break;
    const Rect b{x, kTop + 93, w, 11};
    const bool on = sel(i);
    if (on) {
      c.fillRound(b, 2, ac.bg);
      c.strokeRound(b, 2, ac.main);
    } else {
      c.strokeRound(b, 2, theme::line2);
    }
    const int lw = fonts_.draw(c, Face::Mono, theme::kTiny, b.x + 4, b.y + 8, label, on ? theme::text : theme::text2);
    fonts_.draw(c, Face::MonoBold, theme::kTiny, b.x + 6 + lw, b.y + 8, v, theme::text);
    x += w + 3;
  }
}

// --- FM (Ch_Edit, Op_Edit) -----------------------------------------------------------

void ChannelScreen::drawFmPage(Canvas& c, int ch) {
  // The algorithm (modulators above their carriers, the selected operator
  // lit) with the feedback under it, and the operator table: wave, ratio,
  // level as a bar, envelope (Ch_Edit). MODE and the other globals as chips.
  const State& s = st_[static_cast<size_t>(ch)];
  const og::ChannelPatch& cp = channel(ch);
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  const std::vector<Row> rs = rows(ch);
  const og::ParamLayout& lay = layoutOf(cp);
  const int g0 = og::kFmOps * og::kFmOpParams;
  const og::FmAlgoInfo al = og::fmAlgo(static_cast<int>(cp.params[static_cast<size_t>(g0)]));
  auto sel = [&](int i) { return s.focus == Focus::Body && i == s.row; };
  auto rowOfParam = [&](int idx) {
    for (int i = 0; i < static_cast<int>(rs.size()); ++i)
      if (rs[static_cast<size_t>(i)].kind == Row::Param && rs[static_cast<size_t>(i)].index == idx) return i;
    return -1;
  };
  int selOp = 0;
  if (s.row < static_cast<int>(rs.size()) && rs[static_cast<size_t>(s.row)].kind == Row::Op) selOp = rs[static_cast<size_t>(s.row)].index;
  // The algorithm panel.
  const Rect ap{68, kTop, 73, 110};
  const int algoRow = rowOfParam(g0), fbRow = rowOfParam(g0 + 1);
  panel(c, ap, ac, sel(algoRow));
  char buf[48];
  std::snprintf(buf, sizeof buf, "ALGO %02d", static_cast<int>(cp.params[static_cast<size_t>(g0)]) + 1);
  fonts_.draw(c, Face::MonoBold, theme::kTiny, ap.x + 5, ap.y + 8, buf, sel(algoRow) ? theme::text : ac.light);
  const uint8_t act = al.active();
  std::array<int, og::kFmOps> depth{};
  int maxDepth = 0;
  for (int k = 0; k < og::kFmOps; ++k) {
    if (!(act & (1u << k)) || (al.carriers & (1u << k))) continue;
    for (int t = 0; t < k; ++t)
      if (al.mods[static_cast<size_t>(t)] & (1u << k)) depth[static_cast<size_t>(k)] = std::max(depth[static_cast<size_t>(k)], depth[static_cast<size_t>(t)] + 1);
    maxDepth = std::max(maxDepth, depth[static_cast<size_t>(k)]);
  }
  std::array<Rect, og::kFmOps> box{};
  constexpr int bh = 9;
  int maxCols = 1;
  for (int dd = 0; dd <= maxDepth; ++dd) {
    int cols = 0;
    for (int k = 0; k < og::kFmOps; ++k)
      if ((act & (1u << k)) && depth[static_cast<size_t>(k)] == dd) ++cols;
    maxCols = std::max(maxCols, cols);
  }
  // v0.98.11.1: shrink box width and gap when 4+ operators share a row (e.g.
  // ALGO 08: 1+2+3+4) so every box and its 2 px selection glow stay inside `ap`.
  int bw = 19, gap = 3;
  const int avail = ap.w - 6;
  if (maxCols * bw + (maxCols - 1) * gap > avail) {
    gap = maxCols <= 4 ? 2 : 1;
    bw = std::max(9, (avail - (maxCols - 1) * gap) / maxCols);
  }
  const int rowGap = std::min(22, 70 / std::max(1, maxDepth + 1));
  const int blockH = maxDepth * rowGap + bh + 12;  // the boxes and the carriers' line to OUT
  const int baseY = ap.y + 12 + (ap.h - 28 - blockH) / 2 + maxDepth * rowGap;
  for (int dd = 0; dd <= maxDepth; ++dd) {
    std::vector<int> ops;
    for (int k = og::kFmOps - 1; k >= 0; --k)
      if ((act & (1u << k)) && depth[static_cast<size_t>(k)] == dd) ops.push_back(k);
    const int total = static_cast<int>(ops.size()) * bw + (static_cast<int>(ops.size()) - 1) * gap;
    for (size_t j = 0; j < ops.size(); ++j)
      box[static_cast<size_t>(ops[j])] = {ap.x + (ap.w - total) / 2 + static_cast<int>(j) * (bw + gap), baseY - dd * rowGap, bw, bh};
  }
  int minX = kScreenW, maxX = 0;
  for (int k = 0; k < og::kFmOps; ++k) {
    if (!(act & (1u << k))) continue;
    const Rect& b = box[static_cast<size_t>(k)];
    if (al.carriers & (1u << k)) {
      c.vline(b.x + bw / 2, b.bottom(), baseY + bh + 5, ac.main);
      minX = std::min(minX, b.x + bw / 2);
      maxX = std::max(maxX, b.x + bw / 2);
    }
    for (int t = 0; t < og::kFmOps; ++t) {
      if (!(al.mods[static_cast<size_t>(t)] & (1u << k))) continue;
      const Rect& tb = box[static_cast<size_t>(t)];
      c.line(static_cast<float>(b.x + bw / 2), static_cast<float>(b.bottom()), static_cast<float>(tb.x + bw / 2),
             static_cast<float>(tb.y), ac.light, 0.8f);
    }
  }
  if (maxX >= minX) {
    c.hline(minX, maxX, baseY + bh + 5, ac.main);
    c.vline((minX + maxX) / 2, baseY + bh + 5, baseY + bh + 12, ac.main);
  }
  for (int k = 0; k < og::kFmOps; ++k) {
    if (!(act & (1u << k))) continue;
    const Rect& b = box[static_cast<size_t>(k)];
    const bool carrier = (al.carriers & (1u << k)) != 0;
    const bool lit = selOp == k + 1;
    if (lit) c.glow(b, 2, theme::highlight, 2, 0.45f);
    c.fillRound(b, 2, lit ? theme::highlight : (carrier ? ac.main : ac.bg2));
    if (!lit && !carrier) c.strokeRound(b, 2, ac.main);
    std::snprintf(buf, sizeof buf, "OP%d", k + 1);
    int lx = b.x + 2;
    if (bw < 19) {
      int lw = fonts_.width(Face::MonoBold, theme::kTiny, buf);
      if (lw > b.w - 2) {
        std::snprintf(buf, sizeof buf, "%d", k + 1);
        lw = fonts_.width(Face::MonoBold, theme::kTiny, buf);
      }
      lx = b.x + (b.w - lw) / 2;
    }
    fonts_.draw(c, Face::MonoBold, theme::kTiny, lx, b.y + 7, buf, lit || carrier ? theme::bg : ac.light);
  }
  // FB under the algorithm (the FB row).
  int fbOp = 0;
  for (int k = 0; k < og::kFmOps; ++k)
    if (al.feedback & (1u << k)) fbOp = k + 1;
  std::snprintf(buf, sizeof buf, "FB→OP%d %.2f", fbOp, static_cast<double>(cp.params[static_cast<size_t>(g0 + 1)]));
  const Rect fb{ap.x + 3, ap.bottom() - 12, ap.w - 6, 10};
  if (sel(fbRow)) {
    c.fillRound(fb, 2, ac.bg);
    c.strokeRound(fb, 2, ac.main);
  }
  fonts_.draw(c, Face::Mono, theme::kTiny, fb.x + 2, fb.y + 7, buf, sel(fbRow) ? theme::text : ac.light);
  // The operator table.
  const int tx = 145, tw = kScreenW - 4 - tx;
  const char* const kHead[] = {"OP", "WAVE", "RATIO", "LEVEL", "ENV"};
  const int col[] = {3, 21, 60, 84, 136};
  for (int k = 0; k < 5; ++k) fonts_.draw(c, Face::Mono, theme::kTiny, tx + col[k], kTop + 6, kHead[k], theme::text3);
  for (int op = 1; op <= og::kFmOps; ++op) {
    const int b = (op - 1) * og::kFmOpParams;
    int row = -1;
    for (int i = 0; i < static_cast<int>(rs.size()); ++i)
      if (rs[static_cast<size_t>(i)].kind == Row::Op && rs[static_cast<size_t>(i)].index == op) row = i;
    const Rect rr{tx, kTop + 9 + (op - 1) * 13, tw, 12};
    const bool on = sel(row);
    const bool active = (act & (1u << (op - 1))) != 0;
    c.fillRound(rr, 3, on ? ac.bg : theme::surface);
    c.strokeRound(rr, 3, on ? ac.main : theme::line2);
    const Color ink = active ? theme::text : theme::text3;
    std::snprintf(buf, sizeof buf, "OP%d", op);
    fonts_.draw(c, Face::MonoBold, theme::kTiny, rr.x + col[0], rr.y + 8, buf, ink);
    std::string wave;
    if (cp.params[static_cast<size_t>(b + 1)] >= 0.5f) {
      wave = "USER";  // v0.95.1: the user wave (PATCH > WAVES)
    } else {
      const float m = cp.params[static_cast<size_t>(b)] * static_cast<float>(og::kMorphWaveCount - 1);
      const int wa = std::min(static_cast<int>(m), og::kMorphWaveCount - 1);
      wave = kFmWaves[wa];
      if (m - static_cast<float>(wa) > 0.05f && wa + 1 < og::kMorphWaveCount) wave += std::string("→") + kFmWaves[wa + 1];
    }
    fonts_.draw(c, Face::Mono, theme::kTiny, rr.x + col[1], rr.y + 8, wave, ink);
    if (cp.params[static_cast<size_t>(b + 3)] >= 0.5f)
      std::snprintf(buf, sizeof buf, "%.0fHz", static_cast<double>(cp.params[static_cast<size_t>(b + 4)]));
    else
      std::snprintf(buf, sizeof buf, "%.2f", static_cast<double>(cp.params[static_cast<size_t>(b + 2)]));
    fonts_.draw(c, Face::Mono, theme::kTiny, rr.x + col[2], rr.y + 8, buf, ink);
    const float lv = cp.params[static_cast<size_t>(b + 6)];
    c.fillRect({rr.x + col[3], rr.y + 4, 22, 3}, theme::line2);
    c.fillRect({rr.x + col[3], rr.y + 4, static_cast<int>(std::clamp(lv / 2.0f, 0.0f, 1.0f) * 22.0f), 3},
               on ? theme::text : ac.main);
    std::snprintf(buf, sizeof buf, "%.2f", static_cast<double>(lv));
    fonts_.draw(c, Face::Mono, theme::kTiny, rr.x + col[3] + 25, rr.y + 8, buf, ink);
    const int env = static_cast<int>(cp.params[static_cast<size_t>(b + og::kFmOpParams - 1)]);
    std::snprintf(buf, sizeof buf, env > 0 ? "ENV %d" : "--", env);
    fonts_.draw(c, Face::Mono, theme::kTiny, rr.x + col[4], rr.y + 8, buf, ink);
  }
  // MODE and the other globals as chips under the table.
  int x = tx;
  for (int i = 0; i < static_cast<int>(rs.size()); ++i) {
    const Row& row = rs[static_cast<size_t>(i)];
    const bool global = row.kind == Row::Mode || (row.kind == Row::Param && row.index >= g0 + 2);
    if (!global) continue;
    std::string label = row.kind == Row::Mode ? "MODE" : og::paramLabel(lay.params[row.index]);
    if (label == "MORPH OFS") label = "MRPH";
    if (label == "PITCH ENV") label = "P.ENV";
    if (label == "PITCH DEPTH") label = "P.DEP";
    const std::string v = rowValue(ch, row);
    const int w = fonts_.width(Face::Mono, theme::kTiny, label) + fonts_.width(Face::MonoBold, theme::kTiny, v) + 9;
    const Rect b{x, kTop + 89, w, 11};
    if (sel(i)) {
      c.fillRound(b, 2, ac.bg);
      c.strokeRound(b, 2, ac.main);
    } else {
      c.strokeRound(b, 2, theme::line2);
    }
    const int lw = fonts_.draw(c, Face::Mono, theme::kTiny, b.x + 3, b.y + 8, label, sel(i) ? theme::text : theme::text2);
    fonts_.draw(c, Face::MonoBold, theme::kTiny, b.x + 5 + lw, b.y + 8, v, theme::text);
    x += w + 2;
    if (x > kScreenW - 30) {  // a second line of chips
      x = tx;
    }
  }
}

void ChannelScreen::drawOpPage(Canvas& c, int ch) {
  // The operator page without the page column (Op_Edit): where it is, its
  // wave large (the morph between the 8 FM waves), the 8 waves as cells with
  // the two it is between lit, the morph bar; the values on the right with
  // its envelope under them.
  const State& s = st_[static_cast<size_t>(ch)];
  const og::ChannelPatch& cp = channel(ch);
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  const int g0 = og::kFmOps * og::kFmOpParams;
  const og::FmAlgoInfo al = og::fmAlgo(static_cast<int>(cp.params[static_cast<size_t>(g0)]));
  const int b = (s.op - 1) * og::kFmOpParams;
  // Breadcrumb: A · FM · ALGO 05 › OP2  CARRIER / MODULATOR -> OP1.
  char buf[64];
  std::snprintf(buf, sizeof buf, "%c · FM · ALGO %02d ›", 'A' + ch, static_cast<int>(cp.params[static_cast<size_t>(g0)]) + 1);
  int x = 7 + fonts_.draw(c, Face::Mono, theme::kTiny, 7, kTop + 6, buf, theme::text3) + 4;
  std::snprintf(buf, sizeof buf, "OP%d", s.op);
  x += fonts_.draw(c, Face::DisplayBold, theme::kBody, x, kTop + 7, buf, ac.main) + 4;
  std::string role;
  if (al.carriers & (1u << (s.op - 1))) {
    role = "CARRIER";
  } else {
    role = "MODULATOR →";
    for (int t = 0; t < og::kFmOps; ++t)
      if (al.mods[static_cast<size_t>(t)] & (1u << (s.op - 1))) role += " OP" + std::to_string(t + 1);
  }
  fonts_.draw(c, Face::Mono, theme::kTiny, x, kTop + 6, role, theme::text3);
  // The wave.
  const Rect wp{7, kTop + 11, 170, 58};
  panel(c, wp, ac);
  const bool table = cp.params[static_cast<size_t>(b + 1)] >= 0.5f;
  const float morph = std::clamp(cp.params[static_cast<size_t>(b)] + cp.params[static_cast<size_t>(g0 + 2)], 0.0f, 1.0f);
  const float m = morph * static_cast<float>(og::kMorphWaveCount - 1);
  const int wa = std::min(static_cast<int>(m), og::kMorphWaveCount - 2);
  const float f = m - static_cast<float>(wa);
  if (table)
    std::snprintf(buf, sizeof buf, "WAVE TABLE %d", static_cast<int>(cp.params[static_cast<size_t>(b + 1)]));
  else
    std::snprintf(buf, sizeof buf, "WAVE %s → %s %.2f", kFmWaves[wa], kFmWaves[wa + 1], static_cast<double>(m));
  fonts_.draw(c, Face::MonoBold, theme::kTiny, wp.x + 5, wp.y + 8, buf, ac.light);
  const og::WaveLibrary& lib = og::waveLibrary();
  const float cy = static_cast<float>(wp.y) + 34.0f, half = 20.0f;
  c.hline(wp.x + 2, wp.right() - 3, static_cast<int>(cy), ac.line);
  float px = 0.0f, py = 0.0f;
  for (int i = 0; i < wp.w - 6; ++i) {
    const double ph = 2.0 * static_cast<double>(i) / (wp.w - 6);  // two periods
    const double p = ph - std::floor(ph);
    const float v = table ? std::sin(static_cast<float>(p) * 6.2831853f)
                          : lib.morph[static_cast<size_t>(wa)].readRaw(p) * (1.0f - f) + lib.morph[static_cast<size_t>(wa + 1)].readRaw(p) * f;
    const float xx = static_cast<float>(wp.x + 3 + i), yy = cy - v * half;
    if (i > 0) {
      c.line(px, py, xx, yy, ac.light, 0.25f, 3.0f);
      c.line(px, py, xx, yy, ac.light);
    }
    px = xx;
    py = yy;
  }
  // The 8 waves.
  for (int k = 0; k < og::kMorphWaveCount; ++k) {
    const Rect cell{7 + k * 21, wp.bottom() + 3, 20, 18};
    const bool on = !table && (k == wa || (k == wa + 1 && f > 0.05f));
    c.fillRound(cell, 2, on ? ac.bg : theme::surface);
    c.strokeRound(cell, 2, on ? ac.main : theme::line2);
    float qx = 0.0f, qy = 0.0f;
    for (int i = 0; i < cell.w - 4; ++i) {
      const float v = lib.morph[static_cast<size_t>(k)].readRaw(static_cast<double>(i) / (cell.w - 4));
      const float xx = static_cast<float>(cell.x + 2 + i), yy = static_cast<float>(cell.y) + 6.0f - v * 4.0f;
      if (i > 0) c.line(qx, qy, xx, yy, on ? ac.light : theme::text3);
      qx = xx;
      qy = yy;
    }
    const int lw = fonts_.width(Face::Mono, theme::kTiny - 1, kFmWaves[k]);
    fonts_.draw(c, Face::Mono, theme::kTiny - 1, cell.x + (cell.w - lw) / 2, cell.bottom() - 2, kFmWaves[k], on ? theme::text : theme::text3);
  }
  drawSlider(c, ch, {7, wp.bottom() + 25, 170, 6}, morph, nullptr, nullptr);
  // The values (7 at a time) and the operator's envelope.
  const Rect tr{183, kTop + 11, kScreenW - 4 - 183, 70};
  const std::vector<Row> rs = rows(ch);
  const int n = static_cast<int>(rs.size());
  const int top = std::clamp(s.row - 6, 0, std::max(0, n - 7));
  for (int k = 0; k < 7 && top + k < n; ++k)
    drawRow(c, ch, {tr.x, tr.y + k * kRowH, tr.w, kRowH - 1}, rs[static_cast<size_t>(top + k)], s.focus == Focus::Body && top + k == s.row);
  const Rect er{183, tr.bottom() + 3, tr.w, kSoftTop - 3 - tr.bottom() - 3};
  c.fillRound(er, 3, theme::surface);
  c.strokeRound(er, 3, theme::line2);
  const int env = static_cast<int>(cp.params[static_cast<size_t>(b + og::kFmOpParams - 1)]);
  if (env > 0) {
    EnvGraph g;
    g.env = &patch().envelopes[static_cast<size_t>(env - 1)];
    g.adsr = &patch().masterAdsr;
    g.tempo = synth_ ? synth_->tempo() : 120.0;
    g.accent = ac;
    std::snprintf(buf, sizeof buf, "ENV %d", env);
    g.title = buf;
    c.setClip(er);
    drawEnvelopeGraph(c, fonts_, g, er);
    c.setClip(kBody);
  } else {
    fonts_.draw(c, Face::Mono, theme::kTiny, er.x + 4, er.y + 8, "ENV --", theme::text3);
  }
}

// --- AMP -----------------------------------------------------------------------------

void ChannelScreen::drawSplitGraph(Canvas& c, int ch, const Rect& r) {
  const og::Patch& p = patch();
  const og::ChannelPatch& curCp = p.channels[static_cast<size_t>(ch)];
  const State& s = st_[static_cast<size_t>(ch)];
  bool velFocus = false;
  if (s.focus == Focus::Body) {
    const std::vector<Row> rs = rows(ch);
    if (s.row >= 0 && s.row < static_cast<int>(rs.size()) && rs[static_cast<size_t>(s.row)].kind == Row::Split) {
      velFocus = rs[static_cast<size_t>(s.row)].index >= static_cast<int>(og::SplitParam::VelLow);
    }
  }
  // Header: title or LEARN prompt + current channel summary.
  const Color chCol = channelColor(ch);
  char hdr[40];
  if (splitLearn_) {
    fonts_.draw(c, Face::MonoBold, theme::kTiny, r.x + 4, r.y + 8, "LEARN: PRESS KEY", theme::arp);
  } else {
    fonts_.draw(c, Face::MonoBold, theme::kTiny, r.x + 4, r.y + 8, velFocus ? "VEL SPLIT" : "KEY SPLIT", chCol);
  }
  if (!curCp.keyTrack)
    std::snprintf(hdr, sizeof hdr, "FIX %s", noteName(curCp.fixedNote).c_str());
  else if (velFocus)
    std::snprintf(hdr, sizeof hdr, "V %d-%d", curCp.velLow, curCp.velHigh);
  else
    std::snprintf(hdr, sizeof hdr, "%s-%s", noteName(curCp.keyLow).c_str(), noteName(curCp.keyHigh).c_str());
  const int hw = fonts_.width(Face::Mono, theme::kTiny, hdr);
  fonts_.draw(c, Face::Mono, theme::kTiny, r.right() - 4 - hw, r.y + 8, hdr, theme::text2);

  // 3-channel Key Split tracks (A / B / C) across MIDI 0..127.
  const int bx = r.x + 13;
  const int bw = r.w - 17;
  const int keyTop = r.y + 12;
  const int trH = 12;
  const int trStep = 13;
  static const char kChLbl[3] = {'A', 'B', 'C'};
  for (int i = 0; i < 3; ++i) {
    const og::ChannelPatch& cp = p.channels[static_cast<size_t>(i)];
    const Color col = channelColor(i);
    const theme::Accent ac = theme::accentFor(col);
    const int ty = keyTop + i * trStep;
    const bool isCur = i == ch;
    const Rect tr{bx, ty, bw, trH};
    c.fillRound(tr, 2, theme::surface);
    c.strokeRound(tr, 2, isCur && !velFocus ? col : theme::line2);
    char lb[2] = {kChLbl[i], '\0'};
    fonts_.draw(c, isCur ? Face::MonoBold : Face::Mono, theme::kTiny, r.x + 4, ty + 9, lb,
                cp.enabled ? col : theme::text3);
    if (!cp.enabled) continue;
    const float fillAlpha = isCur ? 0.55f : 0.30f;
    for (int px = 0; px < bw - 2; ++px) {
      const int note = px * 128 / (bw - 2);
      const float g = og::channelKeyGain(cp, note);
      if (g <= 0.0f) continue;
      const int h = std::max(1, static_cast<int>(std::lround(g * static_cast<float>(trH - 2))));
      const int y0 = ty + trH - 1 - h;
      c.fillRect({bx + 1 + px, y0, 1, h}, col, fillAlpha);
      c.fillRect({bx + 1 + px, y0, 1, 1}, isCur ? col : ac.line);
    }
    if (!cp.keyTrack) {
      const int fx = bx + 1 + static_cast<int>(cp.fixedNote) * (bw - 2) / 128;
      c.fillRect({fx, ty + 1, 1, trH - 2}, theme::text);
    }
  }

  // Mini keyboard bar (0..127) with octave ticks and live sounding notes.
  const int kbY = keyTop + 3 * trStep + 1;
  const Rect kb{bx, kbY, bw, 8};
  c.fillRound(kb, 1, theme::surface);
  for (int o = 0; o <= 10; ++o) {
    const int ox = bx + 1 + o * 12 * (bw - 2) / 128;
    if (ox < kb.right()) c.vline(ox, kb.y + 1, kb.bottom() - 1, o == 5 ? theme::text2 : theme::line2);
  }
  // C4 marker label under/inside mini keyboard.
  if (synth_) {
    const og::DisplayTap& tap = synth_->engine().display();
    for (int n = 0; n < 128; ++n) {
      if (!tap.noteSounding(n)) continue;
      const int nx = bx + 1 + n * (bw - 2) / 128;
      c.fillRect({nx, keyTop, 1, 3 * trStep + 9}, theme::text, 0.85f);
    }
  }

  // 3-channel Velocity Split tracks (1..127).
  const int velHdrY = kb.bottom() + 9;
  fonts_.draw(c, Face::Mono, theme::kTiny, r.x + 4, velHdrY, "VEL", velFocus ? chCol : theme::text3);
  fonts_.draw(c, Face::Mono, theme::kTiny, bx, velHdrY, "1", theme::text3);
  fonts_.draw(c, Face::Mono, theme::kTiny, bx + bw / 2 - 4, velHdrY, "64", theme::text3);
  fonts_.draw(c, Face::Mono, theme::kTiny, bx + bw - 13, velHdrY, "127", theme::text3);
  const int velTop = velHdrY + 2;
  const int vH = 6;
  const int vStep = 7;
  for (int i = 0; i < 3; ++i) {
    const og::ChannelPatch& cp = p.channels[static_cast<size_t>(i)];
    const Color col = channelColor(i);
    const int ty = velTop + i * vStep;
    const bool isCur = i == ch;
    const Rect tr{bx, ty, bw, vH};
    c.fillRound(tr, 1, theme::surface);
    c.strokeRound(tr, 1, isCur && velFocus ? col : theme::line2);
    char lb[2] = {kChLbl[i], '\0'};
    fonts_.draw(c, isCur ? Face::MonoBold : Face::Mono, theme::kTiny, r.x + 4, ty + 6, lb,
                cp.enabled ? col : theme::text3);
    if (!cp.enabled) continue;
    const float fillAlpha = isCur && velFocus ? 0.65f : isCur ? 0.45f : 0.28f;
    for (int px = 0; px < bw - 2; ++px) {
      const int vel = 1 + px * 127 / (bw - 2);
      const float g = og::channelVelGain(cp, vel);
      if (g <= 0.0f) continue;
      const int h = std::max(1, static_cast<int>(std::lround(g * static_cast<float>(vH - 2))));
      c.fillRect({bx + 1 + px, ty + vH - 1 - h, 1, h}, col, fillAlpha);
    }
  }
}

void ChannelScreen::drawAmpPage(Canvas& c, int ch) {
  // The amp envelope (or 3-channel split diagram when a split row is selected)
  // as the main picture, the values on the right.
  drawPages(c, ch);
  drawMaxVoices(c);  // v0.99.35: here too, by PATCH's VOICES
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  panel(c, kPanel, ac);
  c.setClip(kPanel);
  if (splitRowSelected(ch) || splitLearn_)
    drawSplitGraph(c, ch, kPanel);
  else if (patchRowSelected(ch))
    drawPatchGraph(c, ch, kPanel);
  else
    drawAmpGraph(c, ch, kPanel);
  c.setClip(kBody);
  drawRows(c, ch, kTable);
}

// --- The page ---------------------------------------------------------------------

Rect ChannelScreen::knobAnchor(int ch) const {
  const State& s = st_[static_cast<size_t>(ch)];
  const og::ChannelPatch& cp = channel(ch);
  if (s.page == 0 && s.op > 0) return {7, kTop + 11, 170, 58};
  if (s.page == 1 || s.page == 2) return {68, kHeaderH + 19, 157, 96};
  if (s.page == 3) return kPanel;
  switch (cp.mode) {
    case og::SynthMode::VA:
      // Place over the edited oscillator's waveform strip (h = 31) so no
      // value-table row in either MAIN or MOD is ever covered.
      return knobOverlayVaMain_ ? Rect{68, kTop + 13, 120, 31} : Rect{192, kTop + 13, 121, 31};
    case og::SynthMode::FM: return {68, kTop, 73, 97};  // above the bottom FB->OP row
    case og::SynthMode::Voice: return {68, 53, 96, 78};
    case og::SynthMode::Vector:
    case og::SynthMode::West:
    case og::SynthMode::Modal:
    case og::SynthMode::Grand:
    case og::SynthMode::Vocoder: return {66, kHeaderH + 5, 130, 110};
    case og::SynthMode::Wavetable:
    case og::SynthMode::Additive:
    case og::SynthMode::Granular: return {kPanel.x, kPanel.y, kPanel.w, 98};
    default: return kPanel;
  }
}

void ChannelScreen::draw(Canvas& c, int ch, double ms) {
  if (ms >= 0.0) nowMs_ = ms;
  const State& s = st_[static_cast<size_t>(ch)];
  const og::ChannelPatch& cp = channel(ch);
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  if (s.page == 0 && s.op > 0) {
    drawOpPage(c, ch);
  } else if (s.page == 1 || s.page == 2) {
    drawPages(c, ch);
    drawSlotPage(c, ch, s.page - 1);
  } else if (s.page == 3) {
    drawAmpPage(c, ch);
  } else {
    drawPages(c, ch);
    drawMaxVoices(c);
    if (!cp.enabled) {
      drawRows(c, ch, kTable);
      fonts_.draw(c, Face::Text, theme::kBody, kPanel.x + 30, kPanel.y + 50, tr("ch.channel_off"), theme::text3);
    } else {
      switch (cp.mode) {
        case og::SynthMode::VA: drawVaPage(c, ch); break;
        case og::SynthMode::FM: drawFmPage(c, ch); break;
        case og::SynthMode::Voice: drawVoice(c, ch); break;
        case og::SynthMode::Vector: drawVector(c, ch); break;
        case og::SynthMode::West: drawWest(c, ch); break;
        case og::SynthMode::Modal: drawModal(c, ch); break;
        case og::SynthMode::Grand: drawGrand(c, ch); break;
        case og::SynthMode::Vocoder: drawVocoder(c, ch); break;
        case og::SynthMode::Sampler:
        case og::SynthMode::Tape:
          if (s.zoneList) {  // v0.98.8.1: the zone list (v0.98.8.3: the tape set's too)
            drawZoneList(c, ch);
            break;
          }
          [[fallthrough]];
        default: {
          const Rect pr = cp.mode == og::SynthMode::Wavetable || cp.mode == og::SynthMode::Additive || cp.mode == og::SynthMode::Granular
                              ? Rect{kPanel.x, kPanel.y, kPanel.w, 98}
                              : kPanel;
          c.setClip({pr.x, pr.y, pr.w, kSoftTop - 1 - pr.y});
          switch (cp.mode) {
            case og::SynthMode::Wavetable: drawWtGraph(c, ch, pr); break;
            case og::SynthMode::Additive: drawAddGraph(c, ch, pr); break;
            case og::SynthMode::Granular: drawGranGraph(c, ch, pr); break;
            case og::SynthMode::Sampler: drawSampGraph(c, ch, pr); break;
            case og::SynthMode::Tape: drawTapeGraph(c, ch, pr); break;  // (the list: above)
            default: drawImageGraph(c, ch, pr); break;
          }
          c.setClip(kBody);
          drawRows(c, ch, kTable);
          break;
        }
      }
    }
  }
  if (s.page == 0 && isTape(ch) && s.tapeChooser) drawTapeChooser(c, ch);  // v0.98.8.3
  if (s.page == 0 && isTape(ch) && s.autoList) drawAutoList(c, ch);
  if (pending_.active) {  // v0.98.8.3.1: free the groups no channel plays?
    const Rect b{30, 48, 260, 46};
    c.fillRect(kBody, theme::bg, 0.6f);
    c.glow(b, 4, ac.main, 3, 0.4f);
    c.fillRound(b, 4, theme::surface);
    c.strokeRound(b, 4, ac.main);
    int y = b.y + 12;
    for (const std::string& l : wrapText(fonts_, Face::Text, theme::kSmall, pending_.question, b.w - 16, 2)) {
      fonts_.draw(c, Face::Text, theme::kSmall, b.x + 8, y, l, theme::text);
      y += 11;
    }
    fonts_.draw(c, Face::Text, theme::kTiny, b.x + 8, b.bottom() - 6, tr("ch.idle_keys"), theme::accentLight);
  }
  if (copyAsk_.active) {  // v0.99.24: overwrite an enabled destination channel?
    const Rect b{30, 48, 260, 46};
    const std::string sn(1, static_cast<char>('A' + copyAsk_.src));
    const std::string dn(1, static_cast<char>('A' + copyAsk_.dst));
    c.fillRect(kBody, theme::bg, 0.6f);
    c.glow(b, 4, ac.main, 3, 0.4f);
    c.fillRound(b, 4, theme::surface);
    c.strokeRound(b, 4, ac.main);
    int y = b.y + 12;
    for (const std::string& l : wrapText(fonts_, Face::Text, theme::kSmall, trf("ch.copy_confirm", {sn, dn}), b.w - 16, 2)) {
      fonts_.draw(c, Face::Text, theme::kSmall, b.x + 8, y, l, theme::text);
      y += 11;
    }
    fonts_.draw(c, Face::Text, theme::kTiny, b.x + 8, b.bottom() - 6, tr("ch.copy_keys"), theme::accentLight);
  }
  if (undoAsk_) {  // v0.99.29 (R2): the whole patch goes back, the unsaved changes are lost
    const Rect b{30, 48, 260, 46};
    c.fillRect(kBody, theme::bg, 0.6f);
    c.glow(b, 4, ac.main, 3, 0.4f);
    c.fillRound(b, 4, theme::surface);
    c.strokeRound(b, 4, ac.main);
    int y = b.y + 12;
    for (const std::string& l : wrapText(fonts_, Face::Text, theme::kSmall, tr("ch.undo_confirm"), b.w - 16, 2)) {
      fonts_.draw(c, Face::Text, theme::kSmall, b.x + 8, y, l, theme::text);
      y += 11;
    }
    fonts_.draw(c, Face::Text, theme::kTiny, b.x + 8, b.bottom() - 6, tr("ch.undo_keys"), theme::accentLight);
  }
  if (octave_.checking || octave_.asking) {  // v0.98.8.6: AUTO's octave check
    const Rect b{30, 48, 260, 46};
    c.fillRect(kBody, theme::bg, 0.6f);
    c.glow(b, 4, ac.main, 3, 0.4f);
    c.fillRound(b, 4, theme::surface);
    c.strokeRound(b, 4, ac.main);
    const int oct = std::abs(octave_.shift) / 12;
    const std::string q = octave_.checking ? tr("ch.octave_checking")
                                           : trf(octave_.shift > 0 ? "ch.octave_up" : "ch.octave_down", {std::to_string(oct)});
    int y = b.y + 12;
    for (const std::string& l : wrapText(fonts_, Face::Text, theme::kSmall, q, b.w - 16, 2)) {
      fonts_.draw(c, Face::Text, theme::kSmall, b.x + 8, y, l, theme::text);
      y += 11;
    }
    fonts_.draw(c, Face::Text, theme::kTiny, b.x + 8, b.bottom() - 6, tr(octave_.checking ? "ch.octave_stop" : "ch.octave_keys"),
                theme::accentLight);
  }
  if (nameEntry_ || !overwriteAsk_.empty()) {  // v0.98.8.3: SAVE's name, over the page
    const Rect b{78, 56, 224, 30};
    c.glow(b, 4, ac.main, 3, 0.4f);
    c.fillRound(b, 4, theme::surface);
    c.strokeRound(b, 4, ac.main);
    if (nameEntry_) {
      fonts_.draw(c, Face::Text, theme::kTiny, b.x + 6, b.y + 10, tr("ch.set_name"), theme::text3);
      fonts_.draw(c, Face::MonoBold, theme::kBody, b.x + 6, b.y + 24, "Tapes/" + text_.withCaret() + ".json", theme::text);
    } else {
      fonts_.draw(c, Face::Text, theme::kTiny, b.x + 6, b.y + 12, trf("ch.set_exists", {og::tapeSetRel(overwriteAsk_)}), theme::text);
      fonts_.draw(c, Face::Text, theme::kTiny, b.x + 6, b.y + 24, tr("ch.set_overwrite"), theme::accentLight);
    }
  }
  if (lyrics_.active()) lyrics_.draw(c, fonts_, ac);
  if (pickerOpen()) picker_->draw(c, 0.0);  // v0.98.8.1: over the page
  if (loadingShown_) {  // v0.98.8.5: new material being prepared (the patch sounds as before until it is)
    const std::string t = tr("ch.loading_material");
    const int w = fonts_.width(Face::Text, theme::kTiny, t) + 12;
    const Rect b{kScreenW - 4 - w, kSoftTop - 18, w, 13};
    c.fillRound(b, 3, theme::surface);
    c.strokeRound(b, 3, ac.line);
    fonts_.draw(c, Face::Text, theme::kTiny, b.x + 6, b.y + 10, t, ac.light);
  }
  const bool modalOver =
      (s.page == 0 && isTape(ch) && (s.tapeChooser || s.autoList)) || pending_.active || copyAsk_.active || undoAsk_ ||
      lyrics_.active() || octave_.checking || octave_.asking || nameEntry_ || !overwriteAsk_.empty() || pickerOpen() ||
      (s.page == 0 && s.zoneList && (cp.mode == og::SynthMode::Sampler || isTape(ch))) || pathEditing(ch) ||
      curveEditing(ch);
  const bool bigKnobOn = !synth_ || synth_->device().bigKnob;
  if (bigKnobOn && !modalOver && !knobSuppressed_ && message_.empty() &&
      knobOverlayCh_ == ch && knobOverlay_.visible(nowMs_)) {
    drawKnobOverlay(c, fonts_, knobAnchor(ch), knobOverlay_, nowMs_);
  }
  if (!message_.empty()) {
    drawToast(c, fonts_, message_, ac.main, {68, 0, kScreenW - 72, 0}, kSoftTop - 5);
  }
}

}  // namespace og::ui
