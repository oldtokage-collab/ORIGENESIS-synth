#include "mod.h"
#include "i18n.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "core/amp_params.h"
#include "env_graph.h"
#include "fx/fx_params.h"
#include "mod/envelope.h"
#include "mod/lfo.h"
#include "modes/mode.h"
#include "proc/proc.h"

namespace og::ui {

namespace {

const char* const kPageNames[] = {"ENV", "LFO", "MATRIX"};
constexpr int kRowH = 10;
// v0.93 (Env_Edit): the picture on the left, the panels on the right, the
// ENV / LFO / MATRIX buttons at the bottom right.
constexpr int kTop = kHeaderH + 5;
constexpr Rect kGraph{7, kTop, 207, 110};
constexpr Rect kPoint{219, kTop, kScreenW - 219 - 4, 52};   // ENV: POINT; LFO: the values
constexpr Rect kAdsr{219, kTop + 55, kScreenW - 219 - 4, 38};
constexpr Rect kChips{219, kTop + 99, kScreenW - 219 - 4, 10};
constexpr Rect kLfoRows{219, kTop, kScreenW - 219 - 4, 94};
constexpr int kListRowH = 9;
constexpr int kMatrixRows = 9;

theme::Accent modAccent() { return theme::accentFor(tabColor(Tab::Mod)); }

std::string upper(std::string s) {
  for (char& ch : s) ch = ch == '_' ? ' ' : static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
  return s;
}

// Beat lengths for tempo-synced times (envelopes in beats, LFO sync).
constexpr float kBeats[] = {0.0625f, 0.125f, 0.1875f, 0.25f, 0.375f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f, 3.0f,
                            4.0f,    6.0f,   8.0f,    12.0f, 16.0f,  24.0f, 32.0f, 48.0f, 64.0f};
constexpr int kBeatCount = static_cast<int>(sizeof kBeats / sizeof kBeats[0]);

float stepBeats(float v, int dir, bool big, bool allowZero) {
  int i = 0;
  while (i < kBeatCount - 1 && kBeats[i] < v - 1e-4f) ++i;  // first >= v
  if (allowZero && v <= 0.0f) return dir > 0 ? kBeats[0] : 0.0f;
  const bool on = std::fabs(kBeats[i] - v) < 1e-4f;
  int j = dir > 0 ? (on ? i + (big ? 3 : 1) : i) : i - (big ? 3 : 1);
  if (j < 0) return allowZero ? 0.0f : kBeats[0];
  return kBeats[std::min(j, kBeatCount - 1)];
}

std::string formatBeats(float b) {
  char buf[16];
  for (int den : {16, 8, 4, 2}) {
    const float n = b * static_cast<float>(den);
    if (b < 1.0f && std::fabs(n - std::round(n)) < 1e-3f) {
      std::snprintf(buf, sizeof buf, "%d/%d", static_cast<int>(std::lround(n)), den);
      return buf;
    }
  }
  std::snprintf(buf, sizeof buf, "%g", static_cast<double>(b));
  return buf;
}

std::string formatMs(float ms) {
  char buf[24];
  if (ms >= 1000.0f)
    std::snprintf(buf, sizeof buf, "%.2f s", static_cast<double>(ms) / 1000.0);
  else
    std::snprintf(buf, sizeof buf, "%.0f ms", static_cast<double>(ms));
  return buf;
}

float stepMs(float v, int dir, bool big) {
  // A semitone of time (x 2^(1/12)), large: half an octave; 0 <-> 1 ms.
  if (v < 1.0f) return dir > 0 ? 1.0f : 0.0f;
  const float out = v * std::exp2(static_cast<float>(dir) * (big ? 0.5f : 1.0f / 12.0f));
  if (out < 1.0f) return 0.0f;
  return std::min(std::round(out * 10.0f) / 10.0f, og::kEnvMaxTimeMs);
}

const char* const kCurveNames[] = {"SLOPE", "STEP", "QUAD"};
const char* const kGroupNames[] = {"NONE", "A", "D", "S", "R"};
const char* const kLoopNames[] = {"OFF", "HELD", "ALWAYS"};
const char* const kTemplates[] = {"ADSR", "PERC", "SWELL", "GATE", "RANDOM", "CONSTANT"};
constexpr int kTemplateCount = 6;

og::EnvelopeDef makeTemplate(int t, bool bipolar) {
  switch (t) {
    case 0: return og::envAdsr(5.0f, 300.0f, 0.7f, 300.0f);
    case 1: return og::envPercussive(2.0f, 400.0f);
    case 2: return og::envSwell(800.0f, 800.0f);
    case 3: return og::envGatePattern(0xB6B6u, 16, 0.25f);
    case 4: return og::envRandomSteps(8, 0.25f, 0x5EEDu, bipolar);
    default: return og::envConstant(1.0f);
  }
}

}  // namespace

// --- Names --------------------------------------------------------------------

std::string modSourceLabel(og::ModSource s, uint8_t cc) {
  const int e = og::modSourceEnvIndex(s), l = og::modSourceLfoIndex(s);
  if (e >= 0) return "ENV " + std::to_string(e + 1);
  if (l >= 0) return "LFO " + std::to_string(l + 1);
  switch (s) {
    case og::ModSource::None: return "--";
    case og::ModSource::Velocity: return "VELO";
    case og::ModSource::NoteNumber: return "NOTE";
    case og::ModSource::Aftertouch: return "AFTER";
    case og::ModSource::ModWheel: return "MOD WH";
    case og::ModSource::PitchBend: return "BEND";
    case og::ModSource::MidiCC: return "CC " + std::to_string(cc);
    case og::ModSource::ImuTiltX: return "TILT X";
    case og::ModSource::ImuTiltY: return "TILT Y";
    case og::ModSource::ImuShake: return "SHAKE";
    case og::ModSource::CameraBrightness: return "CAM BRT";
    case og::ModSource::CameraHue: return "CAM HUE";
    case og::ModSource::CameraMotion: return "CAM MOV";
    case og::ModSource::MicLevel: return "MIC";
    case og::ModSource::RandomPerNote: return "RANDOM";
    case og::ModSource::Sustain: return "SUSTAIN";  // v0.99.18
    default: return upper(og::modSourceInfo(s).name);
  }
}

bool modSourceAvailable(og::ModSource s, bool cameraAvailable) {
  if (s == og::ModSource::CameraBrightness || s == og::ModSource::CameraHue || s == og::ModSource::CameraMotion)
    return cameraAvailable;
  return true;
}

std::string modDestLabel(const og::Patch& p, og::ModDest d) {
  if (d == og::ModDest::None) return "--";
  const og::ModDestInfo& info = og::modDestInfo(d);
  const std::string ch = info.channel >= 0 ? std::string(1, static_cast<char>('A' + info.channel)) + " " : "";
  int unit = 0, target = 0;
  if (og::modDestFxTarget(d, unit, target)) {
    const og::ParamLayout& lay = og::fxLayout(static_cast<og::FxType>(unit));
    const int i = lay.targets[static_cast<size_t>(target)];
    return upper(og::fxName(static_cast<og::FxType>(unit))) + " " + (i >= 0 ? og::paramLabel(lay.params[i]) : "P" + std::to_string(target + 1));
  }
  const int lr = og::modDestLfoRate(d);
  if (lr >= 0) return "LFO" + std::to_string(lr + 1) + " RATE";
  switch (info.param) {
    case og::ChannelParam::ModeTarget: {
      const og::ChannelPatch& cp = p.channels[static_cast<size_t>(info.channel)];
      const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
      const int i = cp.enabled ? lay.target(info.target, cp.params.data()) : -1;
      return ch + (i >= 0 ? og::paramLabel(lay.params[i]) : "MODE" + std::to_string(info.target + 1));
    }
    case og::ChannelParam::Slot1Target:
    case og::ChannelParam::Slot2Target: {
      const int s = info.param == og::ChannelParam::Slot1Target ? 0 : 1;
      const og::ProcSlotPatch& sp = p.channels[static_cast<size_t>(info.channel)].slots[static_cast<size_t>(s)];
      const og::ParamLayout& lay = *og::procOps(sp.type).layout;
      const int i = lay.targets[static_cast<size_t>(info.target)];
      return ch + "S" + std::to_string(s + 1) + " " + (i >= 0 ? og::paramLabel(lay.params[i]) : "P" + std::to_string(info.target + 1));
    }
    case og::ChannelParam::Level: return info.channel >= 0 ? ch + "LEVEL" : "LEVEL";
    case og::ChannelParam::Pan: return info.channel >= 0 ? ch + "PAN" : "PAN";
    case og::ChannelParam::Pitch: return info.channel >= 0 ? ch + "PITCH" : "PITCH";
    case og::ChannelParam::Fine: return ch + "FINE";
    default: break;
  }
  if (d == og::ModDest::GlitchProb) return "GLITCH";
  return upper(info.name);
}

bool modDestVisible(const og::Patch& p, og::ModDest d) {
  const og::ModDestInfo& info = og::modDestInfo(d);
  if (info.param == og::ChannelParam::ModeTarget && info.target >= 8 && info.channel >= 0 &&
      info.channel < og::config::kNumChannels) {
    const og::ChannelPatch& cp = p.channels[static_cast<size_t>(info.channel)];
    if (!cp.enabled) return false;
    const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
    return lay.target(info.target, cp.params.data()) >= 0;
  }
  return true;
}

std::vector<og::ModDest> modDestOrder(const og::Patch& p) {
  std::vector<og::ModDest> out;
  out.reserve(static_cast<size_t>(og::kModDestCount));
  for (int i = 0; i < og::kModDestCount; ++i) {
    const auto d = static_cast<og::ModDest>(i);
    if (d == og::ModDest::AMode9 || d == og::ModDest::BMode9 || d == og::ModDest::CMode9) continue;
    if (!modDestVisible(p, d)) continue;
    out.push_back(d);
    if (d == og::ModDest::AMode8 && modDestVisible(p, og::ModDest::AMode9)) out.push_back(og::ModDest::AMode9);
    if (d == og::ModDest::BMode8 && modDestVisible(p, og::ModDest::BMode9)) out.push_back(og::ModDest::BMode9);
    if (d == og::ModDest::CMode8 && modDestVisible(p, og::ModDest::CMode9)) out.push_back(og::ModDest::CMode9);
  }
  return out;
}

// --- Screen -------------------------------------------------------------------

ModScreen::ModScreen(Fonts& fonts, Synth* synth) : fonts_(fonts), synth_(synth) { local_ = og::makeInitPatch(); }

const og::Patch& ModScreen::patch() const { return synth_ ? synth_->patch() : local_; }

bool ModScreen::envUsed(int listIndex) const {
  const og::Patch& p = patch();
  const int id = envId(listIndex);
  if (id >= og::kAmpEnvId) return p.channels[static_cast<size_t>(id - og::kAmpEnvId)].enabled;
  for (const og::ModSlot& m : p.matrix)
    if (og::modSourceEnvIndex(m.source) == id || og::modSourceEnvIndex(m.via) == id) return true;
  for (const og::ChannelPatch& cp : p.channels) {
    if (!cp.enabled) continue;
    const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
    for (int i = 0; i < lay.count; ++i)
      if (lay.params[i].kind == og::ParamKind::EnvRef && static_cast<int>(cp.params[static_cast<size_t>(i)]) == id + 1) return true;
    for (const og::ProcSlotPatch& sp : cp.slots) {
      const og::ParamLayout& sl = *og::procOps(sp.type).layout;
      for (int i = 0; i < sl.count; ++i)
        if (sl.params[i].kind == og::ParamKind::EnvRef && static_cast<int>(sp.params[static_cast<size_t>(i)]) == id + 1) return true;
    }
  }
  return false;
}

bool ModScreen::lfoUsed(int lfo) const {
  for (const og::ModSlot& m : patch().matrix)
    if (og::modSourceLfoIndex(m.source) == lfo || og::modSourceLfoIndex(m.via) == lfo) return true;
  return false;
}

void ModScreen::setEnvelope(const og::EnvelopeDef& e) {
  const int id = envId(st_.envIndex);
  if (synth_) {
    synth_->setEnvelope(id, e);
  } else {
    og::EnvelopeDef* d = og::envelopeById(local_, id);
    *d = e;
    og::sanitize(*d);
  }
  st_.point = std::clamp(st_.point, 0, env().numPoints - 1);
}

void ModScreen::setEnvField(og::EnvField f, float v) {
  const int id = envId(st_.envIndex);
  if (synth_)
    synth_->setEnvField(id, st_.point, f, v);
  else
    og::setEnvField(*og::envelopeById(local_, id), st_.point, f, v);
}

void ModScreen::setLfo(og::LfoField f, float v) {
  if (synth_)
    synth_->setLfoField(st_.lfo, f, v);
  else
    og::setLfoField(local_.lfos[static_cast<size_t>(st_.lfo)], f, v);
}

void ModScreen::setSlot(int slot, const og::ModSlot& m) {
  if (synth_)
    synth_->setMatrixSlot(slot, m);
  else
    local_.matrix[static_cast<size_t>(slot)] = m;
}

// --- ENV (Env_Edit, v0.93) --------------------------------------------------------

std::string ModScreen::envRowLabel(EnvRow r) const {
  static const char* const kLabels[kEnvRows] = {"ENVELOPE", "TIME",     "VALUE",      "CURVE",    "GROUP",   "SLOPE",
                                               "VEL TIME", "VEL LEVEL", "SUSTAIN",   "LOOP",     "LOOP S",  "LOOP E",
                                               "UNIT",     "A",         "D",         "S",        "R"};
  return kLabels[static_cast<int>(r)];
}

std::string ModScreen::envRowValue(EnvRow r) const {
  const og::EnvelopeDef& e = env();
  const og::EnvPoint& pt = e.points[static_cast<size_t>(std::clamp(st_.point, 0, e.numPoints - 1))];
  char buf[32];
  switch (r) {
    case EnvRow::Title: {
      const int id = envId(st_.envIndex);
      return id >= og::kAmpEnvId ? std::string("AMP ") + static_cast<char>('A' + id - og::kAmpEnvId) : "ENV " + std::to_string(id + 1);
    }
    case EnvRow::Time:
      if (st_.point == 0) return "--";
      return e.unit == og::TimeUnit::Beats ? formatBeats(pt.time) + " BT" : formatMs(pt.time);
    case EnvRow::Level: std::snprintf(buf, sizeof buf, "%.2f", static_cast<double>(pt.level)); return buf;
    case EnvRow::Curve: return st_.point == 0 ? "--" : kCurveNames[static_cast<int>(pt.curve)];
    case EnvRow::Slope: std::snprintf(buf, sizeof buf, "%+.2f", static_cast<double>(pt.slope)); return buf;
    case EnvRow::Group: return kGroupNames[static_cast<int>(pt.group)];
    case EnvRow::VelTime: std::snprintf(buf, sizeof buf, "%+.2f", static_cast<double>(pt.velTime)); return buf;
    case EnvRow::VelLevel: std::snprintf(buf, sizeof buf, "%+.2f", static_cast<double>(pt.velLevel)); return buf;
    case EnvRow::Sustain: return e.sustainPoint < 0 ? "OFF" : "PT " + std::to_string(e.sustainPoint + 1);
    case EnvRow::Loop: return kLoopNames[static_cast<int>(e.loopMode)];
    case EnvRow::LoopStart: return "PT " + std::to_string(e.loopStart + 1);
    case EnvRow::LoopEnd: return "PT " + std::to_string(e.loopEnd + 1);
    case EnvRow::Unit: return e.unit == og::TimeUnit::Beats ? "BEATS" : "MS";
    case EnvRow::AdsrA:
    case EnvRow::AdsrD:
    case EnvRow::AdsrS:
    case EnvRow::AdsrR: {
      const int i = static_cast<int>(og::AmpParam::AdsrA) + static_cast<int>(r) - static_cast<int>(EnvRow::AdsrA);
      return og::formatParam(og::ampLayout().params[i], og::ampParam(patch(), 0, i));
    }
    case EnvRow::kCount: break;
  }
  return "";
}

KnobSpec ModScreen::envRowKnob(EnvRow r) const {
  const og::EnvelopeDef& e = env();
  const og::EnvPoint& pt = e.points[static_cast<size_t>(std::clamp(st_.point, 0, e.numPoints - 1))];
  switch (r) {
    case EnvRow::Title: return knobChoice(st_.envIndex, kEnvCount);
    case EnvRow::Time: {
      if (st_.point == 0) return KnobSpec{true, 0.0f, false, true};
      if (e.unit == og::TimeUnit::Beats) {
        int bi = 0;
        while (bi < kBeatCount - 1 && kBeats[bi] < pt.time - 1e-4f) ++bi;
        return knobChoice(bi, kBeatCount);
      }
      KnobSpec s;
      s.shown = true;
      s.norm = std::clamp(std::log1p(std::max(0.0f, pt.time) / 20.0f) / std::log1p(og::kEnvMaxTimeMs / 20.0f), 0.0f, 1.0f);
      return s;
    }
    case EnvRow::Level: return e.bipolar ? knobLinear(pt.level, -1.0f, 1.0f, true) : knobLinear(pt.level, 0.0f, 1.0f);
    case EnvRow::Curve: return knobChoice(static_cast<int>(pt.curve), og::kCurveTypeCount, st_.point == 0);
    case EnvRow::Group: return knobChoice(static_cast<int>(pt.group), og::kAdsrGroupCount);
    case EnvRow::Slope: return knobLinear(pt.slope, -1.0f, 1.0f, true);
    case EnvRow::VelTime: return knobLinear(pt.velTime, -1.0f, 1.0f, true);
    case EnvRow::VelLevel: return knobLinear(pt.velLevel, -1.0f, 1.0f, true);
    case EnvRow::Sustain: return knobChoice(e.sustainPoint + 1, e.numPoints + 1);
    case EnvRow::Loop: return knobChoice(static_cast<int>(e.loopMode), 3);
    case EnvRow::LoopStart: return knobChoice(e.loopStart, e.numPoints, e.loopMode == og::LoopMode::Off);
    case EnvRow::LoopEnd: return knobChoice(e.loopEnd, e.numPoints, e.loopMode == og::LoopMode::Off);
    case EnvRow::Unit: return knobBool(e.unit == og::TimeUnit::Beats);
    case EnvRow::AdsrA:
    case EnvRow::AdsrD:
    case EnvRow::AdsrS:
    case EnvRow::AdsrR: {
      const int i = static_cast<int>(og::AmpParam::AdsrA) + static_cast<int>(r) - static_cast<int>(EnvRow::AdsrA);
      return knobFromParam(og::ampLayout().params[i], og::ampParam(patch(), 0, i));
    }
    case EnvRow::kCount: break;
  }
  return KnobSpec{};
}

KnobSpec ModScreen::lfoRowKnob(int row) const {
  if (row == 0) return knobChoice(st_.lfo, og::config::kNumLfos);
  const og::LfoPatch& l = patch().lfos[static_cast<size_t>(st_.lfo)];
  const og::LfoField f = static_cast<og::LfoField>(row - 1);
  const bool dim = (f == og::LfoField::Rate && l.sync) || (f == og::LfoField::SyncBeats && !l.sync) ||
                   (f == og::LfoField::UserWave && l.wave != og::LfoWave::User) || !lfoUsed(st_.lfo);
  const float v = og::lfoField(l, f);
  if (f == og::LfoField::SyncBeats) {
    int bi = 0;
    while (bi < kBeatCount - 1 && kBeats[bi] < v - 1e-4f) ++bi;
    return knobChoice(bi, kBeatCount, dim);
  }
  if (f == og::LfoField::Fade) {
    KnobSpec s;
    s.shown = true;
    s.dim = dim;
    s.norm = std::clamp(std::log1p(std::max(0.0f, v) / 20.0f) / std::log1p(og::kEnvMaxTimeMs / 20.0f), 0.0f, 1.0f);
    return s;
  }
  return knobFromParam(og::lfoLayout().params[row - 1], v, dim);
}

void ModScreen::changeEnvRow(int dir, bool big) {
  const EnvRow r = static_cast<EnvRow>(st_.envRow);
  og::EnvelopeDef e = env();
  const og::EnvPoint& pt = e.points[static_cast<size_t>(st_.point)];
  auto fine = [&](float v, float s, float bs) { return v + static_cast<float>(dir) * (big ? bs : s); };
  switch (r) {
    case EnvRow::Title:  // the envelope: AMP A..C, ENV 1..16
      st_.envIndex = (st_.envIndex + dir + kEnvCount) % kEnvCount;
      st_.point = 0;
      return;
    case EnvRow::Time:
      if (st_.point == 0) return;
      setEnvField(og::EnvField::Time, e.unit == og::TimeUnit::Beats ? stepBeats(pt.time, dir, big, true) : stepMs(pt.time, dir, big));
      return;
    case EnvRow::Level: setEnvField(og::EnvField::Level, std::round(fine(pt.level, 0.01f, 0.1f) * 100.0f) / 100.0f); return;
    case EnvRow::Curve:
      if (st_.point == 0) return;
      setEnvField(og::EnvField::Curve, static_cast<float>((static_cast<int>(pt.curve) + dir + og::kCurveTypeCount) % og::kCurveTypeCount));
      return;
    case EnvRow::Slope: setEnvField(og::EnvField::Slope, std::round(fine(pt.slope, 0.05f, 0.25f) * 20.0f) / 20.0f); return;
    case EnvRow::Group: setEnvField(og::EnvField::Group, static_cast<float>(std::clamp(static_cast<int>(pt.group) + dir, 0, og::kAdsrGroupCount - 1))); return;
    case EnvRow::VelTime: setEnvField(og::EnvField::VelTime, std::round(fine(pt.velTime, 0.05f, 0.25f) * 20.0f) / 20.0f); return;
    case EnvRow::VelLevel: setEnvField(og::EnvField::VelLevel, std::round(fine(pt.velLevel, 0.05f, 0.25f) * 20.0f) / 20.0f); return;
    case EnvRow::Sustain: e.sustainPoint = std::clamp(e.sustainPoint + dir, -1, e.numPoints - 1); break;
    case EnvRow::Loop: e.loopMode = static_cast<og::LoopMode>(std::clamp(static_cast<int>(e.loopMode) + dir, 0, 2)); break;
    case EnvRow::LoopStart: e.loopStart = std::clamp(e.loopStart + dir, 0, std::max(0, e.loopEnd - 1)); break;
    case EnvRow::LoopEnd: e.loopEnd = std::clamp(e.loopEnd + dir, e.loopStart + 1, e.numPoints - 1); break;
    case EnvRow::Unit: {
      // Keep the times: ms <-> beats at the current tempo.
      const bool beats = dir > 0;
      if (beats == (e.unit == og::TimeUnit::Beats)) return;
      const double tempo = synth_ ? synth_->tempo() : 120.0;
      for (int i = 1; i < e.numPoints; ++i) {
        og::EnvPoint& q = e.points[static_cast<size_t>(i)];
        q.time = beats ? static_cast<float>(q.time * tempo / 60000.0) : static_cast<float>(q.time * 60000.0 / tempo);
      }
      e.unit = beats ? og::TimeUnit::Beats : og::TimeUnit::Milliseconds;
      break;
    }
    case EnvRow::AdsrA:
    case EnvRow::AdsrD:
    case EnvRow::AdsrS:
    case EnvRow::AdsrR: {
      const int i = static_cast<int>(og::AmpParam::AdsrA) + static_cast<int>(r) - static_cast<int>(EnvRow::AdsrA);
      const float v = og::stepParam(og::ampLayout().params[i], og::ampParam(patch(), 0, i), dir, big);
      if (synth_)
        synth_->setAmpParam(0, i, v);
      else
        og::setAmpParam(local_, 0, i, v);
      return;
    }
    case EnvRow::kCount: return;
  }
  setEnvelope(e);  // the envelope's structure: handed over
}

void ModScreen::resetEnvRow() {
  const EnvRow r = static_cast<EnvRow>(st_.envRow);
  switch (r) {
    case EnvRow::Slope: setEnvField(og::EnvField::Slope, 0.0f); break;
    case EnvRow::Curve: setEnvField(og::EnvField::Curve, 0.0f); break;
    case EnvRow::Group: setEnvField(og::EnvField::Group, 0.0f); break;
    case EnvRow::VelTime: setEnvField(og::EnvField::VelTime, 0.0f); break;
    case EnvRow::VelLevel: setEnvField(og::EnvField::VelLevel, 0.0f); break;
    case EnvRow::AdsrA:
    case EnvRow::AdsrD:
    case EnvRow::AdsrS:
    case EnvRow::AdsrR: {
      const int i = static_cast<int>(og::AmpParam::AdsrA) + static_cast<int>(r) - static_cast<int>(EnvRow::AdsrA);
      if (synth_)
        synth_->setAmpParam(0, i, 1.0f);
      else
        og::setAmpParam(local_, 0, i, 1.0f);
      break;
    }
    default: break;
  }
}

void ModScreen::applyTemplate(int dir) {
  // TEMPL (Env_Edit): the next template (Shift: the previous) replaces the
  // envelope; its name in the message line.
  st_.templ = st_.templ < 0 ? (dir > 0 ? 0 : kTemplateCount - 1) : (st_.templ + dir + kTemplateCount) % kTemplateCount;
  setEnvelope(makeTemplate(st_.templ, env().bipolar));
  st_.point = 0;
  message_ = trf("mod.template", {kTemplates[st_.templ]});
}

void ModScreen::openEnvelope(int id) {
  for (int i = 0; i < kEnvCount; ++i)
    if (envId(i) == id) st_.envIndex = i;
  st_.page = 0;
  st_.point = 0;
  st_.envRow = static_cast<int>(EnvRow::Title);
  st_.focus = Focus::Rows;
}

void ModScreen::handleEnv(const KeyAction& a, Arrow ar) {
  State& s = st_;
  const bool press = a.type == KeyAction::Press;
  if (press && a.key == Key::Esc) {
    knobOverlay_.clear();
    s.focus = Focus::Pages;
  } else if (ar == Arrow::Up || ar == Arrow::Down) {
    knobOverlay_.clear();
    s.envRow = std::clamp(s.envRow + (ar == Arrow::Up ? -1 : 1), 0, kEnvRows - 1);
  } else if (ar == Arrow::Left || ar == Arrow::Right) {
    changeEnvRow(ar == Arrow::Left ? -1 : 1, a.shift());
    const EnvRow r = static_cast<EnvRow>(s.envRow);
    const bool bigKnobOn = !synth_ || synth_->device().bigKnob;
    if (bigKnobOn && r != EnvRow::Title)
      knobOverlay_.trigger(envRowLabel(r), envRowValue(r), envRowKnob(r), tabColor(Tab::Mod), nowMs_);
    else
      knobOverlay_.clear();
  } else if (press && a.key == Key::Del) {
    resetEnvRow();
    const EnvRow r = static_cast<EnvRow>(s.envRow);
    const bool bigKnobOn = !synth_ || synth_->device().bigKnob;
    if (bigKnobOn && r != EnvRow::Title)
      knobOverlay_.trigger(envRowLabel(r), envRowValue(r), envRowKnob(r), tabColor(Tab::Mod), nowMs_);
    else
      knobOverlay_.clear();
  }
}

void ModScreen::addPoint() {
  // After the selected point: half way along the next segment (which keeps
  // its end time), or a new last point 200 ms (1/2 beat) later at the same level.
  og::EnvelopeDef e = env();
  if (e.numPoints >= og::config::kMaxEnvPoints) {
    message_ = tr("mod.points_max");
    return;
  }
  const int s = st_.point;
  og::EnvPoint np = e.points[static_cast<size_t>(s)];
  np.group = e.points[static_cast<size_t>(s)].group;
  if (s + 1 < e.numPoints) {
    og::EnvPoint& next = e.points[static_cast<size_t>(s + 1)];
    np.time = next.time * 0.5f;
    np.level = 0.5f * (e.points[static_cast<size_t>(s)].level + next.level);
    np.curve = next.curve;
    np.slope = 0.0f;
    next.time -= np.time;
  } else {
    np.time = e.unit == og::TimeUnit::Beats ? 0.5f : 200.0f;
    np.curve = og::CurveType::Slope;
    np.slope = 0.0f;
  }
  for (int i = e.numPoints; i > s + 1; --i) e.points[static_cast<size_t>(i)] = e.points[static_cast<size_t>(i - 1)];
  e.points[static_cast<size_t>(s + 1)] = np;
  ++e.numPoints;
  if (e.sustainPoint > s) ++e.sustainPoint;
  if (e.loopStart > s) ++e.loopStart;
  if (e.loopEnd > s) ++e.loopEnd;
  st_.point = s + 1;
  setEnvelope(e);
}

void ModScreen::deletePoint() {
  og::EnvelopeDef e = env();
  const int s = st_.point;
  if (s == 0 || e.numPoints <= 2) {
    message_ = s == 0 ? tr("mod.first_point") : tr("mod.points_min");
    return;
  }
  if (s + 1 < e.numPoints) e.points[static_cast<size_t>(s + 1)].time += e.points[static_cast<size_t>(s)].time;
  for (int i = s; i < e.numPoints - 1; ++i) e.points[static_cast<size_t>(i)] = e.points[static_cast<size_t>(i + 1)];
  e.points[static_cast<size_t>(e.numPoints - 1)] = og::EnvPoint{};
  --e.numPoints;
  if (e.sustainPoint == s) e.sustainPoint = -1;
  else if (e.sustainPoint > s) --e.sustainPoint;
  if (e.loopStart >= s && e.loopStart > 0) --e.loopStart;
  if (e.loopEnd >= s) --e.loopEnd;
  if (e.loopEnd <= e.loopStart) e.loopMode = og::LoopMode::Off;
  st_.point = s - 1;
  setEnvelope(e);
}


// --- LFO ----------------------------------------------------------------------

void ModScreen::changeLfoRowAt(int field, int dir, bool big) {
  const og::LfoField f = static_cast<og::LfoField>(field);
  const og::LfoPatch& l = patch().lfos[static_cast<size_t>(st_.lfo)];
  const float v = og::lfoField(l, f);
  if (f == og::LfoField::SyncBeats) {
    setLfo(f, stepBeats(v, dir, big, false));
    return;
  }
  if (f == og::LfoField::Fade) {
    setLfo(f, stepMs(v, dir, big));
    return;
  }
  setLfo(f, og::stepParam(og::lfoLayout().params[field], v, dir, big));
}


void ModScreen::handleLfo(const KeyAction& a, Arrow ar) {
  // Row 0: which LFO (the title); rows 1.. its values (v0.93).
  State& s = st_;
  const bool press = a.type == KeyAction::Press;
  if (press && a.key == Key::Esc) {
    knobOverlay_.clear();
    s.focus = Focus::Pages;
  } else if (ar == Arrow::Up || ar == Arrow::Down) {
    knobOverlay_.clear();
    s.lfoRow = std::clamp(s.lfoRow + (ar == Arrow::Up ? -1 : 1), 0, og::kLfoFieldCount);
  } else if (ar == Arrow::Left || ar == Arrow::Right) {
    if (s.lfoRow == 0) {
      knobOverlay_.clear();
      s.lfo = (s.lfo + (ar == Arrow::Left ? -1 : 1) + og::config::kNumLfos) % og::config::kNumLfos;
    } else {
      changeLfoRowAt(s.lfoRow - 1, ar == Arrow::Left ? -1 : 1, a.shift());
      const og::LfoPatch& l = patch().lfos[static_cast<size_t>(s.lfo)];
      const og::LfoField f = static_cast<og::LfoField>(s.lfoRow - 1);
      const float v = og::lfoField(l, f);
      const std::string val = f == og::LfoField::SyncBeats ? formatBeats(v)
                              : f == og::LfoField::Fade    ? formatMs(v)
                                                           : og::formatParam(og::lfoLayout().params[s.lfoRow - 1], v);
      if (!synth_ || synth_->device().bigKnob)
        knobOverlay_.trigger(og::paramLabel(og::lfoLayout().params[s.lfoRow - 1]), val, lfoRowKnob(s.lfoRow),
                             tabColor(Tab::Mod), nowMs_);
      else
        knobOverlay_.clear();
    }
  } else if (press && a.key == Key::Del && s.lfoRow > 0) {
    setLfo(static_cast<og::LfoField>(s.lfoRow - 1), og::lfoLayout().params[s.lfoRow - 1].def);
    const og::LfoPatch& l = patch().lfos[static_cast<size_t>(s.lfo)];
    const og::LfoField f = static_cast<og::LfoField>(s.lfoRow - 1);
    const float v = og::lfoField(l, f);
    const std::string val = f == og::LfoField::SyncBeats ? formatBeats(v)
                            : f == og::LfoField::Fade    ? formatMs(v)
                                                         : og::formatParam(og::lfoLayout().params[s.lfoRow - 1], v);
    if (!synth_ || synth_->device().bigKnob)
      knobOverlay_.trigger(og::paramLabel(og::lfoLayout().params[s.lfoRow - 1]), val, lfoRowKnob(s.lfoRow),
                           tabColor(Tab::Mod), nowMs_);
    else
      knobOverlay_.clear();
  }
}

// --- MATRIX -------------------------------------------------------------------

void ModScreen::changeSlot(int dir, bool big) {
  og::ModSlot m = patch().matrix[static_cast<size_t>(st_.slot)];
  switch (st_.column) {
    case 0:
      if (big && m.source == og::ModSource::MidiCC) {  // Shift: the CC number
        m.sourceCc = static_cast<uint8_t>(std::clamp(static_cast<int>(m.sourceCc) + dir, 0, 127));
      } else {
        m.source = static_cast<og::ModSource>(std::clamp(static_cast<int>(m.source) + dir, 0, og::kModSourceCount - 1));
        if (m.source != og::ModSource::None && m.amount == 0.0f && m.dest != og::ModDest::None) m.amount = 0.5f;
      }
      break;
    case 1: {
      const std::vector<og::ModDest> order = modDestOrder(patch());
      if (!order.empty()) {
        int pos = -1;
        for (int i = 0; i < static_cast<int>(order.size()); ++i) {
          if (order[static_cast<size_t>(i)] == m.dest) {
            pos = i;
            break;
          }
        }
        const int step = big ? 8 : 1;
        if (pos < 0) {
          pos = dir > 0 ? 0 : static_cast<int>(order.size()) - 1;
        } else {
          pos = std::clamp(pos + dir * step, 0, static_cast<int>(order.size()) - 1);
        }
        m.dest = order[static_cast<size_t>(pos)];
      }
      if (m.dest != og::ModDest::None && m.amount == 0.0f && m.source != og::ModSource::None) m.amount = 0.5f;
      break;
    }
    case 2: m.amount = std::clamp(std::round((m.amount + static_cast<float>(dir) * (big ? 0.1f : 0.01f)) * 100.0f) / 100.0f, -1.0f, 1.0f); break;
    default:
      if (big && m.via == og::ModSource::MidiCC)
        m.viaCc = static_cast<uint8_t>(std::clamp(static_cast<int>(m.viaCc) + dir, 0, 127));
      else
        m.via = static_cast<og::ModSource>(std::clamp(static_cast<int>(m.via) + dir, 0, og::kModSourceCount - 1));
      break;
  }
  setSlot(st_.slot, m);
}

void ModScreen::handleMatrix(const KeyAction& a, Arrow ar) {
  State& s = st_;
  const bool press = a.type == KeyAction::Press;
  if (press && a.key == Key::Esc) {
    s.focus = Focus::Pages;
  } else if (ar == Arrow::Up || ar == Arrow::Down) {
    s.slot = std::clamp(s.slot + (ar == Arrow::Up ? -1 : 1), 0, og::config::kNumModSlots - 1);
    if (s.slot < s.slotTop) s.slotTop = s.slot;
    if (s.slot >= s.slotTop + kMatrixRows) s.slotTop = s.slot - kMatrixRows + 1;
  } else if (ar == Arrow::Left || ar == Arrow::Right) {
    changeSlot(ar == Arrow::Left ? -1 : 1, a.shift());
  } else if (press && a.key == Key::Enter) {
    s.column = (s.column + 1) % 4;
  } else if (press && a.key == Key::Del) {
    og::ModSlot m = patch().matrix[static_cast<size_t>(s.slot)];
    if (s.column == 2) m.amount = 0.0f;
    else if (s.column == 3) m.via = og::ModSource::None;
    else m = og::ModSlot{};
    setSlot(s.slot, m);
  }
}


// --- Keys ---------------------------------------------------------------------

void ModScreen::handle(const KeyAction& a) {
  if (a.type == KeyAction::Release) return;
  if (a.ms >= 0.0) nowMs_ = a.ms;
  message_.clear();
  const Arrow ar = arrowOf(a.key);
  if (st_.focus == Focus::Pages) {
    knobOverlay_.clear();
    // The ENV / LFO / MATRIX buttons (ESC from a page comes here, v0.93).
    if (ar == Arrow::Left || ar == Arrow::Up) {
      st_.page = (st_.page + 2) % 3;  // v0.98.9.4: the pages wrap around
    } else if (ar == Arrow::Right || ar == Arrow::Down) {
      st_.page = (st_.page + 1) % 3;
    } else if (a.type == KeyAction::Press && a.key == Key::Enter) {
      st_.focus = Focus::Rows;
    }
    return;
  }
  switch (st_.page) {
    case 0: handleEnv(a, ar); break;
    case 1: handleLfo(a, ar); break;
    default: handleMatrix(a, ar); break;
  }
}

SoftKeys ModScreen::softKeys() const {
  SoftKeys k{};
  const theme::Accent ac = modAccent();
  auto key = [&](const char* label) { return SoftKey{label, Icon::None, false, ac.main}; };
  switch (st_.page) {
    case 0: k = {key("TEMPL"), key("◀ PT"), key("PT ▶"), key("+ PT"), key("− PT")}; break;  // Env_Edit
    case 1: {
      k = {key("WAVE"), key("RATE"), key("SYNC"), key("PHASE"), key("FADE")};
      static const int kRow[5] = {1 + static_cast<int>(og::LfoField::Wave), 1 + static_cast<int>(og::LfoField::Rate),
                                  1 + static_cast<int>(og::LfoField::Sync), 1 + static_cast<int>(og::LfoField::Phase),
                                  1 + static_cast<int>(og::LfoField::Fade)};
      for (int i = 0; i < 5; ++i) k[static_cast<size_t>(i)].on = st_.focus == Focus::Rows && st_.lfoRow == kRow[i];
      break;
    }
    default:
      k = {key("SRC"), key("DEST"), key("AMT"), key("VIA"), key("CLEAR")};
      k[static_cast<size_t>(st_.column)].on = st_.focus == Focus::Rows;
      break;
  }
  return k;
}

void ModScreen::softKey(int index, const KeyAction& a) {
  if (a.type != KeyAction::Press) return;
  if (a.ms >= 0.0) nowMs_ = a.ms;
  knobOverlay_.clear();
  message_.clear();
  State& s = st_;
  s.focus = Focus::Rows;
  if (s.page == 0) {
    const int n = env().numPoints;
    switch (index) {
      case 0: applyTemplate(a.shift() ? -1 : 1); break;
      case 1: s.point = std::max(0, s.point - 1); break;
      case 2: s.point = std::min(n - 1, s.point + 1); break;
      case 3: addPoint(); break;
      default: deletePoint(); break;
    }
    if (index >= 1 && index <= 2 && s.envRow == static_cast<int>(EnvRow::Title)) s.envRow = static_cast<int>(EnvRow::Time);
  } else if (s.page == 1) {
    static const og::LfoField kJump[5] = {og::LfoField::Wave, og::LfoField::Rate, og::LfoField::Sync,
                                          og::LfoField::Phase, og::LfoField::Fade};
    s.lfoRow = 1 + static_cast<int>(kJump[index]);
  } else {
    if (index < 4) {
      s.column = index;
    } else {
      setSlot(s.slot, og::ModSlot{});
      message_ = trf("mod.slot_cleared", {std::to_string(s.slot + 1)});
    }
  }
}

bool ModScreen::update(double ms) {
  bool knobExpired = false;
  if (ms >= 0.0) {
    nowMs_ = ms;
    knobExpired = knobOverlay_.update(ms);
  }
  if (!synth_) return knobExpired;
  og::DisplayTap& tap = synth_->engine().display();
  tap.touch();
  uint64_t h = 1469598103934665603ull;
  auto mixIn = [&h](float v) {
    uint32_t b;
    std::memcpy(&b, &v, 4);
    h = (h ^ b) * 1099511628211ull;
  };
  og::ModView mv;
  if (tap.modView(mv)) {
    if (st_.page == 0) {
      const int id = envId(st_.envIndex);
      if (id >= og::kAmpEnvId) {
        og::ChannelView v;
        if (tap.channelView(id - og::kAmpEnvId, v)) {
          mixIn(static_cast<float>(v.envSegment));
          mixIn(v.envFraction);
          mixIn(v.envLevel);
        }
      } else {
        mixIn(static_cast<float>(mv.envSegment[static_cast<size_t>(id)]));
        mixIn(mv.envFraction[static_cast<size_t>(id)]);
        mixIn(mv.envValue[static_cast<size_t>(id)]);
      }
    } else if (st_.page == 1) {
      mixIn(mv.lfoPhase[static_cast<size_t>(st_.lfo)]);
    } else {
      for (float x : mv.slotSource) mixIn(x);
    }
  }
  const bool changed = knobExpired || h != lastShown_;
  lastShown_ = h;
  return changed;
}


// --- Drawing ------------------------------------------------------------------

void ModScreen::drawPageChips(Canvas& c, const Rect& r) {
  // ENV / LFO / MATRIX: the page shown filled; glowing while they have the
  // focus (ESC from a page; ←→ choose, Enter goes in).
  const theme::Accent ac = modAccent();
  int x = r.x;
  for (int i = 0; i < 3; ++i) {
    const int w = fonts_.width(Face::MonoBold, theme::kTiny, kPageNames[i]) + 8;
    const Rect b{x, r.y, w, r.h};
    if (i == st_.page) {
      if (st_.focus == Focus::Pages) c.glow(b, 2, ac.main, 2, 0.45f);
      c.fillRound(b, 2, ac.main);
    } else {
      c.strokeRound(b, 2, theme::line2);
    }
    fonts_.draw(c, Face::MonoBold, theme::kTiny, b.x + 4, b.y + 8, kPageNames[i], i == st_.page ? theme::bg : theme::text2);
    x += w + 3;
  }
}

void ModScreen::drawEnvPage(Canvas& c) {
  // Env_Edit: the envelope large (which one, and what it drives, in its
  // title), the POINT panel, the MASTER ADSR bars.
  const theme::Accent ac = modAccent();
  const og::Patch& p = patch();
  const int id = envId(st_.envIndex);
  const bool rows = st_.focus == Focus::Rows;
  const EnvRow cur = static_cast<EnvRow>(st_.envRow);
  // The graph and its title: "ENV 2 → OP2 LEVEL" (the first route found).
  c.fillRound(kGraph, 4, ac.bg2);
  c.strokeRound(kGraph, 4, rows && cur == EnvRow::Title ? ac.main : ac.line);
  std::string title = envRowValue(EnvRow::Title);
  if (id < og::kAmpEnvId) {
    for (const og::ModSlot& m : p.matrix)
      if (og::modSourceEnvIndex(m.source) == id && m.dest != og::ModDest::None) {
        title += " → " + modDestLabel(p, m.dest);
        break;
      }
    for (int ch = 0; ch < og::config::kNumChannels && title.find("→") == std::string::npos; ++ch) {
      const og::ChannelPatch& cp = p.channels[static_cast<size_t>(ch)];
      if (!cp.enabled) continue;
      const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
      for (int i = 0; i < lay.count; ++i)
        if (lay.params[i].kind == og::ParamKind::EnvRef && static_cast<int>(cp.params[static_cast<size_t>(i)]) == id + 1) {
          std::string k = lay.params[i].key;  // "op2_env" -> "OP2"
          if (k.size() > 4 && k.compare(k.size() - 4, 4, "_env") == 0) k = k.substr(0, k.size() - 4);
          for (char& ch8 : k) ch8 = ch8 == '_' ? ' ' : static_cast<char>(std::toupper(static_cast<unsigned char>(ch8)));
          title += std::string(" → ") + static_cast<char>('A' + ch) + " " + k;
          break;
        }
    }
  } else {
    title += " → LEVEL";
  }
  if (rows && cur == EnvRow::Title) title = "◀ " + title + " ▶";
  EnvGraph g;
  g.env = &env();
  g.adsr = &p.masterAdsr;
  g.tempo = synth_ ? synth_->tempo() : 120.0;
  g.accent = ac;
  g.selected = st_.point;
  g.title = title.c_str();
  if (synth_) {
    og::DisplayTap& tap = synth_->engine().display();
    if (id >= og::kAmpEnvId) {
      og::ChannelView v;
      if (tap.channelView(id - og::kAmpEnvId, v) && v.envSegment >= 0) {
        g.liveSegment = v.envSegment;
        g.liveFraction = v.envFraction;
        g.liveValue = v.envLevel;
        g.liveSustain = v.envSustain;
      }
    } else {
      og::ModView mv;
      if (tap.modView(mv) && mv.envSegment[static_cast<size_t>(id)] >= 0) {
        g.liveSegment = mv.envSegment[static_cast<size_t>(id)];
        g.liveFraction = mv.envFraction[static_cast<size_t>(id)];
        g.liveValue = mv.envValue[static_cast<size_t>(id)];
        g.liveSustain = mv.envSustain[static_cast<size_t>(id)];
      }
    }
  }
  c.setClip(kGraph);
  drawEnvelopeGraph(c, fonts_, g, kGraph);
  c.setClip(kBody);
  // POINT (and the envelope's own values below the point's).
  const bool pointRows = cur >= EnvRow::Time && cur <= EnvRow::Unit;
  c.fillRound(kPoint, 4, pointRows && rows ? ac.bg : ac.bg2);
  c.strokeRound(kPoint, 4, pointRows && rows ? ac.main : ac.line);
  char buf[32];
  if (cur >= EnvRow::Sustain && cur <= EnvRow::Unit)
    std::snprintf(buf, sizeof buf, "ENVELOPE");
  else
    std::snprintf(buf, sizeof buf, "POINT %d / %d", st_.point + 1, env().numPoints);
  fonts_.draw(c, Face::MonoBold, theme::kTiny, kPoint.x + 4, kPoint.y + 8, buf, ac.light);
  const int first = static_cast<int>(EnvRow::Time), last = static_cast<int>(EnvRow::Unit);
  const int sel = std::clamp(st_.envRow, first, last);
  const int top = std::clamp(sel - 3, first, last - 3);
  drawRows(
      c, {kPoint.x + 2, kPoint.y + 11, kPoint.w - 4, 4 * kRowH}, last + 1, st_.envRow, top, rows && pointRows,
      [&](int i) { return envRowLabel(static_cast<EnvRow>(i)); }, [&](int i) { return envRowValue(static_cast<EnvRow>(i)); },
      [&](int i) {
        const EnvRow r = static_cast<EnvRow>(i);
        if (st_.point == 0 && (r == EnvRow::Time || r == EnvRow::Curve)) return true;
        return (r == EnvRow::LoopStart || r == EnvRow::LoopEnd) && env().loopMode == og::LoopMode::Off;
      },
      [&](int i) { return envRowKnob(static_cast<EnvRow>(i)); });
  // MASTER ADSR: four bars (x1 = half way up), the selected one framed.
  c.fillRound(kAdsr, 4, ac.bg2);
  c.strokeRound(kAdsr, 4, rows && cur >= EnvRow::AdsrA ? ac.main : ac.line);
  fonts_.draw(c, Face::MonoBold, theme::kTiny, kAdsr.x + 4, kAdsr.y + 8, "MASTER ADSR", theme::text3);
  const float vals[4] = {p.masterAdsr.attack, p.masterAdsr.decay, p.masterAdsr.sustain, p.masterAdsr.release};
  const char* const names[4] = {"A", "D", "S", "R"};
  const int bw = 10, gap = (kAdsr.w - 8 - 4 * bw) / 3;
  for (int k = 0; k < 4; ++k) {
    const int x = kAdsr.x + 4 + k * (bw + gap);
    const int h = std::clamp(static_cast<int>(std::sqrt(vals[k] / 4.0f) * 18.0f), 1, 18);
    const bool on = rows && st_.envRow == static_cast<int>(EnvRow::AdsrA) + k;
    c.fillRound({x, kAdsr.y + 29 - h, bw, h}, 1, on ? theme::text : ac.main);
    fonts_.draw(c, Face::Mono, theme::kTiny, x + 3, kAdsr.bottom() - 1, names[k], on ? theme::text : theme::text2);
    if (on) {
      const std::string v = envRowValue(static_cast<EnvRow>(st_.envRow));
      fonts_.draw(c, Face::MonoBold, theme::kTiny, kAdsr.right() - 4 - fonts_.width(Face::MonoBold, theme::kTiny, v), kAdsr.y + 8, v,
                  theme::text);
    }
  }
  drawPageChips(c, kChips);
}

void ModScreen::drawLfoPage(Canvas& c) {
  // The same build without a mockup: one cycle of the wave with the
  // position on the left (which LFO in its title), the values on the right.
  const theme::Accent ac = modAccent();
  const og::Patch& p = patch();
  const og::LfoPatch& l = p.lfos[static_cast<size_t>(st_.lfo)];
  const bool rows = st_.focus == Focus::Rows;
  c.fillRound(kGraph, 4, ac.bg2);
  c.strokeRound(kGraph, 4, rows && st_.lfoRow == 0 ? ac.main : ac.line);
  c.setClip(kGraph);
  const Rect w{kGraph.x + 4, kGraph.y + 13, kGraph.w - 8, kGraph.h - 18};
  const float cy = static_cast<float>(w.y) + static_cast<float>(w.h) * 0.5f, half = static_cast<float>(w.h) * 0.5f - 1.0f;
  c.hline(w.x, w.right() - 1, static_cast<int>(cy), ac.line);
  const og::PatchResources* res = synth_ ? synth_->resources() : nullptr;
  const og::MipWave* user = res ? res->wave(l.userWave) : nullptr;
  std::vector<float> ys(static_cast<size_t>(w.w));
  for (int x = 0; x < w.w; ++x) ys[static_cast<size_t>(x)] = cy - og::lfoValue(l, static_cast<double>(x) / w.w, 1u, user) * half;
  for (size_t i = 1; i < ys.size(); ++i) {
    const float xa = static_cast<float>(w.x) + static_cast<float>(i - 1);
    c.line(xa, ys[i - 1], xa + 1.0f, ys[i], ac.light, 0.22f, 3.0f);
    c.line(xa, ys[i - 1], xa + 1.0f, ys[i], ac.light);
  }
  og::ModView mv;
  if (synth_ && synth_->engine().display().modView(mv) && mv.lfoPhase[static_cast<size_t>(st_.lfo)] >= 0.0f) {
    const int x = w.x + static_cast<int>(mv.lfoPhase[static_cast<size_t>(st_.lfo)] * static_cast<float>(w.w - 1));
    const float y = ys[static_cast<size_t>(std::clamp(x - w.x, 0, w.w - 1))];
    c.vline(x, w.y, w.bottom() - 1, theme::text3, 0.5f);
    const Rect pt{x - 2, static_cast<int>(y) - 2, 5, 5};
    c.glow(pt, 2, theme::highlight, 2, 0.5f);
    c.fillRound(pt, 2, theme::highlight);
  }
  char buf[64];
  const std::string rate = l.sync ? formatBeats(l.syncBeats) + " BEATS" : og::formatParam(og::lfoLayout().params[2], l.rateHz);
  std::snprintf(buf, sizeof buf, "%sLFO %d%s · %s · %s", rows && st_.lfoRow == 0 ? "◀ " : "", st_.lfo + 1,
                rows && st_.lfoRow == 0 ? " ▶" : "", rate.c_str(), l.poly ? "POLY" : "MONO");
  fonts_.draw(c, Face::MonoBold, theme::kTiny, kGraph.x + 5, kGraph.y + 9, buf, ac.light);
  c.setClip(kBody);
  drawRows(
      c, kLfoRows, og::kLfoFieldCount + 1, st_.lfoRow, std::clamp(st_.lfoRow - 8, 1, og::kLfoFieldCount - 8),
      rows && st_.lfoRow > 0, [&](int i) { return i == 0 ? std::string("LFO") : og::paramLabel(og::lfoLayout().params[i - 1]); },
      [&](int i) {
        if (i == 0) return std::to_string(st_.lfo + 1);
        const og::LfoField f = static_cast<og::LfoField>(i - 1);
        const float v = og::lfoField(l, f);
        if (f == og::LfoField::SyncBeats) return formatBeats(v);
        if (f == og::LfoField::Fade) return formatMs(v);
        return og::formatParam(og::lfoLayout().params[i - 1], v);
      },
      [&](int i) {
        if (i == 0) return false;
        const og::LfoField f = static_cast<og::LfoField>(i - 1);
        return (f == og::LfoField::Rate && l.sync) || (f == og::LfoField::SyncBeats && !l.sync) ||
               (f == og::LfoField::UserWave && l.wave != og::LfoWave::User) || !lfoUsed(st_.lfo);
      },
      [&](int i) { return lfoRowKnob(i); });
  drawPageChips(c, kChips);
}

void ModScreen::drawRows(Canvas& c, const Rect& r, int count, int sel, int top, bool focus,
                         const std::function<std::string(int)>& label, const std::function<std::string(int)>& value,
                         const std::function<bool(int)>& dim, const std::function<KnobSpec(int)>& knob) {
  const theme::Accent ac = modAccent();
  const int shown = r.h / kRowH;
  for (int k = 0; k < shown && top + k < count; ++k) {
    const int i = top + k;
    const Rect rr{r.x, r.y + k * kRowH, r.w - 5, kRowH - 1};
    ValueRowStyle st;
    st.selected = focus && i == sel;
    st.dim = dim(i);
    st.accentColor = tabColor(Tab::Mod);
    drawValueRow(c, fonts_, rr, label(i), value(i), knob ? knob(i) : KnobSpec{}, st);
  }
  if (count > shown) {
    const int h = shown * kRowH;
    const int bh = std::max(4, h * shown / count), by = r.y + (h - bh) * top / std::max(1, count - shown);
    c.fillRect({r.right() - 3, r.y, 2, h}, theme::line2);
    c.fillRect({r.right() - 3, by, 2, bh}, ac.main);
  }
}


void ModScreen::drawMatrixPage(Canvas& c) {
  // One row per slot (UI_SPEC 8.3): number, source (with its live level),
  // destination, the amount as a bar from the centre, via.
  const theme::Accent ac = modAccent();
  const og::Patch& p = patch();
  constexpr int xNum = 9, xSrc = 22, xDest = 76, xBar = 178, wBar = 52, xAmt = 236, xVia = 266;  // v0.93: full width
  const int y0 = kTop - 2;
  const Color head = theme::text3;
  fonts_.draw(c, Face::Mono, theme::kTiny, xSrc, y0 + 7, "SOURCE", head);
  fonts_.draw(c, Face::Mono, theme::kTiny, xDest, y0 + 7, "→ DESTINATION", head);
  fonts_.draw(c, Face::Mono, theme::kTiny, xBar, y0 + 7, "AMOUNT", head);
  fonts_.draw(c, Face::Mono, theme::kTiny, xVia, y0 + 7, "VIA", head);
  og::ModView mv;
  const bool live = synth_ && synth_->engine().display().modView(mv) && mv.voice;
  const Color neg = theme::chC;  // negative amounts: the other direction, another colour
  for (int k = 0; k < kMatrixRows && st_.slotTop + k < og::config::kNumModSlots; ++k) {
    const int i = st_.slotTop + k;
    const og::ModSlot& m = p.matrix[static_cast<size_t>(i)];
    const int y = y0 + 10 + k * kListRowH + 1;
    const bool sel = i == st_.slot && st_.focus == Focus::Rows;
    if (sel) {
      c.fillRect({7, y, kScreenW - 7 - 4, kListRowH - 1}, ac.bg);
      static const int kColX[4] = {xSrc - 2, xDest - 2, xBar - 2, xVia - 2};
      static const int kColW[4] = {52, 100, 86, 46};
      c.strokeRound({kColX[st_.column], y, kColW[st_.column], kListRowH - 1}, 2, ac.main);
    }
    const bool on = m.source != og::ModSource::None && m.dest != og::ModDest::None;
    char num[12];
    std::snprintf(num, sizeof num, "%d", i + 1);
    fonts_.draw(c, Face::Mono, theme::kTiny, xNum, y + 7, num, theme::text3);
    const Color srcCol = !modSourceAvailable(m.source, cameraAvailable_) || !on ? theme::text3 : theme::text;
    fonts_.draw(c, Face::Mono, theme::kTiny, xSrc, y + 7, modSourceLabel(m.source, m.sourceCc), srcCol);
    if (live && on && modSourceAvailable(m.source, cameraAvailable_)) {  // the source's level now
      const float v = std::clamp(mv.slotSource[static_cast<size_t>(i)], -1.0f, 1.0f);
      c.hline(xSrc, xSrc + static_cast<int>(std::fabs(v) * 44.0f), y + 8, v >= 0.0f ? ac.light : neg, 0.8f);
    }
    fonts_.draw(c, Face::Mono, theme::kTiny, xDest, y + 7, modDestLabel(p, m.dest), on ? theme::text : theme::text3);
    const int cx = xBar + wBar / 2;
    c.vline(cx, y + 1, y + kListRowH - 3, theme::line2);
    if (m.amount != 0.0f) {
      const int len = static_cast<int>(std::lround(std::fabs(m.amount) * (wBar / 2 - 1)));
      const Rect b = m.amount > 0.0f ? Rect{cx + 1, y + 2, len, kListRowH - 5} : Rect{cx - len, y + 2, len, kListRowH - 5};
      c.fillRect(b, m.amount > 0.0f ? ac.main : neg, on ? 1.0f : 0.4f);
    }
    char amt[12];
    std::snprintf(amt, sizeof amt, "%+.2f", static_cast<double>(m.amount));
    fonts_.draw(c, Face::MonoBold, theme::kTiny, xAmt, y + 7, amt, on ? theme::text : theme::text3);
    fonts_.draw(c, Face::Mono, theme::kTiny, xVia, y + 7, m.via == og::ModSource::None ? "--" : modSourceLabel(m.via, m.viaCc),
                m.via == og::ModSource::None || !modSourceAvailable(m.via, cameraAvailable_) ? theme::text3 : theme::text2);
  }
}


void ModScreen::draw(Canvas& c, double ms) {
  if (ms >= 0.0) nowMs_ = ms;
  const bool showBigKnob = (!synth_ || synth_->device().bigKnob) && !knobSuppressed_ && message_.empty();
  switch (st_.page) {
    case 0:
      drawEnvPage(c);
      if (showBigKnob && knobOverlay_.visible(nowMs_)) drawKnobOverlay(c, fonts_, kGraph, knobOverlay_, nowMs_);
      break;
    case 1:
      drawLfoPage(c);
      if (showBigKnob && knobOverlay_.visible(nowMs_)) drawKnobOverlay(c, fonts_, kGraph, knobOverlay_, nowMs_);
      break;
    default:
      drawMatrixPage(c);
      drawPageChips(c, kChips);
      break;
  }
  if (!message_.empty()) {
    const theme::Accent ac = modAccent();
    drawToast(c, fonts_, message_, ac.main, kBody, kSoftTop - 5);
  }
}

}  // namespace og::ui

namespace og::ui {

og::ModDest ModScreen::selectedDest() const {
  // LFO page: RATE (v0.98.7).
  if (st_.page == 1 && st_.focus == Focus::Rows && st_.lfoRow - 1 == static_cast<int>(og::LfoField::Rate))
    return static_cast<og::ModDest>(static_cast<int>(og::ModDest::Lfo1Rate) + st_.lfo);
  return og::ModDest::None;
}

}  // namespace og::ui
