#include "perf.h"
#include "i18n.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>

#include "icons.h"
#include "material.h"
#include "modes/mode.h"
#include "core/scales.h"
#include "perform/chaos.h"
#include "perform/key_chord.h"
#include "perform/step_presets.h"
#include "proc/proc.h"
#include "sample_edit.h"

namespace og::ui {

namespace {

const char* const kPageNames[] = {"ARP", "STEP", "GLITCH", "KEY", "TAPE", "LOOP"};
constexpr int kTop = kHeaderH + 5;
constexpr Rect kPic{8, kTop, 199, 110};                        // the picture
constexpr Rect kTableR{213, kTop, kScreenW - 213 - 4, 86};     // the values (8 rows)
constexpr Rect kChips{213, kTop + 88, kScreenW - 213 - 4, 22};  // v0.98.5: ARP STEP GLITCH / KEY TAPE, two rows
constexpr int kRowH = 10;

const char* const kArpGlitchNames[] = {"OFF", "RATCHET", "OCTAVE", "REVERSE", "REST", "RANDOM"};
const char* const kLatchModes[] = {"ADD", "CHORD"};
const char* const kWraps[] = {"REST", "WRAP", "OCTAVE"};
const char* const kBuffers[] = {"OFF", "STUTTER", "REVERSE", "GATE", "RANDOM", "TAPE STOP"};
const char* const kGlitchRates[] = {"1/8", "1/8T", "1/16", "1/16T", "1/32", "1/32T"};
const char* const kLengths[] = {"1/32", "1/16", "1/8"};
const char* const kChaos[] = {"OFF", "RATIO", "TIMBRE", "WILD"};
const char* const kKinds[] = {"", "REPEAT", "REVERSE", "GATE", "CHAOS", "TAPE"};

std::string onOff(bool b) { return b ? "ON" : "OFF"; }

}  // namespace

PerfScreen::PerfScreen(Fonts& fonts, Synth* synth, PlayScreen* play) : fonts_(fonts), synth_(synth), play_(play) {}

PerfScreen::~PerfScreen() = default;

theme::Accent PerfScreen::accent() const { return theme::accentFor(st_.page == 2 ? theme::glitch : theme::arp); }

// --- Values ------------------------------------------------------------------------

std::string PerfScreen::arpLabel(int row) const {
  static const char* const k[kArpRows] = {"PATTERN", "TEMPO",  "RATE",       "OCTAVE",   "GATE",    "SWING",
                                          "LATCH",   "GLITCH", "LATCH MODE", "CLK SYNC", "OCT/TRN", "MIDI OUT"};
  return k[row];
}

// v0.98.8.5: TEMPO is row 1 (before RATE, as MORPHASE's ARP); the rows after
// it keep their old numbers in the switches below.
namespace {
constexpr int kTempoRow = 1;
int oldArpRow(int row) { return row > kTempoRow ? row - 1 : row; }
}  // namespace

std::string PerfScreen::tempoValue() const {
  char buf[32];
  const double ext = synth_ ? synth_->engine().display().clockTempo() : 0.0;
  if (ext > 0.0) {  // the MIDI clock's (CLK SYNC), not changed by hand
    std::snprintf(buf, sizeof buf, "EXT %.0f", ext);
    return buf;
  }
  const double t = synth_ ? synth_->tempo() : 120.0;
  if (std::fabs(t - std::round(t)) < 0.05)
    std::snprintf(buf, sizeof buf, "%.0f BPM", t);
  else
    std::snprintf(buf, sizeof buf, "%.1f BPM", t);  // a tapped tempo
  return buf;
}

void PerfScreen::tapTempo(double ms) {
  // ENTER on TEMPO (as Shift + Enter on PLAY): the average of the last taps;
  // a pause of 2 s starts over.
  if (!synth_ || synth_->engine().display().clockTempo() > 0.0) return;
  if (tapCount_ > 0 && ms - taps_[static_cast<size_t>((tapCount_ - 1) % 4)] > 2000.0) tapCount_ = 0;
  taps_[static_cast<size_t>(tapCount_ % 4)] = ms;
  ++tapCount_;
  if (tapCount_ < 2) return;
  const int n = std::min(tapCount_, 4);
  const double beat = (taps_[static_cast<size_t>((tapCount_ - 1) % 4)] - taps_[static_cast<size_t>((tapCount_ - n) % 4)]) / (n - 1);
  if (beat > 0.0) synth_->setTempo(std::clamp(60000.0 / beat, 40.0, 300.0));
}

std::string PerfScreen::arpValue(int row) const {
  if (!synth_) return "--";
  if (row == kTempoRow) return tempoValue();
  const og::ArpSettings& a = synth_->arpSettings();
  char buf[24];
  switch (oldArpRow(row)) {
    case 0: return arpPatternName(a.pattern);
    case 1: return arpRateName(a.rate);
    case 2: return std::to_string(a.octave);
    case 3: std::snprintf(buf, sizeof buf, "%d %%", a.gate); return buf;
    case 4:
      if (a.swing == 50) return "0";
      std::snprintf(buf, sizeof buf, "%+d", a.swing - 50);  // -50 .. +50 (SPEC 19 #71)
      return buf;
    case 5: return onOff(a.latch);
    case 6: return kArpGlitchNames[static_cast<int>(synth_->glitchSettings().arp)];
    case 7: return kLatchModes[static_cast<int>(a.latchMode)];
    case 8: return onOff(a.clockSync);
    case 9: return a.octTrn == og::OctTrn::Input ? "INPUT" : "OUTPUT";
    default: return onOff(a.midiOut);
  }
}

void PerfScreen::changeArp(int row, int dir, bool big) {
  if (!synth_) return;
  const og::ArpSettings& a = synth_->arpSettings();
  using P = og::ArpParamId;
  auto cycle = [&](int v, int n) { return static_cast<float>(std::clamp(v + dir, 0, n - 1)); };
  if (row == kTempoRow) {  // 40 .. 300 BPM, whole numbers (Shift: 10); not while the MIDI clock leads
    if (synth_->engine().display().clockTempo() > 0.0) return;
    synth_->setTempo(std::clamp(std::round(synth_->tempo()) + dir * (big ? 10.0 : 1.0), 40.0, 300.0));
    return;
  }
  switch (oldArpRow(row)) {
    case 0: synth_->setArpField(P::Pattern, cycle(static_cast<int>(a.pattern), og::kArpPatternCount)); break;
    case 1: synth_->setArpField(P::Rate, cycle(static_cast<int>(a.rate), og::kArpRateCount)); break;
    case 2: synth_->setArpField(P::Octave, static_cast<float>(std::clamp(a.octave + dir, 1, 4))); break;
    case 3: synth_->setArpField(P::Gate, static_cast<float>(std::clamp(a.gate + dir * (big ? 10 : 1), 10, 200))); break;
    case 4: synth_->setArpField(P::Swing, static_cast<float>(std::clamp(a.swing + dir * (big ? 10 : 1), 0, 100))); break;
    case 5: synth_->setLatch(!a.latch); break;
    case 6:
      synth_->setGlitchField(og::GlitchParamId::Arp, cycle(static_cast<int>(synth_->glitchSettings().arp), og::kArpGlitchCount));
      break;
    case 7: synth_->setArpField(P::LatchMode, cycle(static_cast<int>(a.latchMode), og::kLatchModeCount)); break;
    case 8: synth_->setArpField(P::ClockSync, a.clockSync ? 0.0f : 1.0f); break;
    case 9: synth_->setArpField(P::OctTrnP, a.octTrn == og::OctTrn::Input ? 1.0f : 0.0f); break;
    default: synth_->setArpField(P::MidiOut, a.midiOut ? 0.0f : 1.0f); break;
  }
}

std::string PerfScreen::stepLabel(int row) const {
  static const char* const k[] = {"STEP", "ON",   "NOTE", "OCT",  "VEL",    "GATE",
                                  "TIE",  "PROB", "PRST", "SLOT", "LENGTH", "WRAP"};
  return k[row];
}

std::string PerfScreen::stepValue(int row) const {
  if (!synth_) return "--";
  const og::StepPattern& p = synth_->stepPattern();
  const og::ArpStep& s = p.steps[static_cast<size_t>(st_.step)];
  char buf[32];
  switch (static_cast<StepRow>(row)) {
    case StepRow::Step: std::snprintf(buf, sizeof buf, "%d / 16", st_.step + 1); return buf;
    case StepRow::On: return s.note > 0 ? "YES" : "NO";
    case StepRow::Note: return s.note > 0 ? std::to_string(s.note) : "REST";
    case StepRow::Oct: std::snprintf(buf, sizeof buf, "%+d", s.oct); return s.oct == 0 ? "0" : buf;
    case StepRow::Vel: return std::to_string(s.vel);
    case StepRow::Gate: std::snprintf(buf, sizeof buf, "%d %%", s.gate); return buf;
    case StepRow::Tie: return s.tie ? "ON" : "OFF";
    case StepRow::Prob: std::snprintf(buf, sizeof buf, "%d %%", s.prob); return buf;
    case StepRow::Preset:
      return og::stepPresetName(st_.stepPreset);
    case StepRow::Slot: return "STEP " + std::to_string(synth_->patternSlot() + 1);
    case StepRow::Length: return std::to_string(p.length);
    case StepRow::Wrap: return kWraps[static_cast<int>(p.wrap)];
    case StepRow::kCount: break;
  }
  return "";
}

void PerfScreen::toggleStep() {
  // ON: a rest, or back to a note (the first of the chord).
  if (!synth_) return;
  const og::ArpStep& s = synth_->stepPattern().steps[static_cast<size_t>(st_.step)];
  synth_->setStepField(st_.step, og::ArpStepField::Note, s.note > 0 ? 0.0f : 1.0f);
}

void PerfScreen::changeStep(int row, int dir, bool big) {
  if (!synth_) return;
  const og::StepPattern& p = synth_->stepPattern();
  const og::ArpStep& s = p.steps[static_cast<size_t>(st_.step)];
  using F = og::ArpStepField;
  switch (static_cast<StepRow>(row)) {
    case StepRow::Step: st_.step = (st_.step + dir + og::kStepCount) % og::kStepCount; break;
    case StepRow::On: toggleStep(); break;
    case StepRow::Note: synth_->setStepField(st_.step, F::Note, static_cast<float>(std::clamp(s.note + dir, 0, 8))); break;
    case StepRow::Oct: synth_->setStepField(st_.step, F::Oct, static_cast<float>(std::clamp(s.oct + dir, -2, 2))); break;
    case StepRow::Vel: synth_->setStepField(st_.step, F::Vel, static_cast<float>(std::clamp(s.vel + dir * (big ? 10 : 1), 1, 127))); break;
    case StepRow::Gate: synth_->setStepField(st_.step, F::Gate, static_cast<float>(std::clamp(s.gate + dir * (big ? 10 : 1), 10, 200))); break;
    case StepRow::Tie: synth_->setStepField(st_.step, F::Tie, s.tie ? 0.0f : 1.0f); break;
    case StepRow::Prob: synth_->setStepField(st_.step, F::Prob, static_cast<float>(std::clamp(s.prob + dir * (big ? 10 : 5), 0, 100))); break;
    case StepRow::Preset:
      st_.stepPreset = (st_.stepPreset + dir + og::kStepPresetCount) % og::kStepPresetCount;
      break;
    case StepRow::Slot: synth_->loadPatternSlot(std::clamp(synth_->patternSlot() + dir, 0, og::kPatternSlots - 1)); break;
    case StepRow::Length: synth_->setArpField(og::ArpParamId::StepLength, static_cast<float>(std::clamp(p.length + dir, 1, 16))); break;
    case StepRow::Wrap:
      synth_->setArpField(og::ArpParamId::StepWrap, static_cast<float>(std::clamp(static_cast<int>(p.wrap) + dir, 0, og::kChordWrapCount - 1)));
      break;
    case StepRow::kCount: break;
  }
}

std::string PerfScreen::glitchLabel(int row) const {
  static const char* const k[kGlitchRows] = {"TYPE", "AMOUNT", "RATE", "LENGTH", "CHAOS", "POSITION", "PROB", "HOLD %", "ALWAYS", "KEY"};
  return k[row];
}

std::string PerfScreen::glitchValue(int row) const {
  if (!synth_) return "--";
  const og::GlitchSettings& g = synth_->glitchSettings();
  char buf[24];
  switch (row) {
    case 0: return kBuffers[static_cast<int>(g.buffer)];
    case 1: std::snprintf(buf, sizeof buf, "%d %%", g.amount); return buf;
    case 2: return kGlitchRates[static_cast<int>(g.rate)];
    case 3: return kLengths[static_cast<int>(g.length)];
    case 4: return kChaos[static_cast<int>(g.chaos)];
    case 5: return g.position == og::GlitchPosition::Post ? "POST" : "PRE";
    case 6: std::snprintf(buf, sizeof buf, "%d %%", g.prob); return buf;
    case 7: std::snprintf(buf, sizeof buf, "%d %%", g.holdProb); return buf;
    case 8: return onOff(g.on);
    default: return play_ && play_->keyboard().glitchToggle ? "TOGGLE" : "HOLD";
  }
}

void PerfScreen::changeGlitch(int row, int dir, bool big) {
  if (!synth_) return;
  const og::GlitchSettings& g = synth_->glitchSettings();
  using P = og::GlitchParamId;
  auto cycle = [&](int v, int n) { return static_cast<float>(std::clamp(v + dir, 0, n - 1)); };
  auto pct = [&](int v) { return static_cast<float>(std::clamp(v + dir * (big ? 10 : 1), 0, 100)); };
  switch (row) {
    case 0: synth_->setGlitchField(P::Buffer, cycle(static_cast<int>(g.buffer), og::kGlitchBufferCount)); break;
    case 1: synth_->setGlitchField(P::Amount, pct(g.amount)); break;
    case 2: synth_->setGlitchField(P::Rate, cycle(static_cast<int>(g.rate), og::kGlitchRateCount)); break;
    case 3: synth_->setGlitchField(P::Length, cycle(static_cast<int>(g.length), og::kGlitchLengthCount)); break;
    case 4: synth_->setGlitchField(P::Chaos, cycle(static_cast<int>(g.chaos), og::kGlitchChaosCount)); break;
    case 5: synth_->setGlitchField(P::Position, g.position == og::GlitchPosition::Post ? 1.0f : 0.0f); break;
    case 6: synth_->setGlitchField(P::Prob, pct(g.prob)); break;
    case 7: synth_->setGlitchField(P::HoldProb, pct(g.holdProb)); break;
    case 8: synth_->setGlitchField(P::On, g.on ? 0.0f : 1.0f); break;
    default:
      if (play_) {  // saved with the device settings (settings.json), as SET > KEYBOARD GLITCH KEY (v0.98.6: was not)
        KeyboardSettings k = play_->keyboard();
        k.glitchToggle = !k.glitchToggle;
        play_->setKeyboard(k);
        og::DeviceSettings d = synth_->device();
        d.glitchToggle = k.glitchToggle;
        synth_->setDevice(d);
      }
      break;
  }
}

// KEY (v0.98.4): scale lock, then chord mode.
std::string PerfScreen::keyLabel(int row) const {
  static const char* const k[kKeyRows] = {"SCALE LOCK", "ROWS",    "ROOT",    "CATEGORY", "SCALE",  "CHORD",
                                          "NOTES",      "TYPE",    "VOICING", "V.LEAD",   "STRUM",  "STRUM DIR"};
  return k[row];
}

std::string PerfScreen::keyValue(int row) const {
  if (!synth_) return "--";
  const og::KeySettings& k = synth_->keySettings();
  static const char* const kNotes[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  char buf[24];
  switch (row) {
    case 0: return og::scaleLockName(k.lock);
    case 1: return og::keyRowsName(k.rows);
    case 2: return kNotes[k.root % 12];
    case 3: return og::scaleCategoryName(og::scaleAt(k.scale).category);
    case 4: return og::scaleAt(k.scale).abbr;
    case 5: return og::chordModeName(k.chord);
    case 6: return k.notes == 3 ? "3 TRIAD" : k.notes == 4 ? "4 7TH" : "5 9TH";
    case 7: return og::chordTypeName(k.type);
    case 8: return og::voicingName(k.voicing);
    case 9: return onOff(k.voiceLeading);
    case 10: std::snprintf(buf, sizeof buf, "%d ms", k.strumMs); return buf;
    default: return og::strumDirName(k.strumDir);
  }
}

bool PerfScreen::keyRowDim(int row) const {
  if (!synth_) return false;
  const og::KeySettings& k = synth_->keySettings();
  const bool chord = k.chord != og::ChordMode::Off;
  switch (row) {
    case 1: return k.lock != og::ScaleLock::Map;
    case 6: return k.chord != og::ChordMode::Diatonic;
    case 7: return k.chord != og::ChordMode::Fixed;
    case 8:
    case 9:
    case 10: return !chord;
    case 11: return !chord || k.strumMs == 0;
    default: return false;
  }
}

void PerfScreen::changeKey(int row, int dir, bool big) {
  if (!synth_) return;
  og::KeySettings k = synth_->keySettings();
  auto cycle = [&](int v, int n) { return std::clamp(v + dir, 0, n - 1); };
  switch (row) {
    case 0: k.lock = static_cast<og::ScaleLock>(cycle(static_cast<int>(k.lock), og::kScaleLockCount)); break;
    case 1: k.rows = static_cast<og::KeyRows>(cycle(static_cast<int>(k.rows), og::kKeyRowsCount)); break;
    case 2: k.root = (k.root + dir + 12) % 12; break;
    case 3: {  // the first scale of the next category (as SET > SCALE did)
      const int cat = std::clamp(og::scaleAt(k.scale).category + dir, 0, og::scaleCategoryCount() - 1);
      int list[og::kScaleCount];
      if (og::scalesInCategory(cat, list, og::kScaleCount) > 0) k.scale = list[0];
      break;
    }
    case 4: {
      int list[og::kScaleCount];
      const int n = og::scalesInCategory(og::scaleAt(k.scale).category, list, og::kScaleCount);
      if (n > 0) k.scale = list[std::clamp(og::scalePositionInCategory(k.scale) + dir, 0, n - 1)];
      break;
    }
    case 5: k.chord = static_cast<og::ChordMode>(cycle(static_cast<int>(k.chord), og::kChordModeCount)); break;
    case 6: k.notes = std::clamp(k.notes + dir, 3, 5); break;
    case 7: k.type = static_cast<og::ChordType>(cycle(static_cast<int>(k.type), og::kChordTypeCount)); break;
    case 8: k.voicing = static_cast<og::Voicing>(cycle(static_cast<int>(k.voicing), og::kVoicingCount)); break;
    case 9: k.voiceLeading = dir > 0; break;
    case 10: k.strumMs = std::clamp(k.strumMs + dir * (big ? 10 : 1), 0, og::kStrumMaxMs); break;
    default: k.strumDir = dir > 0 ? og::StrumDir::Down : og::StrumDir::Up; break;
  }
  synth_->setKeySettings(k);
}

// TAPE (v0.98.5): Tape Stop.
std::string PerfScreen::tapeLabel(int row) const {
  static const char* const k[kTapeRows] = {"MODE", "STOP TIME", "START TIME", "CURVE", "KEY", "TILT"};
  return k[row];
}

namespace {
std::string tapeMs(int ms) {
  char buf[24];
  if (ms < 1000) std::snprintf(buf, sizeof buf, "%d ms", ms);
  else std::snprintf(buf, sizeof buf, "%.2f s", ms / 1000.0);
  return buf;
}
// STOP TIME / START TIME steps: 10 ms below 1 s, 50 ms above (Shift: 100 / 500).
int tapeStepMs(int ms, int dir, bool big) {
  const int step = ms + (dir > 0 ? 0 : -1) < 1000 ? (big ? 100 : 10) : (big ? 500 : 50);
  return ms + dir * step;
}
}  // namespace

std::string PerfScreen::tapeValue(int row) const {
  if (!synth_) return "--";
  const og::TapeStopSettings& t = synth_->tapeStopSettings();
  char buf[24];
  switch (row) {
    case 0: return og::tapeStopModeName(t.mode);
    case 1:
      if (t.mode == og::TapeStopMode::Brake) return tapeMs(t.stopMs) + " /4";
      return tapeMs(t.stopMs);
    case 2: return t.startMs == 0 ? std::string("0 (NOW)") : tapeMs(t.startMs);
    case 3: std::snprintf(buf, sizeof buf, "%d %%", t.curve); return buf;
    case 5: {  // v0.98.7: which way of tilting slows the tape (a device setting)
      static const char* const kTilt[] = {"OFF", "TILT X", "TILT Y", "TILT -X", "TILT -Y"};
      return kTilt[std::clamp(synth_->device().tapeTilt, 0, 4)];
    }
    default: return play_ && play_->keyboard().tapeToggle ? "TOGGLE" : "HOLD";
  }
}

void PerfScreen::changeTape(int row, int dir, bool big) {
  if (!synth_) return;
  og::TapeStopSettings t = synth_->tapeStopSettings();
  switch (row) {
    case 0: t.mode = static_cast<og::TapeStopMode>(std::clamp(static_cast<int>(t.mode) + dir, 0, og::kTapeStopModeCount - 1)); break;
    case 1: t.stopMs = std::clamp(tapeStepMs(t.stopMs, dir, big), og::kTapeStopMinMs, og::kTapeStopMaxMs); break;
    case 2: t.startMs = std::clamp(tapeStepMs(t.startMs, dir, big), 0, og::kTapeStopMaxMs); break;
    case 3: t.curve = std::clamp(t.curve + dir * (big ? 10 : 1), 0, 100); break;
    case 5: {  // v0.98.7: TILT (settings.json pad.tape_tilt)
      og::DeviceSettings d = synth_->device();
      d.tapeTilt = std::clamp(d.tapeTilt + dir, 0, 4);
      synth_->setDevice(d);
      return;
    }
    default:
      if (play_) {  // saved with the device settings (settings.json keyboard.tape_key)
        KeyboardSettings k = play_->keyboard();
        k.tapeToggle = !k.tapeToggle;
        play_->setKeyboard(k);
        og::DeviceSettings d = synth_->device();
        d.tapeToggle = k.tapeToggle;
        synth_->setDevice(d);
        if (!k.tapeToggle && synth_->tapeHeld()) synth_->setTapeHeld(false);  // a toggled stop would stay
      }
      return;
  }
  synth_->setTapeStopSettings(t);
}

// --- LOOP (v0.98.9 .. v0.98.9.2) -----------------------------------------------

// v0.98.9.4: TEMPO is row 2 (under LENGTH, which it sets the bars' seconds with); the
// other rows keep their old numbers (ids) in the switches below.
namespace {
constexpr int kLoopTempoRow = 2;
constexpr int kLoopTempoId = 10;
int loopId(int row) { return row == kLoopTempoRow ? kLoopTempoId : (row > kLoopTempoRow ? row - 1 : row); }
}  // namespace

std::string PerfScreen::loopLabel(int row) const {
  static const char* const k[kLoopRows] = {"SOURCE",      "LENGTH",   "QUANTIZE", "COUNT-IN", "CLICK",
                                           "CLICK LEVEL", "FEEDBACK", "LEVEL",    "MUTE",     "MIC GAIN", "TEMPO"};
  return k[loopId(row)];
}

double PerfScreen::loopEffectiveBpm() const {
  if (!synth_) return 120.0;
  const double ext = synth_->engine().display().clockTempo();
  return ext > 0.0 ? ext : synth_->tempo();
}

bool PerfScreen::loopExceedsLimit() const {
  if (!synth_) return false;
  const og::LooperSettings& s = synth_->looperSettings();
  const int b = og::looperBarsOf(s.length);
  if (b <= 0) return false;
  return static_cast<double>(b) * 4.0 * 60.0 / std::max(20.0, loopEffectiveBpm()) > og::kLooperMaxSeconds + 1e-6;
}

bool PerfScreen::loopRowDim(int row) const {
  if (!synth_) return false;
  row = loopId(row);
  if (row == kLoopTempoId) return synth_->engine().display().clockTempo() > 0.0;  // EXT: the MIDI clock's
  const og::LooperSettings& s = synth_->looperSettings();
  if (row == 3) return synth_->arp() || synth_->engine().display().clockTempo() > 0.0;
  if (row == 5) return s.click == og::LooperClick::Off && s.countIn == og::LooperCountIn::Off;
  if (row == 9) return s.source == og::LooperSource::Synth;
  return false;
}

std::string PerfScreen::loopValue(int row) const {
  if (!synth_) return "--";
  row = loopId(row);
  if (row == kLoopTempoId) return tempoValue();  // the same tempo as ARP > TEMPO
  const og::LooperSettings& s = synth_->looperSettings();
  char buf[32];
  switch (row) {
    case 0: return og::looperSourceName(s.source);
    case 1: return og::looperLengthName(s.length);
    case 2: return og::looperQuantizeName(s.quantize);
    case 3: return og::looperCountInName(s.countIn);
    case 4: return og::looperClickName(s.click);
    case 5: std::snprintf(buf, sizeof buf, "%d %%", s.clickLevel); return buf;
    case 6: std::snprintf(buf, sizeof buf, "%d %%", s.feedback); return buf;
    case 7: std::snprintf(buf, sizeof buf, "%d %%", s.level); return buf;
    case 8: return onOff(s.mute);
    default: std::snprintf(buf, sizeof buf, "%d dB", synth_->micGainDb()); return buf;
  }
}

void PerfScreen::changeLoop(int row, int dir, bool big) {
  if (!synth_) return;
  row = loopId(row);
  if (row == kLoopTempoId) {
    changeArp(kTempoRow, dir, big);  // 40 .. 300 BPM, not while the MIDI clock leads
    return;
  }
  if (row == 9) {
    synth_->stepMicGain(dir * (big ? 6 : 3));  // v0.98.11.9: the microphone in use
    return;
  }
  og::LooperSettings s = synth_->looperSettings();
  switch (row) {
    case 0: s.source = static_cast<og::LooperSource>(std::clamp(static_cast<int>(s.source) + dir, 0, og::kLooperSourceCount - 1)); break;
    case 1: s.length = static_cast<og::LooperLength>(std::clamp(static_cast<int>(s.length) + dir, 0, og::kLooperLengthCount - 1)); break;
    case 2: s.quantize = static_cast<og::LooperQuantize>(std::clamp(static_cast<int>(s.quantize) + dir, 0, og::kLooperQuantizeCount - 1)); break;
    case 3: s.countIn = static_cast<og::LooperCountIn>(std::clamp(static_cast<int>(s.countIn) + dir, 0, og::kLooperCountInCount - 1)); break;
    case 4: s.click = static_cast<og::LooperClick>(std::clamp(static_cast<int>(s.click) + dir, 0, og::kLooperClickCount - 1)); break;
    case 5: s.clickLevel = std::clamp(s.clickLevel + dir * (big ? 10 : 1), 0, 100); break;
    case 6: s.feedback = std::clamp(s.feedback + dir * (big ? 10 : 1), 0, 100); break;
    case 7: s.level = std::clamp(s.level + dir * (big ? 10 : 1), 0, 100); break;
    case 8: s.mute = !s.mute; break;
    default: break;
  }
  synth_->setLooperSettings(s);
}

KnobSpec PerfScreen::arpKnob(int row) const {
  if (!synth_) return KnobSpec{};
  if (row == kTempoRow) {
    const double ext = synth_->engine().display().clockTempo();
    return knobLinear(static_cast<float>(ext > 0.0 ? ext : synth_->tempo()), 40.0f, 300.0f, false, ext > 0.0);
  }
  const og::ArpSettings& a = synth_->arpSettings();
  switch (oldArpRow(row)) {
    case 0: return knobChoice(static_cast<int>(a.pattern), og::kArpPatternCount);
    case 1: return knobChoice(static_cast<int>(a.rate), og::kArpRateCount);
    case 2: return knobLinear(static_cast<float>(a.octave), 1.0f, 4.0f);
    case 3: return knobLinear(static_cast<float>(a.gate), 10.0f, 200.0f);
    case 4: return knobLinear(static_cast<float>(a.swing - 50), -50.0f, 50.0f, true);
    case 5: return knobBool(a.latch);
    case 6: return knobChoice(static_cast<int>(synth_->glitchSettings().arp), og::kArpGlitchCount);
    case 7: return knobChoice(static_cast<int>(a.latchMode), og::kLatchModeCount);
    case 8: return knobBool(a.clockSync);
    case 9: return knobBool(a.octTrn == og::OctTrn::Output);
    default: return knobBool(a.midiOut);
  }
}

KnobSpec PerfScreen::stepKnob(int row) const {
  if (!synth_) return KnobSpec{};
  const og::StepPattern& p = synth_->stepPattern();
  const og::ArpStep& s = p.steps[static_cast<size_t>(st_.step)];
  switch (static_cast<StepRow>(row)) {
    case StepRow::Step: return knobChoice(st_.step, og::kStepCount);
    case StepRow::On: return knobBool(s.note > 0);
    case StepRow::Note: return knobChoice(s.note, 9);
    case StepRow::Oct: return knobLinear(static_cast<float>(s.oct), -2.0f, 2.0f, true);
    case StepRow::Vel: return knobLinear(static_cast<float>(s.vel), 1.0f, 127.0f);
    case StepRow::Gate: return knobLinear(static_cast<float>(s.gate), 10.0f, 200.0f);
    case StepRow::Tie: return knobBool(s.tie);
    case StepRow::Prob: return knobLinear(static_cast<float>(s.prob), 0.0f, 100.0f);
    case StepRow::Preset: return knobChoice(st_.stepPreset, og::kStepPresetCount);
    case StepRow::Slot: return knobChoice(synth_->patternSlot(), og::kPatternSlots);
    case StepRow::Length: return knobLinear(static_cast<float>(p.length), 1.0f, 16.0f);
    case StepRow::Wrap: return knobChoice(static_cast<int>(p.wrap), og::kChordWrapCount);
    case StepRow::kCount: break;
  }
  return KnobSpec{};
}

KnobSpec PerfScreen::glitchKnob(int row) const {
  if (!synth_) return KnobSpec{};
  const og::GlitchSettings& g = synth_->glitchSettings();
  switch (row) {
    case 0: return knobChoice(static_cast<int>(g.buffer), og::kGlitchBufferCount);
    case 1: return knobLinear(static_cast<float>(g.amount), 0.0f, 100.0f);
    case 2: return knobChoice(static_cast<int>(g.rate), og::kGlitchRateCount);
    case 3: return knobChoice(static_cast<int>(g.length), og::kGlitchLengthCount);
    case 4: return knobChoice(static_cast<int>(g.chaos), og::kGlitchChaosCount);
    case 5: return knobBool(g.position == og::GlitchPosition::Post);
    case 6: return knobLinear(static_cast<float>(g.prob), 0.0f, 100.0f);
    case 7: return knobLinear(static_cast<float>(g.holdProb), 0.0f, 100.0f);
    case 8: return knobBool(g.on);
    default: return knobBool(play_ && play_->keyboard().glitchToggle);
  }
}

KnobSpec PerfScreen::keyKnob(int row) const {
  if (!synth_) return KnobSpec{};
  const og::KeySettings& k = synth_->keySettings();
  const bool dim = keyRowDim(row);
  switch (row) {
    case 0: return knobChoice(static_cast<int>(k.lock), og::kScaleLockCount, dim);
    case 1: return knobChoice(static_cast<int>(k.rows), og::kKeyRowsCount, dim);
    case 2: return knobChoice(k.root % 12, 12, dim);
    case 3: return knobChoice(og::scaleAt(k.scale).category, og::scaleCategoryCount(), dim);
    case 4: {
      int list[og::kScaleCount];
      const int n = og::scalesInCategory(og::scaleAt(k.scale).category, list, og::kScaleCount);
      return knobChoice(og::scalePositionInCategory(k.scale), std::max(1, n), dim);
    }
    case 5: return knobChoice(static_cast<int>(k.chord), og::kChordModeCount, dim);
    case 6: return knobLinear(static_cast<float>(k.notes), 3.0f, 5.0f, false, dim);
    case 7: return knobChoice(static_cast<int>(k.type), og::kChordTypeCount, dim);
    case 8: return knobChoice(static_cast<int>(k.voicing), og::kVoicingCount, dim);
    case 9: return knobBool(k.voiceLeading, dim);
    case 10: return knobLinear(static_cast<float>(k.strumMs), 0.0f, static_cast<float>(og::kStrumMaxMs), false, dim);
    default: return knobBool(k.strumDir == og::StrumDir::Down, dim);
  }
}

KnobSpec PerfScreen::tapeKnob(int row) const {
  if (!synth_) return KnobSpec{};
  const og::TapeStopSettings& t = synth_->tapeStopSettings();
  switch (row) {
    case 0: return knobChoice(static_cast<int>(t.mode), og::kTapeStopModeCount);
    case 1: return knobLinear(static_cast<float>(t.stopMs), static_cast<float>(og::kTapeStopMinMs), static_cast<float>(og::kTapeStopMaxMs));
    case 2: return knobLinear(static_cast<float>(t.startMs), 0.0f, static_cast<float>(og::kTapeStopMaxMs));
    case 3: return knobLinear(static_cast<float>(t.curve), 0.0f, 100.0f);
    case 5: return knobChoice(std::clamp(synth_->device().tapeTilt, 0, 4), 5);
    default: return knobBool(play_ && play_->keyboard().tapeToggle);
  }
}

KnobSpec PerfScreen::loopKnob(int row) const {
  if (!synth_) return KnobSpec{};
  const bool dim = loopRowDim(row);
  const int id = loopId(row);
  if (id == kLoopTempoId) return knobLinear(static_cast<float>(loopEffectiveBpm()), 40.0f, 300.0f, false, dim);
  const og::LooperSettings& s = synth_->looperSettings();
  switch (id) {
    case 0: return knobChoice(static_cast<int>(s.source), og::kLooperSourceCount, dim);
    case 1: return knobChoice(static_cast<int>(s.length), og::kLooperLengthCount, dim);
    case 2: return knobChoice(static_cast<int>(s.quantize), og::kLooperQuantizeCount, dim);
    case 3: return knobChoice(static_cast<int>(s.countIn), og::kLooperCountInCount, dim);
    case 4: return knobChoice(static_cast<int>(s.click), og::kLooperClickCount, dim);
    case 5: return knobLinear(static_cast<float>(s.clickLevel), 0.0f, 100.0f, false, dim);
    case 6: return knobLinear(static_cast<float>(s.feedback), 0.0f, 100.0f, false, dim);
    case 7: return knobLinear(static_cast<float>(s.level), 0.0f, 100.0f, false, dim);
    case 8: return knobBool(s.mute, dim);
    default: return knobLinear(static_cast<float>(synth_->micGainDb()), 0.0f, 36.0f, false, dim);
  }
}

void PerfScreen::triggerKnobOverlay(int page, int row, double ms) {
  if (synth_ && !synth_->device().bigKnob) {
    knobOverlay_.clear();
    return;
  }
  const Color col = page == 2 ? theme::glitch : theme::arp;
  std::string lbl, val;
  KnobSpec sp;
  switch (page) {
    case 0: lbl = arpLabel(row); val = arpValue(row); sp = arpKnob(row); break;
    case 1: lbl = stepLabel(row); val = stepValue(row); sp = stepKnob(row); break;
    case 2: lbl = glitchLabel(row); val = glitchValue(row); sp = glitchKnob(row); break;
    case 3: lbl = keyLabel(row); val = keyValue(row); sp = keyKnob(row); break;
    case 4: lbl = tapeLabel(row); val = tapeValue(row); sp = tapeKnob(row); break;
    default: lbl = loopLabel(row); val = loopValue(row); sp = loopKnob(row); break;
  }
  knobOverlay_.trigger(lbl, val, sp, col, ms);
}

bool PerfScreen::micWanted(bool shownOnPerf) const {
  if (!synth_) return false;
  const og::LooperSettings& s = synth_->looperSettings();
  if (s.source == og::LooperSource::Synth) return false;
  if (shownOnPerf && st_.page == 5) return true;
  const og::LooperState st = synth_->looperView().state;
  // v0.98.9.1 .. v0.98.9.2: open in CountIn and PLAY too, so REC / OVERDUB records from sample 0.
  return st == og::LooperState::CountIn || st == og::LooperState::Waiting || st == og::LooperState::Rec ||
         st == og::LooperState::Overdub || st == og::LooperState::Play;
}

bool PerfScreen::takeSavedLoop(std::string& rel) {
  if (savedLoopRel_.empty()) return false;
  rel = savedLoopRel_;
  savedLoopRel_.clear();
  return true;
}

void PerfScreen::startLoopSave() {
  if (!synth_ || synth_->refuseWhileSaving()) return;
  const og::LooperView lv = synth_->looperView();
  if (lv.state == og::LooperState::Overdub) {  // v0.98.9.1 (review G2): PLAY / STOP only
    message_ = tr("loop.save_dub");
    return;
  }
  if (lv.state == og::LooperState::Empty || lv.state == og::LooperState::Waiting ||
      lv.state == og::LooperState::CountIn || lv.state == og::LooperState::Rec) {
    message_ = tr("loop.save_empty");
    return;
  }
  const std::string dir = synth_->resourceDir().empty() ? "." : synth_->resourceDir();
  loopText_.begin(og::nextMaterialName(dir, og::MaterialFolder::Samples, "LOOP"), 24);
}

void PerfScreen::finishLoopSave(const std::string& stem) {
  if (!synth_ || synth_->refuseWhileSaving()) return;
  if (!og::validMaterialName(stem)) {
    message_ = tr("smp.name_bad");
    return;
  }
  const std::string dir = synth_->resourceDir().empty() ? "." : synth_->resourceDir();
  const std::string rel = "Samples/" + stem + ".wav";
  if (!og::materialNameClash(dir, rel).empty()) {
    message_ = trf("smp.exists", {stem + ".wav"});
    return;
  }
  const og::LooperState st = synth_->looperView().state;
  if (st == og::LooperState::Overdub) {  // v0.98.9.1: OVERDUB started while the name was typed
    message_ = tr("loop.save_dub");
    return;
  }
  if (st != og::LooperState::Play && st != og::LooperState::Stop) {
    message_ = tr("loop.save_empty");
    return;
  }
  // v0.98.9.1 (review G1): the copy too is not made on this thread (11.5 MB for
  // 30 s); the looper holds its writes and waits for the audio thread itself.
  // v0.99.29 (S1): on the disk thread, as every save.
  og::Engine* engine = &synth_->engine();
  message_ = tr("loop.saving");
  auto res = std::make_shared<LoopSaveResult>();
  res->rel = rel;
  loopSave_ = res;
  const bool begun = synth_->startSave(
      [dir, rel, engine, res](std::string& err) {
        og::AudioData a;
        a.channels = 2;
        a.samples.resize(2);
        double sr = 48000.0;
        if (!engine->copyLoopForExport(a.samples[0], a.samples[1], sr, &res->serial) || a.samples[0].empty()) {
          res->notCopied = true;
          err = "no loop";
          return false;
        }
        a.sampleRate = sr;
        std::error_code ec;
        std::filesystem::create_directories(dir + "/Samples", ec);
        return og::saveSampleWav(dir + "/" + rel, a, &err);
      },
      [this, res](bool ok, const std::string&) {
        loopSave_.reset();
        if (res->notCopied) {
          const bool dub = synth_->looperView().state == og::LooperState::Overdub;
          message_ = tr(dub ? "loop.save_dub" : "loop.save_empty");
        } else if (ok) {
          synth_->markLoopSaved(res->serial);
          savedLoopRel_ = res->rel;
          message_ = trf("loop.saved", {res->rel});
        } else {
          message_ = failedText("save.failed");
        }
        loopSaved_ = true;
        synth_->noteSave(ok, message_);
      },
      &saveOwner_);
  if (!begun) {
    loopSave_.reset();
    message_.clear();
  }
}

// --- Keys -----------------------------------------------------------------------

void PerfScreen::handle(const KeyAction& a, double ms) {
  (void)ms;
  if (loopText_.active()) {
    const TextInput::State ts = loopText_.handle(a);
    if (ts == TextInput::State::Done) finishLoopSave(loopText_.text());
    return;
  }
  if (a.type == KeyAction::Release) return;
  message_.clear();
  const Arrow ar = arrowOf(a.key);
  const bool press = a.type == KeyAction::Press;
  State& s = st_;
  // v0.99.30: a question goes with its message (Enter answers PRST's own).
  if (a.key != Key::Enter || pending_ != kAskPreset) pending_ = -1;
  if (learning_ && press && a.key == Key::Esc) {  // v0.98.5: ESC drops the chord being learnt
    learning_ = false;
    learnNotes_.clear();
    return;
  }
  if (s.focus == Focus::Pages) {  // the ARP / STEP / GLITCH / KEY / TAPE / LOOP buttons
    knobOverlay_.clear();
    // v0.98.9.4: the pages wrap around (LOOP -> ARP); the rows stop at their ends.
    if (ar == Arrow::Left || ar == Arrow::Up) s.page = (s.page + kPages - 1) % kPages;
    else if (ar == Arrow::Right || ar == Arrow::Down) s.page = (s.page + 1) % kPages;
    else if (press && a.key == Key::Enter) s.focus = Focus::Rows;
    if (s.page == 5 && synth_) synth_->ensureLooper();
    return;
  }
  if (press && a.key == Key::Esc) {
    knobOverlay_.clear();
    s.focus = Focus::Pages;
    return;
  }
  int& row = s.page == 0 ? s.arpRow : s.page == 1 ? s.stepRow : s.page == 2 ? s.glitchRow : s.page == 3 ? s.keyRow : s.page == 4 ? s.tapeRow : s.loopRow;
  const int n = s.page == 0   ? kArpRows
                : s.page == 1 ? static_cast<int>(StepRow::kCount)
                : s.page == 2 ? kGlitchRows
                : s.page == 3 ? kKeyRows
                : s.page == 4 ? kTapeRows
                              : kLoopRows;
  if (ar == Arrow::Up || ar == Arrow::Down) {
    knobOverlay_.clear();
    row = std::clamp(row + (ar == Arrow::Up ? -1 : 1), 0, n - 1);
  } else if (ar == Arrow::Left || ar == Arrow::Right) {
    const int dir = ar == Arrow::Left ? -1 : 1;
    if (s.page == 0) changeArp(row, dir, a.shift());
    else if (s.page == 1) changeStep(row, dir, a.shift());
    else if (s.page == 2) changeGlitch(row, dir, a.shift());
    else if (s.page == 3) changeKey(row, dir, a.shift());
    else if (s.page == 4) changeTape(row, dir, a.shift());
    else changeLoop(row, dir, a.shift());  // (visible row)
    triggerKnobOverlay(s.page, row, ms);
  } else if (press && a.key == Key::Enter && s.page == 1) {
    if (s.stepRow == static_cast<int>(StepRow::Preset) && synth_) {
      if (synth_->stepPatternIsOwn() && !confirm(kAskPreset, ms, tr("perf.own_confirm").c_str())) return;
      const bool toStep = synth_->loadStepPreset(s.stepPreset);
      message_ = trf(toStep ? "perf.preset_to_step" : "perf.preset_loaded", {og::stepPresetName(s.stepPreset)});
    } else if (s.stepRow == static_cast<int>(StepRow::Tie) && synth_) {
      const og::ArpStep& st = synth_->stepPattern().steps[static_cast<size_t>(s.step)];
      synth_->setStepField(s.step, og::ArpStepField::Tie, st.tie ? 0.0f : 1.0f);
    } else {
      toggleStep();  // UI_SPEC 9.2: Enter switches the step
    }
  } else if (press && a.key == Key::Enter && s.page == 0 && row == kTempoRow) {
    tapTempo(ms);  // v0.98.8.5
  } else if (press && a.key == Key::Enter && s.page == 5 && row == kLoopTempoRow) {
    tapTempo(ms);  // v0.98.9.4: as ARP > TEMPO
  } else if (press && a.key == Key::Enter && s.page == 5 && synth_) {
    og::LooperSettings ls = synth_->looperSettings();
    const int id = loopId(row);
    if (id == 3) {
      ls.countIn = ls.countIn == og::LooperCountIn::Off ? og::LooperCountIn::Bar1 : og::LooperCountIn::Off;
      synth_->setLooperSettings(ls);
    } else if (id == 4) {
      ls.click = static_cast<og::LooperClick>((static_cast<int>(ls.click) + 1) % og::kLooperClickCount);
      synth_->setLooperSettings(ls);
    } else if (id == 8) {
      changeLoop(row, 1, false);  // Enter toggles MUTE
    }
  }
}

bool PerfScreen::confirm(int action, double ms, const char* text) {
  if (pending_ == action && ms <= pendingUntil_) {
    pending_ = -1;
    return true;
  }
  pending_ = action;
  pendingUntil_ = ms + 2000.0;
  message_ = text;
  return false;
}

SoftKeys PerfScreen::softKeys() const {
  SoftKeys k{};
  const theme::Accent ac = accent();
  auto key = [&](const char* label, bool on = false) { return SoftKey{label, Icon::None, on, ac.main}; };
  const bool rows = st_.focus == Focus::Rows;
  switch (st_.page) {
    case 0: {
      const bool latch = synth_ && synth_->arpSettings().latch;
      k = {key("PATTERN", rows && st_.arpRow == 0), key("RATE", rows && st_.arpRow == 2), key("OCT", rows && st_.arpRow == 3),
           key("GATE", rows && st_.arpRow == 4), key("LATCH", latch)};
      break;
    }
    case 1: k = {key("◀ ST"), key("ST ▶"), key("ON/OFF"), key("RAND", pending_ == 0), key("CLEAR", pending_ == 1)}; break;
    case 3: {  // v0.98.4: KEY
      const og::KeySettings ks = synth_ ? synth_->keySettings() : og::KeySettings{};
      k = {key("LOCK", ks.lock != og::ScaleLock::Off), key("ROOT", rows && st_.keyRow == 2),
           key("SCALE", rows && st_.keyRow == 4), key("CHORD", ks.chord != og::ChordMode::Off), key("LEARN", learning_)};
      break;
    }
    case 4: {  // v0.98.5: TAPE; the fifth key works the Tape Stop like fn+T
      const Synth::TapeView::Phase ph = synth_ ? synth_->tapeView().phase : Synth::TapeView::Idle;
      const bool on = ph != Synth::TapeView::Idle && ph != Synth::TapeView::Tilt;  // v0.98.7: not the tilt
      k = {key("MODE", rows && st_.tapeRow == 0), key("STOP", rows && st_.tapeRow == 1), key("START", rows && st_.tapeRow == 2),
           key("CURVE", rows && st_.tapeRow == 3), key("TAPE", on)};
      break;
    }
    case 5: {  // v0.98.9 .. v0.98.9.2: LOOP
      const og::LooperView lv = synth_ ? synth_->looperView() : og::LooperView{};
      const bool recOrWait = lv.state == og::LooperState::Waiting || lv.state == og::LooperState::CountIn ||
                             lv.state == og::LooperState::Rec;
      const bool dub = lv.state == og::LooperState::Overdub;
      const char* k0 = lv.state == og::LooperState::Empty || recOrWait ? "REC" : "DUB";
      k[0] = SoftKey{k0, Icon::None, recOrWait || dub, lv.state == og::LooperState::Rec ? theme::accent : ac.main, iconPathFor("REC")};
      k[1] = SoftKey{lv.state == og::LooperState::Stop ? "PLAY" : "STOP", Icon::None, false, ac.main,
                     iconPathFor(lv.state == og::LooperState::Stop ? "LISTEN" : "STOP")};
      k[2] = SoftKey{"UNDO", Icon::None, lv.undoAvailable || lv.redoAvailable, ac.main, iconPathFor("FDBK")};
      k[3] = SoftKey{"CLEAR", Icon::None, pending_ == 2, ac.main, iconPathFor("CLEAR")};
      k[4] = SoftKey{"SAVE", Icon::None, loopText_.active() || loopSave_ != nullptr, ac.main, iconPathFor("SAVE")};
      // v0.98.9.1 (review G2): SAVE only in PLAY / STOP; dim otherwise (pressing it says why).
      k[4].disabled = !(lv.state == og::LooperState::Play || lv.state == og::LooperState::Stop);
      break;
    }
    default: {
      const bool on = synth_ && synth_->glitchSettings().on;
      k = {key("TYPE", rows && st_.glitchRow == 0), key("AMOUNT", rows && st_.glitchRow == 1),
           key("CHAOS", rows && st_.glitchRow == 4), key("POS", rows && st_.glitchRow == 5), key("GLITCH", on)};
      k[3].path = "M8 7l-5 5 5 5M16 7l5 5-5 5";  // Perf_GLITCH: < > (WT's POS is an arrow)
      break;
    }
  }
  return k;
}

void PerfScreen::softKey(int index, const KeyAction& a, double ms) {
  if (loopText_.active()) return;
  if (st_.page == 4 && index == 4) {  // v0.98.5: TAPE works the Tape Stop as fn+T (HOLD / TOGGLE)
    if (a.type != KeyAction::Repeat && play_) play_->tapeKey(a.type == KeyAction::Press);
    return;
  }
  if (a.type != KeyAction::Press) return;
  knobOverlay_.clear();
  message_.clear();
  State& s = st_;
  s.focus = Focus::Rows;
  if (s.page == 5) {  // v0.98.9: LOOP
    if (index != 3) pending_ = -1;
    if (!synth_) return;
    switch (index) {
      case 0: {
        std::string notice;
        synth_->looperCommand(og::LooperCommand::Trigger, &notice);
        if (!notice.empty()) message_ = notice;
        break;
      }
      case 1: synth_->looperCommand(og::LooperCommand::PlayStop); break;
      case 2: synth_->looperCommand(og::LooperCommand::Undo); break;
      case 3:
        if (confirm(2, ms, tr("loop.clear_confirm").c_str())) {
          synth_->looperCommand(og::LooperCommand::Clear);
          message_ = tr("loop.cleared");
        }
        break;
      case 4: startLoopSave(); break;
    }
    return;
  }
  if (s.page == 0) {
    if (index < 4) s.arpRow = index == 0 ? 0 : index + 1;  // PATTERN, RATE, OCT, GATE (v0.98.8.5: TEMPO is row 1)
    else if (synth_) synth_->setLatch(!synth_->arpSettings().latch);
    return;
  }
  if (s.page == 1) {
    switch (index) {
      case 0: s.step = (s.step + og::kStepCount - 1) % og::kStepCount; break;
      case 1: s.step = (s.step + 1) % og::kStepCount; break;
      case 2: toggleStep(); break;
      case 3:
        // v0.99.30 (R14): asked only over a pattern of one's own.
        if (synth_ && (!synth_->stepPatternIsOwn(true) || confirm(0, ms, tr("perf.own_confirm").c_str()))) {
          synth_->randomizeStep(static_cast<uint32_t>(ms * 1000.0));
          message_ = tr("perf.rand_done");
        }
        break;
      default:
        if (confirm(1, ms, tr("perf.clear_confirm").c_str()) && synth_) {
          og::StepPattern p;  // the default steps; length and wrap stay
          p.length = synth_->stepPattern().length;
          p.wrap = synth_->stepPattern().wrap;
          synth_->setStepPattern(p);
          message_ = tr("perf.clear_done");
        }
        break;
    }
    if (index < 3) pending_ = -1;
    return;
  }
  if (s.page == 4) {  // v0.98.5: MODE / STOP / START / CURVE choose the row
    if (index < 4) s.tapeRow = index;
    return;
  }
  if (s.page == 3) {  // v0.98.4: LOCK / ROOT / SCALE / CHORD choose the row; LEARN waits for a chord
    static const int kKeyRow[4] = {0, 2, 4, 5};
    if (index < 4) {
      s.keyRow = kKeyRow[index];
      learning_ = false;
    } else {
      learning_ = !learning_;  // the picture says what to do
      learnNotes_.clear();
    }
    return;
  }
  static const int kRow[4] = {0, 1, 4, 5};
  if (index < 4) s.glitchRow = kRow[index];
  else if (synth_) synth_->setGlitchField(og::GlitchParamId::On, synth_->glitchSettings().on ? 0.0f : 1.0f);
}

void PerfScreen::midiNote(int note, bool on) { midiHeld_[static_cast<size_t>(note & 127)] = on; }

void PerfScreen::learnStep() {
  // LEARN (MEMORY): the notes held together (keys and MIDI) until every one
  // is released; the shape is kept above its lowest note (up to 8 notes).
  std::vector<int> held;
  if (play_) play_->heldNotes(held);
  for (int n = 0; n < 128; ++n)
    if (midiHeld_[static_cast<size_t>(n)]) held.push_back(n);
  if (!held.empty()) {
    for (int n : held)
      if (std::find(learnNotes_.begin(), learnNotes_.end(), n) == learnNotes_.end()) learnNotes_.push_back(n);
    return;
  }
  if (learnNotes_.empty()) return;
  std::sort(learnNotes_.begin(), learnNotes_.end());
  if (learnNotes_.size() < 2) {  // one note is no chord: wait for the next
    learnNotes_.clear();
    return;
  }
  og::KeySettings k = synth_->keySettings();
  k.memoryCount = std::min(static_cast<int>(learnNotes_.size()), og::kChordMaxNotes);
  for (int i = 0; i < k.memoryCount; ++i)
    k.memory[static_cast<size_t>(i)] = static_cast<int8_t>(std::clamp(learnNotes_[static_cast<size_t>(i)] - learnNotes_[0], 0, 48));
  k.chord = og::ChordMode::Memory;
  synth_->setKeySettings(k);
  char name[24];
  og::chordName(learnNotes_[0], learnNotes_.data(), k.memoryCount, name, sizeof name);
  message_ = std::string("MEMORY ") + name;
  learnNotes_.clear();
  learning_ = false;
}

void PerfScreen::waitJobs() {
  // v0.98.9.3: waits for LOOP > SAVE (tests); its result is told as always.
  if (synth_ && loopSave_) synth_->finishSave();
}

bool PerfScreen::update(double ms) {
  // GLITCH: one column of the output per frame, with the event on it.
  const bool knobExpired = knobOverlay_.update(ms);
  if (!synth_) return knobExpired;
  if (learning_) learnStep();  // v0.98.4
  if (pending_ >= 0 && ms > pendingUntil_) {  // the 2 s are over
    pending_ = -1;
    message_.clear();
  }
  const bool jobDone = loopSaved_;
  loopSaved_ = false;
  og::PerfView v;
  synth_->engine().display().perfView(v);
  lastView_ = v;
  wave_[static_cast<size_t>(head_)] = std::max(v.peakL, v.peakR);
  kind_[static_cast<size_t>(head_)] = static_cast<uint8_t>(v.glitchKind);
  event_[static_cast<size_t>(head_)] = v.glitchCount;
  head_ = (head_ + 1) % kCols;
  uint64_t h = 1469598103934665603ull;
  auto mixIn = [&h](uint32_t x) { h = (h ^ x) * 1099511628211ull; };
  mixIn(v.arpCount);
  mixIn(static_cast<uint32_t>(synth_->engine().display().stepPosition() + 1));
  mixIn(static_cast<uint32_t>(std::lround(synth_->engine().display().clockTempo() * 10.0)));  // v0.98.8.5: TEMPO's EXT
  // v0.98.9: fix #2: PERF > TAPE follows phase, progress and speed smoothly.
  const Synth::TapeView tv = synth_->tapeView();
  mixIn(static_cast<uint32_t>(tv.phase));
  if (st_.page == 4) {  // v0.98.9.1 (review G14): the fine speed / cursor only where TAPE shows them
    mixIn(static_cast<uint32_t>(std::lround(tv.speed * 1000.0f) + 4096));
    mixIn(static_cast<uint32_t>(std::lround(tv.progress * 1000.0f)));
  }
  // v0.98.9: LOOP state, progress and meters.
  const og::LooperView lv = synth_->looperView();
  loopOutMeter_ = std::max(lv.outPeak, loopOutMeter_ * 0.82f);
  loopInMeter_ = std::max(lv.inPeak, loopInMeter_ * 0.82f);
  if (loopOutMeter_ < 1e-4f) loopOutMeter_ = 0.0f;
  if (loopInMeter_ < 1e-4f) loopInMeter_ = 0.0f;
  mixIn(static_cast<uint32_t>(lv.state));
  if (st_.page == 5) {
    mixIn(static_cast<uint32_t>(lv.currentBar));
    mixIn(static_cast<uint32_t>(lv.currentBeat));
    mixIn(static_cast<uint32_t>(lv.countIn));
    mixIn(static_cast<uint32_t>(lv.clickBeat));
    mixIn(static_cast<uint32_t>(lv.layers));
    mixIn(static_cast<uint32_t>((lv.muted ? 1 : 0) | (lv.undoAvailable ? 2 : 0) | (lv.redoAvailable ? 4 : 0) | (lv.recIntoOverdub ? 8 : 0)));
    mixIn(static_cast<uint32_t>(std::lround(lv.progress * 256.0f)));
    mixIn(static_cast<uint32_t>(std::lround(loopOutMeter_ * 128.0f)));
    mixIn(static_cast<uint32_t>(std::lround(loopInMeter_ * 128.0f)));
  }
  for (int n = 0; n < 128; n += 32) {
    uint32_t bits = 0;
    for (int k = 0; k < 32; ++k) bits |= synth_->engine().display().noteSounding(n + k) ? 1u << k : 0u;
    mixIn(bits);
  }
  const bool moving = st_.page == 2;  // the scrolling output
  const bool changed = knobExpired || h != lastShown_ || moving || jobDone;
  lastShown_ = h;
  return changed;
}

// --- Drawing --------------------------------------------------------------------

void PerfScreen::drawPageChips(Canvas& c, const Rect& r) {
  // v0.98.5: five buttons do not fit one row: ARP STEP GLITCH above, KEY TAPE below.
  int x = r.x;
  for (int i = 0; i < kPages; ++i) {
    if (i == 3) x = r.x;
    const theme::Accent ac = theme::accentFor(i == 2 ? theme::glitch : theme::arp);
    const int w = fonts_.width(Face::MonoBold, theme::kTiny, kPageNames[i]) + 6;
    const Rect b{x, r.y + (i >= 3 ? 12 : 0), w, 10};
    if (i == st_.page) {
      if (st_.focus == Focus::Pages) c.glow(b, 2, ac.main, 2, 0.45f);
      c.fillRound(b, 2, ac.main);
    } else {
      c.strokeRound(b, 2, theme::line2);
    }
    fonts_.draw(c, Face::MonoBold, theme::kTiny, b.x + 3, b.y + 8, kPageNames[i], i == st_.page ? theme::bg : theme::text2);
    x += w + 2;
  }
}

void PerfScreen::drawTable(Canvas& c, const Rect& r, int count, int sel, const std::function<std::string(int)>& label,
                           const std::function<std::string(int)>& value, const theme::Accent& ac,
                           const std::function<bool(int)>& dim, const std::function<bool(int)>& warn,
                           const std::function<KnobSpec(int)>& knob) {
  const int shown = r.h / kRowH;
  const int top = std::clamp(sel - shown + 1, 0, std::max(0, count - shown));
  for (int k = 0; k < shown && top + k < count; ++k) {
    const int i = top + k;
    const Rect rr{r.x, r.y + k * kRowH, r.w - 4, kRowH - 1};
    const bool on = st_.focus == Focus::Rows && i == sel;
    const bool off = dim && dim(i);  // v0.98.4: a value that does not act now
    const bool alert = warn && warn(i);
    const std::string v = value(i);
    const bool litVal = v == "ON" || v == "YES" || (st_.page == 5 && ((i == 3 && v == "1 BAR") || (i == 4 && v == "REC")));
    ValueRowStyle st;
    st.selected = on;
    st.dim = off;
    st.alert = alert;
    st.litValue = litVal;
    st.accentColor = ac.main;
    drawValueRow(c, fonts_, rr, label(i), v, knob ? knob(i) : KnobSpec{}, st);
  }
  if (count > shown) {
    const int h = shown * kRowH, bh = std::max(4, h * shown / count), by = r.y + (h - bh) * top / std::max(1, count - shown);
    c.fillRect({r.right() - 2, r.y, 2, h}, theme::line2);
    c.fillRect({r.right() - 2, by, 2, bh}, ac.main);
  }
}

void PerfScreen::drawArp(Canvas& c) {
  // Perf_ARP: a cycle of the pattern over the held chord as a roll (rows =
  // notes, columns = steps), the steps already played dim, the step now
  // white, the coming ones bright; under it the held notes and LATCH.
  const theme::Accent ac = theme::accentFor(theme::arp);
  c.fillRound(kPic, 4, ac.bg2);
  c.strokeRound(kPic, 4, ac.line);
  const og::ArpSettings a = synth_ ? synth_->arpSettings() : og::ArpSettings{};
  char buf[48];
  std::snprintf(buf, sizeof buf, "ARP · %s · %s", arpPatternName(a.pattern), arpRateName(a.rate));
  fonts_.draw(c, Face::Mono, theme::kTiny, kPic.x + 5, kPic.y + 8, buf, ac.main);
  std::snprintf(buf, sizeof buf, "♩%.0f · SW%s", synth_ ? synth_->tempo() : 120.0, a.swing == 50 ? "0" : (a.swing > 50 ? "+" : ""));
  std::string right = buf;
  if (a.swing != 50) right += std::to_string(a.swing - 50);
  fonts_.draw(c, Face::Mono, theme::kTiny, kPic.right() - 5 - fonts_.width(Face::Mono, theme::kTiny, right), kPic.y + 8, right, ac.pale);
  // The chord (the engine shows the ARP's chord as the notes held).
  std::vector<int> chord;
  if (synth_)
    for (int n = 0; n < 128; ++n)
      if (synth_->engine().display().noteSounding(n)) chord.push_back(n);
  // One cycle of the pattern (Up / Down / Up-Down over the octaves; the
  // others: the order of the notes).
  std::vector<int> cyc;
  for (int o = 0; o < std::max(1, a.octave); ++o)
    for (int n : chord) cyc.push_back(n + 12 * o);
  std::sort(cyc.begin(), cyc.end());
  cyc.erase(std::unique(cyc.begin(), cyc.end()), cyc.end());
  if (a.pattern == og::ArpPattern::Down) std::reverse(cyc.begin(), cyc.end());
  if (a.pattern == og::ArpPattern::UpDown && cyc.size() > 2)
    for (int i = static_cast<int>(cyc.size()) - 2; i > 0; --i) cyc.push_back(cyc[static_cast<size_t>(i)]);
  if (cyc.size() > 16) cyc.resize(16);
  // Random, Order and Step: the notes as played (the last 16), the newest last.
  const bool history = a.pattern == og::ArpPattern::Random || a.pattern == og::ArpPattern::Order ||
                       a.pattern == og::ArpPattern::Step;
  if (history) {
    cyc.clear();
    const uint32_t n = std::min<uint32_t>(lastView_.arpCount, static_cast<uint32_t>(og::kStepCount));
    for (uint32_t k = lastView_.arpCount - n; k < lastView_.arpCount; ++k)
      cyc.push_back(lastView_.arpNote[k % og::PerfView::kArpNotes]);
    if (chord.empty()) cyc.clear();
  }
  // Rows: the distinct notes, high at the top.
  std::vector<int> rowsN = cyc;
  std::sort(rowsN.begin(), rowsN.end());
  rowsN.erase(std::unique(rowsN.begin(), rowsN.end()), rowsN.end());
  if (rowsN.size() > 8) rowsN.erase(rowsN.begin(), rowsN.end() - 8);
  const Rect grid{kPic.x + 22, kPic.y + 13, kPic.w - 27, 80};
  const int nr = std::max(1, static_cast<int>(rowsN.size()));
  const int rh = grid.h / std::max(8, nr);
  for (int i = 0; i < nr && i < static_cast<int>(rowsN.size()); ++i) {
    const int y = grid.bottom() - (i + 1) * rh;
    c.hline(grid.x, grid.right(), y + rh, ac.bg);
    fonts_.draw(c, Face::Mono, theme::kTiny, kPic.x + 4, y + rh - 2, noteName(rowsN[static_cast<size_t>(i)]), theme::text2);
  }
  // Where the newest note is in the cycle (Up-Down: a note falling from the
  // one before is in the falling half).
  int cur = history && !cyc.empty() ? static_cast<int>(cyc.size()) - 1 : -1;
  if (!history && synth_ && !cyc.empty() && lastView_.arpCount > 0) {
    const og::PerfView& pv = lastView_;
    const int newest = pv.arpNote[(pv.arpCount - 1) % og::PerfView::kArpNotes];
    const int before = pv.arpCount > 1 ? pv.arpNote[(pv.arpCount - 2) % og::PerfView::kArpNotes] : -1;
    const bool falling = before > newest;
    for (int i = 0; i < static_cast<int>(cyc.size()); ++i)
      if (cyc[static_cast<size_t>(i)] == newest && (cur < 0 || falling)) cur = i;
  }
  // 16 columns: the cycle repeated; the note now in the repeat that the
  // count of ARP notes reaches.
  const int cn = static_cast<int>(cyc.size());
  if (!history && cur >= 0 && cn > 0) {
    const int reps = (og::kStepCount + cn - 1) / cn;
    const int col = cur + cn * static_cast<int>(((lastView_.arpCount - 1) / static_cast<uint32_t>(cn)) % static_cast<uint32_t>(reps));
    if (col < og::kStepCount) cur = col;
  }
  const int cw = grid.w / og::kStepCount;
  for (int i = 0; cn > 0 && i < (history ? cn : og::kStepCount); ++i) {
    const auto it = std::find(rowsN.begin(), rowsN.end(), cyc[static_cast<size_t>(i % cn)]);
    if (it == rowsN.end()) continue;
    const int r = static_cast<int>(it - rowsN.begin());
    const Rect cell{grid.x + i * cw + 1, grid.bottom() - (r + 1) * rh + 1, cw - 3, rh - 2};
    if (i == cur) {
      c.glow(cell, 1, theme::highlight, 2, 0.5f);
      c.fillRound(cell, 1, theme::highlight);
      c.vline(cell.x - 2, grid.y, grid.bottom(), theme::text3, 0.6f);
    } else {
      c.fillRound(cell, 1, ac.main, cur >= 0 && i < cur ? 0.45f : 1.0f);
    }
  }
  if (chord.empty()) fonts_.draw(c, Face::Text, theme::kBody, grid.x + 40, grid.y + 44, tr("perf.arp_hint"), theme::text3);
  // HELD and LATCH.
  int x = kPic.x + 5;
  const int y = kPic.bottom() - 13;
  x += fonts_.draw(c, Face::Mono, theme::kTiny, x, y + 8, "HELD", theme::text3) + 4;
  for (size_t i = 0; i < chord.size() && i < 6; ++i) {
    const std::string n = noteName(chord[i]);
    const int w = fonts_.width(Face::MonoBold, theme::kTiny, n) + 6;
    c.strokeRound({x, y, w, 10}, 2, ac.line);
    fonts_.draw(c, Face::MonoBold, theme::kTiny, x + 3, y + 8, n, ac.pale);
    x += w + 3;
  }
  if (a.latch) {
    const int w = fonts_.width(Face::MonoBold, theme::kTiny, "LATCH") + 6;
    c.fillRound({x + 3, y, w, 10}, 2, ac.main);
    fonts_.draw(c, Face::MonoBold, theme::kTiny, x + 6, y + 8, "LATCH", theme::bg);
  }
  drawTable(c, kTableR, kArpRows, st_.arpRow, [&](int i) { return arpLabel(i); }, [&](int i) { return arpValue(i); }, ac,
            [&](int i) {  // v0.98.8.5: TEMPO while the MIDI clock leads (EXT)
              return i == kTempoRow && synth_ && synth_->engine().display().clockTempo() > 0.0;
            },
            nullptr, [&](int i) { return arpKnob(i); });
}

void PerfScreen::drawStep(Canvas& c) {
  // Perf_STEP: 16 columns: on (top), the chord note and octave as height
  // from the centre line (middle), velocity (bottom); the selected step in
  // amber, the step playing in white; its values in the panel on the right.
  const theme::Accent ac = theme::accentFor(theme::arp);
  c.fillRound(kPic, 4, ac.bg2);
  c.strokeRound(kPic, 4, ac.line);
  const og::StepPattern p = synth_ ? synth_->stepPattern() : og::StepPattern{};
  const og::ArpSettings a = synth_ ? synth_->arpSettings() : og::ArpSettings{};
  const int slot = synth_ ? synth_->patternSlot() : 0;
  char buf[48];
  std::snprintf(buf, sizeof buf, "STEP %d · %d · %s", slot + 1, p.length, arpRateName(a.rate));
  fonts_.draw(c, Face::Mono, theme::kTiny, kPic.x + 5, kPic.y + 8, buf, ac.main);
  const int playing = synth_ ? synth_->engine().display().stepPosition() : -1;
  if (playing >= 0) {
    std::snprintf(buf, sizeof buf, "PLAY %d/%d", playing + 1, p.length);
    fonts_.draw(c, Face::Mono, theme::kTiny, kPic.right() - 5 - fonts_.width(Face::Mono, theme::kTiny, buf), kPic.y + 8, buf, ac.pale);
  }
  const int x0 = kPic.x + 6, cw = (kPic.w - 12) / og::kStepCount;
  const int yOn = kPic.y + 14, yMid = kPic.y + 50, yVel = kPic.y + 96;
  c.hline(x0, x0 + cw * og::kStepCount - 2, yMid, ac.line);
  for (int i = 0; i < og::kStepCount; ++i) {
    const og::ArpStep& s = p.steps[static_cast<size_t>(i)];
    const int x = x0 + i * cw;
    const bool in = i < p.length;
    const float alpha = in ? 1.0f : 0.3f;
    const bool on = s.note > 0;
    // v0.99.28 (README_perf_fx.md): probability shown as bar opacity, TIE as horizontal link.
    const float probAlpha = alpha * (0.28f + 0.72f * static_cast<float>(std::clamp(s.prob, 0, 100)) / 100.0f);
    c.fillRound({x + 1, yOn, cw - 3, 5}, 1, on ? ac.main : ac.bg, on ? probAlpha : 1.0f);
    if (on && s.tie && i + 1 < og::kStepCount) {
      c.fillRect({x + cw - 2, yOn + 1, 4, 3}, ac.main, probAlpha);
    }
    if (on) {  // the chord note and octave as height
      const int lvl = (s.note - 1) + 4 * s.oct;  // -8 .. 15
      const int h = std::clamp(std::abs(lvl) * 2 + 1, 1, 26);
      const Rect b = lvl >= 0 ? Rect{x + cw / 2 - 2, yMid - h, 4, h} : Rect{x + cw / 2 - 2, yMid + 1, 4, h};
      c.fillRect(b, ac.main, probAlpha);
    }
    const int vh = std::max(1, s.vel * 14 / 127);
    c.fillRect({x + 2, yVel - vh, cw - 5, vh}, on ? ac.pale : ac.bg, on ? probAlpha * 0.8f : 1.0f);
    char n[4];
    std::snprintf(n, sizeof n, "%d", i + 1);
    fonts_.draw(c, Face::Mono, theme::kTiny, x + (cw - fonts_.width(Face::Mono, theme::kTiny, n)) / 2, kPic.bottom() - 4, n,
                i == st_.step ? ac.main : theme::text3);
    const Rect col{x, yOn - 3, cw - 1, yVel - yOn + 6};
    if (i == playing) c.strokeRound(col, 2, theme::highlight);
    if (i == st_.step) c.strokeRound({col.x + (i == playing ? 1 : 0), col.y + (i == playing ? 1 : 0), col.w - (i == playing ? 2 : 0), col.h - (i == playing ? 2 : 0)}, 2, ac.main);
  }
  // The selected step's values and the pattern's.
  const Rect pr{kTableR.x, kTableR.y, kTableR.w, kTableR.h};
  c.fillRound(pr, 4, ac.bg2);
  c.strokeRound(pr, 4, ac.main);
  std::snprintf(buf, sizeof buf, "STEP %d / 16", st_.step + 1);
  fonts_.draw(c, Face::Mono, theme::kTiny, pr.x + 4, pr.y + 8, buf, ac.main);
  drawTable(c, {pr.x + 2, pr.y + 11, pr.w - 2, pr.h - 13}, static_cast<int>(StepRow::kCount), st_.stepRow,
            [&](int i) { return stepLabel(i); }, [&](int i) { return stepValue(i); }, ac, nullptr, nullptr,
            [&](int i) { return stepKnob(i); });
}

void PerfScreen::drawGlitch(Canvas& c) {
  // Perf_GLITCH: the output scrolling (newest on the right, the white line
  // = now) with a box on every event; the Chaos pool of each channel with
  // the values moving now lit.
  const theme::Accent ac = theme::accentFor(theme::glitch);
  c.fillRound(kPic, 4, ac.bg2);
  c.strokeRound(kPic, 4, ac.line);
  const og::GlitchSettings g = synth_ ? synth_->glitchSettings() : og::GlitchSettings{};
  fonts_.draw(c, Face::Mono, theme::kTiny, kPic.x + 5, kPic.y + 8, std::string("GLITCH · ") + kBuffers[static_cast<int>(g.buffer)], ac.main);
  const std::string right = std::string(g.position == og::GlitchPosition::Post ? "POST FX" : "PRE FX") + " · " +
                            (play_ && play_->keyboard().glitchToggle ? "TOGGLE" : "HOLD");
  fonts_.draw(c, Face::Mono, theme::kTiny, kPic.right() - 5 - fonts_.width(Face::Mono, theme::kTiny, right), kPic.y + 8, right, theme::text);
  const Rect w{kPic.x + 5, kPic.y + 13, kPic.w - 12, 30};
  const int cy = w.y + w.h / 2;
  const int colW = 2;
  const int cols = std::min(kCols, w.w / colW);
  for (int k = 0; k < cols; ++k) {  // oldest on the left
    const int i = (head_ - cols + k + kCols * 2) % kCols;
    const int a = std::max(1, static_cast<int>(std::min(1.0f, wave_[static_cast<size_t>(i)] * 1.4f) * static_cast<float>(w.h / 2)));
    c.vline(w.x + k * colW, cy - a, cy + a, ac.main, 0.55f);
  }
  // The event boxes: runs of columns with the same kind; a line inside where
  // one event follows another (the repeats); the kind under the box when
  // there is room.
  int labelEnd = -1000;
  for (int k = 0; k < cols;) {
    const int i = (head_ - cols + k + kCols * 2) % kCols;
    const int kind = kind_[static_cast<size_t>(i)];
    if (kind == 0) {
      ++k;
      continue;
    }
    int e = k;
    while (e < cols && kind_[static_cast<size_t>((head_ - cols + e + kCols * 2) % kCols)] == kind) ++e;
    const Rect b{w.x + k * colW - 1, w.y - 1, std::max(4, (e - k) * colW + 1), w.h + 2};
    c.fillRound(b, 2, ac.main, 0.18f);
    c.strokeRound(b, 2, ac.main);
    for (int q = k + 1; q < e; ++q) {
      const int j = (head_ - cols + q + kCols * 2) % kCols, jp = (head_ - cols + q - 1 + kCols * 2) % kCols;
      if (event_[static_cast<size_t>(j)] != event_[static_cast<size_t>(jp)]) c.vline(w.x + q * colW - 1, w.y + 1, w.bottom() - 2, ac.main, 0.8f);
    }
    const char* name = kKinds[std::clamp(kind, 0, 5)];
    if (b.x >= labelEnd + 4 && b.x + fonts_.width(Face::Mono, theme::kTiny, name) <= kPic.right() - 4) {
      fonts_.draw(c, Face::Mono, theme::kTiny, b.x, b.bottom() + 8, name, theme::text2);
      labelEnd = b.x + fonts_.width(Face::Mono, theme::kTiny, name);
    }
    k = e;
  }
  c.vline(w.x + cols * colW, w.y - 2, w.bottom() + 1, theme::highlight);
  // Chaos: the pool of each enabled channel's mode (the tiers of the level),
  // the values moving now lit.
  fonts_.draw(c, Face::Mono, theme::kTiny, kPic.x + 5, kPic.y + 63, "CHAOS", theme::text3);
  fonts_.draw(c, Face::Text, theme::kTiny + 1, kPic.x + 5 + fonts_.width(Face::Mono, theme::kTiny, "CHAOS "), kPic.y + 63, tr("perf.chaos_moves"), theme::text3);
  if (synth_) {
    const og::Patch& p = synth_->patch();
    const og::PerfView& pv = lastView_;
    int line = 0;
    for (int ch = 0; ch < 3; ++ch) {
      const og::ChannelPatch& cp = p.channels[static_cast<size_t>(ch)];
      if (!cp.enabled) continue;
      const int y = kPic.y + 69 + line * 12;
      const Color col = ch == 0 ? theme::chA : ch == 1 ? theme::chB : theme::chC;
      c.fillRound({kPic.x + 6, y + 2, 5, 5}, 2, col);
      fonts_.draw(c, Face::MonoBold, theme::kTiny, kPic.x + 14, y + 8, std::string(1, static_cast<char>('A' + ch)), col);
      fonts_.draw(c, Face::Mono, theme::kTiny, kPic.x + 21, y + 8, modeShortName(cp.mode), theme::text);
      const og::ChaosPoolItem* items = nullptr;
      const int n = og::chaosPool(static_cast<int>(cp.mode), &items);
      const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
      int x = kPic.x + 50;
      for (int k = 0; k < n; ++k) {
        if (items[k].tier > std::max(1, static_cast<int>(g.chaos))) continue;
        const int idx = items[k].filterCutoff ? -1 : lay.find(items[k].key);
        std::string label = idx >= 0 ? og::paramLabel(lay.params[idx]) : std::string("CUTOFF");
        bool hot = false;
        for (int q = 0; q < pv.chaosCount; ++q)
          hot = hot || (pv.chaosChannel[static_cast<size_t>(q)] == ch &&
                        ((idx >= 0 && pv.chaosSlot[static_cast<size_t>(q)] < 0 && pv.chaosParam[static_cast<size_t>(q)] == idx) ||
                         (idx < 0 && pv.chaosSlot[static_cast<size_t>(q)] >= 0)));
        const int bw = fonts_.width(Face::Mono, theme::kTiny, label) + 6;
        if (x + bw > kPic.right() - 4) break;
        if (hot) c.fillRound({x, y, bw, 10}, 2, ac.main);
        else c.strokeRound({x, y, bw, 10}, 2, ac.line);
        fonts_.draw(c, Face::Mono, theme::kTiny, x + 3, y + 8, label, hot ? theme::bg : theme::text);
        x += bw + 3;
      }
      if (g.chaos == og::GlitchChaos::Off) fonts_.draw(c, Face::Mono, theme::kTiny, x, y + 8, "(CHAOS OFF)", theme::text3);
      ++line;
    }
  }
  drawTable(c, kTableR, kGlitchRows, st_.glitchRow, [&](int i) { return glitchLabel(i); }, [&](int i) { return glitchValue(i); }, ac,
            nullptr, nullptr, [&](int i) { return glitchKnob(i); });
}

void PerfScreen::drawKey(Canvas& c) {
  // KEY (v0.98.4): the device's two rows of note keys as the scale lock
  // plays them (Q above A, the device's grid), the scale's notes, the chord
  // of each degree (DIATONIC) or the shape (FIXED / MEMORY), the voicing.
  const theme::Accent ac = theme::accentFor(theme::arp);
  c.fillRound(kPic, 4, ac.bg2);
  c.strokeRound(kPic, 4, ac.line);
  const og::KeySettings k = synth_ ? synth_->keySettings() : og::KeySettings{};
  const og::Scale& sc = og::scaleAt(k.scale);
  static const char* const kNotes[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  auto pc = [](int n) { return ((n % 12) + 12) % 12; };
  char buf[64];
  std::snprintf(buf, sizeof buf, "KEY · %s %s · %s", kNotes[k.root], sc.abbr, og::scaleLockName(k.lock));
  fonts_.draw(c, Face::Mono, theme::kTiny, kPic.x + 5, kPic.y + 8, buf, k.lock == og::ScaleLock::Off ? theme::text3 : ac.main);
  if (k.chord == og::ChordMode::Diatonic)
    std::snprintf(buf, sizeof buf, "CHORD DIA %d", k.notes);
  else if (k.chord == og::ChordMode::Fixed)
    std::snprintf(buf, sizeof buf, "CHORD %s", og::chordTypeName(k.type));
  else
    std::snprintf(buf, sizeof buf, "CHORD %s", og::chordModeName(k.chord));
  fonts_.draw(c, Face::Mono, theme::kTiny, kPic.right() - 5 - fonts_.width(Face::Mono, theme::kTiny, buf), kPic.y + 8, buf,
              k.chord == og::ChordMode::Off ? theme::text3 : ac.pale);

  // The keys.
  static const Key kTopKeys[] = {Key::Q, Key::W, Key::E, Key::R, Key::T, Key::Y, Key::U, Key::I, Key::O, Key::P};
  static const Key kBottomKeys[] = {Key::A, Key::S, Key::D, Key::F, Key::G, Key::H, Key::J, Key::K, Key::L};
  static const int kPianoTop[] = {-1, 1, 3, -1, 6, 8, 10, -1, 13, 15};
  static const int kPianoBottom[] = {0, 2, 4, 5, 7, 9, 11, 12, 14};
  const int pitch = 19, kw = 17, kh = 17, x0 = kPic.x + 5, yTop = kPic.y + 13, yBot = yTop + 19;
  auto drawOne = [&](int x, int y, Key key, bool qRow, int index) {
    const Rect b{x, y, kw, kh};
    std::string letter = keyName(key);
    for (char& ch : letter) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    int semis = -1, played = -1;
    bool black = false;
    if (k.lock == og::ScaleLock::Map) {
      const int degree = og::scaleMapKeyDegree(k.scale, k.rows, qRow, index);
      semis = played = k.root + og::scaleDegreeOffset(k.scale, degree);
    } else {
      semis = qRow ? kPianoTop[index] : kPianoBottom[index];
      black = qRow;
      played = semis < 0 ? -1 : k.lock == og::ScaleLock::Snap ? og::scaleSnap(k.scale, k.root, semis) : semis;
    }
    const int lx = b.x + (kw - fonts_.width(Face::Mono, theme::kTiny, letter)) / 2;
    if (semis < 0) {  // not a note key on this layout
      for (int i = 0; i < kw; i += 3) {
        c.blend(b.x + i, b.y, theme::line2);
        c.blend(b.x + i, b.bottom() - 1, theme::line2);
      }
      for (int i = 0; i < kh; i += 3) {
        c.blend(b.x, b.y + i, theme::line2);
        c.blend(b.right() - 1, b.y + i, theme::line2);
      }
      fonts_.draw(c, Face::Mono, theme::kTiny, lx, b.y + 7, letter, theme::text3);
      return;
    }
    const bool root = pc(played) == k.root;
    const bool in = og::inScale(k.scale, k.root, semis);
    const bool moved = played != semis;  // SNAP moved it
    Color fill = 0, ink = theme::bg, inkLetter = theme::text3;
    bool filled = true;
    if (moved) {  // SNAP: plays the note shown (outlined: not its own note)
      filled = false;
      ink = root ? ac.main : ac.pale;
    } else if (root) {
      fill = ac.main;
      inkLetter = theme::bg;
    } else if (!in && k.lock == og::ScaleLock::Off) {  // plays, outside the scale
      filled = false;
      ink = theme::text3;
    } else if (black) {
      fill = theme::surface2;
      ink = theme::text;
    } else {
      fill = theme::text;
    }
    if (filled) {
      c.fillRound(b, 2, fill);
      if (black && !root) c.strokeRound(b, 2, ac.line);
    } else {
      c.strokeRound(b, 2, moved ? ac.line : theme::line2);
    }
    fonts_.draw(c, Face::Mono, theme::kTiny, lx, b.y + 7, letter, inkLetter);
    const char* nn = kNotes[pc(played)];
    fonts_.draw(c, Face::MonoBold, theme::kTiny, b.x + (kw - fonts_.width(Face::MonoBold, theme::kTiny, nn)) / 2, b.y + 15, nn, ink);
  };
  for (int i = 0; i < 10; ++i) drawOne(x0 + i * pitch, yTop, kTopKeys[i], true, i);
  for (int i = 0; i < 9; ++i) drawOne(x0 + i * pitch, yBot, kBottomKeys[i], false, i);

  // The scale's notes, then the chords.
  int y = yBot + kh + 9;
  std::string notes = std::string(kNotes[k.root]) + " " + sc.name + ":";
  for (int i = 0; i < sc.count; ++i) notes += std::string(" ") + kNotes[pc(k.root + sc.steps[i])];
  fonts_.draw(c, Face::Mono, theme::kTiny, kPic.x + 5, y, fitText(fonts_, Face::Mono, theme::kTiny, notes, kPic.w - 10), theme::text2);
  y += 4;
  const int bx = kPic.x + 5, bw = kPic.w - 10;
  if (k.chord == og::ChordMode::Diatonic) {
    // One box per degree: the degree and the chord's name; the I chord lit.
    const int n = std::min(sc.count, 8);
    const int w = (bw - (n - 1) * 2) / n;
    for (int d = 0; d < n; ++d) {
      const Rect b{bx + d * (w + 2), y, w, 20};
      int cn[og::kChordMaxNotes];
      const int rootNote = 60 + k.root + og::scaleDegreeOffset(k.scale, d);
      const int cnt = og::chordNotes(k, rootNote, cn);
      char name[24];
      og::chordName(rootNote, cn, cnt, name, sizeof name);
      if (d == 0) {
        c.fillRound(b, 2, ac.bg);
        c.strokeRound(b, 2, ac.main);
      } else {
        c.strokeRound(b, 2, ac.line);
      }
      std::snprintf(buf, sizeof buf, "%d", d + 1);
      fonts_.draw(c, Face::Mono, theme::kTiny, b.x + 3, b.y + 7, buf, theme::text3);
      const std::string nm = fitText(fonts_, Face::MonoBold, theme::kTiny, name, w - 4);
      fonts_.draw(c, Face::MonoBold, theme::kTiny, b.x + (w - fonts_.width(Face::MonoBold, theme::kTiny, nm)) / 2, b.y + 16, nm,
                  d == 0 ? ac.main : ac.pale);
    }
  } else if (k.chord == og::ChordMode::Fixed || k.chord == og::ChordMode::Memory) {
    const int rootNote = 60 + k.root;
    int cn[og::kChordMaxNotes];
    const int cnt = og::chordNotes(k, rootNote, cn);
    if (learning_ || (k.chord == og::ChordMode::Memory && k.memoryCount < 2)) {
      fonts_.draw(c, Face::Text, theme::kSmall, bx + 3, y + 13, tr(learning_ ? "perf.key_learn_wait" : "perf.key_learn_hint"),
                  learning_ ? ac.main : theme::text3);
    } else {
      char name[24];
      og::chordName(rootNote, cn, cnt, name, sizeof name);
      int x = bx;
      const Rect nb{x, y, fonts_.width(Face::MonoBold, theme::kSmall, name) + 10, 20};
      c.fillRound(nb, 2, ac.bg);
      c.strokeRound(nb, 2, ac.main);
      fonts_.draw(c, Face::MonoBold, theme::kSmall, nb.x + 5, nb.y + 13, name, ac.main);
      x = nb.right() + 6;
      fonts_.draw(c, Face::Mono, theme::kTiny, x, y + 7, k.chord == og::ChordMode::Fixed ? "FIXED" : "MEMORY", theme::text3);
      std::string list;
      for (int i = 0; i < cnt; ++i) list += std::string(i ? " " : "") + kNotes[pc(cn[i])];
      fonts_.draw(c, Face::MonoBold, theme::kTiny, x, y + 16, list, ac.pale);
    }
  } else {
    fonts_.draw(c, Face::Text, theme::kSmall, bx + 3, y + 13, "CHORD OFF", theme::text3);
  }
  // The voicing of the I chord as it sounds, and the strum.
  if (k.chord != og::ChordMode::Off) {
    int cn[og::kChordMaxNotes];
    const int cnt = og::chordNotes(k, 60 + k.root, cn);
    og::applyVoicing(k.voicing, cn, cnt);
    std::string line = og::voicingName(k.voicing);
    line += " ";
    for (int i = 0; i < cnt; ++i) line += (i ? " " : "") + noteName(cn[i]);
    line += k.voiceLeading ? " · V.LEAD" : "";
    if (k.strumMs > 0) {
      std::snprintf(buf, sizeof buf, " · STRUM %d %s", k.strumMs, k.strumDir == og::StrumDir::Up ? "UP" : "DN");
      line += buf;
    }
    fonts_.draw(c, Face::Mono, theme::kTiny, kPic.x + 5, kPic.bottom() - 4,
                fitText(fonts_, Face::Mono, theme::kTiny, line, kPic.w - 10), theme::text3);
  }
  drawTable(c, kTableR, kKeyRows, st_.keyRow, [&](int i) { return keyLabel(i); }, [&](int i) { return keyValue(i); }, ac,
            [&](int i) { return keyRowDim(i); }, nullptr, [&](int i) { return keyKnob(i); });
}

void PerfScreen::drawTape(Canvas& c) {
  // TAPE (v0.98.5): the speed over time — the stop (STOP TIME, the curve of
  // MODE / CURVE), the stopped stretch (as long as fn+T is held, or until the
  // second press), the start (START TIME) — with the speed now on it while
  // the Tape Stop works; under it the speed as a meter.
  const theme::Accent ac = theme::accentFor(theme::arp);
  c.fillRound(kPic, 4, ac.bg2);
  c.strokeRound(kPic, 4, ac.line);
  const og::TapeStopSettings t = synth_ ? synth_->tapeStopSettings() : og::TapeStopSettings{};
  const Synth::TapeView v = synth_ ? synth_->tapeView() : Synth::TapeView{};
  const bool toggle = play_ && play_->keyboard().tapeToggle;
  fonts_.draw(c, Face::Mono, theme::kTiny, kPic.x + 5, kPic.y + 8, std::string("TAPE · ") + og::tapeStopModeName(t.mode), ac.main);
  const std::string right = std::string("fn+T · ") + (toggle ? "TOGGLE" : "HOLD");
  fonts_.draw(c, Face::Mono, theme::kTiny, kPic.right() - 5 - fonts_.width(Face::Mono, theme::kTiny, right), kPic.y + 8, right, theme::text);

  // The graph: speed 1 at the top, 0 on the base line (SPINBACK: down to -3).
  const bool back = t.mode == og::TapeStopMode::Spinback;
  const float lo = back ? og::kTapeSpinbackSpeed : 0.0f;
  const Rect g{kPic.x + 22, kPic.y + 16, kPic.w - 30, back ? 50 : 40};
  auto yOf = [&](float s) { return static_cast<float>(g.y) + (1.0f - s) / (1.0f - lo) * static_cast<float>(g.h - 1); };
  const int y1 = static_cast<int>(yOf(1.0f)), y0 = static_cast<int>(yOf(0.0f));
  fonts_.draw(c, Face::Mono, theme::kTiny, kPic.x + 5, y1 + 3, "1×", theme::text3);
  fonts_.draw(c, Face::Mono, theme::kTiny, kPic.x + 9, y0 + 3, "0", theme::text3);
  if (back) fonts_.draw(c, Face::Mono, theme::kTiny, kPic.x + 3, g.bottom() + 2, "−3×", theme::text3);
  for (int x = g.x; x < g.right(); x += 3) c.blend(x, y1, theme::line2);
  c.hline(g.x, g.right() - 1, y0, theme::line2);

  const int stopMs = og::tapeStopDurationMs(t);
  constexpr int kHoldW = 30;
  const int avail = g.w - kHoldW;
  const int total = std::max(1, stopMs + t.startMs);
  const int ws = std::max(8, avail * stopMs / total);
  const int wst = t.startMs == 0 ? 0 : std::max(8, avail - ws);
  const int xs = g.x, xh = xs + ws, xr = xh + kHoldW, xe = xr + wst;
  auto curve = [&](int x0, int w, bool stop) {
    float px = static_cast<float>(x0), py = yOf(stop ? 1.0f : 0.0f);
    for (int i = 1; i <= w; ++i) {
      const float u = static_cast<float>(i) / static_cast<float>(w);
      const float s = stop ? og::tapeStopSpeed(t, u) : og::tapeStartSpeed(t, u);
      const float x = static_cast<float>(x0 + i), y = yOf(s);
      c.vline(x0 + i, std::min(static_cast<int>(y), y0), std::max(static_cast<int>(y), y0), ac.main, 0.16f);
      c.line(px, py, x, y, ac.main, 1.0f, 1.5f);
      px = x;
      py = y;
    }
  };
  // Playing before, the stop, the stopped stretch (dotted), the start, playing after.
  curve(xs, ws, true);
  for (int x = xh; x < xr; x += 2) c.blend(x, y0, ac.main);
  if (wst > 0) curve(xr, wst, false);
  else c.vline(xr, y1, y0, ac.main);
  if (xe < g.right()) c.hline(xe, g.right() - 1, y1, ac.main);
  // The times under the stretches.
  auto under = [&](int x0, int w, const std::string& s, Color col) {
    const int tw = fonts_.width(Face::Mono, theme::kTiny, s);
    fonts_.draw(c, Face::Mono, theme::kTiny, std::max(kPic.x + 4, x0 + (w - tw) / 2), g.bottom() + 9, s, col);
  };
  under(xs, ws, tapeMs(stopMs), st_.focus == Focus::Rows && st_.tapeRow == 1 ? ac.main : theme::text2);
  under(xh, kHoldW, toggle ? "×2" : "HELD", theme::text3);
  under(xr, std::max(wst, 16), t.startMs == 0 ? std::string("0") : tapeMs(t.startMs),
        st_.focus == Focus::Rows && st_.tapeRow == 2 ? ac.main : theme::text2);
  // Where the speed is now.
  if (v.phase != Synth::TapeView::Idle && v.phase != Synth::TapeView::Tilt) {
    float x = static_cast<float>(xh + kHoldW / 2);
    if (v.phase == Synth::TapeView::Stopping) x = static_cast<float>(xs) + v.progress * static_cast<float>(ws);
    if (v.phase == Synth::TapeView::Starting) x = static_cast<float>(xr) + v.progress * static_cast<float>(wst);
    const Rect pt{static_cast<int>(x) - 1, static_cast<int>(yOf(v.speed)) - 1, 3, 3};
    c.glow(pt, 1, theme::highlight, 2, 0.5f);
    c.fillRect(pt, theme::highlight);
  }

  // The speed meter: 0 .. 1 (SPINBACK: the backwards speed in its own colour).
  const int my = kPic.bottom() - 17;
  fonts_.draw(c, Face::Mono, theme::kTiny, kPic.x + 5, my + 7, "SPEED", theme::text3);
  const Rect bar{kPic.x + 34, my, kPic.w - 34 - 46, 8};
  c.strokeRound(bar, 2, theme::line2);
  const float sp = v.phase == Synth::TapeView::Idle ? 1.0f : v.speed;
  const int fill = static_cast<int>(std::min(1.0f, std::fabs(sp)) * static_cast<float>(bar.w - 4) + 0.5f);
  if (fill > 0) c.fillRect({bar.x + 2, bar.y + 2, fill, bar.h - 4}, sp < 0.0f ? theme::glitch : ac.main, v.phase == Synth::TapeView::Idle ? 0.35f : 1.0f);
  char buf[24];
  std::snprintf(buf, sizeof buf, "%.2f×", sp);
  const char* state = v.phase == Synth::TapeView::Idle      ? "PLAY"
                      : v.phase == Synth::TapeView::Tilt    ? "TILT"
                      : v.phase == Synth::TapeView::Stopped ? "STOPPED"
                      : v.phase == Synth::TapeView::Starting ? "START"
                                                             : "STOP";
  fonts_.draw(c, Face::MonoBold, theme::kTiny, kPic.right() - 5 - fonts_.width(Face::MonoBold, theme::kTiny, buf), my + 7, buf,
              v.phase == Synth::TapeView::Idle ? theme::text3 : theme::text);
  // v0.98.7: TILT slows the tape as the device is tilted (the speed above).
  static const char* const kTilt[] = {"", "TILT X", "TILT Y", "TILT -X", "TILT -Y"};
  const int tilt = synth_ ? std::clamp(synth_->device().tapeTilt, 0, 4) : 0;
  int sx = kPic.x + 5;
  sx += fonts_.draw(c, Face::Mono, theme::kTiny, sx, kPic.bottom() - 3, state, theme::text3);
  if (tilt > 0) sx += fonts_.draw(c, Face::MonoBold, theme::kTiny, sx, kPic.bottom() - 3, std::string(" · ") + kTilt[tilt], ac.main);
  fonts_.draw(c, Face::Mono, theme::kTiny, sx, kPic.bottom() - 3,
              fitText(fonts_, Face::Mono, theme::kTiny, " · MASTER OUT, AFTER REVERB", kPic.right() - 4 - sx), theme::text3);
  drawTable(c, kTableR, kTapeRows, st_.tapeRow, [&](int i) { return tapeLabel(i); }, [&](int i) { return tapeValue(i); }, ac,
            nullptr, nullptr, [&](int i) { return tapeKnob(i); });
}

void PerfScreen::drawLoop(Canvas& c) {
  const theme::Accent ac = theme::accentFor(theme::arp);
  c.fillRound(kPic, 4, ac.bg2);
  c.strokeRound(kPic, 4, ac.line);

  const og::LooperSettings s = synth_ ? synth_->looperSettings() : og::LooperSettings{};
  const og::LooperView lv = synth_ ? synth_->looperView() : og::LooperView{};
  const Color scol = lv.muted                                ? theme::text3
                     : lv.state == og::LooperState::Rec       ? theme::accent
                     : lv.state == og::LooperState::Play      ? theme::chB
                     : lv.state == og::LooperState::Waiting || lv.state == og::LooperState::CountIn ||
                               lv.state == og::LooperState::Overdub
                         ? theme::arp
                         : theme::text3;

  int lx = kPic.x + 5;
  lx += fonts_.draw(c, Face::Mono, theme::kTiny, lx, kPic.y + 8, "LOOP · ", ac.main);
  char sbuf[24];
  const char* sname = "EMPTY";
  if (lv.state == og::LooperState::CountIn) {
    std::snprintf(sbuf, sizeof sbuf, "● COUNT %d", std::max(1, lv.countIn));
    sname = sbuf;
  } else if (lv.state == og::LooperState::Waiting) {
    const auto wf = static_cast<og::Looper::WaitFor>(lv.waitFor);  // v0.98.9.3 (P3)
    sname = wf == og::Looper::WaitFor::Beat   ? "● NEXT BEAT"
            : wf == og::Looper::WaitFor::Note ? "● WAIT"
                                              : "● NEXT BAR";
  } else if (lv.state == og::LooperState::Rec) {
    sname = lv.recIntoOverdub ? "● REC→DUB" : "● REC";
  } else if (lv.state == og::LooperState::Play) {
    sname = lv.muted ? "▶ MUTE" : "▶ PLAY";
  } else if (lv.state == og::LooperState::Overdub) {
    sname = "●+ OVERDUB";
  } else if (lv.state == og::LooperState::Stop) {
    sname = "■ STOP";
  }
  fonts_.draw(c, Face::MonoBold, theme::kTiny, lx, kPic.y + 8, sname, lv.state == og::LooperState::Empty ? theme::text3 : scol);

  const double nowBpm = loopEffectiveBpm();
  const bool freeUnq = lv.bars == 0 && s.quantize == og::LooperQuantize::Off;
  const bool preRec =
      lv.state == og::LooperState::Empty || lv.state == og::LooperState::Waiting || lv.state == og::LooperState::CountIn;
  const bool tempoDiff = !preRec && !freeUnq && std::fabs(nowBpm - lv.recTempo) >= 0.5;
  const bool overLimit = loopExceedsLimit();
  char rbuf[48];
  Color rcol = theme::text2;
  if (tempoDiff) {
    std::snprintf(rbuf, sizeof rbuf, "REC ♩%.0f ≠ %.0f", lv.recTempo, nowBpm);
    rcol = theme::arp;
  } else if (preRec) {
    const int b = og::looperBarsOf(s.length);
    if (b > 0) {
      const double sec = static_cast<double>(b) * 4.0 * 60.0 / std::max(20.0, nowBpm);
      if (overLimit) {
        std::snprintf(rbuf, sizeof rbuf, "%s · %.1fs (>30s)", og::looperLengthName(s.length), sec);
        rcol = theme::accentLight;
      } else {
        std::snprintf(rbuf, sizeof rbuf, "%s · %.1fs", og::looperLengthName(s.length), sec);
      }
    } else {
      std::snprintf(rbuf, sizeof rbuf, "FREE · MAX 30s");
    }
  } else if (lv.bars > 0) {
    std::snprintf(rbuf, sizeof rbuf, "BAR %d/%d · %.1fs", lv.currentBar, lv.bars, lv.loopSeconds);
  } else {
    std::snprintf(rbuf, sizeof rbuf, "FREE · %.1fs", lv.loopSeconds);
  }
  fonts_.draw(c, Face::MonoBold, theme::kTiny, kPic.right() - 5 - fonts_.width(Face::MonoBold, theme::kTiny, rbuf), kPic.y + 8, rbuf, rcol);

  // Waveform / timeline box.
  const Rect wb{kPic.x + 5, kPic.y + 13, kPic.w - 10, 50};
  c.fillRound(wb, 2, theme::bg, 0.65f);
  c.strokeRound(wb, 2, lv.state == og::LooperState::CountIn ? ac.line : theme::line2);
  const int cy = wb.y + wb.h / 2;

  if (lv.state == og::LooperState::CountIn) {
    const int activeIdx = std::clamp(4 - std::max(1, lv.countIn), 0, 3);
    constexpr int kCellW = 36, kGap = 6, kCellH = 22;
    const int totalW = 4 * kCellW + 3 * kGap;
    const int x0 = wb.x + (wb.w - totalW) / 2;
    const int y0 = wb.y + 5;
    for (int b = 0; b < 4; ++b) {
      const Rect box{x0 + b * (kCellW + kGap), y0, kCellW, kCellH};
      char nb[8];
      std::snprintf(nb, sizeof nb, "%d", 4 - b);
      if (b == activeIdx) {
        c.glow(box, 3, theme::arp, 2, 0.45f);
        c.fillRound(box, 3, ac.bg);
        c.strokeRound(box, 3, theme::arp);
      } else if (b < activeIdx) {
        c.fillRound(box, 3, theme::surface);
        c.strokeRound(box, 3, ac.line);
      } else {
        c.strokeRound(box, 3, theme::line2);
      }
      const int tw = fonts_.width(Face::DisplayBold, theme::kTitle, nb);
      fonts_.draw(c, Face::DisplayBold, theme::kTitle, box.x + (box.w - tw) / 2, box.y + 16, nb,
                  b == activeIdx ? theme::highlight : b < activeIdx ? ac.main : theme::text3);

      const Rect pb{box.x, y0 + kCellH + 4, kCellW, 4};
      c.fillRect(pb, theme::line2);
      const float u = std::clamp(lv.progress * 4.0f - static_cast<float>(b), 0.0f, 1.0f);
      if (u > 0.0f) {
        const int fw = std::max(1, static_cast<int>(std::lround(u * static_cast<float>(kCellW))));
        c.fillRect({pb.x, pb.y, fw, pb.h}, theme::arp, 0.92f);
        if (u < 1.0f) c.fillRect({pb.x + std::max(0, fw - 1), pb.y, 1, pb.h}, theme::highlight);
      }
    }
    const char* cancelHint = "fn+Q / fn+E   CANCEL";
    const int hw = fonts_.width(Face::Mono, theme::kTiny, cancelHint);
    fonts_.draw(c, Face::Mono, theme::kTiny, wb.x + (wb.w - hw) / 2, wb.bottom() - 4, cancelHint, theme::text3);
  } else {
    c.hline(wb.x + 1, wb.right() - 2, cy, theme::line);
    const int gridBars = (lv.state == og::LooperState::Empty || lv.state == og::LooperState::Waiting) ? og::looperBarsOf(s.length) : lv.bars;
    if (gridBars > 0) {
      for (int b = 0; b < gridBars; ++b) {
        const int bx = wb.x + b * wb.w / gridBars;
        if (b > 0) c.vline(bx, wb.y + 1, wb.bottom() - 2, theme::line2);
        for (int bt = 1; bt < 4; ++bt) {
          const int tx = bx + bt * (wb.w / gridBars) / 4;
          c.vline(tx, wb.bottom() - 4, wb.bottom() - 2, theme::line);
        }
        char nb[16];
        std::snprintf(nb, sizeof nb, "%d", b + 1);
        const bool cur = lv.state != og::LooperState::Empty && lv.state != og::LooperState::Waiting && b + 1 == lv.currentBar;
        fonts_.draw(c, Face::Mono, theme::kTiny, bx + 2, wb.bottom() + 8, nb, cur ? scol : theme::text3);
      }
    }

    if (lv.state == og::LooperState::Empty || lv.state == og::LooperState::Waiting) {
      fonts_.draw(c, Face::Mono, theme::kTiny, wb.x + 8, wb.y + 18, "fn+Q   REC → PLAY → OVERDUB", theme::text2);
      fonts_.draw(c, Face::Text, theme::kTiny, wb.x + 8, wb.y + 38, "fn+W   UNDO / CLEAR    fn+E   STOP", theme::text3);
    } else if (synth_) {
      std::array<uint8_t, og::kLooperWaveCols> wv{};
      synth_->looperWave(wv);
      const int playX = wb.x + 1 + static_cast<int>(std::lround(lv.progress * static_cast<float>(wb.w - 3)));
      const int odX0 = wb.x + 1 + static_cast<int>(std::lround(lv.odStart * static_cast<float>(wb.w - 3)));
      const int odX1 = wb.x + 1 + static_cast<int>(std::lround(lv.odEnd * static_cast<float>(wb.w - 3)));
      if (lv.state == og::LooperState::Overdub) {
        if (odX1 >= odX0 && odX1 > odX0) {
          c.fillRect({odX0, wb.y + 1, odX1 - odX0, wb.h - 2}, theme::arp, 0.14f);
        } else if (odX1 < odX0) {
          c.fillRect({odX0, wb.y + 1, wb.right() - 1 - odX0, wb.h - 2}, theme::arp, 0.14f);
          if (odX1 > wb.x + 1) c.fillRect({wb.x + 1, wb.y + 1, odX1 - (wb.x + 1), wb.h - 2}, theme::arp, 0.14f);
        }
      }
      const Color waveBase = lv.state == og::LooperState::Rec ? theme::accent : theme::chB;
      for (int i = 1; i < wb.w - 1; ++i) {
        const int col = std::clamp((i - 1) * og::kLooperWaveCols / std::max(1, wb.w - 2), 0, og::kLooperWaveCols - 1);
        const float pk = static_cast<float>(wv[static_cast<size_t>(col)]) / 255.0f;
        if (pk <= 0.004f) continue;
        const int hh = std::clamp(static_cast<int>(std::lround(pk * static_cast<float>(wb.h / 2 - 3))), 1, wb.h / 2 - 2);
        const int x = wb.x + i;
        bool inOd = false;
        if (lv.state == og::LooperState::Overdub) {
          inOd = odX1 >= odX0 ? (x >= odX0 && x <= odX1) : (x >= odX0 || x <= odX1);
        }
        c.vline(x, cy - hh, cy + hh, inOd ? theme::arp : waveBase, lv.muted ? 0.35f : (inOd ? 0.92f : 0.78f));
      }
      const Rect ph{playX, wb.y + 1, 1, wb.h - 2};
      c.glow(ph, 1, theme::highlight, 2, 0.55f);
      c.vline(playX, wb.y + 1, wb.bottom() - 2, theme::highlight);
    }
  }

  // Meters & beat dots.
  const int my = kPic.bottom() - 24;
  const bool usesMic = s.source != og::LooperSource::Synth;
  fonts_.draw(c, Face::Mono, theme::kTiny, kPic.x + 5, my + 7, usesMic ? "IN/LP" : "LOOP", theme::text3);
  const Rect mbar{kPic.x + 33, my + 1, 86, 5};
  c.strokeRound(mbar, 1, theme::line2);
  const int outFill = std::clamp(static_cast<int>(std::lround(std::min(1.0f, loopOutMeter_) * static_cast<float>(mbar.w - 2))), 0, mbar.w - 2);
  if (outFill > 0) c.fillRect({mbar.x + 1, mbar.y + 1, outFill, 3}, scol, 0.85f);
  if (usesMic) {
    const Rect micBar{kPic.x + 33, my + 7, 86, 3};
    c.fillRect(micBar, theme::line);
    const int inFill = std::clamp(static_cast<int>(std::lround(std::min(1.0f, loopInMeter_) * static_cast<float>(micBar.w))), 0, micBar.w);
    if (inFill > 0) c.fillRect({micBar.x, micBar.y, inFill, 3}, theme::accentLight, 0.85f);
  }
  const int dx = kPic.right() - 5 - 38;
  const bool transportBeats =
      lv.state == og::LooperState::CountIn || lv.state == og::LooperState::Rec || lv.state == og::LooperState::Play ||
      lv.state == og::LooperState::Overdub;
  const int shownBeat = transportBeats ? lv.currentBeat : lv.clickBeat;
  const Color dotCol = transportBeats ? scol : ac.main;
  for (int bt = 0; bt < 4; ++bt) {
    const Rect dot{dx + bt * 8, my + 2, 5, 5};
    const bool onBeat = shownBeat > 0 && (bt + 1 == shownBeat);
    if (onBeat) {
      const Color dc = (!transportBeats && bt == 0) ? theme::accentLight : dotCol;
      c.glow(dot, 2, dc, 1, 0.5f);
      c.fillRound(dot, 2, dc);
    } else {
      c.fillRound(dot, 2, theme::line2);
    }
  }

  // Bottom status line.
  std::string bot;
  Color bcol = theme::text3;
  if (lv.state == og::LooperState::CountIn) {
    bot = tr("loop.countin_status");
    bcol = theme::arp;
  } else if (lv.state == og::LooperState::Waiting) {
    bot = tr(synth_ && (synth_->arp() || synth_->engine().display().clockTempo() > 0.0) ? "loop.waiting_bar" : "loop.waiting_note");
    bcol = theme::arp;
  } else if (lv.state == og::LooperState::Empty) {
    if (usesMic && !headphones_) {
      bot = tr("loop.earphones");
      bcol = theme::arp;
    } else {
      bot = tr(s.length == og::LooperLength::Free ? "loop.free_hint" : "loop.empty_hint");
    }
  } else if (tempoDiff) {
    char sb[16], tb[16];
    std::snprintf(sb, sizeof sb, "%.2f", lv.loopSeconds);
    std::snprintf(tb, sizeof tb, "%.0f", lv.recTempo);
    bot = trf("loop.tempo_kept", {sb, tb});
    if (lv.undoAvailable) bot += " · " + tr("loop.undo_ready");
  } else {
    bot = trf("loop.layers", {std::to_string(std::max(1, lv.layers))});
    if (lv.state == og::LooperState::Overdub) bot += " · " + tr("loop.save_when");  // v0.98.9.1: why SAVE is dim
    if (lv.undoAvailable) bot += " · " + tr("loop.undo_ready");
    else if (lv.redoAvailable) bot += " · " + tr("loop.redo_ready");
    if (usesMic && !headphones_) {
      bot += " · " + tr("loop.earphones");
      bcol = theme::arp;
    }
  }
  fonts_.draw(c, Face::Text, theme::kTiny, kPic.x + 5, kPic.bottom() - 3, fitText(fonts_, Face::Text, theme::kTiny, bot, kPic.w - 10), bcol);

  drawTable(c, kTableR, kLoopRows, st_.loopRow, [&](int i) { return loopLabel(i); }, [&](int i) { return loopValue(i); }, ac,
            [&](int i) { return loopRowDim(i); }, [&](int i) { return loopId(i) == 1 && overLimit; },
            [&](int i) { return loopKnob(i); });
}

void PerfScreen::draw(Canvas& c, double ms) {
  switch (st_.page) {
    case 0: drawArp(c); break;
    case 1: drawStep(c); break;
    case 2: drawGlitch(c); break;
    case 3: drawKey(c); break;
    case 4: drawTape(c); break;
    default: drawLoop(c); break;
  }
  drawPageChips(c, kChips);
  const bool bigKnobOn = !synth_ || synth_->device().bigKnob;
  if (bigKnobOn && !loopText_.active() && !knobSuppressed_ && message_.empty() && knobOverlay_.visible(ms)) {
    drawKnobOverlay(c, fonts_, kPic, knobOverlay_, ms);
  }
  if (loopText_.active()) {
    c.fillRect(kBody, theme::bg, 0.45f);
    const theme::Accent ac = accent();
    const Rect b{44, 54, 232, 34};
    c.glow(b, 4, ac.main, 3, 0.4f);
    c.fillRound(b, 4, theme::surface);
    c.strokeRound(b, 4, ac.main);
    fonts_.draw(c, Face::Text, theme::kTiny, b.x + 7, b.y + 11,
                fitText(fonts_, Face::Text, theme::kTiny, tr("loop.save_prompt"), b.w - 14), theme::text2);
    fonts_.draw(c, Face::MonoBold, theme::kBody, b.x + 7, b.y + 26, loopText_.withCaret() + ".wav", theme::text);
  }
  if (!message_.empty()) {
    const theme::Accent ac = accent();
    drawToast(c, fonts_, message_, ac.main, kBody, kSoftTop - 5);
  }
}

}  // namespace og::ui

namespace og::ui {

og::ModDest PerfScreen::selectedDest() const {
  // GLITCH page: PROB (v0.98.7).
  if (st_.page == 2 && st_.focus == Focus::Rows && st_.glitchRow == 6) return og::ModDest::GlitchProb;
  return og::ModDest::None;
}

}  // namespace og::ui
