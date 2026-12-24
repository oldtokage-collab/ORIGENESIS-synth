#include "patch_json.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <nlohmann/json.hpp>

#include "core/scales.h"
#include "file_util.h"
#include "modes/mode.h"
#include "modes/vocoder.h"
#include "proc/proc.h"

namespace og {
namespace {

using json = nlohmann::json;

// --- enum names ---------------------------------------------------------------

struct NameTable {
  const char* const* names;
  int count;
};

const char* const kUnitNames[] = {"ms", "beats"};
const char* const kLoopNames[] = {"off", "held", "always"};
const char* const kCurveNames[] = {"slope", "step", "quadratic"};
const char* const kGroupNames[] = {"none", "a", "d", "s", "r"};
const char* const kMonoNames[] = {"legato", "retrigger"};
const char* const kNormalizeNames[] = {"off", "row", "global"};
const char* const kDirectionNames[] = {"both", "horizontal", "vertical"};
const char* const kLyricsEndNames[] = {"loop", "stop"};
static_assert(sizeof(kLyricsEndNames) / sizeof(kLyricsEndNames[0]) == kLyricsEndCount, "names");
static_assert(sizeof(kDirectionNames) / sizeof(kDirectionNames[0]) == kDevelopDirectionCount, "names");

static_assert(sizeof(kUnitNames) / sizeof(kUnitNames[0]) == kTimeUnitCount, "names");
static_assert(sizeof(kLoopNames) / sizeof(kLoopNames[0]) == kLoopModeCount, "names");
static_assert(sizeof(kCurveNames) / sizeof(kCurveNames[0]) == kCurveTypeCount, "names");
static_assert(sizeof(kGroupNames) / sizeof(kGroupNames[0]) == kAdsrGroupCount, "names");
static_assert(sizeof(kMonoNames) / sizeof(kMonoNames[0]) == kMonoModeCount, "names");
static_assert(sizeof(kNormalizeNames) / sizeof(kNormalizeNames[0]) == kTableNormalizeCount, "names");

// Reader with a path for warnings.
class Reader {
 public:
  explicit Reader(std::vector<std::string>& warnings) : warnings_(warnings) {}

  void warn(const std::string& path, const std::string& msg) {
    warnings_.push_back(path + ": " + msg);
  }

  template <typename T>
  void num(const json& j, const char* key, T& out, const std::string& path) {
    auto it = j.find(key);
    if (it == j.end()) return;
    if (!it->is_number() && !it->is_boolean()) {
      warn(path + "." + key, "not a number, ignored");
      return;
    }
    if constexpr (std::is_same_v<T, bool>) {
      out = it->is_boolean() ? it->get<bool>() : (it->get<double>() != 0.0);
    } else if constexpr (std::is_integral_v<T>) {
      const double d = it->get<double>();
      out = static_cast<T>(std::llround(d));
    } else {
      out = static_cast<T>(it->get<double>());
    }
  }

  // Enum given as a number (canonical) or a name. `valid` is the range check.
  template <typename E, typename NameFn>
  void enumValue(const json& j, const char* key, E& out, bool (*valid)(int), NameFn fromName,
                 const std::string& path) {
    auto it = j.find(key);
    if (it == j.end()) return;
    if (it->is_number_integer() || it->is_number_unsigned()) {
      const long long v = it->get<long long>();
      if (v >= 0 && v <= 255 && valid(static_cast<int>(v))) {
        out = static_cast<E>(v);
      } else {
        warn(path + "." + key, "unknown value " + std::to_string(v) + ", default used");
      }
      return;
    }
    if (it->is_string()) {
      const std::string s = it->get<std::string>();
      E e{};
      if (fromName(s.c_str(), e)) {
        out = e;
      } else {
        warn(path + "." + key, "unknown name '" + s + "', default used");
      }
      return;
    }
    warn(path + "." + key, "not an enum value, ignored");
  }

