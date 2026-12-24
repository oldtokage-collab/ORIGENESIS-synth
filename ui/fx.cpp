#include "fx.h"
#include "i18n.h"
#include "panel_meta.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "config.h"
#include "fx/fx_params.h"

namespace og::ui {

namespace {

const char* const kPadNames[8] = {"DRIVE", "CRUSH", "CHORUS", "TAPE", "M.COMB", "DELAY", "REVERB", "LIMIT"};
const char* const kUnitNames[8] = {"DRIVE", "CRUSH", "CHORUS", "TAPE", "MULTICOMB", "DELAY", "REVERB", "LIMITER"};
constexpr int kTop = kHeaderH + 5;
constexpr Rect kPic{8, kTop, 199, 110};
constexpr Rect kTableR{213, kTop, kScreenW - 213 - 4, 100};
constexpr int kRowH = 10;
constexpr float kTau = 6.2831853f;

// The note values of Delay's TIME with SYNC (beats).
struct NoteValue {
  float beats;
  const char* name;
};
constexpr NoteValue kNotes[] = {{0.125f, "1/32"}, {1.0f / 6.0f, "1/16T"}, {0.1875f, "1/32D"}, {0.25f, "1/16"},
                                {1.0f / 3.0f, "1/8T"}, {0.375f, "1/16D"}, {0.5f, "1/8"},   {2.0f / 3.0f, "1/4T"},
                                {0.75f, "1/8D"},   {1.0f, "1/4"},         {4.0f / 3.0f, "1/2T"}, {1.5f, "1/4D"},
                                {2.0f, "1/2"},     {3.0f, "1/2D"},        {4.0f, "1/1"}};

float dbOf(float g) { return g > 1e-6f ? 20.0f * std::log10(g) : -120.0f; }

}  // namespace

FxScreen::FxScreen(Fonts& fonts, Synth* synth) : fonts_(fonts), synth_(synth) {}

const char* FxScreen::beatsName(float beats) {
  for (const NoteValue& n : kNotes)
    if (std::fabs(n.beats - beats) < 1e-3f) return n.name;
  return nullptr;
}

float FxScreen::stepBeats(float beats, int dir) {
  // The next note value up / down (from a value between two: the nearer one
  // in that direction).
  constexpr int n = static_cast<int>(sizeof kNotes / sizeof kNotes[0]);
  if (dir > 0) {
    for (int i = 0; i < n; ++i)
      if (kNotes[i].beats > beats + 1e-3f) return kNotes[i].beats;
    return kNotes[n - 1].beats;
  }
  for (int i = n - 1; i >= 0; --i)
    if (kNotes[i].beats < beats - 1e-3f) return kNotes[i].beats;
  return kNotes[0].beats;
}

const char* fxUnitName(int unit) { return unit >= 0 && unit < 8 ? kUnitNames[unit] : ""; }

float FxScreen::param(int unit, const char* key) const {
  return synth_ ? synth_->patch().fx.param(static_cast<og::FxType>(unit), key) : 0.0f;
}

// --- Rows -----------------------------------------------------------------------

int FxScreen::rowCount(int unit) const {
  if (unit == kLimiter) return 6;
  const og::ParamLayout& lay = og::fxLayout(static_cast<og::FxType>(unit));
  return lay.count + 1 - (unit == static_cast<int>(og::FxType::Delay) ? 1 : 0);  // + STATE; Delay: beats in TIME
}

int FxScreen::rowParam(int unit, int row) const {
  const og::ParamLayout& lay = og::fxLayout(static_cast<og::FxType>(unit));
  if (unit == static_cast<int>(og::FxType::Delay)) {
    const int beats = lay.find("beats");
    if (row >= beats) ++row;  // skip "beats": TIME shows it with SYNC
  }
  return row < lay.count ? row : -1;
}

std::string FxScreen::rowLabel(int unit, int row) const {
  if (unit == kLimiter) {
    static const char* const k[] = {"CEILING", "RELEASE", "HOLD", "GR NOW", "PEAK 3 s", "HOLD PEAK"};
    return k[row];
  }
  const int i = rowParam(unit, row);
  if (i < 0) return "STATE";
  const og::ParamDesc& d = og::fxLayout(static_cast<og::FxType>(unit)).params[i];
  return fxParamLabel(d);
}

std::string FxScreen::delayTime() const {
  const int u = static_cast<int>(og::FxType::Delay);
  char buf[32];
  if (param(u, "sync") > 0.5f) {
    const float b = param(u, "beats");
    if (const char* n = beatsName(b)) return n;
    std::snprintf(buf, sizeof buf, "%.2f BEAT", static_cast<double>(b));
    return buf;
  }
  std::snprintf(buf, sizeof buf, "%.0f ms", static_cast<double>(param(u, "time_ms")));
  return buf;
}

std::string FxScreen::rowValue(int unit, int row) const {
  char buf[32];
  if (unit == kLimiter) {
    switch (row) {
      case 0: std::snprintf(buf, sizeof buf, "%.1f dB", og::config::kLimiterCeilingDb); return buf;
      case 1: std::snprintf(buf, sizeof buf, "%.0f ms", og::config::kLimiterReleaseMs); return buf;
      case 2: std::snprintf(buf, sizeof buf, "%.0f ms", og::config::kLimiterHoldMs); return buf;
      case 3: std::snprintf(buf, sizeof buf, "%.1f dB", static_cast<double>(grNow_)); return buf;
      case 4: {
        float p = 0.0f;
        for (int k = 0; k < histCount_; ++k) {
          const int i = (histHead_ - 1 - k + kHist) % kHist;
          if (now_ - grMs_[static_cast<size_t>(i)] > 3000.0) break;
          p = std::max(p, peak_[static_cast<size_t>(i)]);
        }
        if (p <= 1e-6f) return "-- dBFS";
        std::snprintf(buf, sizeof buf, "%.1f dBFS", static_cast<double>(dbOf(p)));
        return buf;
      }
      default:
        if (holdPeak_ <= 1e-6f) return "-- dBFS";
        std::snprintf(buf, sizeof buf, "%.1f dBFS", static_cast<double>(dbOf(holdPeak_)));
        return buf;
    }
  }
  const int i = rowParam(unit, row);
  if (i < 0) return synth_ && synth_->fxBypassed(unit) ? "BYPASS" : "ON";
  const og::ParamDesc& d = og::fxLayout(static_cast<og::FxType>(unit)).params[i];
  const float v = synth_ ? synth_->patch().fx.units[static_cast<size_t>(unit)].params[static_cast<size_t>(i)] : d.def;
  if (std::strcmp(d.key, "time_ms") == 0) return delayTime();
  if (std::strcmp(d.key, "feedback") == 0) {
    std::snprintf(buf, sizeof buf, "%.0f %%", static_cast<double>(v) * 100.0);
    return buf;
  }
  return og::formatParam(d, v);
}

KnobSpec FxScreen::rowKnob(int unit, int row) const {
  if (unit == kLimiter) return KnobSpec{};
  const int i = rowParam(unit, row);
  if (i < 0) return knobBool(!(synth_ && synth_->fxBypassed(unit)));
  const og::ParamLayout& lay = og::fxLayout(static_cast<og::FxType>(unit));
  const og::ParamDesc& d = lay.params[i];
  const float v = synth_ ? synth_->patch().fx.units[static_cast<size_t>(unit)].params[static_cast<size_t>(i)] : d.def;
  if (std::strcmp(d.key, "time_ms") == 0 && param(unit, "sync") > 0.5f) {
    constexpr int n = static_cast<int>(sizeof kNotes / sizeof kNotes[0]);
    const float b = param(unit, "beats");
    int idx = 0;
    for (int k = 0; k < n; ++k) {
      if (std::fabs(kNotes[k].beats - b) < 1e-3f) {
        idx = k;
        break;
      }
      if (kNotes[k].beats < b) idx = k;
    }
    return knobChoice(idx, n);
  }
  return knobFromParam(d, v);
}

void FxScreen::changeRow(int unit, int row, int dir, bool big) {
  if (!synth_ || unit == kLimiter) return;  // the limiter is fixed (SPEC 19 #78)
  const int i = rowParam(unit, row);
  if (i < 0) {
    toggleBypass(unit);
    return;
  }
  const og::ParamLayout& lay = og::fxLayout(static_cast<og::FxType>(unit));
  const og::ParamDesc& d = lay.params[i];
  const float v = synth_->patch().fx.units[static_cast<size_t>(unit)].params[static_cast<size_t>(i)];
  if (std::strcmp(d.key, "time_ms") == 0 && param(unit, "sync") > 0.5f) {
    const int b = lay.find("beats");
    synth_->setFxParam(unit, b, stepBeats(param(unit, "beats"), dir));
    return;
  }
  if (std::strcmp(d.key, "feedback") == 0 || std::strcmp(d.key, "mix") == 0) {  // whole percents
    const float step = big ? 0.10f : 0.01f;
    synth_->setFxParam(unit, i, std::round((v + static_cast<float>(dir) * step) * 100.0f) / 100.0f);
    return;
  }
  synth_->setFxParam(unit, i, og::stepParam(d, v, dir, big));
}

void FxScreen::toggleBypass(int unit) {
  if (!synth_) return;
  if (unit == kLimiter) {
    message_ = tr("fx.limiter_fixed");
    return;
  }
  if (synth_->dry()) return;  // DRY holds every unit off
  synth_->setFxBypass(unit, !synth_->fxBypassed(unit));
}

// --- Keys -----------------------------------------------------------------------

void FxScreen::handle(const KeyAction& a, double ms) {
  now_ = ms;
  if (a.type == KeyAction::Release) return;
  message_.clear();
  const bool press = a.type == KeyAction::Press;
  if (a.fn() && digitOf(a.key) >= 0) return;  // fn + 1 .. 7 (bypass) are the App's, on every screen
  // fn + F / Z / X / C (the device's arrows, the PC arrows in og_sim) go on as arrows.
  const Arrow ar = arrowOf(a.key);
  State& s = st_;
  if (!s.open) {  // the pads, 4 x 2
    knobOverlay_.clear();
    const int col = s.pad % 4, row = s.pad / 4;
    if (ar == Arrow::Left) s.pad = row * 4 + std::max(0, col - 1);
    else if (ar == Arrow::Right) s.pad = row * 4 + std::min(3, col + 1);
    else if (ar == Arrow::Up || ar == Arrow::Down) s.pad = (ar == Arrow::Up ? 0 : 4) + col;
    else if (press && a.key == Key::Enter) s.open = true;
    return;
  }
  if (press && a.key == Key::Esc) {
    knobOverlay_.clear();
    s.open = false;
    return;
  }
  int& row = s.row[static_cast<size_t>(s.pad)];
  if (ar == Arrow::Up || ar == Arrow::Down) {
    knobOverlay_.clear();
    row = std::clamp(row + (ar == Arrow::Up ? -1 : 1), 0, rowCount(s.pad) - 1);
  } else if (ar == Arrow::Left || ar == Arrow::Right) {
    changeRow(s.pad, row, ar == Arrow::Left ? -1 : 1, a.shift());
    if (s.pad != kLimiter && (!synth_ || synth_->device().bigKnob)) {
      knobOverlay_.trigger(rowLabel(s.pad, row), rowValue(s.pad, row), rowKnob(s.pad, row), theme::accent, ms);
    } else {
      knobOverlay_.clear();
    }
  }
}

SoftKeys FxScreen::softKeys() const {
  SoftKeys k{};
  const Color ac = theme::accent;
  auto key = [&](const char* label, bool on = false) { return SoftKey{label, Icon::None, on, ac}; };
  if (!st_.open) {
    k[0] = key("BYPASS", st_.pad < kLimiter && synth_ && synth_->fxBypassed(st_.pad));
    k[1] = key("EDIT");
    k[2] = key("DRY", synth_ && synth_->dry());
    return k;
  }
  if (st_.pad == kLimiter) {
    k[0] = key("RESET");
    return k;
  }
  // The unit's main values (the mockup's TIME FDBK MIX TONE for Delay), then BYPASS.
  static const char* const kKeys[7][4] = {{"DRIVE", "TONE", "MIX", nullptr},  {"BITS", "DOWN", "MIX", nullptr},
                                          {"RATE", "DEPTH", "MIX", nullptr},  {"WOW", "FLUTTER", "AGE", "MIX"},
                                          {"FREQ", "FDBK", "MIX", nullptr},   {"TIME", "FDBK", "MIX", "TONE"},
                                          {"SIZE", "WIDTH", "MIX", nullptr}};
  const int row = st_.row[static_cast<size_t>(st_.pad)];
  for (int i = 0; i < 4; ++i) {
    const char* l = kKeys[st_.pad][i];
    if (!l) continue;
    k[static_cast<size_t>(i)] = key(l, false);
  }
  // Light the key of the selected row.
  for (int i = 0; i < 4; ++i)
    if (!k[static_cast<size_t>(i)].label.empty()) {
      const int target = [&] {
        for (int r = 0; r < rowCount(st_.pad); ++r) {
          std::string lab = rowLabel(st_.pad, r);
          const std::string kl = k[static_cast<size_t>(i)].label;
          if (lab == kl || (kl == "FDBK" && lab == "FEEDBACK") || (kl == "DOWN" && lab == "DOWNSAMPLE")) return r;
        }
        return -1;
      }();
      k[static_cast<size_t>(i)].on = target == row;
    }
  for (auto& s : k) {
    if (s.label == "TONE") s.path = "M3 15c4 0 4-6 9-6s5 6 9 6";  // FX_Delay: a curve
    if (s.label == "MIX") s.path = "M4 8h16M14 5v6M4 16h16M10 13v6";  // FX_Delay: two faders
  }
  k[4] = key("BYPASS", synth_ && synth_->fxBypassed(st_.pad));
  return k;
}

void FxScreen::softKey(int index, const KeyAction& a, double ms) {
  (void)ms;
  if (a.type == KeyAction::Repeat) return;
  State& s = st_;
  if (!s.open) {
    if (index == 2) {  // DRY: while held (UI_SPEC 10, SPEC 19 #78)
      if (synth_) synth_->setDry(a.type == KeyAction::Press);
      return;
    }
    if (a.type != KeyAction::Press) return;
    message_.clear();
    if (index == 0) toggleBypass(s.pad);
    else if (index == 1) s.open = true;
    return;
  }
  if (a.type != KeyAction::Press) return;
  knobOverlay_.clear();
  message_.clear();
  if (s.pad == kLimiter) {
    if (index == 0) {
      holdPeak_ = 0.0f;
      message_ = tr("fx.peak_cleared");
    }
    return;
  }
  if (index == 4) {
    toggleBypass(s.pad);
    return;
  }
  const std::string want = softKeys()[static_cast<size_t>(index)].label;
  for (int r = 0; r < rowCount(s.pad); ++r) {
    const std::string lab = rowLabel(s.pad, r);
    if (lab == want || (want == "FDBK" && lab == "FEEDBACK") || (want == "DOWN" && lab == "DOWNSAMPLE"))
      s.row[static_cast<size_t>(s.pad)] = r;
  }
}

bool FxScreen::update(double ms) {
  now_ = ms;
  const bool knobExpired = knobOverlay_.update(ms);
  if (!synth_) return knobExpired;
  og::DisplayTap& tap = synth_->engine().display();
  og::PerfView v;
  tap.perfView(v);
  const float pk = std::max(v.peakL, v.peakR);
  grNow_ = -dbOf(std::min(1.0f, v.limiterGain));
  if (grNow_ < 0.05f) grNow_ = 0.0f;
  grDb_[static_cast<size_t>(histHead_)] = grNow_;
  peak_[static_cast<size_t>(histHead_)] = pk;
  grMs_[static_cast<size_t>(histHead_)] = ms;
  histHead_ = (histHead_ + 1) % kHist;
  histCount_ = std::min(kHist, histCount_ + 1);
  holdPeak_ = std::max(holdPeak_, pk);
  peakL_ = std::max(v.peakL, peakL_ * 0.85f);
  peakR_ = std::max(v.peakR, peakR_ * 0.85f);
  // A new note starts Delay's white line.
  bool fresh = false;
  for (int w = 0; w < 4; ++w) {
    uint32_t bits = 0;
    for (int k = 0; k < 32; ++k) bits |= tap.noteSounding(w * 32 + k) ? 1u << k : 0u;
    if (bits & ~notesPrev_[static_cast<size_t>(w)]) fresh = true;
    notesPrev_[static_cast<size_t>(w)] = bits;
  }
  if (fresh) lastNoteMs_ = ms;
  // Moving: the meters and the limiter's graph always; the Delay line while it runs.
  if (st_.open && st_.pad == kLimiter) return true;
  if (!st_.open) {  // the LIMIT pad
    const uint64_t h = static_cast<uint64_t>(peakL_ * 200.0f) * 1000 + static_cast<uint64_t>(peakR_ * 200.0f) +
                       (static_cast<uint64_t>(grNow_ * 10.0f) << 32);
    const bool changed = knobExpired || h != lastShown_;
    lastShown_ = h;
    return changed;
  }
  return knobExpired || (st_.pad == static_cast<int>(og::FxType::Delay) && ms - lastNoteMs_ < 8000.0);
}

// --- Drawing --------------------------------------------------------------------

std::string FxScreen::mainValue(int unit) const {
  char buf[32];
  switch (unit) {
    case 0: std::snprintf(buf, sizeof buf, "%.2f", static_cast<double>(param(unit, "drive"))); return buf;
    case 1: std::snprintf(buf, sizeof buf, "%.0f BIT", static_cast<double>(param(unit, "bits"))); return buf;
    case 2: std::snprintf(buf, sizeof buf, "%.2f", static_cast<double>(param(unit, "depth"))); return buf;
    case 3: std::snprintf(buf, sizeof buf, "AGE %.0f", static_cast<double>(param(unit, "age")) * 100.0); return buf;
    case 4: std::snprintf(buf, sizeof buf, "%.0f Hz", static_cast<double>(param(unit, "freq"))); return buf;
    case 5: return delayTime();
    case 6: std::snprintf(buf, sizeof buf, "SIZE %.0f", static_cast<double>(param(unit, "size")) * 100.0); return buf;
    default: std::snprintf(buf, sizeof buf, "GR %.1f", static_cast<double>(grNow_)); return buf;
  }
}

void FxScreen::drawPicture(Canvas& c, int unit, const Rect& r, bool large, Color col, float alpha) {
  // The pad's picture; on a unit's page the same, large.
  const float lw = large ? 1.6f : 1.2f;
  const float cx = static_cast<float>(r.x), cy = static_cast<float>(r.y) + static_cast<float>(r.h) * 0.5f;
  const float w = static_cast<float>(r.w), h = static_cast<float>(r.h);
  auto curve = [&](auto f, float a = 1.0f) {
    float px = cx, py = cy - f(0.0f) * h * 0.45f;
    for (int i = 1; i <= r.w; ++i) {
      const float t = static_cast<float>(i) / w;
      const float x = cx + static_cast<float>(i), y = cy - f(t) * h * 0.45f;
      c.line(px, py, x, y, col, alpha * a, lw);
      px = x;
      py = y;
    }
  };
  switch (unit) {
    case 0: {  // Drive: the transfer curve (steeper with more drive)
      const float g = 1.0f + param(unit, "drive") * 8.0f;
      curve([g](float t) { return std::tanh((t * 2.0f - 1.0f) * g) / std::tanh(g); });
      break;
    }
    case 1: {  // Crush: a sine in steps (bits: the height of a step; downsample: the width)
      const int levels = std::clamp(static_cast<int>(std::pow(2.0f, param(unit, "bits") / 3.0f)), 2, 24);
      const int hold = std::clamp(static_cast<int>(param(unit, "downsample")), 1, 32);
      const int steps = std::clamp(48 / hold, 4, 48);
      float py = 0.0f;
      for (int s = 0; s < steps; ++s) {
        const float t = (static_cast<float>(s) + 0.5f) / static_cast<float>(steps);
        const float q = std::round(std::sin(t * kTau) * static_cast<float>(levels)) / static_cast<float>(levels);
        const float x0 = cx + w * static_cast<float>(s) / static_cast<float>(steps);
        const float x1 = cx + w * static_cast<float>(s + 1) / static_cast<float>(steps);
        const float y = cy - q * h * 0.42f;
        if (s > 0) c.line(x0, py, x0, y, col, alpha, lw);
        c.line(x0, y, x1, y, col, alpha, lw);
        py = y;
      }
      break;
    }
    case 2: {  // Chorus: two sines apart by the depth
      const float d = 0.15f + param(unit, "depth") * 0.6f;
      curve([](float t) { return 0.7f * std::sin(t * kTau * 2.0f); });
      curve([d](float t) { return 0.7f * std::sin(t * kTau * 2.0f + d * 3.0f); }, 0.55f);
      break;
    }
    case 3: {  // Tape: two reels
      const int rad = std::min(r.h / 2 - 2, r.w / 5);
      for (int k = 0; k < 2; ++k) {
        const float rx = cx + w * (k == 0 ? 0.3f : 0.7f), ry = cy;
        const float rr = static_cast<float>(k == 0 ? rad : rad * 4 / 5);
        float px = rx + rr, py = ry;
        for (int i = 1; i <= 32; ++i) {
          const float a = kTau * static_cast<float>(i) / 32.0f;
          const float x = rx + rr * std::cos(a), y = ry + rr * std::sin(a);
          c.line(px, py, x, y, col, alpha, lw);
          px = x;
          py = y;
        }
        c.fillRound({static_cast<int>(rx) - 1, static_cast<int>(ry) - 1, 3, 3}, 1, col, alpha);
      }
      break;
    }
    case 4: {  // MultiComb: the teeth (count x 3)
      const int teeth = std::clamp(static_cast<int>(param(unit, "count")) * 2, 2, 12);
      const float tw = w / static_cast<float>(teeth);
      for (int i = 0; i < teeth; ++i) {
        const float x0 = cx + tw * static_cast<float>(i);
        c.line(x0, cy + h * 0.42f, x0 + tw * 0.5f, cy - h * 0.42f, col, alpha, lw);
        c.line(x0 + tw * 0.5f, cy - h * 0.42f, x0 + tw, cy + h * 0.42f, col, alpha, lw);
      }
      break;
    }
    case 5: {  // Delay (pad): the echoes falling by the feedback
      const float fb = param(unit, "feedback");
      const int n = 6;
      const float bw = w / static_cast<float>(n);
      float level = 1.0f;
      for (int i = 0; i < n; ++i) {
        const int bh = std::max(1, static_cast<int>(level * h * 0.85f));
        c.fillRound({static_cast<int>(cx + bw * static_cast<float>(i) + 2.0f), r.bottom() - bh, std::max(2, static_cast<int>(bw * 0.45f)), bh}, 1,
                    col, alpha * (i == 0 ? 1.0f : 0.75f));
        level *= fb;
      }
      break;
    }
    case 6: {  // Reverb: the tail (longer with the size)
      const float k = 2.0f + (1.0f - param(unit, "size")) * 10.0f;
      for (int i = 0; i < r.w; ++i) {
        const float t = static_cast<float>(i) / w;
        const int hh = std::max(1, static_cast<int>(std::exp(-t * k) * h * 0.95f));
        c.vline(r.x + i, r.bottom() - hh, r.bottom(), col, alpha * 0.45f);
        c.blend(r.x + i, r.bottom() - hh, col, alpha);
      }
      break;
    }
    default: {  // the limiter: the output L / R and the ceiling
      const float ceil = static_cast<float>(std::pow(10.0, og::config::kLimiterCeilingDb / 20.0));
      const int full = r.w * 4 / 5;
      for (int k = 0; k < 2; ++k) {
        const float p = std::min(1.0f, (k == 0 ? peakL_ : peakR_) / ceil);
        const int bw = std::max(1, static_cast<int>(p * static_cast<float>(full)));
        c.fillRound({r.x, r.y + 3 + k * (r.h / 2), bw, r.h / 2 - 5}, 1, col, alpha);
      }
      for (int y = r.y; y < r.bottom(); y += 2) c.blend(r.x + full + 4, y, theme::text, alpha);
      break;
    }
  }
}

void FxScreen::drawPads(Canvas& c) {
  const bool dry = synth_ && synth_->dry();
  for (int i = 0; i < 8; ++i) {
    const Rect p{8 + (i % 4) * 77, kTop + (i / 4) * 56, 72, 52};
    const bool limiter = i == kLimiter;
    const bool bypassed = !limiter && synth_ && (synth_->fxBypassed(i) || dry);
    const bool off = !limiter && !bypassed && param(i, "mix") <= 0.0f;
    const bool sel = i == st_.pad;
    const bool dim = bypassed || off;
    if (sel) c.glow(p, 4, theme::accent, 2, 0.35f);
    c.fillRound(p, 4, dim ? theme::surface : theme::accentBg2);
    c.strokeRound(p, 4, sel ? theme::accent : dim ? theme::line2 : theme::accentLine);
    fonts_.draw(c, Face::MonoBold, theme::kSmall, p.x + 5, p.y + 10, kPadNames[i], dim ? theme::text3 : theme::text);
    // The F key (the limiter has none).
    char fk[4];
    std::snprintf(fk, sizeof fk, limiter ? "-" : "F%d", i + 1);
    const int fw = fonts_.width(Face::MonoBold, theme::kTiny, fk) + 6;
    const Rect fb{p.right() - 5 - fw, p.y + 3, fw, 9};
    if (dim) {
      c.strokeRound(fb, 2, theme::line2);
    } else {
      c.fillRound(fb, 2, theme::accent);
    }
    fonts_.draw(c, Face::MonoBold, theme::kTiny, fb.x + 3, fb.y + 7, fk, dim ? theme::text3 : theme::bg);
    drawPicture(c, i, {p.x + 6, p.y + 15, p.w - 12, 20}, false, dim ? theme::text3 : theme::accentLight, dim ? 0.6f : 1.0f);
    const std::string v = bypassed ? (dry ? "DRY" : "BYPASS") : off ? "MIX 0" : mainValue(i);
    fonts_.draw(c, Face::Mono, theme::kTiny, p.x + 5, p.bottom() - 5, v, dim ? theme::text3 : theme::text2);
  }
  if (!message_.empty()) {
    drawToast(c, fonts_, message_, theme::accent, kBody, kSoftTop - 5);
  }
}

void FxScreen::drawUnit(Canvas& c, double ms) {
  const int u = st_.pad;
  const bool bypassed = synth_ && synth_->fxBypassed(u);
  const bool off = param(u, "mix") <= 0.0f;
  c.fillRound(kPic, 4, theme::accentBg2);
  c.strokeRound(kPic, 4, theme::accentLine);
  std::string title = kUnitNames[u];
  if (u == static_cast<int>(og::FxType::Delay)) {
    title += " · " + delayTime();
    if (param(u, "sync") > 0.5f) {
      char buf[24];
      const double tempo = synth_ ? synth_->tempo() : 120.0;
      std::snprintf(buf, sizeof buf, " · %.0f ms", static_cast<double>(param(u, "beats")) * 60000.0 / tempo);
      title += buf;
    }
  }
  fonts_.draw(c, Face::Mono, theme::kTiny, kPic.x + 5, kPic.y + 8, title, theme::accentLight);
  std::string right = bypassed ? "BYPASS" : off ? "MIX 0" : "";
  if (right.empty() && u == static_cast<int>(og::FxType::Delay) && param(u, "pingpong") > 0.5f) right = "PING-PONG";
  if (!right.empty())
    fonts_.draw(c, Face::Mono, theme::kTiny, kPic.right() - 5 - fonts_.width(Face::Mono, theme::kTiny, right), kPic.y + 8, right,
                bypassed || off ? theme::text3 : theme::accentLight);
  const Color col = bypassed || off ? theme::text3 : theme::accentLight;
  if (u == static_cast<int>(og::FxType::Delay)) {
    // FX_Delay: the echoes in time (one cell = the delay time), L up and R
    // down taking turns with ping-pong, the height = how loud; the white line
    // is the time since the last note.
    const Rect g{kPic.x + 14, kPic.y + 14, kPic.w - 22, 80};
    const int mid = g.y + g.h / 2;
    c.hline(g.x, g.right(), mid, theme::accentLine);
    fonts_.draw(c, Face::Mono, theme::kTiny, kPic.x + 5, g.y + 7, "L", theme::text3);
    fonts_.draw(c, Face::Mono, theme::kTiny, kPic.x + 5, g.bottom(), "R", theme::text3);
    const bool pp = param(u, "pingpong") > 0.5f;
    const float fb = param(u, "feedback");
    const double tempo = synth_ ? synth_->tempo() : 120.0;
    const double stepMs = param(u, "sync") > 0.5f ? static_cast<double>(param(u, "beats")) * 60000.0 / tempo
                                                  : static_cast<double>(param(u, "time_ms"));
    const int cells = 6;
    const int cw = g.w / (cells + 1);
    float level = 1.0f;
    for (int i = 0; i <= cells; ++i) {
      const int x = g.x + 4 + i * cw;
      const int bh = std::max(2, static_cast<int>(level * static_cast<float>(g.h / 2 - 4)));
      const bool up = !pp || i % 2 == 0;
      const bool down = !pp || i % 2 == 1 || i == 0;
      const Color bc = i == 0 ? theme::text : col;
      if (up) c.fillRound({x, mid - bh, 5, bh}, 2, bc, i == 0 ? 1.0f : 0.8f);
      if (down && (i > 0 || !pp)) c.fillRound({x, mid + 1, 5, bh}, 2, bc, i == 0 ? 1.0f : 0.8f);
      if (i > 0) {
        char n[4];
        std::snprintf(n, sizeof n, "%d", i);
        fonts_.draw(c, Face::Mono, theme::kTiny, x, up ? mid - bh - 3 : mid + bh + 9, n, theme::text3);
      }
      level *= fb;
    }
    const double since = ms - lastNoteMs_;
    if (since >= 0.0 && stepMs > 0.0 && since < stepMs * (cells + 0.5)) {
      const int x = g.x + 6 + static_cast<int>(since / stepMs * cw);
      c.vline(x, g.y, g.bottom(), theme::text, 0.8f);
    }
    char buf[16];
    std::snprintf(buf, sizeof buf, "%.0f", stepMs);
    fonts_.draw(c, Face::Text, theme::kTiny + 1, kPic.x + 5, kPic.bottom() - 4,
                fitText(fonts_, Face::Text, theme::kTiny + 1, trf("fx.delay_legend", {buf}), kPic.w - 10), theme::text3);
  } else {
    drawPicture(c, u, {kPic.x + 12, kPic.y + 18, kPic.w - 24, kPic.h - 30}, true, col, 1.0f);
  }
  // The values.
  const int n = rowCount(u), sel = st_.row[static_cast<size_t>(u)];
  const int shown = kTableR.h / kRowH;
  const int top = std::clamp(sel - shown + 1, 0, std::max(0, n - shown));
  for (int k = 0; k < shown && top + k < n; ++k) {
    const int i = top + k;
    const Rect rr{kTableR.x, kTableR.y + k * kRowH, kTableR.w, kRowH - 1};
    const std::string v = rowValue(u, i);
    ValueRowStyle st;
    st.selected = i == sel;
    st.accentColor = theme::accent;
    st.valueColor = v == "ON" ? theme::accent : v == "BYPASS" ? theme::text3 : theme::text;
    drawValueRow(c, fonts_, rr, rowLabel(u, i), v, rowKnob(u, i), st);
  }
  fonts_.draw(c, Face::Text, theme::kTiny + 1, kTableR.x + 2, kPic.bottom() - 4, tr("fx.esc_to_list"), theme::text3);
  const bool bigKnobOn = !synth_ || synth_->device().bigKnob;
  if (bigKnobOn && !knobSuppressed_ && message_.empty() && knobOverlay_.visible(ms)) {
    drawKnobOverlay(c, fonts_, kPic, knobOverlay_, ms);
  }
}

void FxScreen::drawLimiter(Canvas& c, double ms) {
  // FX_Limiter: the gain reduction of the last 4 s (down from 0 dB), the
  // output meters with the ceiling.
  c.fillRound(kPic, 4, theme::accentBg2);
  c.strokeRound(kPic, 4, theme::accentLine);
  fonts_.draw(c, Face::Mono, theme::kTiny, kPic.x + 5, kPic.y + 8, "LIMITER · ALWAYS ON", theme::accentLight);
  char buf[48];
  std::snprintf(buf, sizeof buf, "GR %.1f dB", static_cast<double>(grNow_));
  fonts_.draw(c, Face::Mono, theme::kTiny, kPic.right() - 5 - fonts_.width(Face::Mono, theme::kTiny, buf), kPic.y + 8, buf,
              theme::accentLight);
  fonts_.draw(c, Face::Text, theme::kTiny + 1, kPic.x + 5, kPic.y + 19, tr("fx.gr_history"), theme::text3);
  const Rect g{kPic.x + 6, kPic.y + 23, kPic.w - 42, 34};
  const float range = 6.0f;  // dB down to the bottom
  for (int d = 0; d <= 6; d += 3) {
    const int y = g.y + static_cast<int>(static_cast<float>(d) / range * static_cast<float>(g.h - 2));
    c.hline(g.x, g.right(), y, d == 0 ? theme::text3 : theme::accentLine);
    std::snprintf(buf, sizeof buf, d == 0 ? "0 dB" : "-%d dB", d);
    fonts_.draw(c, Face::Mono, theme::kTiny, g.right() + 3, y + 3, buf, theme::text3);
  }
  // The history, newest on the right.
  int prevX = -1, prevY = 0;
  for (int k = 0; k < histCount_; ++k) {
    const int i = (histHead_ - 1 - k + kHist) % kHist;
    const double age = ms - grMs_[static_cast<size_t>(i)];
    if (age > 4000.0) break;
    const int x = g.right() - static_cast<int>(age / 4000.0 * g.w);
    const float d = std::min(range, grDb_[static_cast<size_t>(i)]);
    const int y = g.y + static_cast<int>(d / range * static_cast<float>(g.h - 2));
    if (y > g.y) c.vline(x, g.y, y, theme::accent, 0.35f);
    if (prevX >= 0) c.line(static_cast<float>(prevX), static_cast<float>(prevY), static_cast<float>(x), static_cast<float>(y), theme::accentLight, 1.0f, 1.2f);
    prevX = x;
    prevY = y;
  }
  // The meters: -40 .. 0 dB, green to amber to red; the ceiling line.
  fonts_.draw(c, Face::Text, theme::kTiny + 1, kPic.x + 5, kPic.y + 70, tr("fx.output"), theme::text3);
  const Rect m{kPic.x + 16, kPic.y + 74, kPic.w - 32, 9};
  auto xOf = [&](float db) { return m.x + static_cast<int>((std::clamp(db, -40.0f, 0.0f) + 40.0f) / 40.0f * static_cast<float>(m.w)); };
  for (int k = 0; k < 2; ++k) {
    const Rect b{m.x, m.y + k * 12, m.w, m.h};
    fonts_.draw(c, Face::Mono, theme::kTiny, kPic.x + 6, b.y + 7, k == 0 ? "L" : "R", theme::text3);
    c.fillRound(b, 2, theme::accentBg);
    const int to = xOf(dbOf(k == 0 ? peakL_ : peakR_));
    for (int x = b.x; x < to; ++x) {
      const float db = (static_cast<float>(x - m.x) / static_cast<float>(m.w)) * 40.0f - 40.0f;
      const Color cc = db < -12.0f ? theme::chB : db < -4.0f ? theme::arp : theme::accent;
      c.vline(x, b.y, b.bottom() - 1, cc);
    }
  }
  const int cx = xOf(static_cast<float>(og::config::kLimiterCeilingDb));
  c.vline(cx, m.y - 3, m.y + 23, theme::text);
  std::snprintf(buf, sizeof buf, "%.1f dB", og::config::kLimiterCeilingDb);
  fonts_.draw(c, Face::Mono, theme::kTiny, cx - fonts_.width(Face::Mono, theme::kTiny, buf) / 2, kPic.bottom() - 3, buf, theme::text2);
  // The values: the fixed ones dim.
  for (int i = 0; i < 6; ++i) {
    const Rect rr{kTableR.x, kTableR.y + i * kRowH, kTableR.w, kRowH - 1};
    const bool fixed = i < 3;
    fonts_.draw(c, Face::Mono, theme::kTiny, rr.x + 3, rr.y + 7, rowLabel(kLimiter, i), fixed ? theme::text3 : theme::text2);
    const std::string v = rowValue(kLimiter, i);
    fonts_.draw(c, Face::MonoBold, theme::kTiny, rr.right() - 3 - fonts_.width(Face::MonoBold, theme::kTiny, v), rr.y + 7, v,
                fixed ? theme::text3 : theme::text);
  }
  const int y = kTableR.y + 6 * kRowH + 10;
  // v0.95.1: one sentence, on two lines when it does not fit one; then "(always on, fixed)".
  std::vector<std::string> note = wrapText(fonts_, Face::Text, theme::kTiny + 1, tr("fx.limiter_note"), kTableR.w - 2, 2);
  note.push_back(fitText(fonts_, Face::Text, theme::kTiny + 1, tr("fx.limiter_note3"), kTableR.w - 2));
  for (size_t k = 0; k < note.size(); ++k)
    fonts_.draw(c, Face::Text, theme::kTiny + 1, kTableR.x + 2, y + 10 * static_cast<int>(k), note[k], theme::text3);
}

void FxScreen::draw(Canvas& c, double ms) {
  if (!st_.open) drawPads(c);
  else if (st_.pad == kLimiter) drawLimiter(c, ms);
  else drawUnit(c, ms);
  if (st_.open && !message_.empty()) {
    drawToast(c, fonts_, message_, theme::accent, kBody, kSoftTop - 5);
  }
}

}  // namespace og::ui

namespace og::ui {

og::ModDest FxScreen::selectedDest() const {
  // A unit's page (not the limiter's): its four matrix targets (v0.98.7).
  const int unit = st_.pad;
  if (!st_.open || unit >= 7 || !og::isValidFxType(unit)) return og::ModDest::None;
  const int index = rowParam(unit, st_.row[static_cast<size_t>(unit)]);
  if (index < 0) return og::ModDest::None;
  const og::ParamLayout& lay = og::fxLayout(static_cast<og::FxType>(unit));
  for (int k = 0; k < 4; ++k)
    if (lay.targets[static_cast<size_t>(k)] == index)
      return static_cast<og::ModDest>(static_cast<int>(og::ModDest::FxDriveP1) + unit * 4 + k);
  return og::ModDest::None;
}

}  // namespace og::ui
