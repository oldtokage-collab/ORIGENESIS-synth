#include "settings.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <nlohmann/json.hpp>

#include "core/scales.h"
#include "file_util.h"
#include "perform/perform_text.h"

namespace og {
namespace {

using json = nlohmann::json;
const char* const kPortaNames[kPortaModeCount] = {"off", "always", "legato"};

// Value of a JSON field as text for parsePerformValue().
bool jsonText(const json& v, std::string& out) {
  if (v.is_string()) {
    out = v.get<std::string>();
  } else if (v.is_boolean()) {
    out = v.get<bool>() ? "on" : "off";
  } else if (v.is_number()) {
    const double d = v.get<double>();
    out = std::to_string(d);
    // strtod-friendly: drop trailing zeros
    while (!out.empty() && out.back() == '0') out.pop_back();
    if (!out.empty() && out.back() == '.') out.pop_back();
  } else {
    return false;
  }
  return true;
}

void readPattern(const json& o, StepPattern& p, std::vector<std::string>& warnings) {
  ArpSettings dummy;
  for (const char* k : {"length", "wrap"}) {
    auto it = o.find(k);
    if (it == o.end()) continue;
    const PerformKey* pk = findArpKey(k);
    std::string t;
    float v = 0.0f;
    if (pk && jsonText(*it, t) && parsePerformValue(*pk, t, v)) {
      applyArpParam(dummy, p, static_cast<ArpParamId>(pk->id), v);
    } else {
      warnings.push_back(std::string("pattern.") + k + ": invalid value, ignored");
    }
  }
  auto st = o.find("steps");
  if (st != o.end() && st->is_array()) {
    for (size_t i = 0; i < st->size() && i < static_cast<size_t>(kStepCount); ++i) {
      const json& sj = (*st)[i];
      if (!sj.is_object()) continue;
      const char* names[4] = {"note", "oct", "vel", "gate"};
      for (int f = 0; f < 4; ++f) {
        auto it = sj.find(names[f]);
        if (it != sj.end() && it->is_number()) {
          applyArpStep(p, static_cast<int>(i), static_cast<ArpStepField>(f), it->get<float>());
        }
      }
      // v0.99.28: optional tie (bool/number) and prob (0..100); defaults kept when absent.
      auto tieIt = sj.find("tie");
      if (tieIt != sj.end()) {
        if (tieIt->is_boolean()) applyArpStep(p, static_cast<int>(i), ArpStepField::Tie, tieIt->get<bool>() ? 1.0f : 0.0f);
        else if (tieIt->is_number()) applyArpStep(p, static_cast<int>(i), ArpStepField::Tie, tieIt->get<float>());
      }
      auto probIt = sj.find("prob");
      if (probIt != sj.end() && probIt->is_number()) {
        applyArpStep(p, static_cast<int>(i), ArpStepField::Prob, probIt->get<float>());
      }
    }
  }
}

json writePattern(const StepPattern& p) {
  const PerformKey* wrap = findArpKey("wrap");
  json o;
  o["length"] = p.length;
  o["wrap"] = arpValueText(ArpSettings{}, p, *wrap);
  json steps = json::array();
  for (const ArpStep& s : p.steps) {
    json sj = {{"note", s.note}, {"oct", s.oct}, {"vel", s.vel}, {"gate", s.gate}};
    if (s.tie) sj["tie"] = true;
    if (s.prob != 100) sj["prob"] = s.prob;
    steps.push_back(std::move(sj));
  }
  o["steps"] = steps;
  return o;
}

}  // namespace

const char* portaModeName(PortaMode m) {
  const int i = static_cast<int>(m);
  return isValidPortaMode(i) ? kPortaNames[i] : "?";
}

bool portaModeFromName(const char* name, PortaMode& out) {
  for (int i = 0; i < kPortaModeCount; ++i) {
    if (std::strcmp(kPortaNames[i], name) == 0) {
      out = static_cast<PortaMode>(i);
      return true;
    }
  }
  return false;
}

namespace {

const char* const kLearnSwitchNames[kLearnSwitchCount] = {
    "none",    "lyrics_reset", "freeze_a", "freeze_b", "freeze_c",   "arp",        "latch",
    "hold",    "glitch",       "porta",    "mute_a",   "mute_b",     "mute_c",     "patch_next",
    "patch_prev", "panic",     "load_patch", "tape_stop", "loop_rec", "loop_stop", "loop_undo",
    "loop_clear", "loop_mute", "loop_click"};

// v0.97.1: "keyboard", "midi", "pad", "audio" (SET).
void readDevice(const json& j, DeviceSettings& d, SettingsIoResult& r) {
  auto get = [](const json& o, const char* k, auto& v) {
    auto it = o.find(k);
    if (it == o.end()) return;
    using T = std::decay_t<decltype(v)>;
    if constexpr (std::is_same_v<T, bool>) {
      if (it->is_boolean()) v = it->get<bool>();
    } else if constexpr (std::is_same_v<T, std::string>) {
      if (it->is_string()) v = it->get<std::string>();
    } else {
      if (it->is_number()) v = static_cast<T>(it->get<double>());
    }
  };
  auto kb = j.find("keyboard");
  if (kb != j.end() && kb->is_object()) {
    auto gk = kb->find("glitch_key");
    if (gk != kb->end() && gk->is_string()) d.glitchToggle = gk->get<std::string>() == "toggle";
    auto tk = kb->find("tape_key");  // v0.98.5
    if (tk != kb->end() && tk->is_string()) d.tapeToggle = tk->get<std::string>() == "toggle";
    auto pm = kb->find("porta_on");
    if (pm != kb->end() && pm->is_string()) d.portaLegato = pm->get<std::string>() == "legato";
  }
  auto mi = j.find("midi");
  if (mi != j.end() && mi->is_object()) {
    get(*mi, "port", d.midiPort);
    get(*mi, "channel", d.midiChannel);
    get(*mi, "clock_out", d.clockOut);
    auto ci = mi->find("clock_in");  // v0.98.6.1: "off", "all" or a port
    if (ci != mi->end() && ci->is_string()) {
      const std::string v = ci->get<std::string>();
      d.clockInOn = v != "off";
      d.clockInPort = v == "off" || v == "all" ? std::string() : v;
    }
    auto op = mi->find("out_port");  // v0.98.6.1: "off", "all" or a port
    if (op != mi->end() && op->is_string()) {
      const std::string v = op->get<std::string>();
      d.outOn = v != "off";
      d.outPort = v == "off" || v == "all" ? std::string() : v;
    }
    get(*mi, "out_channel", d.outChannel);
    auto on = mi->find("out_notes");
    if (on != mi->end() && on->is_string()) d.outKeys = on->get<std::string>() == "arp_keys";
    get(*mi, "out_program", d.outProgram);
    get(*mi, "grove_din", d.groveDin);
    get(*mi, "ble", d.ble);  // v0.98.6.3
    auto bl = mi->find("ble_latency");  // v0.98.6.3.1
    if (bl != mi->end() && bl->is_string()) d.bleLowLatency = bl->get<std::string>() == "low";
    auto pm = mi->find("pc_mode");  // v0.97.1.4
    if (pm != mi->end() && pm->is_string()) d.pcTable = pm->get<std::string>() == "table";
    get(*mi, "pc_morph_ms", d.pcMorphMs);
    auto lr = mi->find("learn");
    if (lr != mi->end() && lr->is_array()) {
      for (const json& e : *lr) {
        if (!e.is_object()) continue;
        LearnEntry le;
        get(e, "cc", le.cc);
        if (e.contains("pc")) {  // v0.97.1.4: a program change row
          get(e, "pc", le.cc);
          le.pc = true;
        }
        auto to = e.find("to");
        const std::string t = to != e.end() && to->is_string() ? to->get<std::string>() : std::string();
        auto sw = e.find("switch");
        if (sw != e.end() && sw->is_string()) {
          le.kind = LearnKind::Switch;
          if (!learnSwitchFromName(sw->get<std::string>().c_str(), le.sw)) {
            r.warnings.push_back("midi.learn: unknown switch '" + sw->get<std::string>() + "', ignored");
            continue;
          }
          auto mo = e.find("mode");
          le.momentary = mo != e.end() && mo->is_string() && mo->get<std::string>() == "momentary";
          get(e, "patch", le.patch);  // v0.97.1.3
          get(e, "morph_ms", le.morphMs);  // v0.97.1.4
        } else if (t == "pad_x" || t == "pad_y") {
          le.kind = t == "pad_x" ? LearnKind::PadX : LearnKind::PadY;
        } else if (learnKeyFromName(t.c_str(), le.key)) {  // v0.98.4
          le.kind = LearnKind::Key;
        } else if (learnTapeFromName(t.c_str(), le.tape)) {  // v0.98.5
          le.kind = LearnKind::Tape;
        } else if (!modDestFromName(t.c_str(), le.dest) || le.dest == ModDest::None) {
          r.warnings.push_back("midi.learn: unknown destination '" + t + "', ignored");
          continue;
        }
        if (static_cast<int>(d.learn.size()) < kMaxLearn) d.learn.push_back(le);
      }
    }
  }
  auto pad = j.find("pad");
  if (pad != j.end() && pad->is_object()) {
    auto rt = pad->find("return");
    if (rt != pad->end() && rt->is_string()) d.padCenter = rt->get<std::string>() == "center";
    get(*pad, "sens", d.tiltSens);
    get(*pad, "invert_x", d.invertX);
    get(*pad, "invert_y", d.invertY);
    auto src = pad->find("source");  // v0.98.7
    if (src != pad->end() && src->is_string()) d.padSource = src->get<std::string>() == "pad";
    get(*pad, "dead_zone", d.tiltDead);
    auto cv = pad->find("curve");
    if (cv != pad->end() && cv->is_string()) d.tiltCurveExp = cv->get<std::string>() == "exp";
    get(*pad, "smooth", d.tiltSmooth);
    get(*pad, "center_x", d.tiltCenterX);
    get(*pad, "center_y", d.tiltCenterY);
    auto sh = pad->find("shake");
    if (sh != pad->end() && sh->is_string()) {
      const std::string s = sh->get<std::string>();
      d.shakeAction = s == "glitch" ? 1 : s == "tape_stop" ? 2 : 0;
    }
    get(*pad, "shake_level", d.shakeLevel);
    auto tt = pad->find("tape_tilt");
    if (tt != pad->end() && tt->is_string()) {
      const std::string s = tt->get<std::string>();
      d.tapeTilt = s == "x" ? 1 : s == "y" ? 2 : s == "-x" ? 3 : s == "-y" ? 4 : 0;
    }
  }
  auto au = j.find("audio");
  if (au != j.end() && au->is_object()) {
    get(*au, "buffer", d.buffer);
    get(*au, "periods", d.periods);  // v0.98.1
    get(*au, "volume_speaker", d.volumeSpeaker);
    get(*au, "volume_headphones", d.volumeHeadphones);
    std::string mic;  // v0.98.1.2
    get(*au, "mic_input", mic);
    if (!mic.empty()) d.micBuiltIn = mic == "builtin";
    get(*au, "mic_gain", d.micGainDb);
    get(*au, "mic_gain_headset", d.micGainHeadsetDb);  // v0.98.11.9
    std::string vd;  // v0.98.2.1
    get(*au, "volume_display", vd);
    if (!vd.empty()) d.volumeInDb = vd == "db";
    get(*au, "speaker_eq", d.speakerEq);  // v0.98.3.1
    get(*au, "clock_hold", d.clockHold);
  }
  auto dp = j.find("display");  // v0.98.3; v0.99.25: theme; v0.99.26: big_knob; v0.99.27: lizard
  if (dp != j.end() && dp->is_object()) {
    get(*dp, "screen_off", d.screenOffSec);
    std::string th;
    get(*dp, "theme", th);
    if (!th.empty()) uiThemeFromName(th.c_str(), d.uiTheme);
    get(*dp, "big_knob", d.bigKnob);
    get(*dp, "lizard", d.lizard);
  }
  auto cm = j.find("camera");  // v0.98.10.2
  if (cm != j.end() && cm->is_object()) {
    std::string mode;
    get(*cm, "mod", mode);
    if (!mode.empty()) d.cameraModOff = mode == "off";
  }
  auto rc = j.find("rec");  // v0.98.8.1
  if (rc != j.end() && rc->is_object()) {
    std::string v;
    get(*rc, "source", v);
    if (!v.empty()) d.recSource = v == "resample" ? 1 : 0;
    v.clear();
    get(*rc, "mic_start", v);
    if (!v.empty()) d.recMicStart = v == "manual" ? 0 : 1;
    v.clear();
    get(*rc, "resample_start", v);
    if (!v.empty()) d.recResampleStart = v == "note" ? 1 : v == "bars" ? 2 : 0;
    get(*rc, "threshold", d.recThresholdDb);
    get(*rc, "bars", d.recBars);
  }
  auto wb = j.find("web");  // v0.99.0
  if (wb != j.end() && wb->is_object()) {
    get(*wb, "enabled", d.webEnabled);
    get(*wb, "port", d.webPort);
  }
  sanitize(d);
}

void writeDevice(const DeviceSettings& d, json& j) {
  j["keyboard"] = {{"glitch_key", d.glitchToggle ? "toggle" : "hold"},
                   {"tape_key", d.tapeToggle ? "toggle" : "hold"},
                   {"porta_on", d.portaLegato ? "legato" : "always"}};
  json learn = json::array();
  for (const LearnEntry& e : d.learn) {
    json o;
    o[e.pc ? "pc" : "cc"] = e.cc;
    switch (e.kind) {
      case LearnKind::Switch:
        o["switch"] = learnSwitchName(e.sw);
        o["mode"] = e.momentary ? "momentary" : "toggle";
        if (e.sw == LearnSwitch::LoadPatch) {
          o["patch"] = e.patch;
          o["morph_ms"] = e.morphMs;
        }
        break;
      case LearnKind::PadX: o["to"] = "pad_x"; break;
      case LearnKind::PadY: o["to"] = "pad_y"; break;
      case LearnKind::Key: o["to"] = learnKeyName(e.key); break;  // v0.98.4
      case LearnKind::Tape: o["to"] = learnTapeName(e.tape); break;  // v0.98.5
      default: o["to"] = modDestInfo(e.dest).name; break;
    }
    learn.push_back(o);
  }
  auto offAllOr = [](bool on, const std::string& port) { return !on ? std::string("off") : port.empty() ? std::string("all") : port; };
  j["midi"] = {{"port", d.midiPort}, {"channel", d.midiChannel}, {"clock_in", offAllOr(d.clockInOn, d.clockInPort)},
               {"clock_out", d.clockOut}, {"out_port", offAllOr(d.outOn, d.outPort)}, {"out_channel", d.outChannel},
               {"out_notes", d.outKeys ? "arp_keys" : "arp"}, {"out_program", d.outProgram}, {"grove_din", d.groveDin}, {"ble", d.ble},
               {"ble_latency", d.bleLowLatency ? "low" : "stable"},
               {"pc_mode", d.pcTable ? "table" : "folder"}, {"pc_morph_ms", d.pcMorphMs}, {"learn", learn}};
  static const char* const kShake[] = {"off", "glitch", "tape_stop"};
  static const char* const kTapeTilt[] = {"off", "x", "y", "-x", "-y"};
  j["pad"] = {{"return", d.padCenter ? "center" : "hold"}, {"sens", d.tiltSens}, {"invert_x", d.invertX}, {"invert_y", d.invertY},
              {"source", d.padSource ? "pad" : "imu"}, {"dead_zone", d.tiltDead}, {"curve", d.tiltCurveExp ? "exp" : "linear"},
              {"smooth", d.tiltSmooth}, {"center_x", d.tiltCenterX}, {"center_y", d.tiltCenterY},
              {"shake", kShake[d.shakeAction]}, {"shake_level", d.shakeLevel}, {"tape_tilt", kTapeTilt[d.tapeTilt]}};
  j["audio"] = {{"buffer", d.buffer}, {"periods", d.periods}, {"volume_speaker", d.volumeSpeaker}, {"volume_headphones", d.volumeHeadphones},
                {"mic_input", d.micBuiltIn ? "builtin" : "auto"}, {"mic_gain", d.micGainDb},
                {"mic_gain_headset", d.micGainHeadsetDb},
                {"volume_display", d.volumeInDb ? "db" : "0-100"}, {"speaker_eq", d.speakerEq},
                {"clock_hold", d.clockHold}};
  j["display"] = {{"screen_off", d.screenOffSec}, {"theme", uiThemeName(d.uiTheme)}, {"big_knob", d.bigKnob},
                  {"lizard", d.lizard}};  // v0.98.3, v0.99.25, v0.99.26, v0.99.27
  j["camera"] = {{"mod", d.cameraModOff ? "off" : "auto"}};  // v0.98.10.2
  static const char* const kResStart[] = {"manual", "note", "bars"};
  j["rec"] = {{"source", d.recSource == 1 ? "resample" : "mic"}, {"mic_start", d.recMicStart == 0 ? "manual" : "threshold"},
              {"resample_start", kResStart[d.recResampleStart]}, {"threshold", d.recThresholdDb}, {"bars", d.recBars}};  // v0.98.8.1
  j["web"] = {{"enabled", d.webEnabled}, {"port", d.webPort}};  // v0.99.0
}

}  // namespace

const char* learnSwitchName(LearnSwitch s) {
  const int i = static_cast<int>(s);
  return i >= 0 && i < kLearnSwitchCount ? kLearnSwitchNames[i] : "none";
}

bool learnSwitchFromName(const char* name, LearnSwitch& out) {
  for (int i = 1; i < kLearnSwitchCount; ++i)
    if (std::strcmp(name, kLearnSwitchNames[i]) == 0) {
      out = static_cast<LearnSwitch>(i);
      return true;
    }
  return false;
}

namespace {
const char* const kLearnKeyNames[kLearnKeyCount] = {"key_lock", "key_root", "key_scale", "key_chord", "key_type"};
}  // namespace

const char* learnKeyName(LearnKey k) {
  const int i = static_cast<int>(k);
  return i >= 0 && i < kLearnKeyCount ? kLearnKeyNames[i] : "key_lock";
}

bool learnKeyFromName(const char* name, LearnKey& out) {
  for (int i = 0; i < kLearnKeyCount; ++i)
    if (std::strcmp(name, kLearnKeyNames[i]) == 0) {
      out = static_cast<LearnKey>(i);
      return true;
    }
  return false;
}

namespace {
const char* const kLearnTapeNames[kLearnTapeCount] = {"tape_stop_time", "tape_start_time"};  // v0.98.5
}  // namespace

const char* learnTapeName(LearnTape t) {
  const int i = static_cast<int>(t);
  return i >= 0 && i < kLearnTapeCount ? kLearnTapeNames[i] : "tape_stop_time";
}

bool learnTapeFromName(const char* name, LearnTape& out) {
  for (int i = 0; i < kLearnTapeCount; ++i)
    if (std::strcmp(name, kLearnTapeNames[i]) == 0) {
      out = static_cast<LearnTape>(i);
      return true;
    }
  return false;
}

const char* uiThemeName(UiTheme t) {
  static const char* const kNames[kUiThemeCount] = {"glow", "offwhite", "cud", "high_contrast"};
  const int i = static_cast<int>(t);
  return i >= 0 && i < kUiThemeCount ? kNames[i] : "glow";
}

const char* uiThemeLabel(UiTheme t) {
  static const char* const kLabels[kUiThemeCount] = {"GLOW", "OFF-WHITE", "CUD", "HIGH CONTRAST"};
  const int i = static_cast<int>(t);
  return i >= 0 && i < kUiThemeCount ? kLabels[i] : "GLOW";
}

const char* uiThemeShortLabel(UiTheme t) {
  static const char* const kShort[kUiThemeCount] = {"GLOW", "OFF-WHITE", "CUD", "HI-CONT"};
  const int i = static_cast<int>(t);
  return i >= 0 && i < kUiThemeCount ? kShort[i] : "GLOW";
}

bool uiThemeFromName(const char* name, UiTheme& out) {
  if (!name) return false;
  if (std::strcmp(name, "glow") == 0) {
    out = UiTheme::Glow;
    return true;
  }
  if (std::strcmp(name, "offwhite") == 0 || std::strcmp(name, "off-white") == 0 || std::strcmp(name, "light") == 0) {
    out = UiTheme::OffWhite;
    return true;
  }
  if (std::strcmp(name, "cud") == 0) {
    out = UiTheme::Cud;
    return true;
  }
  if (std::strcmp(name, "high_contrast") == 0 || std::strcmp(name, "hc") == 0 || std::strcmp(name, "high-contrast") == 0) {
    out = UiTheme::HighContrast;
    return true;
  }
  return false;
}

bool DeviceSettings::operator==(const DeviceSettings& o) const {
  return glitchToggle == o.glitchToggle && tapeToggle == o.tapeToggle && portaLegato == o.portaLegato &&
         midiPort == o.midiPort && midiChannel == o.midiChannel && clockOut == o.clockOut && pcTable == o.pcTable &&
         clockInOn == o.clockInOn && clockInPort == o.clockInPort && outOn == o.outOn && outPort == o.outPort &&
         outChannel == o.outChannel && outKeys == o.outKeys && outProgram == o.outProgram && groveDin == o.groveDin && ble == o.ble &&
         bleLowLatency == o.bleLowLatency &&
         pcMorphMs == o.pcMorphMs && learn == o.learn &&
         padCenter == o.padCenter && tiltSens == o.tiltSens && invertX == o.invertX && invertY == o.invertY && buffer == o.buffer &&
         padSource == o.padSource && tiltDead == o.tiltDead && tiltCurveExp == o.tiltCurveExp && tiltSmooth == o.tiltSmooth &&
         tiltCenterX == o.tiltCenterX && tiltCenterY == o.tiltCenterY && shakeAction == o.shakeAction && shakeLevel == o.shakeLevel &&
         tapeTilt == o.tapeTilt &&
         periods == o.periods && volumeSpeaker == o.volumeSpeaker && volumeHeadphones == o.volumeHeadphones &&
         micBuiltIn == o.micBuiltIn && micGainDb == o.micGainDb && micGainHeadsetDb == o.micGainHeadsetDb &&
         volumeInDb == o.volumeInDb && screenOffSec == o.screenOffSec && uiTheme == o.uiTheme && bigKnob == o.bigKnob && lizard == o.lizard && speakerEq == o.speakerEq &&
         clockHold == o.clockHold &&
         cameraModOff == o.cameraModOff &&
         recSource == o.recSource && recMicStart == o.recMicStart && recResampleStart == o.recResampleStart &&
         recThresholdDb == o.recThresholdDb && recBars == o.recBars &&
         webEnabled == o.webEnabled && webPort == o.webPort;
}

void sanitize(DeviceSettings& d) {
  d.midiChannel = std::clamp(d.midiChannel, 0, 16);
  d.outChannel = std::clamp(d.outChannel, 1, 16);  // v0.98.6.1
  d.outProgram = std::clamp(d.outProgram, 0, 128);
  if (!std::isfinite(d.tiltSens)) d.tiltSens = 1.0f;
  d.tiltSens = std::clamp(d.tiltSens, 0.5f, 2.0f);
  {  // v0.98.7: DEAD ZONE to its nearest step
    static const int kDead[] = {0, 5, 10, 15, 20, 30};
    int best = 5;
    for (int v : kDead)
      if (std::abs(v - d.tiltDead) < std::abs(best - d.tiltDead)) best = v;
    d.tiltDead = best;
  }
  d.tiltSmooth = std::clamp(d.tiltSmooth, 0, 2);
  if (!std::isfinite(d.tiltCenterX)) d.tiltCenterX = 0.0f;
  if (!std::isfinite(d.tiltCenterY)) d.tiltCenterY = 0.0f;
  d.tiltCenterX = std::clamp(d.tiltCenterX, -90.0f, 90.0f);
  d.tiltCenterY = std::clamp(d.tiltCenterY, -90.0f, 90.0f);
  d.shakeAction = std::clamp(d.shakeAction, 0, 2);
  d.shakeLevel = std::clamp(d.shakeLevel, 1, 5);
  d.tapeTilt = std::clamp(d.tapeTilt, 0, 4);
  static const int kBuffers[] = {64, 128, 256, 512};
  int best = 256;
  for (int b : kBuffers)
    if (std::abs(b - d.buffer) < std::abs(best - d.buffer)) best = b;
  d.buffer = best;
  d.periods = std::clamp(d.periods, 2, 4);  // v0.98.1
  d.volumeSpeaker = std::clamp(d.volumeSpeaker, -60, 0);
  d.volumeHeadphones = std::clamp(d.volumeHeadphones, -60, 0);
  d.micGainDb = std::clamp((d.micGainDb + 1) / 3 * 3, 0, 42);  // v0.98.1.2: the PGA's 3 dB steps
  d.micGainHeadsetDb = std::clamp((d.micGainHeadsetDb + 1) / 3 * 3, 0, 42);  // v0.98.11.9
  d.recSource = std::clamp(d.recSource, 0, 1);  // v0.98.8.1
  d.recMicStart = std::clamp(d.recMicStart, 0, 1);
  d.recResampleStart = std::clamp(d.recResampleStart, 0, 2);
  d.recThresholdDb = std::clamp(d.recThresholdDb, -60, -6);
  {
    static const int kBars[] = {1, 2, 4, 8, 16};
    int best = 4;
    for (int b : kBars)
      if (std::abs(b - d.recBars) < std::abs(best - d.recBars)) best = b;
    d.recBars = best;
  }
  {  // v0.98.3: OFF or one of the steps of SET > DISPLAY SCREEN OFF (the nearest)
    static const int kOff[] = {0, 30, 60, 300};
    int best = 60;
    for (int s : kOff)
      if (std::abs(s - d.screenOffSec) < std::abs(best - d.screenOffSec)) best = s;
    d.screenOffSec = best;
  }
  if (static_cast<int>(d.uiTheme) >= kUiThemeCount) d.uiTheme = UiTheme::Glow;
  for (LearnEntry& e : d.learn) {
    e.cc = std::clamp(e.cc, -1, 127);
    e.morphMs = std::isfinite(e.morphMs) ? std::clamp(e.morphMs, 0.0f, 10000.0f) : 0.0f;
    if (e.kind != LearnKind::Switch) e.pc = false;  // program change only works switches
  }
  d.pcMorphMs = std::isfinite(d.pcMorphMs) ? std::clamp(d.pcMorphMs, 0.0f, 10000.0f) : 0.0f;
  if (static_cast<int>(d.learn.size()) > kMaxLearn) d.learn.resize(kMaxLearn);
  if (d.webPort < 1025 || d.webPort > 65535) d.webPort = 8910;  // v0.99.0: unprivileged ports only
}

SettingsIoResult settingsFromJson(const std::string& text, Settings& out) {
  SettingsIoResult r;
  json j = json::parse(text, nullptr, false, true);
  if (j.is_discarded() || !j.is_object()) {
    r.error = "invalid settings JSON";
    return r;
  }
  try {
    Settings s;
    auto num = [&](const json& o, const char* k, auto& v) {
      auto it = o.find(k);
      if (it == o.end()) return;
      if (!it->is_number()) {
        r.warnings.push_back(std::string(k) + ": not a number, ignored");
        return;
      }
      v = static_cast<std::decay_t<decltype(v)>>(it->get<double>());
    };
    auto p = j.find("perform");
    if (p != j.end() && p->is_object()) {
      num(*p, "bend_range", s.perform.bendRange);
      num(*p, "porta_time_ms", s.perform.portaTimeMs);
      num(*p, "chord_window_ms", s.perform.chordWindowMs);  // v0.96.8
      auto km = p->find("key_midi_in");  // v0.98.4: SET > KEYBOARD APPLY TO MIDI IN
      if (km != p->end() && km->is_boolean()) s.perform.keyMidiIn = km->get<bool>();
      auto pm = p->find("porta_mode");
      if (pm != p->end()) {
        PortaMode m = s.perform.portaMode;
        if (pm->is_number_integer() && isValidPortaMode(pm->get<int>())) {
          m = static_cast<PortaMode>(pm->get<int>());
        } else if (pm->is_string() && portaModeFromName(pm->get<std::string>().c_str(), m)) {
        } else {
          r.warnings.push_back("porta_mode: unknown value, default used");
        }
        s.perform.portaMode = m;
      }
    }
    auto fm = j.find("format");
    s.format = fm != j.end() && fm->is_number_integer() ? fm->get<int>() : 0;
    num(j, "tempo", s.tempo);
    // v0.5: ARP, STEP pattern, GLITCH (names or numbers).
    auto arp = j.find("arp");
    if (arp != j.end() && arp->is_object()) {
      for (auto it = arp->begin(); it != arp->end(); ++it) {
        const PerformKey* pk = findArpKey(it.key());
        std::string t;
        float v = 0.0f;
        if (!pk || it.key() == "length" || it.key() == "wrap") {
          r.warnings.push_back("arp." + it.key() + ": unknown key, ignored");
        } else if (jsonText(it.value(), t) && parsePerformValue(*pk, t, v)) {
          applyArpParam(s.arp, s.pattern, static_cast<ArpParamId>(pk->id), v);
        } else {
          r.warnings.push_back("arp." + it.key() + ": invalid value, ignored");
        }
      }
    }
    auto pat = j.find("pattern");
    if (pat != j.end() && pat->is_object()) {
      readPattern(*pat, s.pattern, r.warnings);
      auto sl = pat->find("slot");
      if (sl != pat->end() && sl->is_number_integer()) s.patternSlot = std::clamp(sl->get<int>(), 0, kPatternSlots - 1);
    }
    auto gl = j.find("glitch");
    if (gl != j.end() && gl->is_object()) {
      for (auto it = gl->begin(); it != gl->end(); ++it) {
        const PerformKey* pk = findGlitchKey(it.key());
        std::string t;
        float v = 0.0f;
        if (!pk) {
          r.warnings.push_back("glitch." + it.key() + ": unknown key, ignored");
        } else if (jsonText(it.value(), t) && parsePerformValue(*pk, t, v)) {
          applyGlitchParam(s.glitch, static_cast<GlitchParamId>(pk->id), v);
        } else {
          r.warnings.push_back("glitch." + it.key() + ": invalid value, ignored");
        }
      }
    }
    // v0.98.5: Tape Stop (missing: the defaults).
    auto ts = j.find("tape_stop");
    if (ts != j.end() && ts->is_object()) {
      auto md = ts->find("mode");
      if (md != ts->end() && md->is_string()) {
        const std::string m = md->get<std::string>();
        if (m == "stop") s.tapeStop.mode = TapeStopMode::Stop;
        else if (m == "brake") s.tapeStop.mode = TapeStopMode::Brake;
        else if (m == "spinback") s.tapeStop.mode = TapeStopMode::Spinback;
        else r.warnings.push_back("tape_stop.mode: unknown value, ignored");
      }
      auto num = [&](const char* key, TapeField f) {
        auto it = ts->find(key);
        if (it == ts->end()) return;
        if (it->is_number()) applyTapeField(s.tapeStop, f, static_cast<float>(it->get<double>()));
        else r.warnings.push_back(std::string("tape_stop.") + key + ": invalid value, ignored");
      };
      num("stop_ms", TapeField::StopMs);
      num("start_ms", TapeField::StartMs);
      num("curve", TapeField::Curve);
    }
    // v0.98.9: the looper (missing: the defaults; mute and loop audio are never saved).
    auto lp = j.find("looper");
    if (lp != j.end() && lp->is_object()) {
      auto sr = lp->find("source");
      if (sr != lp->end() && sr->is_string()) {
        const std::string v = sr->get<std::string>();
        if (v == "synth") s.looper.source = LooperSource::Synth;
        else if (v == "mic") s.looper.source = LooperSource::Mic;
        else if (v == "synth_mic") s.looper.source = LooperSource::SynthMic;
        else r.warnings.push_back("looper.source: unknown value, ignored");
      }
      auto ln = lp->find("length");
      if (ln != lp->end() && ln->is_string()) {
        const std::string v = ln->get<std::string>();
        if (v == "1_bar" || v == "1") s.looper.length = LooperLength::Bars1;
        else if (v == "2_bars" || v == "2") s.looper.length = LooperLength::Bars2;
        else if (v == "4_bars" || v == "4") s.looper.length = LooperLength::Bars4;
        else if (v == "8_bars" || v == "8") s.looper.length = LooperLength::Bars8;
        else if (v == "free") s.looper.length = LooperLength::Free;
        else r.warnings.push_back("looper.length: unknown value, ignored");
      }
      auto qt = lp->find("quantize");
      if (qt != lp->end() && qt->is_string()) {
        const std::string v = qt->get<std::string>();
        if (v == "off") s.looper.quantize = LooperQuantize::Off;
        else if (v == "beat") s.looper.quantize = LooperQuantize::Beat;
        else if (v == "bar") s.looper.quantize = LooperQuantize::Bar;
        else r.warnings.push_back("looper.quantize: unknown value, ignored");
      }
      auto ck = lp->find("click");
      if (ck != lp->end() && ck->is_string()) {
        const std::string v = ck->get<std::string>();
        if (v == "off") s.looper.click = LooperClick::Off;
        else if (v == "rec") s.looper.click = LooperClick::Rec;
        else if (v == "on") s.looper.click = LooperClick::On;
        else r.warnings.push_back("looper.click: unknown value, ignored");
      }
      auto ci = lp->find("count_in");
      if (ci != lp->end() && ci->is_string()) {
        const std::string v = ci->get<std::string>();
        if (v == "off") s.looper.countIn = LooperCountIn::Off;
        else if (v == "1_bar" || v == "1") s.looper.countIn = LooperCountIn::Bar1;
        else r.warnings.push_back("looper.count_in: unknown value, ignored");
      }
      auto lnum = [&](const char* key, LooperField f) {
        auto it = lp->find(key);
        if (it == lp->end()) return;
        if (it->is_number()) applyLooperField(s.looper, f, static_cast<float>(it->get<double>()));
        else r.warnings.push_back(std::string("looper.") + key + ": invalid value, ignored");
      };
      lnum("feedback", LooperField::Feedback);
      lnum("level", LooperField::Level);
      lnum("click_level", LooperField::ClickLevel);
      s.looper.mute = false;
    }
    // v0.95: favorites, language, author.
    auto fav = j.find("favorites");
    if (fav != j.end() && fav->is_array())
      for (const auto& v : *fav)
        if (v.is_string()) s.favorites.push_back(v.get<std::string>());
    auto lang = j.find("language");
    if (lang != j.end() && lang->is_string() && !lang->get<std::string>().empty()) s.language = lang->get<std::string>();
    auto au = j.find("author");
    if (au != j.end() && au->is_string()) s.author = au->get<std::string>();
    readDevice(j, s.device, r);
    auto clampf = [](float v, float lo, float hi, float d) {
      return std::isfinite(v) ? (v < lo ? lo : (v > hi ? hi : v)) : d;
    };
    s.perform.bendRange = clampf(s.perform.bendRange, 0.0f, 48.0f, 2.0f);
    s.perform.portaTimeMs = clampf(s.perform.portaTimeMs, 0.0f, 10000.0f, 100.0f);
    s.perform.chordWindowMs = clampf(s.perform.chordWindowMs, 0.0f, 150.0f, 60.0f);
    s.tempo = std::isfinite(s.tempo) ? std::fmin(400.0, std::fmax(20.0, s.tempo)) : 120.0;
    out = s;
    r.ok = true;
  } catch (const std::exception& e) {
    r.error = std::string("settings read error: ") + e.what();
  }
  return r;
}

std::string settingsToJson(const Settings& s, int indent) {
  json j;
  j["format"] = kSettingsFormat;
  j["perform"] = {{"bend_range", s.perform.bendRange},
                  {"porta_mode", static_cast<int>(s.perform.portaMode)},
                  {"porta_time_ms", s.perform.portaTimeMs},
                  {"chord_window_ms", s.perform.chordWindowMs},
                  {"key_midi_in", s.perform.keyMidiIn}};
  j["tempo"] = s.tempo;
  j["favorites"] = s.favorites;
  j["language"] = s.language;
  j["author"] = s.author;
  writeDevice(s.device, j);
  const PerformKey* keys = nullptr;
  json arp;
  for (int i = 0, n = arpKeys(&keys); i < n; ++i) {
    const std::string k = keys[i].key;
    if (k == "length" || k == "wrap") continue;  // part of "pattern"
    const std::string v = arpValueText(s.arp, s.pattern, keys[i]);
    if (keys[i].boolean) {
      arp[k] = v == "on";
    } else if (keys[i].names) {
      arp[k] = v;
    } else {
      arp[k] = std::stoi(v);
    }
  }
  j["arp"] = arp;
  json pat = writePattern(s.pattern);
  pat["slot"] = s.patternSlot;
  j["pattern"] = pat;
  json gl;
  for (int i = 0, n = glitchKeys(&keys); i < n; ++i) {
    const std::string v = glitchValueText(s.glitch, keys[i]);
    if (keys[i].boolean) {
      gl[keys[i].key] = v == "on";
    } else if (keys[i].names) {
      gl[keys[i].key] = v;
    } else {
      gl[keys[i].key] = std::stoi(v);
    }
  }
  j["glitch"] = gl;
  static const char* const kTapeModes[kTapeStopModeCount] = {"stop", "brake", "spinback"};  // v0.98.5
  j["tape_stop"] = {{"mode", kTapeModes[static_cast<int>(s.tapeStop.mode)]},
                    {"stop_ms", s.tapeStop.stopMs},
                    {"start_ms", s.tapeStop.startMs},
                    {"curve", s.tapeStop.curve}};
  static const char* const kLoopSrc[kLooperSourceCount] = {"synth", "mic", "synth_mic"};  // v0.98.9 .. v0.98.9.2
  static const char* const kLoopLen[kLooperLengthCount] = {"1_bar", "2_bars", "4_bars", "8_bars", "free"};
  static const char* const kLoopQuant[kLooperQuantizeCount] = {"off", "beat", "bar"};
  static const char* const kLoopClick[kLooperClickCount] = {"off", "rec", "on"};
  static const char* const kLoopCountIn[kLooperCountInCount] = {"off", "1_bar"};
  j["looper"] = {{"source", kLoopSrc[static_cast<int>(s.looper.source)]},
                 {"length", kLoopLen[static_cast<int>(s.looper.length)]},
                 {"quantize", kLoopQuant[static_cast<int>(s.looper.quantize)]},
                 {"feedback", s.looper.feedback},
                 {"level", s.looper.level},
                 {"click", kLoopClick[static_cast<int>(s.looper.click)]},
                 {"click_level", s.looper.clickLevel},
                 {"count_in", kLoopCountIn[static_cast<int>(s.looper.countIn)]}};
  return j.dump(indent) + "\n";
}

SettingsIoResult loadSettingsFile(const std::string& path, Settings& out) {
  SettingsIoResult r;
  std::string text;
  if (!readTextFile(path, text, &r.error)) {
    r.unreadable = true;
    return r;
  }
  return settingsFromJson(text, out);
}

bool saveSettingsFile(const std::string& path, const Settings& s, std::string* error) {
  return writeFileAtomic(path, settingsToJson(s), error);
}

void applySettings(Engine& engine, const Settings& s) {
  engine.setPerformSettings(s.perform);
  engine.postEvent(Event::make(EventType::Tempo, static_cast<float>(s.tempo)));
  engine.setStepPattern(s.pattern);
  engine.setGlitchSettings(s.glitch);
  engine.setTapeStopSettings(s.tapeStop);  // v0.98.5
  engine.setLooperSettings(s.looper);      // v0.98.9
  engine.setArpSettings(s.arp);
}

SettingsIoResult patternFromJson(const std::string& text, StepPattern& out) {
  SettingsIoResult r;
  json j = json::parse(text, nullptr, false, true);
  if (j.is_discarded() || !j.is_object()) {
    r.error = "invalid pattern JSON";
    return r;
  }
  try {
    StepPattern p;
    readPattern(j, p, r.warnings);
    out = p;
    r.ok = true;
  } catch (const std::exception& e) {
    r.error = std::string("pattern read error: ") + e.what();
  }
  return r;
}

std::string patternToJson(const StepPattern& p, int indent) {
  json j = writePattern(p);
  j["format"] = kPatternFormat;
  return j.dump(indent) + "\n";
}

SettingsIoResult loadPatternFile(const std::string& path, StepPattern& out) {
  SettingsIoResult r;
  std::string text;
  if (!readTextFile(path, text, &r.error)) return r;
  return patternFromJson(text, out);
}

bool savePatternFile(const std::string& path, const StepPattern& p, std::string* error) {
  return writeFileAtomic(path, patternToJson(p), error);
}

std::string patternSlotPath(int slot) {
  return "Patterns/" + std::to_string(std::clamp(slot, 0, kPatternSlots - 1) + 1) + ".json";
}

int migratePatternSlotFiles(const std::string& settingsDir) {
  namespace fs = std::filesystem;
  int n = 0;
  std::error_code ec;
  for (int k = kPatternSlots - 1; k >= 0; --k) {  // 7 -> 8 first: no name is taken twice
    const fs::path from = fs::path(settingsDir) / "Patterns" / (std::to_string(k) + ".json");
    const fs::path to = fs::path(settingsDir) / "Patterns" / (std::to_string(k + 1) + ".json");
    if (!fs::exists(from, ec) || fs::exists(to, ec)) continue;
    fs::rename(from, to, ec);
    if (!ec) ++n;
  }
  return n;
}

}  // namespace og