 private:
  std::vector<std::string>& warnings_;
};

template <typename E>
auto tableLookup(const NameTable& t) {
  return [t](const char* s, E& out) {
    for (int i = 0; i < t.count; ++i) {
      if (std::strcmp(t.names[i], s) == 0) {
        out = static_cast<E>(i);
        return true;
      }
    }
    return false;
  };
}

#define OG_TABLE(arr) NameTable{arr, static_cast<int>(sizeof(arr) / sizeof(arr[0]))}

uint32_t parseMask(const json& v) {
  if (v.is_number()) return static_cast<uint32_t>(v.get<double>());
  if (v.is_string()) {
    // "x.x." style: x / 1 = on, anything else = off; first char = first step.
    const std::string s = v.get<std::string>();
    uint32_t m = 0;
    for (size_t i = 0; i < s.size() && i < 32; ++i) {
      if (s[i] == 'x' || s[i] == 'X' || s[i] == '1') m |= 1u << i;
    }
    return m;
  }
  return 0;
}

void readEnvelope(Reader& rd, const json& j, EnvelopeDef& env, const std::string& path) {
  if (!j.is_object()) {
    rd.warn(path, "not an object, ignored");
    return;
  }
  auto tpl = j.find("template");
  if (tpl != j.end()) {
    std::string name = tpl->is_string() ? tpl->get<std::string>() : "";
    auto f = [&j](const char* k, float d) {
      auto it = j.find(k);
      return (it != j.end() && it->is_number()) ? it->get<float>() : d;
    };
    if (name == "adsr") {
      env = envAdsr(f("a", 5), f("d", 300), f("s", 0.7f), f("r", 300));
    } else if (name == "perc" || name == "percussive") {
      env = envPercussive(f("a", 2), f("d", 500));
    } else if (name == "swell") {
      env = envSwell(f("a", 1000), f("r", 1000));
    } else if (name == "gate") {
      auto m = j.find("mask");
      const uint32_t mask = m != j.end() ? parseMask(*m) : 0x5555u;
      int steps = 16;
      if (m != j.end() && m->is_string()) steps = static_cast<int>(m->get<std::string>().size());
      steps = static_cast<int>(f("steps", static_cast<float>(steps)));
      env = envGatePattern(mask, steps, f("step_beats", 0.25f));
    } else if (name == "random") {
      env = envRandomSteps(static_cast<int>(f("steps", 8)), f("step_beats", 0.25f),
                           static_cast<uint32_t>(f("seed", 1)), j.value("bipolar", false));
    } else if (name == "constant") {
      env = envConstant(f("v", 1.0f));
    } else {
      rd.warn(path + ".template", "unknown template '" + name + "', ignored");
    }
    if (sanitize(env)) rd.warn(path, "values clamped");
    return;
  }

  EnvelopeDef e;
  rd.enumValue(j, "unit", e.unit, isValidTimeUnit, tableLookup<TimeUnit>(OG_TABLE(kUnitNames)),
               path);
  rd.num(j, "bipolar", e.bipolar, path);
  rd.num(j, "sustain", e.sustainPoint, path);
  rd.enumValue(j, "loop_mode", e.loopMode, isValidLoopMode,
               tableLookup<LoopMode>(OG_TABLE(kLoopNames)), path);
  rd.num(j, "loop_start", e.loopStart, path);
  rd.num(j, "loop_end", e.loopEnd, path);
  auto pts = j.find("points");
  if (pts != j.end() && pts->is_array()) {
    int n = 0;
    for (const json& pj : *pts) {
      if (n >= config::kMaxEnvPoints) {
        rd.warn(path + ".points", "more than 64 points, rest ignored");
        break;
      }
      const std::string pp = path + ".points[" + std::to_string(n) + "]";
      EnvPoint p;
      if (pj.is_array() && pj.size() >= 2 && pj[0].is_number() && pj[1].is_number()) {
        // Short form: [time, level] or [time, level, slope].
        p.time = pj[0].get<float>();
        p.level = pj[1].get<float>();
        if (pj.size() >= 3 && pj[2].is_number()) p.slope = pj[2].get<float>();
      } else if (pj.is_object()) {
        rd.num(pj, "t", p.time, pp);
        rd.num(pj, "v", p.level, pp);
        rd.enumValue(pj, "curve", p.curve, isValidCurveType,
                     tableLookup<CurveType>(OG_TABLE(kCurveNames)), pp);
        rd.num(pj, "slope", p.slope, pp);
        rd.enumValue(pj, "group", p.group, isValidAdsrGroup,
                     tableLookup<AdsrGroup>(OG_TABLE(kGroupNames)), pp);
        rd.num(pj, "vel_t", p.velTime, pp);
        rd.num(pj, "vel_v", p.velLevel, pp);
      } else {
        rd.warn(pp, "invalid point, skipped");
        continue;
      }
      e.points[n++] = p;
    }
    e.numPoints = n > 0 ? n : 1;
  }
  if (sanitize(e)) rd.warn(path, "values clamped");
  env = e;
}

json writeEnvelope(const EnvelopeDef& e) {
  json j;
  j["unit"] = static_cast<int>(e.unit);
  if (e.bipolar) j["bipolar"] = true;
  j["sustain"] = e.sustainPoint;
  j["loop_mode"] = static_cast<int>(e.loopMode);
  if (e.loopMode != LoopMode::Off) {
    j["loop_start"] = e.loopStart;
    j["loop_end"] = e.loopEnd;
  }
  json pts = json::array();
  for (int i = 0; i < e.numPoints; ++i) {
    const EnvPoint& p = e.points[i];
    json pj;
    pj["t"] = p.time;
    pj["v"] = p.level;
    if (p.curve != CurveType::Slope) pj["curve"] = static_cast<int>(p.curve);
    if (p.slope != 0.0f) pj["slope"] = p.slope;
    if (p.group != AdsrGroup::None) pj["group"] = static_cast<int>(p.group);
    if (p.velTime != 0.0f) pj["vel_t"] = p.velTime;
    if (p.velLevel != 0.0f) pj["vel_v"] = p.velLevel;
    pts.push_back(pj);
  }
  j["points"] = pts;
  return j;
}

// Read a parameter object {"key": value} into `out` using `layout`.
// Enum parameters accept numbers or names.
void readParams(Reader& rd, const json& j, const ParamLayout& layout, float* out, int maxCount,
                const std::string& path) {
  if (j.is_array()) {
    // v0.1 wrote slot parameters as an array (they had no meaning yet).
    for (size_t k = 0; k < j.size() && static_cast<int>(k) < layout.count && static_cast<int>(k) < maxCount; ++k) {
      if (j[k].is_number() && j[k].get<double>() != 0.0) {
        out[k] = layout.clampValue(static_cast<int>(k), j[k].get<float>());
      }
    }
    return;
  }
  if (!j.is_object()) {
    rd.warn(path, "not an object, ignored");
    return;
  }
  for (auto it = j.begin(); it != j.end(); ++it) {
    const int i = layout.find(it.key().c_str());
    if (i < 0 || i >= maxCount) {
      rd.warn(path + "." + it.key(), "unknown parameter, ignored");
      continue;
    }
    if (layout.params[i].transient) continue;  // v0.96.4: a performance state, always its default
    float v = 0.0f;
    if (it->is_number() || it->is_boolean()) {
      v = it->is_boolean() ? (it->get<bool>() ? 1.0f : 0.0f) : it->get<float>();
    } else if (it->is_string() && layout.params[i].kind == ParamKind::Enum) {
      if (!layout.enumFromName(i, it->get<std::string>().c_str(), v)) {
        rd.warn(path + "." + it.key(), "unknown name '" + it->get<std::string>() + "', default used");
        continue;
      }
    } else {
      rd.warn(path + "." + it.key(), "invalid value, ignored");
      continue;
    }
    const ParamDesc& d = layout.params[i];
    if (d.kind == ParamKind::Enum && (v < 0.0f || v > static_cast<float>(d.nameCount - 1))) {
      rd.warn(path + "." + it.key(), "unknown value, default used");
      continue;
    }
    out[i] = layout.clampValue(i, v);
  }
}

json writeParams(const ParamLayout& layout, const float* params) {
  json j = json::object();
  for (int i = 0; i < layout.count; ++i) {
    const ParamDesc& d = layout.params[i];
    if (d.transient) continue;  // v0.96.4: not stored
    const float v = layout.clampValue(i, params[i]);
    if (d.kind == ParamKind::Float) {
      j[d.key] = v;
    } else {
      j[d.key] = static_cast<int>(v);
    }
  }
  return j;
}

// v0.99.7: the Image Filter CURVE, [[x, db], ...] (2..16 points).
void readCurve(Reader& rd, const json& j, SlotCurve& c, const std::string& path) {
  if (!j.is_array() || j.size() < 2 || j.size() > static_cast<size_t>(kCurveMaxPoints)) {
    rd.warn(path, "not an array of 2..16 points, flat line used");
    c = SlotCurve{};
    return;
  }
  SlotCurve r;
  r.numPoints = static_cast<int>(j.size());
  for (size_t i = 0; i < j.size(); ++i) {
    const json& p = j[i];
    if (!p.is_array() || p.size() != 2 || !p[0].is_number() || !p[1].is_number()) {
      rd.warn(path, "a point is not [x, db], flat line used");
      c = SlotCurve{};
      return;
    }
    r.points[i].x = p[0].get<float>();
    r.points[i].db = p[1].get<float>();
  }
  if (sanitizeCurve(r)) rd.warn(path, "points adjusted to the valid range");
  c = r;
}

json writeCurve(const SlotCurve& c) {
  json a = json::array();
  for (int i = 0; i < c.numPoints; ++i)
    a.push_back({c.points[static_cast<size_t>(i)].x, c.points[static_cast<size_t>(i)].db});
  return a;
}

void readChannel(Reader& rd, const json& j, ChannelPatch& ch, const std::string& path) {
  if (!j.is_object()) {
    rd.warn(path, "not an object, ignored");
    return;
  }
  ch.enabled = true;  // a listed channel is on unless it says otherwise
  rd.num(j, "enabled", ch.enabled, path);
  SynthMode mode = ch.mode;
  rd.enumValue(j, "mode", mode, isValidSynthMode, synthModeFromName, path);
  ch.setMode(mode);
  auto prm = j.find("params");
  if (prm != j.end()) {
    readParams(rd, *prm, *modeOps(ch.mode).layout, ch.params.data(), kMaxModeParams, path + ".params");
  }
  // v0.98.2: AUTO GATE is on for a new VOCODER, but a patch (or card) written
  // before it existed has no "gate_auto" and keeps the fixed GATE it was made
  // with, so that it sounds as it did.
  if (ch.mode == SynthMode::Vocoder && !(prm != j.end() && prm->is_object() && prm->contains("gate_auto")))
    ch.params[static_cast<size_t>(vocoder::gateAutoParam())] = 0.0f;
  rd.num(j, "level", ch.level, path);
  rd.num(j, "pan", ch.pan, path);
  rd.num(j, "mute", ch.mute, path);
  rd.num(j, "transpose", ch.transpose, path);
  rd.num(j, "fine", ch.fine, path);
  // v0.99.13: per-channel key / velocity split and fixed pitch (read via signed
  // int so negative numbers clamp cleanly instead of wrapping uint8_t).
  auto readU8 = [&](const char* key, uint8_t& out, int lo, int hi) {
    int tmp = static_cast<int>(out);
    rd.num(j, key, tmp, path);
    out = static_cast<uint8_t>(std::clamp(tmp, lo, hi));
  };
  readU8("key_low", ch.keyLow, 0, 127);
  readU8("key_high", ch.keyHigh, 0, 127);
  readU8("key_fade_lo", ch.keyFadeLo, 0, 24);
  readU8("key_fade_hi", ch.keyFadeHi, 0, 24);
  readU8("vel_low", ch.velLow, 1, 127);
  readU8("vel_high", ch.velHigh, 1, 127);
  readU8("vel_fade_lo", ch.velFadeLo, 0, 64);
  readU8("vel_fade_hi", ch.velFadeHi, 0, 64);
  rd.num(j, "key_track", ch.keyTrack, path);
  readU8("fixed_note", ch.fixedNote, 0, 127);
  auto slots = j.find("slots");
  if (slots != j.end() && slots->is_array()) {
    for (size_t i = 0; i < slots->size() && i < ch.slots.size(); ++i) {
      const json& sj = (*slots)[i];
      const std::string sp = path + ".slots[" + std::to_string(i) + "]";
      if (!sj.is_object()) continue;
      ProcType t = ProcType::Off;
      rd.enumValue(sj, "type", t, isValidProcType, procTypeFromName, sp);
      ch.slots[i].setType(t);
      auto sprm = sj.find("params");
      if (sprm != sj.end()) {
        readParams(rd, *sprm, *procOps(t).layout, ch.slots[i].params.data(), kMaxProcParams,
                   sp + ".params");
      }
      auto cv = sj.find("curve");  // v0.99.7: [[x, db], ...]
      if (cv != sj.end()) readCurve(rd, *cv, ch.slots[i].curve, sp + ".curve");
    }
  }
  auto amp = j.find("amp");
  if (amp != j.end() && amp->is_object()) {
    rd.num(*amp, "vel_sens", ch.amp.velSens, path + ".amp");
    rd.num(*amp, "pan", ch.amp.pan, path + ".amp");
    auto env = amp->find("env");
    if (env != amp->end()) readEnvelope(rd, *env, ch.amp.env, path + ".amp.env");
  }
}

json writeChannel(const ChannelPatch& ch) {
  json j;
  j["enabled"] = ch.enabled;
  j["mode"] = static_cast<int>(ch.mode);
  j["params"] = writeParams(*modeOps(ch.mode).layout, ch.params.data());
  j["level"] = ch.level;
  j["pan"] = ch.pan;
  j["mute"] = ch.mute;
  j["transpose"] = ch.transpose;
  j["fine"] = ch.fine;
  // v0.99.13: write split and fixed-pitch keys only when they differ from defaults
  // so existing patches and cards stay compatible without bumping kCardFormat.
  if (ch.keyLow != 0) j["key_low"] = ch.keyLow;
  if (ch.keyHigh != 127) j["key_high"] = ch.keyHigh;
  if (ch.keyFadeLo != 0) j["key_fade_lo"] = ch.keyFadeLo;
  if (ch.keyFadeHi != 0) j["key_fade_hi"] = ch.keyFadeHi;
  if (ch.velLow != 1) j["vel_low"] = ch.velLow;
  if (ch.velHigh != 127) j["vel_high"] = ch.velHigh;
  if (ch.velFadeLo != 0) j["vel_fade_lo"] = ch.velFadeLo;
  if (ch.velFadeHi != 0) j["vel_fade_hi"] = ch.velFadeHi;
  if (!ch.keyTrack) j["key_track"] = false;
  if (ch.fixedNote != 60) j["fixed_note"] = ch.fixedNote;
  json slots = json::array();
  for (const ProcSlotPatch& s : ch.slots) {
    json sj;
    sj["type"] = static_cast<int>(s.type);
    sj["params"] = writeParams(*procOps(s.type).layout, s.params.data());
    if (!curveIsDefault(s.curve)) sj["curve"] = writeCurve(s.curve);  // v0.99.7
    slots.push_back(sj);
  }
  j["slots"] = slots;
  j["amp"] = {{"vel_sens", ch.amp.velSens}, {"pan", ch.amp.pan}, {"env", writeEnvelope(ch.amp.env)}};
  return j;
}

void readLfo(Reader& rd, const json& j, LfoPatch& l, const std::string& path) {
  if (!j.is_object()) return;
  rd.enumValue(j, "wave", l.wave, isValidLfoWave, lfoWaveFromName, path);
  rd.num(j, "user_wave", l.userWave, path);
  rd.num(j, "rate_hz", l.rateHz, path);
  rd.num(j, "sync", l.sync, path);
  rd.num(j, "sync_beats", l.syncBeats, path);
  rd.num(j, "phase", l.phase, path);
  rd.num(j, "key_restart", l.keyRestart, path);
  rd.num(j, "fade_ms", l.fadeMs, path);
  rd.num(j, "poly", l.poly, path);
}

json writeLfo(const LfoPatch& l) {
  return json{{"wave", static_cast<int>(l.wave)}, {"user_wave", l.userWave}, {"rate_hz", l.rateHz},
              {"sync", l.sync},  {"sync_beats", l.syncBeats}, {"phase", l.phase},
              {"key_restart", l.keyRestart}, {"fade_ms", l.fadeMs}, {"poly", l.poly}};
}

// --- develop settings (v0.76, SPEC 11.1) --------------------------------------

struct DevelopFloat {
  const char* key;
  float DevelopSettings::*member;
};
const DevelopFloat kDevelopFloats[] = {
    {"temp", &DevelopSettings::temp},
    {"tint", &DevelopSettings::tint},
    {"exposure", &DevelopSettings::exposure},
    {"contrast", &DevelopSettings::contrast},
    {"highlights", &DevelopSettings::highlights},
    {"shadows", &DevelopSettings::shadows},
    {"whites", &DevelopSettings::whites},
    {"blacks", &DevelopSettings::blacks},
    {"texture", &DevelopSettings::texture},
    {"clarity", &DevelopSettings::clarity},
    {"dehaze", &DevelopSettings::dehaze},
    {"vibrance", &DevelopSettings::vibrance},
    {"saturation", &DevelopSettings::saturation},
    {"sharpen_amount", &DevelopSettings::sharpenAmount},
    {"sharpen_radius", &DevelopSettings::sharpenRadius},
    {"sharpen_detail", &DevelopSettings::sharpenDetail},
    {"sharpen_masking", &DevelopSettings::sharpenMasking},
    {"noise_luminance", &DevelopSettings::noiseLuminance},
    {"noise_color", &DevelopSettings::noiseColor},
    {"vignette_amount", &DevelopSettings::vignetteAmount},
    {"vignette_midpoint", &DevelopSettings::vignetteMidpoint},
    {"vignette_feather", &DevelopSettings::vignetteFeather},
    {"grain_amount", &DevelopSettings::grainAmount},
    {"grain_size", &DevelopSettings::grainSize},
    {"grain_roughness", &DevelopSettings::grainRoughness},
    {"crop_left", &DevelopSettings::cropLeft},
    {"crop_right", &DevelopSettings::cropRight},
    {"crop_top", &DevelopSettings::cropTop},
    {"crop_bottom", &DevelopSettings::cropBottom},
    {"blur", &DevelopSettings::blur},
};

// Applies the keys present in `j` onto `d` (missing keys keep their values).
void readDevelop(Reader& rd, const json& j, DevelopSettings& d, const std::string& path) {
  for (const DevelopFloat& f : kDevelopFloats) rd.num(j, f.key, d.*f.member, path);
  rd.num(j, "flip_horizontal", d.flipHorizontal, path);
  rd.num(j, "flip_vertical", d.flipVertical, path);
  rd.enumValue(j, "sharpen_direction", d.sharpenDirection, isValidDevelopDirection,
               tableLookup<DevelopDirection>(OG_TABLE(kDirectionNames)), path);
  rd.enumValue(j, "blur_direction", d.blurDirection, isValidDevelopDirection,
               tableLookup<DevelopDirection>(OG_TABLE(kDirectionNames)), path);
  auto tc = j.find("tone_curve");
  if (tc != j.end()) {
    // [[x, y], ...], input / output 0..255.
    DevelopSettings c;
    int n = 0;
    if (tc->is_array()) {
      for (const json& pt : *tc) {
        if (n >= kToneCurveMaxPoints) {
          rd.warn(path + ".tone_curve", "more than 16 points, rest ignored");
          break;
        }
        if (!pt.is_array() || pt.size() != 2 || !pt[0].is_number() || !pt[1].is_number()) {
          rd.warn(path + ".tone_curve", "point is not [x, y], ignored");
          continue;
        }
        c.curve[static_cast<size_t>(n++)] = {pt[0].get<float>(), pt[1].get<float>()};
      }
    }
    if (n >= 2) {
      d.curve = c.curve;
      d.curvePoints = n;
    } else {
      rd.warn(path + ".tone_curve", "needs at least 2 points, ignored");
    }
  }
}

// Only the values that differ from the defaults.
json writeDevelop(const DevelopSettings& d) {
  const DevelopSettings def;
  json o = json::object();
  for (const DevelopFloat& f : kDevelopFloats) {
    if (d.*f.member != def.*f.member) o[f.key] = d.*f.member;
  }
  if (d.flipHorizontal) o["flip_horizontal"] = true;
  if (d.flipVertical) o["flip_vertical"] = true;
  if (d.sharpenDirection != def.sharpenDirection) o["sharpen_direction"] = static_cast<int>(d.sharpenDirection);
  if (d.blurDirection != def.blurDirection) o["blur_direction"] = static_cast<int>(d.blurDirection);
  bool curveDefault = d.curvePoints == def.curvePoints;
  for (int i = 0; curveDefault && i < d.curvePoints; ++i) {
    curveDefault = d.curve[static_cast<size_t>(i)].x == def.curve[static_cast<size_t>(i)].x &&
                   d.curve[static_cast<size_t>(i)].y == def.curve[static_cast<size_t>(i)].y;
  }
  if (!curveDefault) {
    json pts = json::array();
    for (int i = 0; i < d.curvePoints; ++i) {
      pts.push_back({d.curve[static_cast<size_t>(i)].x, d.curve[static_cast<size_t>(i)].y});
    }
    o["tone_curve"] = pts;
  }
  return o;
}

}  // namespace

PatchIoResult developFromJson(const std::string& text, DevelopSettings& out) {
  PatchIoResult res;
  json j = json::parse(text, nullptr, false, true);
  if (j.is_discarded() || !j.is_object()) {
    res.error = "develop settings must be a JSON object";
    return res;
  }
  try {
    Reader rd(res.warnings);
    DevelopSettings d = out;
    readDevelop(rd, j, d, "develop");
    sanitize(d);
    out = d;
    res.ok = true;
  } catch (const std::exception& e) {
    res.error = std::string("develop read error: ") + e.what();
  }
  return res;
}

std::string developToJson(const DevelopSettings& d, int indent) { return writeDevelop(d).dump(indent); }

bool isDevelopKey(const std::string& key) {
  for (const DevelopFloat& f : kDevelopFloats) {
    if (key == f.key) return true;
  }
  return key == "flip_horizontal" || key == "flip_vertical" || key == "sharpen_direction" ||
         key == "blur_direction" || key == "tone_curve";
}

PatchIoResult patchFromJson(const std::string& text, Patch& out) {
  PatchIoResult res;
  json j = json::parse(text, nullptr, false, true);
  if (j.is_discarded()) {
    res.error = "invalid JSON";
    return res;
  }
  if (!j.is_object()) {
    res.error = "patch must be a JSON object";
    return res;
  }
  try {
    Reader rd(res.warnings);
    Patch p;
    int format = 0;
    rd.num(j, "format", format, "patch");
    if (format <= 0) {
      res.error = "missing \"format\"";
      return res;
    }
    if (format > config::kPatchFormat) {
      rd.warn("patch.format", "newer format " + std::to_string(format) +
                                  " than supported " + std::to_string(config::kPatchFormat));
    }
    auto name = j.find("name");
    if (name != j.end() && name->is_string()) p.setName(name->get<std::string>().c_str());

    auto v = j.find("voice");
    if (v != j.end() && v->is_object()) {
      rd.num(*v, "voices", p.voice.voices, "voice");
      rd.enumValue(*v, "mono_mode", p.voice.monoMode, isValidMonoMode,
                   tableLookup<MonoMode>(OG_TABLE(kMonoNames)), "voice");
      // "porta_mode", "porta_time_ms" and "bend_range" (format 1) are
      // performance settings now (SPEC 19 decision 4): ignored on purpose.
    }
    auto ma = j.find("master_adsr");
    if (ma != j.end() && ma->is_object()) {
      rd.num(*ma, "a", p.masterAdsr.attack, "master_adsr");
      rd.num(*ma, "d", p.masterAdsr.decay, "master_adsr");
      rd.num(*ma, "s", p.masterAdsr.sustain, "master_adsr");
      rd.num(*ma, "r", p.masterAdsr.release, "master_adsr");
    }
    if (format == 1) {
      // Format 1 had no fixed master headroom and a default gain of -6 dB.
      // Since v0.2 the engine applies -6 dB itself (SPEC 19 decision 1), so
      // the stored gain is raised by 6 dB to keep the same output level.
      float g = -6.0f;
      rd.num(j, "gain_db", g, "patch");
      p.gainDb = g + 6.0f;
    } else {
      rd.num(j, "gain_db", p.gainDb, "patch");
    }
    rd.num(j, "seed", p.seed, "patch");

    auto chs = j.find("channels");
    if (chs != j.end() && chs->is_array()) {
      if (chs->size() > p.channels.size()) rd.warn("channels", "more than 3 channels, rest ignored");
      for (size_t i = 0; i < chs->size() && i < p.channels.size(); ++i) {
        readChannel(rd, (*chs)[i], p.channels[i], "channels[" + std::to_string(i) + "]");
      }
    }
    auto envs = j.find("envelopes");
    if (envs != j.end() && envs->is_array()) {
      for (size_t i = 0; i < envs->size() && i < p.envelopes.size(); ++i) {
        if ((*envs)[i].is_null()) continue;
        readEnvelope(rd, (*envs)[i], p.envelopes[i], "envelopes[" + std::to_string(i) + "]");
      }
    }
    auto lfos = j.find("lfos");
    if (lfos != j.end() && lfos->is_array()) {
      for (size_t i = 0; i < lfos->size() && i < p.lfos.size(); ++i) {
        readLfo(rd, (*lfos)[i], p.lfos[i], "lfos[" + std::to_string(i) + "]");
      }
    }
    auto waves = j.find("waves");
    if (waves != j.end() && waves->is_array()) {
      for (size_t i = 0; i < waves->size() && i < p.waves.size(); ++i) {
        if ((*waves)[i].is_string() && !p.waves[i].set((*waves)[i].get<std::string>().c_str()))
          rd.warn("waves[" + std::to_string(i) + "]", "path too long (127 bytes at most), left empty");
      }
    }
    auto smp = j.find("samples");
    if (smp != j.end() && smp->is_array()) {
      size_t next = 0;
      for (size_t k = 0; k < smp->size(); ++k) {
        const json& sj = (*smp)[k];
        const std::string sp = "samples[" + std::to_string(k) + "]";
        if (!sj.is_object()) continue;
        size_t slot = next;
        auto si = sj.find("slot");
        if (si != sj.end() && si->is_number_integer()) slot = si->get<size_t>();
        if (slot >= p.samples.size()) {
          rd.warn(sp, "slot out of range, ignored");
          continue;
        }
        SampleSlot& z = p.samples[slot];
        auto src = sj.find("source");
        if (src != sj.end() && src->is_string() && !z.set(src->get<std::string>().c_str()))
          rd.warn(sp, "path too long (127 bytes at most), left empty");
        rd.num(sj, "root", z.root, sp);
        rd.num(sj, "low", z.lowKey, sp);
        rd.num(sj, "high", z.highKey, sp);
        rd.num(sj, "vel_low", z.lowVel, sp);
        rd.num(sj, "vel_high", z.highVel, sp);
        rd.num(sj, "group", z.group, sp);
        rd.num(sj, "fine", z.fine, sp);
        rd.num(sj, "gain_db", z.gainDb, sp);
        next = slot + 1;
      }
    }
    auto fxj = j.find("fx");
    if (fxj != j.end() && fxj->is_object()) {
      for (auto it = fxj->begin(); it != fxj->end(); ++it) {
        int t = -1;
        for (int k = 0; k < kFxCount; ++k) {
          if (it.key() == fxName(static_cast<FxType>(k))) t = k;
        }
        if (t < 0) {
          rd.warn("fx." + it.key(), "unknown FX, ignored");
          continue;
        }
        readParams(rd, it.value(), fxLayout(static_cast<FxType>(t)), p.fx.units[static_cast<size_t>(t)].params.data(),
                   kMaxFxParams, "fx." + it.key());
      }
    }
    auto lyr = j.find("lyrics");  // v0.80
    if (lyr != j.end() && lyr->is_object()) {
      auto txt = lyr->find("text");
      if (txt != lyr->end() && txt->is_string()) {
        const std::string t = txt->get<std::string>();
        std::vector<std::string> errs;
        std::array<Syllable, kMaxSyllables> tmp;
        parseLyrics(t.c_str(), tmp, &errs);
        for (const std::string& e : errs) rd.warn("lyrics.text", e);
        p.lyrics.setText(t.c_str());
      }
      rd.enumValue(*lyr, "end", p.lyrics.end, isValidLyricsEnd,
                   tableLookup<LyricsEnd>(OG_TABLE(kLyricsEndNames)), "lyrics");
    }
    auto groups = j.find("sample_groups");  // v0.98.8.3: the groups' names (tape sets)
    if (groups != j.end() && groups->is_array()) {
      for (size_t g = 0; g < groups->size() && g < p.groupNames.size(); ++g) {
        const json& gj = (*groups)[g];
        if (gj.is_object() && gj.contains("name") && gj["name"].is_string())
          p.setGroupName(static_cast<int>(g), gj["name"].get<std::string>().c_str());
      }
    }
    auto perf = j.find("perf");  // v0.98.4: scale lock and chord mode (SPEC 10.4)
    if (perf != j.end() && perf->is_object()) {
      auto kj = perf->find("key");
      if (kj != perf->end() && kj->is_object()) {
        KeySettings& k = p.key;
        const std::string kp = "perf.key";
        auto byNumber = [](const char*, auto&) { return false; };
        rd.enumValue(*kj, "lock", k.lock, isValidScaleLock, byNumber, kp);
        rd.enumValue(*kj, "rows", k.rows, isValidKeyRows, byNumber, kp);
        rd.num(*kj, "root", k.root, kp);
        auto sc = kj->find("scale");
        if (sc != kj->end()) {
          int v = -1;
          if (sc->is_string()) v = scaleFromAlias(sc->get<std::string>().c_str());
          else if (sc->is_number_integer()) v = sc->get<int>();
          if (v >= 0 && v < kScaleCount) k.scale = v;
          else rd.warn(kp + ".scale", "unknown scale, default used");
        }
        rd.enumValue(*kj, "chord", k.chord, isValidChordMode, byNumber, kp);
        rd.num(*kj, "notes", k.notes, kp);
        rd.enumValue(*kj, "chord_type", k.type, isValidChordType, byNumber, kp);
        rd.enumValue(*kj, "voicing", k.voicing, isValidVoicing, byNumber, kp);
        rd.num(*kj, "voice_leading", k.voiceLeading, kp);
        rd.num(*kj, "strum_ms", k.strumMs, kp);
        rd.enumValue(*kj, "strum_dir", k.strumDir, isValidStrumDir, byNumber, kp);
        auto mem = kj->find("memory");
        if (mem != kj->end() && mem->is_array()) {
          k.memoryCount = 0;
          for (const json& m : *mem)
            if (m.is_number() && k.memoryCount < kChordMaxNotes)
              k.memory[static_cast<size_t>(k.memoryCount++)] = static_cast<int8_t>(std::clamp(static_cast<int>(m.get<double>()), 0, 48));
        }
        sanitize(k);
      }
    }
    auto imgs = j.find("images");
    if (imgs != j.end() && imgs->is_array()) {
      for (size_t i = 0; i < imgs->size() && i < p.images.size(); ++i) {
        const json& ij = (*imgs)[i];
        if (ij.is_string()) {
          if (!p.images[i].set(ij.get<std::string>().c_str())) rd.warn("images[" + std::to_string(i) + "]", "path too long (127 bytes at most), left empty");
        } else if (ij.is_object()) {
          // v0.76: {"source": "...", "develop": {...}}
          auto src = ij.find("source");
          if (src != ij.end() && src->is_string() && !p.images[i].set(src->get<std::string>().c_str()))
            rd.warn("images[" + std::to_string(i) + "]", "path too long (127 bytes at most), left empty");
          auto dv = ij.find("develop");
          if (dv != ij.end() && dv->is_object()) {
            readDevelop(rd, *dv, p.images[i].develop, "images[" + std::to_string(i) + "].develop");
          }
        }
      }
    }
    auto tbl = j.find("tables");
    if (tbl != j.end() && tbl->is_array()) {
      size_t next = 0;
      for (size_t k = 0; k < tbl->size(); ++k) {
        const json& tj = (*tbl)[k];
        const std::string tp = "tables[" + std::to_string(k) + "]";
        if (!tj.is_object()) continue;
        size_t slot = next;
        auto si = tj.find("slot");
        if (si != tj.end() && si->is_number_integer()) slot = si->get<size_t>();
        if (slot >= p.tables.size()) {
          rd.warn(tp, "slot out of range, ignored");
          continue;
        }
        TableSlot& t = p.tables[slot];
        auto src = tj.find("source");
        if (src != tj.end() && src->is_string() && !t.set(src->get<std::string>().c_str()))
          rd.warn(tp, "path too long (127 bytes at most), left empty");
        rd.num(tj, "rows", t.rows, tp);
        rd.num(tj, "dc_remove", t.dcRemove, tp);
        rd.enumValue(tj, "normalize", t.normalize, isValidTableNormalize,
                     tableLookup<TableNormalize>(OG_TABLE(kNormalizeNames)), tp);
        next = slot + 1;
      }
    }
    auto mx = j.find("matrix");
    if (mx != j.end() && mx->is_array()) {
      size_t next = 0;
      for (size_t k = 0; k < mx->size(); ++k) {
        const json& mj = (*mx)[k];
        const std::string mp = "matrix[" + std::to_string(k) + "]";
        if (!mj.is_object()) continue;
        size_t slot = next;
        auto si = mj.find("slot");
        if (si != mj.end() && si->is_number_integer()) slot = si->get<size_t>();
        if (slot >= p.matrix.size()) {
          rd.warn(mp, "slot out of range, ignored");
          continue;
        }
        ModSlot& m = p.matrix[slot];
        rd.enumValue(mj, "src", m.source, isValidModSource, modSourceFromName, mp);
        rd.enumValue(mj, "dest", m.dest, isValidModDest, modDestFromName, mp);
        rd.enumValue(mj, "via", m.via, isValidModSource, modSourceFromName, mp);
        rd.num(mj, "amount", m.amount, mp);
        rd.num(mj, "src_cc", m.sourceCc, mp);
        rd.num(mj, "via_cc", m.viaCc, mp);
        next = slot + 1;
      }
    }
    sanitize(p);
    out = p;
    res.ok = true;
  } catch (const std::exception& e) {
    res.error = std::string("patch read error: ") + e.what();
  }
  return res;
}

std::string patchToJson(const Patch& p, int indent) {
  json j;
  j["format"] = config::kPatchFormat;
  j["name"] = std::string(p.name.data());
  j["voice"] = {{"voices", p.voice.voices}, {"mono_mode", static_cast<int>(p.voice.monoMode)}};
  j["master_adsr"] = {{"a", p.masterAdsr.attack},
                      {"d", p.masterAdsr.decay},
                      {"s", p.masterAdsr.sustain},
                      {"r", p.masterAdsr.release}};
  j["gain_db"] = p.gainDb;
  j["seed"] = p.seed;
  json chs = json::array();
  for (const ChannelPatch& ch : p.channels) chs.push_back(writeChannel(ch));
  j["channels"] = chs;
  json envs = json::array();
  for (const EnvelopeDef& e : p.envelopes) envs.push_back(writeEnvelope(e));
  j["envelopes"] = envs;
  json lfos = json::array();
  for (const LfoPatch& l : p.lfos) lfos.push_back(writeLfo(l));
  j["lfos"] = lfos;
  json waves = json::array();
  for (const WaveSlot& w : p.waves) waves.push_back(std::string(w.source.data()));
  j["waves"] = waves;
  json mx = json::array();
  for (size_t i = 0; i < p.matrix.size(); ++i) {
    const ModSlot& m = p.matrix[i];
    if (m.source == ModSource::None && m.dest == ModDest::None) continue;
    json mj = {{"slot", i},
               {"src", static_cast<int>(m.source)},
               {"dest", static_cast<int>(m.dest)},
               {"amount", m.amount},
               {"via", static_cast<int>(m.via)}};
    if (m.source == ModSource::MidiCC) mj["src_cc"] = m.sourceCc;
    if (m.via == ModSource::MidiCC) mj["via_cc"] = m.viaCc;
    mx.push_back(mj);
  }
  j["matrix"] = mx;
  json smp = json::array();
  for (size_t i = 0; i < p.samples.size(); ++i) {
    const SampleSlot& z = p.samples[i];
    if (z.empty()) continue;
    smp.push_back({{"slot", i},
                   {"source", std::string(z.source.data())},
                   {"root", z.root},
                   {"low", z.lowKey},
                   {"high", z.highKey},
                   {"vel_low", z.lowVel},
                   {"vel_high", z.highVel},
                   {"group", z.group},
                   {"fine", z.fine},
                   {"gain_db", z.gainDb}});
  }
  j["samples"] = smp;
  json tbl = json::array();
  for (size_t i = 0; i < p.tables.size(); ++i) {
    const TableSlot& t = p.tables[i];
    if (t.empty()) continue;
    tbl.push_back({{"slot", i},
                   {"source", std::string(t.source.data())},
                   {"rows", t.rows},
                   {"dc_remove", t.dcRemove},
                   {"normalize", static_cast<int>(t.normalize)}});
  }
  j["tables"] = tbl;
  json imgs = json::array();
  for (const ImageSlot& im : p.images) {
    // A plain file name unless the slot has develop settings (v0.76).
    if (im.develop == DevelopSettings{}) {
      imgs.push_back(std::string(im.source.data()));
    } else {
      imgs.push_back({{"source", std::string(im.source.data())}, {"develop", writeDevelop(im.develop)}});
    }
  }
  j["images"] = imgs;
  json fx = json::object();
  for (int t = 0; t < kFxCount; ++t) {
    const FxType ft = static_cast<FxType>(t);
    fx[fxName(ft)] = writeParams(fxLayout(ft), p.fx.units[static_cast<size_t>(t)].params.data());
  }
  j["fx"] = fx;
  j["lyrics"] = {{"text", std::string(p.lyrics.text.data())}, {"end", static_cast<int>(p.lyrics.end)}};
  {  // v0.98.8.3: written only when a group has a name (older patches stay as they were)
    bool any = false;
    json groups = json::array();
    for (int g = 0; g < kNumSampleGroups; ++g) {
      const std::string n = p.groupName(g);
      any = any || !n.empty();
      groups.push_back({{"name", n}});
    }
    if (any) j["sample_groups"] = groups;
  }
  {  // v0.98.4: scale lock and chord mode (SPEC 10.4); enums by number (append-only)
    const KeySettings& k = p.key;
    json mem = json::array();
    for (int i = 0; i < k.memoryCount; ++i) mem.push_back(static_cast<int>(k.memory[static_cast<size_t>(i)]));
    j["perf"] = {{"key",
                  {{"lock", static_cast<int>(k.lock)},
                   {"rows", static_cast<int>(k.rows)},
                   {"root", k.root},
                   {"scale", std::string(scaleAt(k.scale).name)},
                   {"chord", static_cast<int>(k.chord)},
                   {"notes", k.notes},
                   {"chord_type", static_cast<int>(k.type)},  // not "type" (the card keeps "type" keys)
                   {"voicing", static_cast<int>(k.voicing)},
                   {"voice_leading", k.voiceLeading},
                   {"strum_ms", k.strumMs},
                   {"strum_dir", static_cast<int>(k.strumDir)},
                   {"memory", mem}}}};
  }
  return j.dump(indent, ' ', false, json::error_handler_t::replace) + "\n";
}

PatchIoResult loadPatchFile(const std::string& path, Patch& out) {
  PatchIoResult res;
  std::string text;
  if (!readTextFile(path, text, &res.error)) return res;
  return patchFromJson(text, out);
}

bool savePatchFile(const std::string& path, const Patch& p, std::string* error) {
  return writeFileAtomic(path, patchToJson(p), error);
}

}  // namespace og
