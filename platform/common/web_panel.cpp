// ORIGENESIS Web Editor PANEL backend and bidirectional SSE sync (v0.99.1, SPEC 13).
// - Derives parameter schemas directly from engine ParamLayout tables (modes,
//   slots, AMP/Master ADSR, LFO, master FX) plus shared ui/panel_meta descriptors
//   (grouping, primary knobs, conditional visibility, ARP/GLITCH) so Web and
//   device UI never drift.
// - Never touches Engine or Synth from HTTP worker threads: continuous edits go
//   into a latest-wins coalescing map drained on the UI thread in pumpUi(), while
//   structural edits (channel mode / slot type / swap) use dispatchToUi().
// - Debounces PERF settings/pattern disk persistence (400 ms idle or explicit
//   commit on pointer release) while applying audio changes immediately.
// - Diffs Synth against PanelSnap on the UI thread and broadcasts throttled
//   (~20 Hz max) delta SSE events ("param") tagged with edit source and sequence
//   so browser drag avoids echo jitter while honoring last-write-wins.
#include "web_server.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <unordered_set>

#include "config.h"
#include "core/amp_params.h"
#include "core/lyrics.h"
#include "lyrics_en.h"
#include "core/mod_edit.h"
#include "core/mode_order.h"
#include "core/params.h"
#include "core/resources.h"
#include "core/scales.h"
#include "fx/fx_params.h"
#include "image_write.h"
#include "material.h"
#include "mod.h"
#include "modes/additive.h"
#include "modes/fm.h"
#include "modes/grand.h"
#include "modes/modal.h"
#include "modes/mode.h"
#include "modes/vocoder.h"
#include "panel_meta.h"
#include "paths.h"
#include "perform/key_chord.h"
#include "perform/looper.h"
#include "perform/perform_types.h"
#include "perform/step_presets.h"
#include "perform/tape_stop.h"
#include "pitch.h"
#include "proc/proc.h"
#include "tapeset.h"
#include "web_json.h"
#include "web_security.h"
#include "viz_data.h"

namespace og::platform {
namespace {

using json = nlohmann::json;

const char* kindName(og::ParamKind k) {
  switch (k) {
    case og::ParamKind::Float: return "float";
    case og::ParamKind::Int: return "int";
    case og::ParamKind::Enum: return "enum";
    case og::ParamKind::Bool: return "bool";
    case og::ParamKind::EnvRef: return "env";
    case og::ParamKind::WaveRef: return "wave";
  }
  return "float";
}

const char* unitName(og::ParamUnit u) {
  switch (u) {
    case og::ParamUnit::None: return "none";
    case og::ParamUnit::Hz: return "hz";
    case og::ParamUnit::Ms: return "ms";
    case og::ParamUnit::Semi: return "semi";
    case og::ParamUnit::Cent: return "cent";
    case og::ParamUnit::Db: return "db";
    case og::ParamUnit::Percent: return "percent";
    case og::ParamUnit::Ratio: return "ratio";
    case og::ParamUnit::Number1: return "number1";
    case og::ParamUnit::Note: return "note";
  }
  return "none";
}

std::string upperEnumName(const char* raw) {
  std::string s = raw ? raw : "?";
  for (char& ch : s) {
    ch = ch == '_' ? ' ' : static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
  }
  return s;
}

json serializeParamDesc(int idx, const og::ParamDesc& d, const std::string* labelOverride = nullptr,
                        const char* unitOverride = nullptr, int displayOffset = 0, bool forceBipolar = false) {
  json j;
  j["i"] = idx;
  j["k"] = d.key;
  j["l"] = labelOverride ? *labelOverride : og::paramLabel(d);
  j["kind"] = kindName(d.kind);
  j["min"] = d.min;
  j["max"] = d.max;
  j["def"] = d.def;
  j["scale"] = (d.scale == og::ParamScale::Log) ? "log" : "linear";
  j["unit"] = unitOverride ? unitOverride : unitName(og::paramUnit(d));
  if (d.step > 0.0f) j["step"] = d.step;
  if (d.bigStep > 0.0f) j["bigStep"] = d.bigStep;
  if (d.kind == og::ParamKind::Enum && d.names && d.nameCount > 0) {
    json names = json::array();
    for (int n = 0; n < d.nameCount; ++n) names.push_back(upperEnumName(d.names[n]));
    j["names"] = std::move(names);
  }
  if (d.zeroName) {
    j["zeroName"] = d.zeroName;
    j["zeroGap"] = d.zeroGap;
  }
  if (d.transient) j["transient"] = true;
  if (forceBipolar || (d.min < 0.0f && d.max > 0.0f)) j["bipolar"] = true;
  if (displayOffset != 0) j["offset"] = displayOffset;
  return j;
}

const char* visOpName(og::ui::PanelVisibilityRule::Op op) {
  using Op = og::ui::PanelVisibilityRule::Op;
  switch (op) {
    case Op::Eq: return "eq";
    case Op::Neq: return "neq";
    case Op::Gte: return "gte";
    case Op::Lt: return "lt";
  }
  return "eq";
}

json serializeSectionMeta(const og::ParamLayout& lay, const og::ui::PanelSectionMeta& meta, int maxPrimary) {
  json out;
  json primary = json::array();
  for (const char* k : meta.primary) {
    const int idx = lay.find(k);
    if (idx >= 0) primary.push_back(idx);
  }
  if (primary.empty()) {
    for (int i = 0; i < lay.count && i < maxPrimary; ++i) primary.push_back(i);
  }
  out["primary"] = std::move(primary);

  std::vector<bool> seen(static_cast<size_t>(lay.count), false);
  json groups = json::array();
  for (const auto& g : meta.groups) {
    json idxs = json::array();
    for (const char* k : g.keys) {
      const int idx = lay.find(k);
      if (idx >= 0 && !seen[static_cast<size_t>(idx)]) {
        idxs.push_back(idx);
        seen[static_cast<size_t>(idx)] = true;
      }
    }
    if (!idxs.empty()) {
      groups.push_back({{"id", g.id}, {"label", g.label}, {"params", std::move(idxs)}});
    }
  }
  // Guarantee every parameter in ParamLayout is exposed even if newly added.
  json leftover = json::array();
  for (int i = 0; i < lay.count; ++i) {
    if (!seen[static_cast<size_t>(i)]) leftover.push_back(i);
  }
  if (!leftover.empty()) {
    groups.push_back({{"id", "other"}, {"label", "OTHER"}, {"params", std::move(leftover)}});
  }
  out["groups"] = std::move(groups);

  json rules = json::array();
  for (const auto& r : meta.rules) {
    const int pi = lay.find(r.paramKey);
    const int di = lay.find(r.depKey);
    if (pi >= 0 && di >= 0) {
      rules.push_back({{"p", pi}, {"dep", di}, {"op", visOpName(r.op)}, {"val", r.value}});
    }
  }
  if (!rules.empty()) out["rules"] = std::move(rules);
  return out;
}

std::string buildPanelSchemaJson() {
  json root;
  root["ok"] = true;

  // The synthesis modes, by number (a patch's mode is the index here) ...
  json modes = json::array();
  for (int m = 0; m < og::kSynthModeCount; ++m) {
    const auto sm = static_cast<og::SynthMode>(m);
    const og::ModeOps& ops = og::modeOps(sm);
    const og::ParamLayout& lay = *ops.layout;
    json mj;
    mj["id"] = m;
    mj["key"] = ops.name ? ops.name : "";
    mj["name"] = (sm == og::SynthMode::Vector) ? "VECTOR" : og::ui::modeShortName(sm);
    json plist = json::array();
    for (int i = 0; i < lay.count; ++i) {
      plist.push_back(serializeParamDesc(i, lay.params[i]));
    }
    mj["params"] = std::move(plist);
    const json meta = serializeSectionMeta(lay, og::ui::modePanelMeta(sm), 8);
    mj["primary"] = meta["primary"];
    mj["groups"] = meta["groups"];
    if (meta.contains("rules")) mj["rules"] = meta["rules"];

    // Short primary card labels for compact FM / VECTOR display.
    if (sm == og::SynthMode::FM) {
      json pl = json::object();
      auto addPl = [&](const char* key, const char* lbl) {
        const int idx = lay.find(key);
        if (idx >= 0) pl[std::to_string(idx)] = lbl;
      };
      addPl("op1_level", "OP1 LVL");
      addPl("op2_ratio", "OP2 RAT");
      addPl("op2_level", "OP2 LVL");
      addPl("op3_level", "OP3 LVL");
      addPl("pitch_env_depth", "P.ENV");
      mj["primaryLabels"] = std::move(pl);
    } else if (sm == og::SynthMode::Vector) {
      json pl = json::object();
      auto addPl = [&](const char* key, const char* lbl) {
        const int idx = lay.find(key);
        if (idx >= 0) pl[std::to_string(idx)] = lbl;
      };
      addPl("a_wave", "A");
      addPl("b_wave", "B");
      addPl("c_wave", "C");
      addPl("d_wave", "D");
      mj["primaryLabels"] = std::move(pl);
    }
    modes.push_back(std::move(mj));
  }
  root["modes"] = std::move(modes);
  // ... and the numbers in the order the lists show them.
  json order = json::array();
  for (const og::SynthMode m : og::kModeOrder) order.push_back(static_cast<int>(m));
  root["modeOrder"] = std::move(order);

  // 7 Processing Slot Types (Off + 6 types)
  json slots = json::array();
  for (int t = 0; t < og::kProcTypeCount; ++t) {
    const auto pt = static_cast<og::ProcType>(t);
    const og::ProcOps& ops = og::procOps(pt);
    const og::ParamLayout& lay = *ops.layout;
    json sj;
    sj["id"] = t;
    sj["key"] = ops.name ? ops.name : "";
    sj["name"] = og::ui::procShortName(pt);
    json plist = json::array();
    for (int i = 0; i < lay.count; ++i) {
      plist.push_back(serializeParamDesc(i, lay.params[i]));
    }
    sj["params"] = std::move(plist);
    const json meta = serializeSectionMeta(lay, og::ui::procPanelMeta(pt), 4);
    sj["primary"] = meta["primary"];
    sj["groups"] = meta["groups"];
    if (meta.contains("rules")) sj["rules"] = meta["rules"];
    slots.push_back(std::move(sj));
  }
  root["slots"] = std::move(slots);

  // AMP + Master ADSR
  {
    const og::ParamLayout& lay = og::ampLayout();
    json arr = json::array();
    for (int i = 0; i < lay.count; ++i) {
      arr.push_back(serializeParamDesc(i, lay.params[i]));
    }
    root["amp"] = std::move(arr);
  }

  // v0.99.13: Channel Key/Velocity Split + Fixed Pitch
  {
    const og::ParamLayout& lay = og::splitLayout();
    json arr = json::array();
    for (int i = 0; i < lay.count; ++i) {
      arr.push_back(serializeParamDesc(i, lay.params[i]));
    }
    root["split"] = std::move(arr);
  }

  // LFO
  {
    const og::ParamLayout& lay = og::lfoLayout();
    json arr = json::array();
    for (int i = 0; i < lay.count; ++i) {
      arr.push_back(serializeParamDesc(i, lay.params[i]));
    }
    root["lfo"] = std::move(arr);
  }

  // Master FX (7 units + Limiter fixed info)
  {
    static const char* const kFxPadNames[og::kFxCount] = {"DRIVE", "CRUSH", "CHORUS", "TAPE", "M.COMB", "DELAY", "REVERB"};
    json fxArr = json::array();
    for (int u = 0; u < og::kFxCount; ++u) {
      const auto ft = static_cast<og::FxType>(u);
      const og::ParamLayout& lay = og::fxLayout(ft);
      json uj;
      uj["id"] = u;
      uj["key"] = og::fxName(ft);
      uj["name"] = kFxPadNames[u];
      uj["mixIndex"] = og::fxMixIndex(ft);
      json plist = json::array();
      for (int i = 0; i < lay.count; ++i) {
        const std::string lbl = og::ui::fxParamLabel(lay.params[i]);
        const char* uov = (std::strcmp(lay.params[i].key, "feedback") == 0) ? "percent" : nullptr;
        plist.push_back(serializeParamDesc(i, lay.params[i], &lbl, uov));
      }
      uj["params"] = std::move(plist);
      fxArr.push_back(std::move(uj));
    }
    root["fx"] = std::move(fxArr);
    root["limiter"] = {
        {"ceilingDb", og::config::kLimiterCeilingDb},
        {"releaseMs", og::config::kLimiterReleaseMs},
        {"holdMs", og::config::kLimiterHoldMs},
    };
  }

  // PERF: ARP & GLITCH
  {
    const og::ParamLayout& lay = og::ui::arpParamLayout();
    json arr = json::array();
    for (int i = 0; i < lay.count; ++i) {
      const char* k = lay.params[i].key;
      const bool isSwing = (std::strcmp(k, "swing") == 0);
      const bool isGate = (std::strcmp(k, "gate") == 0);
      arr.push_back(serializeParamDesc(i, lay.params[i], nullptr, isGate ? "percent_int" : nullptr,
                                       isSwing ? -50 : 0, isSwing));
    }
    root["arp"] = std::move(arr);
  }
  {
    const og::ParamLayout& lay = og::ui::glitchParamLayout();
    json arr = json::array();
    for (int i = 0; i < lay.count; ++i) {
      const char* k = lay.params[i].key;
      const bool isPct = (std::strcmp(k, "amount") == 0 || std::strcmp(k, "prob") == 0 || std::strcmp(k, "hold_prob") == 0);
      arr.push_back(serializeParamDesc(i, lay.params[i], nullptr, isPct ? "percent_int" : nullptr));
    }
    root["glitch"] = std::move(arr);
  }

  // Delay synced note labels (matching ui/fx.cpp)
  root["delayNotes"] = json::array({
      {0.125, "1/32"}, {1.0 / 6.0, "1/16T"}, {0.1875, "1/32D"}, {0.25, "1/16"},
      {1.0 / 3.0, "1/8T"}, {0.375, "1/16D"}, {0.5, "1/8"}, {2.0 / 3.0, "1/4T"},
      {0.75, "1/8D"}, {1.0, "1/4"}, {4.0 / 3.0, "1/2T"}, {1.5, "1/4D"},
      {2.0, "1/2"}, {3.0, "1/2D"}, {4.0, "1/1"},
  });

  // v0.99.1.2: Modulation sources (matching ui/mod.cpp)
  {
    json srcs = json::array();
    for (int i = 0; i < og::kModSourceCount; ++i) {
      const auto s = static_cast<og::ModSource>(i);
      const bool isCc = (s == og::ModSource::MidiCC);
      srcs.push_back({
          {"id", i},
          {"name", isCc ? std::string("MIDI CC") : og::ui::modSourceLabel(s, 1)},
          {"hasCc", isCc},
      });
    }
    root["modSources"] = std::move(srcs);
  }

  // v0.99.1.2: Scales & categories (PERF > KEY)
  {
    json cats = json::array();
    for (int c = 0; c < og::scaleCategoryCount(); ++c) cats.push_back(og::scaleCategoryName(c));
    json scales = json::array();
    for (int i = 0; i < og::kScaleCount; ++i) {
      const og::Scale& sc = og::scaleAt(i);
      scales.push_back({{"id", i}, {"name", sc.name}, {"abbr", sc.abbr}, {"cat", sc.category}});
    }
    root["scaleCategories"] = std::move(cats);
    root["scales"] = std::move(scales);
  }

  // v0.99.1.2: PERF KEY / TAPE / LOOP / STEP descriptors
  {
    json locks = json::array(), rows = json::array(), chords = json::array(), ctypes = json::array(), voicings = json::array(), sdirs = json::array();
    for (int i = 0; i < og::kScaleLockCount; ++i) locks.push_back(og::scaleLockName(static_cast<og::ScaleLock>(i)));
    for (int i = 0; i < og::kKeyRowsCount; ++i) rows.push_back(og::keyRowsName(static_cast<og::KeyRows>(i)));
    for (int i = 0; i < og::kChordModeCount; ++i) chords.push_back(og::chordModeName(static_cast<og::ChordMode>(i)));
    for (int i = 0; i < og::kChordTypeCount; ++i) ctypes.push_back(og::chordTypeName(static_cast<og::ChordType>(i)));
    for (int i = 0; i < og::kVoicingCount; ++i) voicings.push_back(og::voicingName(static_cast<og::Voicing>(i)));
    for (int i = 0; i < og::kStrumDirCount; ++i) sdirs.push_back(og::strumDirName(static_cast<og::StrumDir>(i)));
    root["keyMeta"] = {
        {"locks", std::move(locks)},
        {"rows", std::move(rows)},
        {"roots", json::array({"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"})},
        {"chords", std::move(chords)},
        {"notes", json::array({"3 TRIAD", "4 7TH", "5 9TH"})},
        {"chordTypes", std::move(ctypes)},
        {"voicings", std::move(voicings)},
        {"strumDirs", std::move(sdirs)},
        {"strumMaxMs", og::kStrumMaxMs},
    };
  }
  {
    json tmodes = json::array();
    for (int i = 0; i < og::kTapeStopModeCount; ++i) tmodes.push_back(og::tapeStopModeName(static_cast<og::TapeStopMode>(i)));
    root["tapeMeta"] = {
        {"modes", std::move(tmodes)},
        {"minMs", og::kTapeStopMinMs},
        {"maxMs", og::kTapeStopMaxMs},
    };
  }
  {
    json srcs = json::array(), lens = json::array(), qs = json::array(), clks = json::array(), cis = json::array();
    for (int i = 0; i < og::kLooperSourceCount; ++i) srcs.push_back(og::looperSourceName(static_cast<og::LooperSource>(i)));
    for (int i = 0; i < og::kLooperLengthCount; ++i) lens.push_back(og::looperLengthName(static_cast<og::LooperLength>(i)));
    for (int i = 0; i < og::kLooperQuantizeCount; ++i) qs.push_back(og::looperQuantizeName(static_cast<og::LooperQuantize>(i)));
    for (int i = 0; i < og::kLooperClickCount; ++i) clks.push_back(og::looperClickName(static_cast<og::LooperClick>(i)));
    for (int i = 0; i < og::kLooperCountInCount; ++i) cis.push_back(og::looperCountInName(static_cast<og::LooperCountIn>(i)));
    root["loopMeta"] = {
        {"sources", std::move(srcs)},
        {"lengths", std::move(lens)},
        {"quantizes", std::move(qs)},
        {"clicks", std::move(clks)},
        {"countIns", std::move(cis)},
        {"maxSec", og::kLooperMaxSeconds},
    };
  }
  {
    json presets = json::array();
    for (int i = 0; i < og::kStepPresetCount; ++i) presets.push_back(og::stepPresetName(i));
    root["stepMeta"] = {
        {"wraps", json::array({"REST", "WRAP", "OCTAVE"})},
        {"slots", og::kPatternSlots},
        {"steps", og::kStepCount},
        {"presets", std::move(presets)},
    };
  }

  return root.dump();
}

json serializeEnvelopePreview(const og::EnvelopeDef& e) {
  json pts = json::array();
  const int n = std::clamp(e.numPoints, 0, og::config::kMaxEnvPoints);
  for (int i = 0; i < n; ++i) {
    const og::EnvPoint& p = e.points[static_cast<size_t>(i)];
    pts.push_back({p.time, p.level, static_cast<int>(p.curve)});
  }
  return {
      {"bipolar", e.bipolar},
      {"sustain", e.sustainPoint},
      {"loop", static_cast<int>(e.loopMode)},
      {"unit", static_cast<int>(e.unit)},
      {"points", std::move(pts)},
  };
}

bool envStructureEquals(const og::EnvelopeDef& a, const og::EnvelopeDef& b) {
  return a.numPoints == b.numPoints && a.bipolar == b.bipolar && a.sustainPoint == b.sustainPoint &&
         a.loopMode == b.loopMode && a.loopStart == b.loopStart && a.loopEnd == b.loopEnd && a.unit == b.unit;
}

bool floatDiff(float a, float b) {
  return std::fabs(a - b) > 1e-5f;
}

const char* editTypeTag(uint8_t t) {
  switch (t) {
    case 0: return "m";
    case 1: return "s";
    case 2: return "a";
    case 3: return "f";
    case 4: return "l";
    case 5: return "x";
    case 6: return "mu";
    case 7: return "fb";
    case 8: return "dry";
    case 9: return "arp";
    case 10: return "gl";
    case 11: return "st";
    case 12: return "bpm";
    case 13: return "key";
    case 14: return "tape";
    case 15: return "loop";
    case 16: return "pc";
    case 17: return "ef";
    case 18: return "sp";
  }
  return "";
}

}  // namespace

void WebServer::handleGetPanelSchema(HttpResponse& resp) const {
  std::lock_guard<std::mutex> lk(panelMu_);
  if (cachedSchemaJson_.empty()) cachedSchemaJson_ = buildPanelSchemaJson();
  resp.status = 200;
  resp.body = cachedSchemaJson_;
  resp.setHeader("Cache-Control", "private, max-age=3600");
}

void WebServer::handleGetPanelState(HttpResponse& resp) const {
  std::lock_guard<std::mutex> lk(panelMu_);
  if (!panelSnap_.initialized) {
    resp.status = 503;
    resp.body = "{\"ok\":false,\"error\":\"panel state not ready\"}";
    return;
  }
  resp.status = 200;
  resp.body = buildPanelStateJsonLocked();
  resp.setHeader("Cache-Control", "no-store");
}

std::string WebServer::buildPanelStateJsonLocked() const {
  const PanelSnap& ps = panelSnap_;
  json root;
  root["ok"] = true;
  root["panelRev"] = ps.panelRev;
  root["patchIndex"] = ps.patchIndex;
  root["patchName"] = ps.patchName;
  root["edited"] = ps.edited;
  root["tempo"] = ps.tempo;
  root["patchCommon"] = {
      {"voices", ps.patch.voice.voices},
      {"maxVoices", ps.maxVoices},
      {"effectiveVoices", ps.effectiveVoices},
      {"monoMode", static_cast<int>(ps.patch.voice.monoMode)},
      {"gainDb", ps.patch.gainDb},
  };

  // Channels A / B / C
  json chs = json::array();
  for (int ch = 0; ch < og::config::kNumChannels; ++ch) {
    const og::ChannelPatch& cp = ps.patch.channels[static_cast<size_t>(ch)];
    const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
    json cj;
    cj["enabled"] = cp.enabled;
    cj["mode"] = static_cast<int>(cp.mode);
    cj["mute"] = ps.muted[static_cast<size_t>(ch)];
    json mp = json::array();
    for (int i = 0; i < lay.count; ++i) mp.push_back(cp.params[static_cast<size_t>(i)]);
    cj["params"] = std::move(mp);

    json sls = json::array();
    for (int s = 0; s < og::config::kNumProcSlots; ++s) {
      const og::ProcSlotPatch& sp = cp.slots[static_cast<size_t>(s)];
      const og::ParamLayout& slay = *og::procOps(sp.type).layout;
      json spArr = json::array();
      for (int i = 0; i < slay.count; ++i) spArr.push_back(sp.params[static_cast<size_t>(i)]);
      json sj = {{"type", static_cast<int>(sp.type)}, {"params", std::move(spArr)}};
      if (sp.type == og::ProcType::ImageFilter) {  // v0.99.7: the CURVE's points [[x, db], ...]
        json cv = json::array();
        for (int i = 0; i < sp.curve.numPoints; ++i)
          cv.push_back({sp.curve.points[static_cast<size_t>(i)].x, sp.curve.points[static_cast<size_t>(i)].db});
        sj["curve"] = std::move(cv);
      }
      sls.push_back(std::move(sj));
    }
    cj["slots"] = std::move(sls);

    json amp = json::array();
    for (int i = 0; i < 6; ++i) amp.push_back(og::ampParam(ps.patch, ch, i));
    cj["amp"] = std::move(amp);
    json spArr = json::array();
    for (int i = 0; i < og::kSplitParamCount; ++i) spArr.push_back(og::splitParam(ps.patch, ch, i));
    cj["split"] = std::move(spArr);
    cj["ampEnv"] = serializeEnvelopePreview(cp.amp.env);
    chs.push_back(std::move(cj));
  }
  root["channels"] = std::move(chs);

  // Master ADSR (indices 6..9 of ampLayout)
  json madsr = json::array();
  for (int i = 6; i < og::kAmpParamCount; ++i) madsr.push_back(og::ampParam(ps.patch, 0, i));
  root["masterAdsr"] = std::move(madsr);

  // LFOs 1..4
  json lfos = json::array();
  for (int l = 0; l < og::config::kNumLfos; ++l) {
    const og::LfoPatch& lp = ps.patch.lfos[static_cast<size_t>(l)];
    json vals = json::array();
    for (int f = 0; f < og::kLfoFieldCount; ++f) vals.push_back(og::lfoField(lp, static_cast<og::LfoField>(f)));
    lfos.push_back(std::move(vals));
  }
  root["lfos"] = std::move(lfos);

  // Free Envelopes 1..16 (preview points + usage flag)
  std::array<bool, og::config::kNumFreeEnvelopes> envUsed{};
  for (int s = 0; s < og::config::kNumModSlots; ++s) {
    const og::ModSlot& ms = ps.patch.matrix[static_cast<size_t>(s)];
    if (ms.source == og::ModSource::None || ms.dest == og::ModDest::None) continue;
    const int ei = og::modSourceEnvIndex(ms.source);
    if (ei >= 0 && ei < og::config::kNumFreeEnvelopes) envUsed[static_cast<size_t>(ei)] = true;
    const int vi = og::modSourceEnvIndex(ms.via);
    if (vi >= 0 && vi < og::config::kNumFreeEnvelopes) envUsed[static_cast<size_t>(vi)] = true;
  }
  json envs = json::array();
  for (int e = 0; e < og::config::kNumFreeEnvelopes; ++e) {
    json ej = serializeEnvelopePreview(ps.patch.envelopes[static_cast<size_t>(e)]);
    ej["id"] = e;
    ej["used"] = envUsed[static_cast<size_t>(e)];
    envs.push_back(std::move(ej));
  }
  root["envs"] = std::move(envs);

  // Modulation Matrix (16 slots) + dynamic destination labels for current patch modes/slots
  json mat = json::array();
  for (int s = 0; s < og::config::kNumModSlots; ++s) {
    const og::ModSlot& ms = ps.patch.matrix[static_cast<size_t>(s)];
    const bool assigned = (ms.source != og::ModSource::None && ms.dest != og::ModDest::None);
    mat.push_back({
        {"slot", s},
        {"assigned", assigned},
        {"src", ps.matrixSrc[static_cast<size_t>(s)]},
        {"dst", ps.matrixDst[static_cast<size_t>(s)]},
        {"via", ps.matrixVia[static_cast<size_t>(s)]},
        {"amt", ms.amount},
        {"srcId", static_cast<int>(ms.source)},
        {"dstId", static_cast<int>(ms.dest)},
        {"viaId", static_cast<int>(ms.via)},
        {"srcCc", static_cast<int>(ms.sourceCc)},
        {"viaCc", static_cast<int>(ms.viaCc)},
    });
  }
  root["matrix"] = std::move(mat);
  json dests = json::array();
  for (const og::ModDest md : og::ui::modDestOrder(ps.patch)) {
    dests.push_back({{"id", static_cast<int>(md)}, {"label", og::ui::modDestLabel(ps.patch, md)}});
  }
  root["modDests"] = std::move(dests);

  // Master FX
  json fxUnits = json::array();
  for (int u = 0; u < og::kFxCount; ++u) {
    const og::ParamLayout& lay = og::fxLayout(static_cast<og::FxType>(u));
    json vals = json::array();
    for (int i = 0; i < lay.count; ++i) vals.push_back(ps.patch.fx.units[static_cast<size_t>(u)].params[static_cast<size_t>(i)]);
    fxUnits.push_back({
        {"bypass", ps.fxBypass[static_cast<size_t>(u)]},
        {"params", std::move(vals)},
    });
  }
  root["fx"] = {{"dry", ps.dry}, {"units", std::move(fxUnits)}};

  // PERF (ARP / GLITCH / STEP)
  json arpVals = json::array();
  const og::ParamLayout& arpLay = og::ui::arpParamLayout();
  for (int i = 0; i < arpLay.count; ++i) arpVals.push_back(og::ui::arpParamValue(ps.arp, ps.step, i));

  json glVals = json::array();
  const og::ParamLayout& glLay = og::ui::glitchParamLayout();
  for (int i = 0; i < glLay.count; ++i) glVals.push_back(og::ui::glitchParamValue(ps.glitch, i));

  json steps = json::array();
  for (int s = 0; s < og::kStepCount; ++s) {
    const og::ArpStep& st = ps.step.steps[static_cast<size_t>(s)];
    steps.push_back({st.note, st.oct, st.vel, st.gate, st.tie ? 1 : 0, st.prob});
  }
  const og::KeySettings& ks = ps.patch.key;
  const og::TapeStopSettings& ts = ps.tapeStop;
  const og::LooperSettings& ls = ps.looper;
  root["perf"] = {
      {"arp", std::move(arpVals)},
      {"glitch", std::move(glVals)},
      {"steps", std::move(steps)},
      {"stepSlot", ps.stepSlot},
      {"stepLength", ps.step.length},
      {"stepWrap", static_cast<int>(ps.step.wrap)},
      {"key",
       {
           {"lock", static_cast<int>(ks.lock)},
           {"rows", static_cast<int>(ks.rows)},
           {"root", ks.root},
           {"scale", ks.scale},
           {"chord", static_cast<int>(ks.chord)},
           {"notes", ks.notes},
           {"type", static_cast<int>(ks.type)},
           {"voicing", static_cast<int>(ks.voicing)},
           {"voiceLeading", ks.voiceLeading ? 1 : 0},
           {"strumMs", ks.strumMs},
           {"strumDir", static_cast<int>(ks.strumDir)},
       }},
      {"tape",
       {
           {"mode", static_cast<int>(ts.mode)},
           {"stopMs", ts.stopMs},
           {"startMs", ts.startMs},
           {"curve", ts.curve},
           {"held", ps.tapeHeld ? 1 : 0},
       }},
      {"loop",
       {
           {"source", static_cast<int>(ls.source)},
           {"length", static_cast<int>(ls.length)},
           {"quantize", static_cast<int>(ls.quantize)},
           {"feedback", ls.feedback},
           {"level", ls.level},
           {"mute", ls.mute ? 1 : 0},
           {"click", static_cast<int>(ls.click)},
           {"clickLevel", ls.clickLevel},
           {"countIn", static_cast<int>(ls.countIn)},
       }},
  };

  // Lightweight resource metadata for SOURCE/SLOT visualizers & v0.99.1.3 pickers/zone editor
  json resSamples = json::array();
  for (int i = 0; i < og::kNumSampleSlots; ++i) {
    const og::SampleSlot& sl = ps.patch.samples[static_cast<size_t>(i)];
    if (sl.empty()) continue;
    resSamples.push_back({
        {"i", i},
        {"g", static_cast<int>(sl.group)},
        {"r", static_cast<int>(sl.root)},
        {"lo", static_cast<int>(sl.lowKey)},
        {"hi", static_cast<int>(sl.highKey)},
        {"vLo", static_cast<int>(sl.lowVel)},
        {"vHi", static_cast<int>(sl.highVel)},
        {"fine", std::round(sl.fine * 10.0f) / 10.0f},
        {"gainDb", std::round(sl.gainDb * 10.0f) / 10.0f},
        {"p", std::string(sl.source.data())},
    });
  }
  json resGroups = json::array();
  for (int g = 0; g < og::kNumSampleGroups; ++g) resGroups.push_back(ps.patch.groupName(g));
  json resImages = json::array();
  for (int i = 0; i < og::kNumImageSlots; ++i) resImages.push_back(std::string(ps.patch.images[static_cast<size_t>(i)].source.data()));
  json resTables = json::array();
  for (int i = 0; i < og::kNumTableSlots; ++i) resTables.push_back(std::string(ps.patch.tables[static_cast<size_t>(i)].source.data()));
  json resWaves = json::array();
  for (int i = 0; i < og::config::kNumUserWaves; ++i) resWaves.push_back(std::string(ps.patch.waves[static_cast<size_t>(i)].source.data()));
  json lyricsRomaji = json::array(), lyricsKanaArr = json::array();
  for (int i = 0; i < ps.patch.lyrics.count; ++i) {
    lyricsRomaji.push_back(og::syllableRomaji(ps.patch.lyrics.syllables[static_cast<size_t>(i)]));
    lyricsKanaArr.push_back(og::syllableKana(ps.patch.lyrics.syllables[static_cast<size_t>(i)]));
  }
  root["resources"] = {
      {"samples", std::move(resSamples)},
      {"maxSamples", og::kNumSampleSlots},
      {"groupNames", std::move(resGroups)},
      {"images", std::move(resImages)},
      {"tables", std::move(resTables)},
      {"waves", std::move(resWaves)},
      {"lyrics",
       {
           {"text", std::string(ps.patch.lyrics.text.data())},
           {"kana", og::lyricsKana(ps.patch.lyrics)},
           {"kanaList", std::move(lyricsKanaArr)},
           {"romaji", std::move(lyricsRomaji)},
           {"count", ps.patch.lyrics.count},
           {"end", static_cast<int>(ps.patch.lyrics.end)},
       }},
  };

  return jsonDumpSafe(root);
}

void WebServer::handlePostPanelBatch(const HttpRequest& req, HttpResponse& resp) {
  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  const std::string clientId = truncateUtf8Safe(jsonStr(j, "clientId"), 32);
  const uint64_t seq = jsonU64(j, "seq", 0);
  const bool commit = jsonBool(j, "commit", false);
  if (!j.contains("edits") || !j["edits"].is_array()) {
    if (commit) {
      {
        std::lock_guard<std::mutex> lk(paramEditMu_);
        pendingPerfCommit_ = true;
      }
      wakeUi();  // v0.99.9.2
      resp.status = 200;
      resp.body = "{\"ok\":true,\"accepted\":0}";
      return;
    }
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"missing edits array\"}";
    return;
  }

  const auto& arr = j["edits"];
  if (arr.size() > 64) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"too many edits in batch\"}";
    return;
  }

  std::vector<std::pair<uint64_t, PanelEdit>> parsed;
  parsed.reserve(arr.size());
  for (const auto& item : arr) {
    if (!item.is_object()) continue;
    const std::string t = jsonStr(item, "t");
    if (!item.contains("v") || !item["v"].is_number()) continue;
    const double vd = item["v"].get<double>();
    const float vf = static_cast<float>(vd);
    if (!std::isfinite(vf)) continue;

    PanelEdit e;
    e.value = vf;
    e.clientId = clientId;
    e.seq = seq;

    bool ok = false;
    if (t == "m") {
      const int ch = jsonInt(item, "ch", -1);
      const int idx = jsonInt(item, "i", -1);
      if (ch >= 0 && ch < og::config::kNumChannels && idx >= 0 && idx < og::kMaxModeParams) {
        e.type = PanelEditType::ModeParam;
        e.a = static_cast<uint8_t>(ch);
        e.i = static_cast<uint8_t>(idx);
        ok = true;
      }
    } else if (t == "s") {
      const int ch = jsonInt(item, "ch", -1);
      const int sl = jsonInt(item, "sl", -1);
      const int idx = jsonInt(item, "i", -1);
      if (ch >= 0 && ch < og::config::kNumChannels && sl >= 0 && sl < og::config::kNumProcSlots &&
          idx >= 0 && idx < og::kMaxProcParams) {
        e.type = PanelEditType::SlotParam;
        e.a = static_cast<uint8_t>(ch);
        e.b = static_cast<uint8_t>(sl);
        e.i = static_cast<uint8_t>(idx);
        ok = true;
      }
    } else if (t == "a") {
      const int ch = jsonInt(item, "ch", 0);
      const int idx = jsonInt(item, "i", -1);
      if (ch >= 0 && ch < og::config::kNumChannels && idx >= 0 && idx < og::kAmpParamCount) {
        e.type = PanelEditType::AmpParam;
        e.a = (idx >= 6) ? 0 : static_cast<uint8_t>(ch);  // Master ADSR is patch-wide
        e.i = static_cast<uint8_t>(idx);
        ok = true;
      }
    } else if (t == "f") {
      const int u = jsonInt(item, "u", -1);
      const int idx = jsonInt(item, "i", -1);
      if (og::isValidFxType(u) && idx >= 0 && idx < og::kMaxFxParams) {
        e.type = PanelEditType::FxParam;
        e.a = static_cast<uint8_t>(u);
        e.i = static_cast<uint8_t>(idx);
        ok = true;
      }
    } else if (t == "l") {
      const int u = jsonInt(item, "u", -1);
      const int idx = jsonInt(item, "i", -1);
      if (u >= 0 && u < og::config::kNumLfos && idx >= 0 && idx < og::kLfoFieldCount) {
        e.type = PanelEditType::LfoField;
        e.a = static_cast<uint8_t>(u);
        e.i = static_cast<uint8_t>(idx);
        ok = true;
      }
    } else if (t == "x") {
      const int u = jsonInt(item, "u", -1);
      if (u >= 0 && u < og::config::kNumModSlots) {
        e.type = PanelEditType::MatrixAmt;
        e.a = static_cast<uint8_t>(u);
        ok = true;
      }
    } else if (t == "mu") {
      const int ch = jsonInt(item, "ch", -1);
      if (ch >= 0 && ch < og::config::kNumChannels) {
        e.type = PanelEditType::ChanMute;
        e.a = static_cast<uint8_t>(ch);
        ok = true;
      }
    } else if (t == "fb") {
      const int u = jsonInt(item, "u", -1);
      if (og::isValidFxType(u)) {
        e.type = PanelEditType::FxBypass;
        e.a = static_cast<uint8_t>(u);
        ok = true;
      }
    } else if (t == "dry") {
      e.type = PanelEditType::FxDry;
      ok = true;
    } else if (t == "arp") {
      const int idx = jsonInt(item, "i", -1);
      if (idx >= 0 && idx < og::ui::arpParamLayout().count) {
        e.type = PanelEditType::ArpParam;
        e.i = static_cast<uint8_t>(idx);
        ok = true;
      }
    } else if (t == "gl") {
      const int idx = jsonInt(item, "i", -1);
      if (idx >= 0 && idx < og::ui::glitchParamLayout().count) {
        e.type = PanelEditType::GlitchParam;
        e.i = static_cast<uint8_t>(idx);
        ok = true;
      }
    } else if (t == "st") {
      const int u = jsonInt(item, "u", -1);
      const int idx = jsonInt(item, "i", -1);
      if (u >= 0 && u < og::kStepCount && idx >= 0 && idx < 6) {
        e.type = PanelEditType::StepField;
        e.a = static_cast<uint8_t>(u);
        e.i = static_cast<uint8_t>(idx);
        ok = true;
      }
    } else if (t == "bpm") {
      e.type = PanelEditType::Tempo;
      ok = true;
    } else if (t == "key") {
      const int idx = jsonInt(item, "i", -1);
      if (idx >= 0 && idx <= 10) {
        e.type = PanelEditType::KeyField;
        e.i = static_cast<uint8_t>(idx);
        ok = true;
      }
    } else if (t == "tape") {
      const int idx = jsonInt(item, "i", -1);
      if (idx >= 0 && idx <= 3) {
        e.type = PanelEditType::TapeField;
        e.i = static_cast<uint8_t>(idx);
        ok = true;
      }
    } else if (t == "loop") {
      const int idx = jsonInt(item, "i", -1);
      if (idx >= 0 && idx <= 8) {
        e.type = PanelEditType::LoopField;
        e.i = static_cast<uint8_t>(idx);
        ok = true;
      }
    } else if (t == "pc") {
      const int idx = jsonInt(item, "i", -1);
      if (idx >= 0 && idx <= 2) {
        e.type = PanelEditType::PatchCommon;
        e.i = static_cast<uint8_t>(idx);
        ok = true;
      }
    } else if (t == "ef") {
      const int id = jsonInt(item, "id", -1);
      const int pt = jsonInt(item, "pt", -1);
      const int f = jsonInt(item, "f", -1);
      if (id >= 0 && id < og::kEnvIdCount && pt >= 0 && pt < og::config::kMaxEnvPoints &&
          f >= 0 && f < og::kEnvFieldCount) {
        e.type = PanelEditType::EnvField;
        e.a = static_cast<uint8_t>(id);
        e.b = static_cast<uint8_t>(pt);
        e.i = static_cast<uint8_t>(f);
        ok = true;
      }
    } else if (t == "sp") {
      const int ch = jsonInt(item, "ch", -1);
      const int idx = jsonInt(item, "i", -1);
      if (ch >= 0 && ch < og::config::kNumChannels && idx >= 0 && idx < og::kSplitParamCount) {
        e.type = PanelEditType::ChanSplit;
        e.a = static_cast<uint8_t>(ch);
        e.i = static_cast<uint8_t>(idx);
        ok = true;
      }
    }

    if (ok) {
      const uint64_t key = panelEditKey(e.type, e.a, e.b, e.i);
      parsed.emplace_back(key, std::move(e));
    }
  }

  {
    std::lock_guard<std::mutex> lk(paramEditMu_);
    for (auto& kv : parsed) {
      pendingParamEdits_[kv.first] = std::move(kv.second);
    }
    if (commit) pendingPerfCommit_ = true;
    wakeUi();  // v0.99.9.2: the knob reaches the sound in this frame
  }

  resp.status = 200;
  resp.body = json{{"ok", true}, {"accepted", parsed.size()}}.dump();
}

void WebServer::handlePostPanelStructure(const HttpRequest& req, HttpResponse& resp) {
  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  const std::string action = jsonStr(j, "action");
  if (action == "lyrics_preview") {
    // v0.99.24: pure read-only parse for Web live syllable preview (never touches
    // the patch, engine, or UI thread).
    const std::string rawText = truncateUtf8Safe(jsonStr(j, "text"), static_cast<size_t>(og::kLyricsTextMax - 1));
    const og::LyricsPreview pv = og::parseLyricsDetailed(rawText.c_str());
    json romaji = json::array(), kana = json::array(), skipped = json::array();
    for (int i = 0; i < pv.count; ++i) {
      romaji.push_back(og::syllableRomaji(pv.syllables[static_cast<size_t>(i)]));
      kana.push_back(og::syllableKana(pv.syllables[static_cast<size_t>(i)]));
    }
    for (const og::LyricsErrorSpan& sp : pv.skipped) {
      skipped.push_back({{"start", sp.start}, {"len", sp.len}, {"msg", sp.message}});
    }
    resp.status = 200;
    resp.body = jsonDumpSafe(json{
        {"ok", true},
        {"text", rawText},
        {"count", pv.count},
        {"max", og::kMaxSyllables},
        {"truncated", pv.truncated},
        {"romaji", std::move(romaji)},
        {"kana", std::move(kana)},
        {"skipped", std::move(skipped)},
    });
    return;
  }
  if (action == "lyrics_english") {
    // English words -> romaji, read-only like lyrics_preview: the page puts
    // the romaji into its field and sends it with "lyrics" like any other.
    const std::string rawText = truncateUtf8Safe(jsonStr(j, "text"), static_cast<size_t>(og::kLyricsTextMax - 1));
    const og::EnglishLyrics en = og::englishToRomaji(rawText);
    json words = json::array();
    for (const og::EnglishWord& w : en.words) {
      words.push_back({{"text", rawText.substr(static_cast<size_t>(w.start), static_cast<size_t>(w.len))},
                       {"romaji", w.romaji}});
    }
    resp.status = 200;
    resp.body = jsonDumpSafe(json{
        {"ok", true},
        {"words", std::move(words)},
        {"count", en.syllables},
        {"max", og::kMaxSyllables},
        {"fitting", en.fitting},           // whole words, as many as a patch holds
        {"fittingWords", en.fittingWords},
        {"overSyllables", en.overSyllables},
        {"overBytes", en.overBytes},
    });
    return;
  }
  auto cmd = std::make_shared<PendingCmd>();
  cmd->kind = CmdKind::PanelStructure;
  cmd->name = action;
  cmd->ch = jsonInt(j, "ch", -1);
  cmd->slot = jsonInt(j, "slot", 0);
  cmd->flag1 = jsonBool(j, "enabled", true);
  if (action == "channel_mode") {
    cmd->valInt = jsonInt(j, "mode", 0);
  } else if (action == "copy_channel") {
    cmd->valInt = jsonInt(j, "dst", -1);
  } else if (action == "rand_channel") {
    cmd->flag1 = jsonBool(j, "keepMode", false);
  } else if (action == "step_preset" || action == "step_rand") {
    cmd->valInt = jsonInt(j, "index", 0);
    cmd->flag1 = jsonBool(j, "force", false);
  } else if (action == "slot_type") {
    cmd->valInt = jsonInt(j, "type", 0);
  } else if (action == "lyrics") {
    cmd->flag1 = jsonBool(j, "loop", true);
    cmd->flag2 = jsonBool(j, "reset", false);
    if (!cmd->flag2) {
      const std::string rawText = jsonStr(j, "text");
      for (unsigned char c : rawText) {
        if (c > 0x7Eu || (c < 0x20u && c != '\t')) {
          resp.status = 400;
          resp.body = "{\"ok\":false,\"error\":\"lyrics must use ASCII letters (romaji)\"}";
          return;
        }
      }
      cmd->textVal = truncateUtf8Safe(rawText, static_cast<size_t>(og::kLyricsTextMax - 1));
    }
  } else if (action == "matrix_slot") {
    cmd->slot = jsonInt(j, "slot", -1);
    cmd->flag1 = jsonBool(j, "clear", false);
    cmd->valInt = jsonInt(j, "source", 0);
    cmd->val2 = jsonInt(j, "dest", 0);
    cmd->val3 = jsonInt(j, "via", 0);
    cmd->val4 = jsonInt(j, "sourceCc", 1);
    cmd->val5 = jsonInt(j, "viaCc", 1);
    cmd->valFloat = std::clamp(jsonFloat(j, "amount", 0.0f), -1.0f, 1.0f);
  } else if (action == "tape_hold") {
    cmd->flag1 = jsonBool(j, "held", false);
  } else if (action == "loop_cmd") {
    cmd->textVal = jsonStr(j, "cmd");
  } else if (action == "assign_material") {
    cmd->textVal = jsonStr(j, "kind");
    cmd->path = jsonStr(j, "path");
    cmd->slot = jsonInt(j, "slot", -1);
    cmd->valInt = jsonInt(j, "procSlot", -1);  // optional SLOT index for ImgFlt
  } else if (action == "zone_add") {
    cmd->path = jsonStr(j, "path");
    if (j.contains("paths") && j["paths"].is_array()) {
      if (j["paths"].size() > static_cast<size_t>(og::kNumSampleSlots)) {
        resp.status = 400;
        resp.body = "{\"ok\":false,\"error\":\"too many paths\"}";
        return;
      }
      for (const auto& it : j["paths"]) {
        if (it.is_string()) cmd->paths.push_back(it.get<std::string>());
      }
    }
    if (cmd->paths.empty() && !cmd->path.empty()) cmd->paths.push_back(cmd->path);
  } else if (action == "zone_edit") {
    cmd->slot = jsonInt(j, "slot", -1);
    cmd->valInt = jsonInt(j, "root", 60);
    cmd->val2 = jsonInt(j, "lowKey", 0);
    cmd->val3 = jsonInt(j, "highKey", 127);
    cmd->val4 = jsonInt(j, "lowVel", 1);
    cmd->val5 = jsonInt(j, "highVel", 127);
    cmd->valFloat = std::clamp(jsonFloat(j, "fine", 0.0f), -100.0f, 100.0f);
    cmd->valFloat2 = std::clamp(jsonFloat(j, "gainDb", 0.0f), -24.0f, 24.0f);
  } else if (action == "zone_delete") {
    cmd->slot = jsonInt(j, "slot", -1);
  } else if (action == "zone_split") {
    // ch already parsed above
  }

  const CmdResult r = dispatchToUi(cmd);
  resp.status = r.httpStatus;
  resp.body = r.jsonBody;
}

WebServer::CmdResult WebServer::executePanelStructureCommand(PendingCmd& cmd, og::ui::Synth& synth, double ms) {
  CmdResult r;
  if (cmd.name == "channel_mode" || cmd.name == "slot_type" || cmd.name == "slot_swap") {
    if (cmd.ch < 0 || cmd.ch >= og::config::kNumChannels) {
      r.httpStatus = 400;
      r.jsonBody = "{\"ok\":false,\"error\":\"invalid channel\"}";
      return r;
    }
    if (cmd.name == "channel_mode") {
      if (cmd.flag1 && !og::isValidSynthMode(cmd.valInt)) {
        r.httpStatus = 400;
        r.jsonBody = "{\"ok\":false,\"error\":\"invalid mode\"}";
        return r;
      }
      const og::SynthMode m = cmd.flag1 ? static_cast<og::SynthMode>(cmd.valInt)
                                        : synth.patch().channels[static_cast<size_t>(cmd.ch)].mode;
      synth.setChannelMode(cmd.ch, cmd.flag1, m);
      r.mutatedState = true;
      r.jsonBody = "{\"ok\":true}";
      return r;
    }
    if (cmd.name == "slot_type") {
      if (cmd.slot < 0 || cmd.slot >= og::config::kNumProcSlots || !og::isValidProcType(cmd.valInt)) {
        r.httpStatus = 400;
        r.jsonBody = "{\"ok\":false,\"error\":\"invalid slot or type\"}";
        return r;
      }
      synth.setSlotType(cmd.ch, cmd.slot, static_cast<og::ProcType>(cmd.valInt));
      r.mutatedState = true;
      r.jsonBody = "{\"ok\":true}";
      return r;
    }
    synth.swapSlots(cmd.ch);
    r.mutatedState = true;
    r.jsonBody = "{\"ok\":true}";
    return r;
  }

  if (cmd.name.rfind("step_", 0) == 0) {
    // v0.99.30: values of steps sent before this command belong to the pattern
    // there is now, not to the one that comes.
    r.mutatedState = drainPanelEdits(synth, ms);
  }
  auto askOwn = [&r] {  // v0.99.30 (R14): the page asks and sends it again with "force"
    r.httpStatus = 409;
    r.jsonBody = "{\"ok\":false,\"own\":true,\"error\":\"a pattern of your own is in this slot\"}";
    return r;
  };
  if (cmd.name == "step_slot") {
    if (cmd.slot < 0 || cmd.slot >= og::kPatternSlots) {
      r.httpStatus = 400;
      r.jsonBody = "{\"ok\":false,\"error\":\"invalid pattern slot\"}";
      return r;
    }
    synth.loadPatternSlot(cmd.slot);
    r.mutatedState = true;
    r.jsonBody = json{{"ok", true}, {"slot", synth.patternSlot()}}.dump();
    return r;
  }
  if (cmd.name == "step_preset") {
    if (cmd.valInt < 0 || cmd.valInt >= og::kStepPresetCount) {
      r.httpStatus = 400;
      r.jsonBody = "{\"ok\":false,\"error\":\"invalid step preset\"}";
      return r;
    }
    if (synth.stepPatternIsOwn() && !cmd.flag1) return askOwn();
    const bool toStep = synth.loadStepPreset(cmd.valInt);
    r.mutatedState = true;
    r.jsonBody = jsonDumpSafe(json{{"ok", true}, {"index", cmd.valInt}, {"name", og::stepPresetName(cmd.valInt)}, {"to_step", toStep}});
    return r;
  }
  if (cmd.name == "step_rand") {
    if (synth.stepPatternIsOwn(true) && !cmd.flag1) return askOwn();
    const auto nowUs = std::chrono::duration_cast<std::chrono::microseconds>(
                           std::chrono::steady_clock::now().time_since_epoch())
                           .count();
    synth.randomizeStep(static_cast<uint32_t>(nowUs));
    r.mutatedState = true;
    r.jsonBody = "{\"ok\":true}";
    return r;
  }
  if (cmd.name == "step_clear") {
    og::StepPattern p;
    p.length = synth.stepPattern().length;
    p.wrap = synth.stepPattern().wrap;
    synth.setStepPattern(p);
    r.mutatedState = true;
    r.jsonBody = "{\"ok\":true}";
    return r;
  }
  if (cmd.name == "rand_channel") {
    if (cmd.ch < 0 || cmd.ch >= og::config::kNumChannels) {
      r.httpStatus = 400;
      r.jsonBody = "{\"ok\":false,\"error\":\"invalid channel\"}";
      return r;
    }
    if (synth.saving()) return savingResult();  // v0.99.29 (S1)
    const og::RandomChannelResult res = synth.randomizeChannel(cmd.ch, cmd.flag1);
    r.mutatedState = res.ok;
    r.jsonBody = jsonDumpSafe(json{
        {"ok", res.ok},
        {"ch", cmd.ch},
        {"mode", static_cast<int>(res.mode)},
        {"modeName", og::ui::modeShortName(res.mode)},
        {"randomHistory", synth.randomHistoryCount()},
    });
    return r;
  }
  if (cmd.name == "copy_channel") {
    if (cmd.ch < 0 || cmd.ch >= og::config::kNumChannels || cmd.valInt < 0 ||
        cmd.valInt >= og::config::kNumChannels || cmd.ch == cmd.valInt) {
      r.httpStatus = 400;
      r.jsonBody = "{\"ok\":false,\"error\":\"invalid channel copy\"}";
      return r;
    }
    const og::ChannelCopyResult res = synth.copyChannel(cmd.ch, cmd.valInt);
    r.mutatedState = res.copied;
    r.jsonBody = jsonDumpSafe(json{
        {"ok", res.copied},
        {"src", cmd.ch},
        {"dst", cmd.valInt},
        {"modCopied", res.modCopied},
        {"modSkipped", res.modSkipped},
    });
    return r;
  }
  if (cmd.name == "lyrics") {
    if (cmd.flag2) {
      synth.lyricsReset();
      r.jsonBody = "{\"ok\":true,\"reset\":true}";
      return r;
    }
    std::vector<std::string> errs;
    synth.setLyricsText(cmd.textVal, &errs);
    synth.setLyricsLoop(cmd.flag1);
    const og::Lyrics& ly = synth.patch().lyrics;
    json romaji = json::array(), kana = json::array();
    for (int i = 0; i < ly.count; ++i) {
      romaji.push_back(og::syllableRomaji(ly.syllables[static_cast<size_t>(i)]));
      kana.push_back(og::syllableKana(ly.syllables[static_cast<size_t>(i)]));
    }
    r.mutatedState = true;
    r.jsonBody = jsonDumpSafe(json{
        {"ok", true},
        {"text", std::string(ly.text.data())},
        {"count", ly.count},
        {"end", static_cast<int>(ly.end)},
        {"romaji", std::move(romaji)},
        {"kana", std::move(kana)},
        {"errors", std::move(errs)},
    });
    return r;
  }
  if (cmd.name == "matrix_slot") {
    if (cmd.slot < 0 || cmd.slot >= og::config::kNumModSlots) {
      r.httpStatus = 400;
      r.jsonBody = "{\"ok\":false,\"error\":\"invalid matrix slot\"}";
      return r;
    }
    og::ModSlot m{};
    if (!cmd.flag1) {
      if (cmd.valInt < 0 || cmd.valInt >= og::kModSourceCount ||
          cmd.val2 < 0 || cmd.val2 >= og::kModDestCount ||
          cmd.val3 < 0 || cmd.val3 >= og::kModSourceCount) {
        r.httpStatus = 400;
        r.jsonBody = "{\"ok\":false,\"error\":\"invalid modulation route\"}";
        return r;
      }
      m.source = static_cast<og::ModSource>(cmd.valInt);
      m.dest = static_cast<og::ModDest>(cmd.val2);
      m.via = static_cast<og::ModSource>(cmd.val3);
      m.sourceCc = static_cast<uint8_t>(std::clamp(cmd.val4, 0, 127));
      m.viaCc = static_cast<uint8_t>(std::clamp(cmd.val5, 0, 127));
      m.amount = std::clamp(cmd.valFloat, -1.0f, 1.0f);
    }
    synth.setMatrixSlot(cmd.slot, m);
    r.mutatedState = true;
    r.jsonBody = "{\"ok\":true}";
    return r;
  }
  if (cmd.name == "tape_hold") {
    synth.setTapeHeld(cmd.flag1);
    r.jsonBody = json{{"ok", true}, {"held", synth.tapeHeld()}}.dump();
    return r;
  }
  if (cmd.name == "loop_cmd") {
    og::LooperCommand lc = og::LooperCommand::Trigger;
    if (cmd.textVal == "trigger") lc = og::LooperCommand::Trigger;
    else if (cmd.textVal == "play_stop") lc = og::LooperCommand::PlayStop;
    else if (cmd.textVal == "undo") lc = og::LooperCommand::Undo;
    else if (cmd.textVal == "clear") lc = og::LooperCommand::Clear;
    else {
      r.httpStatus = 400;
      r.jsonBody = "{\"ok\":false,\"error\":\"invalid loop command\"}";
      return r;
    }
    std::string notice;
    synth.looperCommand(lc, &notice);
    r.jsonBody = json{{"ok", true}, {"notice", notice}}.dump();
    return r;
  }

  // v0.99.1.3: Material assignment (sample / tapeset / image / table / wave) & SAMP/TAPE zone editor
  auto validateRelFile = [&](const std::string& rel, std::string& normOut, std::string& fullOut, std::string& errOut) -> bool {
    if (rel.empty()) {
      normOut.clear();
      fullOut.clear();
      return true;
    }
    const og::WebPathResult ck = og::validateWebPath(cfg_.paths, rel, og::WebAccess::Read);
    if (!ck.ok) {
      errOut = ck.error.empty() ? "invalid path" : ck.error;
      return false;
    }
    normOut = ck.normalizedRel;
    fullOut = ck.fullPath;
    return true;
  };

  auto slotReadByOther = [&](const og::Patch& p, int slotIdx, int exceptCh) -> bool {
    for (int c = 0; c < og::config::kNumChannels; ++c) {
      if (c == exceptCh) continue;
      const og::ChannelPatch& o = p.channels[static_cast<size_t>(c)];
      if (!o.enabled || std::lround(o.param("sample")) != slotIdx + 1) continue;
      if (o.mode == og::SynthMode::Granular && std::lround(o.param("source")) == 0) return true;
      if (o.mode == og::SynthMode::Vocoder && std::lround(o.param("source")) == og::vocoder::kSample) return true;
    }
    return false;
  };

  if (cmd.name == "assign_material") {
    const std::string& kind = cmd.textVal;
    const og::Patch& p = synth.patch();

    if (kind == "image") {
      int imgSlot = cmd.slot;
      if (imgSlot < 0 && cmd.ch >= 0 && cmd.ch < og::config::kNumChannels) {
        const og::ChannelPatch& cp = p.channels[static_cast<size_t>(cmd.ch)];
        if (cmd.valInt >= 0 && cmd.valInt < og::config::kNumProcSlots) {
          const auto& sp = cp.slots[static_cast<size_t>(cmd.valInt)];
          const auto& slay = *og::procOps(sp.type).layout;
          const int ip = slay.find("image");
          imgSlot = ip >= 0 ? std::clamp(static_cast<int>(std::lround(sp.params[static_cast<size_t>(ip)])) - 1, 0, og::kNumImageSlots - 1) : 0;
        } else {
          imgSlot = std::clamp(static_cast<int>(std::lround(cp.param("image"))) - 1, 0, og::kNumImageSlots - 1);
        }
      }
      if (imgSlot < 0 || imgSlot >= og::kNumImageSlots) {
        r.httpStatus = 400;
        r.jsonBody = "{\"ok\":false,\"error\":\"invalid image slot\"}";
        return r;
      }
      std::string norm, full, err;
      if (!validateRelFile(cmd.path, norm, full, err)) {
        r.httpStatus = 400;
        r.jsonBody = json{{"ok", false}, {"error", err}}.dump();
        return r;
      }
      og::ImageSlot is = p.images[static_cast<size_t>(imgSlot)];
      is.set(norm.c_str());
      synth.setImageSlot(imgSlot, is);
      if (cmd.ch >= 0 && cmd.ch < og::config::kNumChannels) {
        const og::ChannelPatch& cp = p.channels[static_cast<size_t>(cmd.ch)];
        if (cmd.valInt >= 0 && cmd.valInt < og::config::kNumProcSlots) {
          const auto& slay = *og::procOps(cp.slots[static_cast<size_t>(cmd.valInt)].type).layout;
          const int ip = slay.find("image");
          if (ip >= 0) synth.setSlotParam(cmd.ch, cmd.valInt, ip, static_cast<float>(imgSlot + 1));
        } else if (cp.mode == og::SynthMode::ImageSynth) {
          const int ip = og::modeOps(cp.mode).layout->find("image");
          if (ip >= 0) synth.setParam(cmd.ch, ip, static_cast<float>(imgSlot + 1));
        }
      }
      r.mutatedState = true;
      r.jsonBody = json{{"ok", true}, {"slot", imgSlot}, {"path", norm}}.dump();
      return r;
    }

    if (kind == "table") {
      std::string srcPath = cmd.path;
      const bool special = srcPath.empty() || srcPath.rfind("builtin:", 0) == 0 || srcPath.rfind("image:", 0) == 0;
      if (!special) {
        std::string norm, full, err;
        if (!validateRelFile(srcPath, norm, full, err)) {
          r.httpStatus = 400;
          r.jsonBody = json{{"ok", false}, {"error", err}}.dump();
          return r;
        }
        srcPath = norm;
      }
      int slot = cmd.slot;
      int ch = cmd.ch;
      int paramIdx = -1;
      bool shared = false;
      if (ch >= 0 && ch < og::config::kNumChannels) {
        const og::ChannelPatch& cp = p.channels[static_cast<size_t>(ch)];
        paramIdx = og::modeOps(cp.mode).layout->find("table");
        if (slot < 0) slot = std::clamp(static_cast<int>(std::lround(cp.param("table"))) - 1, 0, og::kNumTableSlots - 1);
        for (int c = 0; c < og::config::kNumChannels; ++c) {
          const og::ChannelPatch& o = p.channels[static_cast<size_t>(c)];
          if (c != ch && o.enabled && o.mode == og::SynthMode::Wavetable && std::lround(o.param("table")) == slot + 1) shared = true;
        }
        if (shared) {
          int freeT = -1;
          for (int i = 0; i < og::kNumTableSlots && freeT < 0; ++i)
            if (p.tables[static_cast<size_t>(i)].empty()) freeT = i;
          if (freeT >= 0) slot = freeT;
        }
      }
      if (slot < 0 || slot >= og::kNumTableSlots) {
        r.httpStatus = 400;
        r.jsonBody = "{\"ok\":false,\"error\":\"invalid table slot\"}";
        return r;
      }
      og::TableSlot ts = shared ? og::TableSlot{} : p.tables[static_cast<size_t>(slot)];
      ts.set(srcPath.c_str());
      synth.setTableSlot(slot, ts, paramIdx >= 0 ? ch : -1, paramIdx, static_cast<float>(slot + 1));
      r.mutatedState = true;
      r.jsonBody = json{{"ok", true}, {"slot", slot}, {"path", srcPath}}.dump();
      return r;
    }

    if (kind == "wave") {
      if (cmd.slot < 0 || cmd.slot >= og::config::kNumUserWaves) {
        r.httpStatus = 400;
        r.jsonBody = "{\"ok\":false,\"error\":\"invalid wave slot\"}";
        return r;
      }
      std::string srcPath = cmd.path;
      const bool special = srcPath.empty() || srcPath.rfind("builtin:", 0) == 0 || srcPath.rfind("image:", 0) == 0;
      if (!special) {
        std::string norm, full, err;
        if (!validateRelFile(srcPath, norm, full, err)) {
          r.httpStatus = 400;
          r.jsonBody = json{{"ok", false}, {"error", err}}.dump();
          return r;
        }
        srcPath = norm;
      }
      synth.setWaveSlot(cmd.slot, srcPath);
      r.mutatedState = true;
      r.jsonBody = json{{"ok", true}, {"slot", cmd.slot}, {"path", srcPath}}.dump();
      return r;
    }

    if (kind == "sample") {
      std::string norm, full, err;
      if (cmd.path.empty() || !validateRelFile(cmd.path, norm, full, err)) {
        r.httpStatus = 400;
        r.jsonBody = json{{"ok", false}, {"error", err.empty() ? "missing sample path" : err}}.dump();
        return r;
      }
      // Replace an explicit SAMP / TAPE zone's file
      if (cmd.slot >= 0 && cmd.slot < og::kNumSampleSlots && cmd.ch < 0) {
        og::SampleSlot z = p.samples[static_cast<size_t>(cmd.slot)];
        z.set(norm.c_str());
        synth.setSampleSlot(cmd.slot, z);
        // v0.99.9: a file with its own loop (an AIFF's) sets the loop of a Sampler playing it alone.
        bool fileLoop = false;
        for (int c = 0; c < og::config::kNumChannels; ++c) {
          const og::ChannelPatch& o = synth.patch().channels[static_cast<size_t>(c)];
          if (o.mode == og::SynthMode::Sampler && std::lround(o.param("group")) == z.group && synth.applyFileLoop(c, norm)) fileLoop = true;
        }
        r.mutatedState = true;
        r.jsonBody = json{{"ok", true}, {"slot", cmd.slot}, {"path", norm}, {"fileLoop", fileLoop}}.dump();
        return r;
      }
      if (cmd.ch < 0 || cmd.ch >= og::config::kNumChannels) {
        r.httpStatus = 400;
        r.jsonBody = "{\"ok\":false,\"error\":\"invalid channel\"}";
        return r;
      }
      const og::ChannelPatch& cp = p.channels[static_cast<size_t>(cmd.ch)];
      const int idx = og::modeOps(cp.mode).layout->find("sample");
      if (idx < 0) {
        r.httpStatus = 400;
        r.jsonBody = "{\"ok\":false,\"error\":\"channel has no sample parameter\"}";
        return r;
      }
      int slot = cmd.slot >= 0 ? std::clamp(cmd.slot, 0, og::kNumSampleSlots - 1)
                               : std::clamp(static_cast<int>(std::lround(cp.param("sample"))) - 1, 0, og::kNumSampleSlots - 1);
      bool shared = false;
      std::array<bool, og::kNumSampleGroups> groupUsed{};
      for (int c = 0; c < og::config::kNumChannels; ++c) {
        const og::ChannelPatch& o = p.channels[static_cast<size_t>(c)];
        if (o.enabled && (o.mode == og::SynthMode::Sampler || o.mode == og::SynthMode::Tape)) {
          const int g = std::clamp(static_cast<int>(std::lround(o.param("group"))), 0, og::kNumSampleGroups - 1);
          groupUsed[static_cast<size_t>(g)] = true;
          if (!p.samples[static_cast<size_t>(slot)].empty() && p.samples[static_cast<size_t>(slot)].group == g) shared = true;
        }
      }
      if (slotReadByOther(p, slot, cmd.ch)) shared = true;
      if (shared) {
        int freeS = -1;
        for (int i = 0; i < og::kNumSampleSlots && freeS < 0; ++i)
          if (p.samples[static_cast<size_t>(i)].empty()) freeS = i;
        if (freeS < 0) {
          r.httpStatus = 409;
          r.jsonBody = "{\"ok\":false,\"error\":\"all sample slots are full\"}";
          return r;
        }
        slot = freeS;
      }
      og::SampleSlot z;
      z.set(norm.c_str());
      const og::PitchResult pr = og::detectPitchOfFile(full);
      z.root = static_cast<uint8_t>(pr.ok ? pr.note : 60);
      int g = 0;
      while (g < og::kNumSampleGroups - 1 && groupUsed[static_cast<size_t>(g)]) ++g;
      z.group = static_cast<uint8_t>(g);
      std::vector<std::pair<int, std::pair<int, float>>> params{{cmd.ch, {idx, static_cast<float>(slot + 1)}}};
      const int srcParam = og::modeOps(cp.mode).layout->find("source");
      if (srcParam >= 0) {
        const float sampleSrc =
            cp.mode == og::SynthMode::Vocoder ? static_cast<float>(og::vocoder::kSample) : 0.0f;
        params.push_back({cmd.ch, {srcParam, sampleSrc}});  // SOURCE SAMPLE
      }
      synth.setSampleSlots({{slot, z}}, params);
      r.mutatedState = true;
      r.jsonBody = json{{"ok", true}, {"slot", slot}, {"path", norm}, {"root", z.root}}.dump();
      return r;
    }

    if (kind == "tapeset") {
      if (cmd.ch < 0 || cmd.ch >= og::config::kNumChannels) {
        r.httpStatus = 400;
        r.jsonBody = "{\"ok\":false,\"error\":\"invalid channel\"}";
        return r;
      }
      std::string norm, full, err;
      if (cmd.path.empty() || !validateRelFile(cmd.path, norm, full, err)) {
        r.httpStatus = 400;
        r.jsonBody = json{{"ok", false}, {"error", err.empty() ? "invalid tape set path" : err}}.dump();
        return r;
      }
      og::TapeSet ts;
      if (!og::loadTapeSet(cfg_.paths.dataDir, norm, ts, &err) || ts.tapes.empty()) {
        r.httpStatus = 400;
        r.jsonBody = json{{"ok", false}, {"error", err.empty() ? "failed to load tape set" : err}}.dump();
        return r;
      }
      const int g = std::clamp(static_cast<int>(std::lround(p.channels[static_cast<size_t>(cmd.ch)].param("group"))), 0,
                               og::kNumSampleGroups - 1);
      std::vector<bool> freeSlot(og::kNumSampleSlots, false);
      int room = 0;
      for (int i = 0; i < og::kNumSampleSlots; ++i) {
        const og::SampleSlot& s = p.samples[static_cast<size_t>(i)];
        freeSlot[static_cast<size_t>(i)] = s.empty() || s.group == g;
        room += freeSlot[static_cast<size_t>(i)] ? 1 : 0;
      }
      // Reclaim unused groups if the tape set needs more slots than currently free.
      if (static_cast<int>(ts.tapes.size()) > room) {
        for (int k = 0; k < og::kNumSampleGroups && room < static_cast<int>(ts.tapes.size()); ++k) {
          if (k == g) continue;
          bool played = false;
          for (int c = 0; c < og::config::kNumChannels; ++c) {
            const og::ChannelPatch& o = p.channels[static_cast<size_t>(c)];
            if (o.enabled && (o.mode == og::SynthMode::Sampler || o.mode == og::SynthMode::Tape) &&
                std::lround(o.param("group")) == k)
              played = true;
          }
          if (played) continue;
          for (int i = 0; i < og::kNumSampleSlots; ++i) {
            const og::SampleSlot& s = p.samples[static_cast<size_t>(i)];
            if (!s.empty() && s.group == k && !slotReadByOther(p, i, -1)) {
              freeSlot[static_cast<size_t>(i)] = true;
              ++room;
            }
          }
          synth.setGroupName(k, "");
        }
      }
      if (static_cast<int>(ts.tapes.size()) > room) {
        r.httpStatus = 409;
        r.jsonBody = "{\"ok\":false,\"error\":\"not enough free sample slots for tape set\"}";
        return r;
      }
      std::vector<std::pair<int, og::SampleSlot>> updates;
      size_t ti = 0;
      for (int i = 0; i < og::kNumSampleSlots; ++i) {
        if (!freeSlot[static_cast<size_t>(i)]) continue;
        if (ti < ts.tapes.size()) {
          const og::TapeEntry& te = ts.tapes[ti++];
          og::SampleSlot z;
          z.set(te.source.c_str());
          z.group = static_cast<uint8_t>(g);
          z.root = static_cast<uint8_t>(std::clamp(te.root, 0, 127));
          z.lowKey = static_cast<uint8_t>(std::clamp(te.low, 0, 127));
          z.highKey = static_cast<uint8_t>(std::clamp(te.high, static_cast<int>(z.lowKey), 127));
          z.fine = std::clamp(te.fine, -100.0f, 100.0f);
          z.gainDb = std::clamp(te.gainDb, -24.0f, 24.0f);
          updates.push_back({i, z});
        } else if (!p.samples[static_cast<size_t>(i)].empty()) {
          updates.push_back({i, og::SampleSlot{}});
        }
      }
      synth.setSampleSlots(updates);
      const std::string setName = !ts.name.empty() ? ts.name : std::filesystem::path(norm).stem().string();
      synth.setGroupName(g, setName);
      r.mutatedState = true;
      r.jsonBody = json{{"ok", true}, {"name", setName}, {"count", ts.tapes.size()}}.dump();
      return r;
    }

    r.httpStatus = 400;
    r.jsonBody = "{\"ok\":false,\"error\":\"unknown material kind\"}";
    return r;
  }

  if (cmd.name == "zone_add") {
    if (cmd.ch < 0 || cmd.ch >= og::config::kNumChannels || cmd.paths.empty()) {
      r.httpStatus = 400;
      r.jsonBody = "{\"ok\":false,\"error\":\"invalid channel or paths\"}";
      return r;
    }
    const og::Patch& p = synth.patch();
    const og::ChannelPatch& cp = p.channels[static_cast<size_t>(cmd.ch)];
    const int g = std::clamp(static_cast<int>(std::lround(cp.param("group"))), 0, og::kNumSampleGroups - 1);
    const bool isTape = (cp.mode == og::SynthMode::Tape);
    std::vector<bool> used(og::kNumSampleSlots, false);
    for (int i = 0; i < og::kNumSampleSlots; ++i) used[static_cast<size_t>(i)] = !p.samples[static_cast<size_t>(i)].empty();
    std::vector<std::pair<int, og::SampleSlot>> add;
    for (const std::string& raw : cmd.paths) {
      std::string norm, full, err;
      if (raw.empty() || !validateRelFile(raw, norm, full, err)) continue;
      int slot = -1;
      for (int i = 0; i < og::kNumSampleSlots; ++i) {
        if (!used[static_cast<size_t>(i)]) {
          used[static_cast<size_t>(i)] = true;
          slot = i;
          break;
        }
      }
      if (slot < 0) break;
      og::SampleSlot z;
      z.set(norm.c_str());
      z.group = static_cast<uint8_t>(g);
      const int named = isTape ? og::noteFromName(std::filesystem::path(norm).stem().string()) : -1;
      if (named >= 0) {
        z.root = static_cast<uint8_t>(named);
      } else {
        const og::PitchResult pr = og::detectPitchOfFile(full);
        z.root = static_cast<uint8_t>(pr.ok ? pr.note : 60);
        z.fine = pr.ok ? std::clamp(-pr.cents, -100.0f, 100.0f) : 0.0f;
      }
      add.push_back({slot, z});
    }
    if (add.empty()) {
      r.httpStatus = 409;
      r.jsonBody = "{\"ok\":false,\"error\":\"no free sample slots or invalid paths\"}";
      return r;
    }
    synth.setSampleSlots(add);
    // v0.99.9: one file with its own loop (an AIFF's) sets the Sampler's loop (as the device's picker).
    const bool fileLoop = add.size() == 1 && !isTape && synth.applyFileLoop(cmd.ch, add[0].second.source.data());
    // Auto-split when adding to TAPE or adding multiple files to SAMP (matching ChannelScreen::picked).
    if (isTape || add.size() > 1) {
      const og::Patch& p2 = synth.patch();
      std::vector<int> zIdx;
      for (int i = 0; i < og::kNumSampleSlots; ++i)
        if (!p2.samples[static_cast<size_t>(i)].empty() && p2.samples[static_cast<size_t>(i)].group == g) zIdx.push_back(i);
      if (zIdx.size() >= 2) {
        std::vector<std::pair<int, og::SampleSlot>> spOut;
        if (isTape) {
          std::vector<og::TapeEntry> te;
          for (int i : zIdx) {
            og::TapeEntry e;
            e.root = p2.samples[static_cast<size_t>(i)].root;
            te.push_back(e);
          }
          og::splitTapeRanges(te);
          for (size_t k = 0; k < zIdx.size(); ++k) {
            og::SampleSlot s = p2.samples[static_cast<size_t>(zIdx[k])];
            s.lowKey = static_cast<uint8_t>(te[k].low);
            s.highKey = static_cast<uint8_t>(te[k].high);
            spOut.push_back({zIdx[k], s});
          }
        } else {
          std::vector<int> roots;
          for (int i : zIdx) roots.push_back(p2.samples[static_cast<size_t>(i)].root);
          std::sort(roots.begin(), roots.end());
          roots.erase(std::unique(roots.begin(), roots.end()), roots.end());
          for (int i : zIdx) {
            og::SampleSlot s = p2.samples[static_cast<size_t>(i)];
            const size_t k = static_cast<size_t>(std::lower_bound(roots.begin(), roots.end(), static_cast<int>(s.root)) - roots.begin());
            s.lowKey = static_cast<uint8_t>(k == 0 ? 0 : (roots[k - 1] + roots[k]) / 2 + 1);
            s.highKey = static_cast<uint8_t>(k + 1 == roots.size() ? 127 : (roots[k] + roots[k + 1]) / 2);
            spOut.push_back({i, s});
          }
        }
        synth.setSampleSlots(spOut);
      }
    }
    r.mutatedState = true;
    r.jsonBody = json{{"ok", true}, {"added", add.size()}, {"lastSlot", add.back().first}, {"fileLoop", fileLoop}}.dump();
    return r;
  }

  if (cmd.name == "zone_edit") {
    if (cmd.slot < 0 || cmd.slot >= og::kNumSampleSlots) {
      r.httpStatus = 400;
      r.jsonBody = "{\"ok\":false,\"error\":\"invalid sample slot\"}";
      return r;
    }
    og::SampleSlot z = synth.patch().samples[static_cast<size_t>(cmd.slot)];
    if (z.empty()) {
      r.httpStatus = 404;
      r.jsonBody = "{\"ok\":false,\"error\":\"zone slot is empty\"}";
      return r;
    }
    z.root = static_cast<uint8_t>(std::clamp(cmd.valInt, 0, 127));
    const int lo = std::clamp(cmd.val2, 0, 127);
    const int hi = std::clamp(cmd.val3, lo, 127);
    z.lowKey = static_cast<uint8_t>(lo);
    z.highKey = static_cast<uint8_t>(hi);
    const int vlo = std::clamp(cmd.val4, 1, 127);
    const int vhi = std::clamp(cmd.val5, vlo, 127);
    z.lowVel = static_cast<uint8_t>(vlo);
    z.highVel = static_cast<uint8_t>(vhi);
    z.fine = std::clamp(cmd.valFloat, -100.0f, 100.0f);
    z.gainDb = std::clamp(cmd.valFloat2, -24.0f, 24.0f);
    synth.setSampleSlot(cmd.slot, z);
    r.mutatedState = true;
    r.jsonBody = json{{"ok", true}, {"slot", cmd.slot}}.dump();
    return r;
  }

  if (cmd.name == "zone_delete") {
    if (cmd.slot < 0 || cmd.slot >= og::kNumSampleSlots) {
      r.httpStatus = 400;
      r.jsonBody = "{\"ok\":false,\"error\":\"invalid sample slot\"}";
      return r;
    }
    synth.setSampleSlot(cmd.slot, og::SampleSlot{});
    r.mutatedState = true;
    r.jsonBody = json{{"ok", true}, {"slot", cmd.slot}}.dump();
    return r;
  }

  if (cmd.name == "zone_split") {
    if (cmd.ch < 0 || cmd.ch >= og::config::kNumChannels) {
      r.httpStatus = 400;
      r.jsonBody = "{\"ok\":false,\"error\":\"invalid channel\"}";
      return r;
    }
    const og::Patch& p = synth.patch();
    const og::ChannelPatch& cp = p.channels[static_cast<size_t>(cmd.ch)];
    const int g = std::clamp(static_cast<int>(std::lround(cp.param("group"))), 0, og::kNumSampleGroups - 1);
    const bool isTape = (cp.mode == og::SynthMode::Tape);
    std::vector<int> zIdx;
    for (int i = 0; i < og::kNumSampleSlots; ++i)
      if (!p.samples[static_cast<size_t>(i)].empty() && p.samples[static_cast<size_t>(i)].group == g) zIdx.push_back(i);
    if (zIdx.size() < 2) {
      r.jsonBody = json{{"ok", true}, {"count", zIdx.size()}}.dump();
      return r;
    }
    std::vector<std::pair<int, og::SampleSlot>> spOut;
    if (isTape) {
      std::vector<og::TapeEntry> te;
      for (int i : zIdx) {
        og::TapeEntry e;
        e.root = p.samples[static_cast<size_t>(i)].root;
        te.push_back(e);
      }
      og::splitTapeRanges(te);
      for (size_t k = 0; k < zIdx.size(); ++k) {
        og::SampleSlot s = p.samples[static_cast<size_t>(zIdx[k])];
        s.lowKey = static_cast<uint8_t>(te[k].low);
        s.highKey = static_cast<uint8_t>(te[k].high);
        spOut.push_back({zIdx[k], s});
      }
    } else {
      std::vector<int> roots;
      for (int i : zIdx) roots.push_back(p.samples[static_cast<size_t>(i)].root);
      std::sort(roots.begin(), roots.end());
      roots.erase(std::unique(roots.begin(), roots.end()), roots.end());
      for (int i : zIdx) {
        og::SampleSlot s = p.samples[static_cast<size_t>(i)];
        const size_t k = static_cast<size_t>(std::lower_bound(roots.begin(), roots.end(), static_cast<int>(s.root)) - roots.begin());
        s.lowKey = static_cast<uint8_t>(k == 0 ? 0 : (roots[k - 1] + roots[k]) / 2 + 1);
        s.highKey = static_cast<uint8_t>(k + 1 == roots.size() ? 127 : (roots[k] + roots[k + 1]) / 2);
        spOut.push_back({i, s});
      }
    }
    synth.setSampleSlots(spOut);
    r.mutatedState = true;
    r.jsonBody = json{{"ok", true}, {"count", zIdx.size()}}.dump();
    return r;
  }

  r.httpStatus = 400;
  r.jsonBody = "{\"ok\":false,\"error\":\"unknown structure action\"}";
  return r;
}

bool WebServer::drainPanelEdits(og::ui::Synth& synth, double ms) {
  std::unordered_map<uint64_t, PanelEdit> batch;
  bool commit = false;
  {
    std::lock_guard<std::mutex> lk(paramEditMu_);
    if (!pendingParamEdits_.empty()) batch.swap(pendingParamEdits_);
    commit = pendingPerfCommit_;
    pendingPerfCommit_ = false;
  }

  bool anyApplied = false;
  bool anyPerfEdit = false;
  bool anyStep = false;  // v0.99.30 (R9): the STEP pattern goes to the sound once, after all of them

  for (const auto& kv : batch) {
    const uint64_t key = kv.first;
    const PanelEdit& e = kv.second;
    anyApplied = true;
    webEditSource_[key] = {e.clientId, e.seq};

    switch (e.type) {
      case PanelEditType::ModeParam:
        synth.setParam(e.a, e.i, e.value);
        break;
      case PanelEditType::SlotParam:
        synth.setSlotParam(e.a, e.b, e.i, e.value);
        break;
      case PanelEditType::AmpParam:
        synth.setAmpParam(e.a, e.i, e.value);
        break;
      case PanelEditType::FxParam:
        synth.setFxParam(e.a, e.i, e.value);
        break;
      case PanelEditType::LfoField:
        synth.setLfoField(e.a, static_cast<og::LfoField>(e.i), e.value);
        break;
      case PanelEditType::MatrixAmt: {
        og::ModSlot m = synth.patch().matrix[static_cast<size_t>(e.a)];
        if (m.source != og::ModSource::None && m.dest != og::ModDest::None) {
          m.amount = std::clamp(e.value, -1.0f, 1.0f);
          synth.setMatrixSlot(e.a, m);
        }
        break;
      }
      case PanelEditType::ChanMute:
        synth.setMute(e.a, e.value >= 0.5f);
        break;
      case PanelEditType::FxBypass:
        synth.setFxBypass(e.a, e.value >= 0.5f);
        break;
      case PanelEditType::FxDry:
        synth.setDry(e.value >= 0.5f);
        break;
      case PanelEditType::ArpParam: {
        const og::ArpParamId id = og::ui::arpParamIdAt(e.i);
        if (id == og::ArpParamId::On) synth.setArp(e.value >= 0.5f, false);
        else if (id == og::ArpParamId::Latch) synth.setLatch(e.value >= 0.5f, false);
        else synth.setArpField(id, e.value, false);
        anyPerfEdit = true;
        perfDirty_ = true;
        if (id == og::ArpParamId::StepLength || id == og::ArpParamId::StepWrap) perfPatternDirty_ = true;
        break;
      }
      case PanelEditType::GlitchParam: {
        const og::GlitchParamId id = og::ui::glitchParamIdAt(e.i);
        synth.setGlitchField(id, e.value, false);
        anyPerfEdit = true;
        perfDirty_ = true;
        break;
      }
      case PanelEditType::StepField:
        synth.setStepField(e.a, static_cast<og::ArpStepField>(e.i), e.value, false, false);
        anyStep = true;
        anyPerfEdit = true;
        perfDirty_ = true;
        perfPatternDirty_ = true;
        break;
      case PanelEditType::Tempo:
        synth.setTempo(static_cast<double>(e.value), false);
        anyPerfEdit = true;
        perfDirty_ = true;
        break;
      case PanelEditType::KeyField: {
        og::KeySettings k = synth.keySettings();
        const int iv = static_cast<int>(std::lround(e.value));
        switch (e.i) {
          case 0: k.lock = static_cast<og::ScaleLock>(std::clamp(iv, 0, og::kScaleLockCount - 1)); break;
          case 1: k.rows = static_cast<og::KeyRows>(std::clamp(iv, 0, og::kKeyRowsCount - 1)); break;
          case 2: k.root = ((iv % 12) + 12) % 12; break;
          case 3: k.scale = std::clamp(iv, 0, og::kScaleCount - 1); break;
          case 4: k.chord = static_cast<og::ChordMode>(std::clamp(iv, 0, og::kChordModeCount - 1)); break;
          case 5: k.notes = std::clamp(iv, 3, 5); break;
          case 6: k.type = static_cast<og::ChordType>(std::clamp(iv, 0, og::kChordTypeCount - 1)); break;
          case 7: k.voicing = static_cast<og::Voicing>(std::clamp(iv, 0, og::kVoicingCount - 1)); break;
          case 8: k.voiceLeading = e.value >= 0.5f; break;
          case 9: k.strumMs = std::clamp(iv, 0, og::kStrumMaxMs); break;
          case 10: k.strumDir = e.value >= 0.5f ? og::StrumDir::Down : og::StrumDir::Up; break;
          default: break;
        }
        synth.setKeySettings(k, true);
        break;
      }
      case PanelEditType::TapeField: {
        og::TapeStopSettings t = synth.tapeStopSettings();
        const int iv = static_cast<int>(std::lround(e.value));
        switch (e.i) {
          case 0: t.mode = static_cast<og::TapeStopMode>(std::clamp(iv, 0, og::kTapeStopModeCount - 1)); break;
          case 1: t.stopMs = std::clamp(iv, og::kTapeStopMinMs, og::kTapeStopMaxMs); break;
          case 2: t.startMs = std::clamp(iv, 0, og::kTapeStopMaxMs); break;
          case 3: t.curve = std::clamp(iv, 0, 100); break;
          default: break;
        }
        synth.setTapeStopSettings(t, false);
        anyPerfEdit = true;
        perfDirty_ = true;
        break;
      }
      case PanelEditType::LoopField: {
        og::LooperSettings ls = synth.looperSettings();
        const int iv = static_cast<int>(std::lround(e.value));
        bool needsPersist = true;
        switch (e.i) {
          case 0: ls.source = static_cast<og::LooperSource>(std::clamp(iv, 0, og::kLooperSourceCount - 1)); break;
          case 1: ls.length = static_cast<og::LooperLength>(std::clamp(iv, 0, og::kLooperLengthCount - 1)); break;
          case 2: ls.quantize = static_cast<og::LooperQuantize>(std::clamp(iv, 0, og::kLooperQuantizeCount - 1)); break;
          case 3: ls.feedback = std::clamp(iv, 0, 100); break;
          case 4: ls.level = std::clamp(iv, 0, 100); break;
          case 5: ls.mute = e.value >= 0.5f; needsPersist = false; break;
          case 6: ls.click = static_cast<og::LooperClick>(std::clamp(iv, 0, og::kLooperClickCount - 1)); break;
          case 7: ls.clickLevel = std::clamp(iv, 0, 100); break;
          case 8: ls.countIn = static_cast<og::LooperCountIn>(std::clamp(iv, 0, og::kLooperCountInCount - 1)); break;
          default: needsPersist = false; break;
        }
        synth.setLooperSettings(ls, false);
        if (needsPersist) {
          anyPerfEdit = true;
          perfDirty_ = true;
        }
        break;
      }
      case PanelEditType::PatchCommon: {
        switch (e.i) {
          case 0: synth.setPatchVoices(static_cast<int>(std::lround(e.value))); break;
          case 1: synth.setPatchMonoMode(e.value >= 0.5f ? og::MonoMode::Retrigger : og::MonoMode::Legato); break;
          case 2: synth.setPatchGainDb(e.value); break;
          default: break;
        }
        break;
      }
      case PanelEditType::EnvField:
        synth.setEnvField(e.a, e.b, static_cast<og::EnvField>(e.i), e.value);
        break;
      case PanelEditType::ChanSplit:
        synth.setSplitParam(e.a, e.i, e.value);
        break;
    }
  }

  if (anyStep) synth.sendStepPattern();

  // Deferred PERF settings persistence: flush on explicit commit (pointerup) or
  // after 400 ms idle so dragging ARP/GLITCH at 30 Hz never hammers disk I/O.
  if (perfDirty_) {
    if (commit) {
      synth.flushPerfSettings(perfPatternDirty_);
      perfDirty_ = false;
      perfPatternDirty_ = false;
      perfSaveDueMs_ = -1.0;
    } else if (anyPerfEdit) {
      perfSaveDueMs_ = ms + 400.0;
    } else if (perfSaveDueMs_ > 0.0 && ms >= perfSaveDueMs_) {
      synth.flushPerfSettings(perfPatternDirty_);
      perfDirty_ = false;
      perfPatternDirty_ = false;
      perfSaveDueMs_ = -1.0;
    }
  }

  return anyApplied;
}

void WebServer::syncPanelSnapshot(og::ui::Synth& synth, double ms, bool forceFull) {
  const og::Patch& p = synth.patch();
  const uint64_t synthRev = synth.patchRevision();
  const int pIdx = synth.patchIndex();
  const bool edited = synth.edited();

  std::string fullEvent;
  std::string paramEvent;
  std::string vizEvent;
  bool vizNeedsUpdate = vizDirty_;
  bool vizForceImmediate = false;

  const og::PatchResources* curRes = synth.resources();
  // v0.99.9.1: by its revision; resources() is the same address for every patch,
  // so the viz built before a sample had loaded stayed ("NO MATERIAL").
  const uint64_t resRev = synth.resourcesRevision();
  if (resRev != lastVizResourcesRev_) {
    lastVizResourcesRev_ = resRev;
    sampleVizPeakCache_.clear();
    vizNeedsUpdate = true;
    vizForceImmediate = true;
  }
  bool imgChanged = false;
  refreshImageGridSnaps(synth, curRes, resRev, imgChanged);
  if (imgChanged) {
    vizNeedsUpdate = true;
    vizForceImmediate = true;
  }

  {
    std::lock_guard<std::mutex> lk(panelMu_);
    bool structural = !panelSnap_.initialized || forceFull || panelSnap_.patchIndex != pIdx ||
                      panelSnap_.patchName != synth.patchName();

    if (!structural && panelSnap_.synthPatchRev != synthRev) {
      // Check channel enabled/mode, slot types, matrix wiring, and envelopes.
      for (int ch = 0; ch < og::config::kNumChannels && !structural; ++ch) {
        const auto& a = p.channels[static_cast<size_t>(ch)];
        const auto& b = panelSnap_.patch.channels[static_cast<size_t>(ch)];
        if (a.enabled != b.enabled || a.mode != b.mode) structural = true;
        for (int s = 0; s < og::config::kNumProcSlots && !structural; ++s) {
          if (a.slots[static_cast<size_t>(s)].type != b.slots[static_cast<size_t>(s)].type) structural = true;
        }
        if (!structural && !envStructureEquals(a.amp.env, b.amp.env)) structural = true;
      }
      for (int s = 0; s < og::config::kNumModSlots && !structural; ++s) {
        const auto& a = p.matrix[static_cast<size_t>(s)];
        const auto& b = panelSnap_.patch.matrix[static_cast<size_t>(s)];
        if (a.source != b.source || a.dest != b.dest || a.via != b.via ||
            a.sourceCc != b.sourceCc || a.viaCc != b.viaCc) {
          structural = true;
        }
      }
      for (int e = 0; e < og::config::kNumFreeEnvelopes && !structural; ++e) {
        if (!envStructureEquals(p.envelopes[static_cast<size_t>(e)], panelSnap_.patch.envelopes[static_cast<size_t>(e)])) {
          structural = true;
        }
      }
      if (!structural &&
          (std::strcmp(p.lyrics.text.data(), panelSnap_.patch.lyrics.text.data()) != 0 ||
           p.lyrics.end != panelSnap_.patch.lyrics.end)) {
        structural = true;
      }
      for (int i = 0; i < og::kNumSampleSlots && !structural; ++i) {
        const auto& a = p.samples[static_cast<size_t>(i)];
        const auto& b = panelSnap_.patch.samples[static_cast<size_t>(i)];
        if (std::strcmp(a.source.data(), b.source.data()) != 0 ||
            a.root != b.root || a.lowKey != b.lowKey || a.highKey != b.highKey ||
            a.lowVel != b.lowVel || a.highVel != b.highVel || a.group != b.group ||
            std::fabs(a.fine - b.fine) > 1e-4f || std::fabs(a.gainDb - b.gainDb) > 1e-4f) {
          structural = true;
        }
      }
      for (int g = 0; g < og::kNumSampleGroups && !structural; ++g) {
        if (p.groupName(g) != panelSnap_.patch.groupName(g)) structural = true;
      }
      for (int i = 0; i < og::kNumImageSlots && !structural; ++i) {
        if (std::strcmp(p.images[static_cast<size_t>(i)].source.data(),
                        panelSnap_.patch.images[static_cast<size_t>(i)].source.data()) != 0) {
          structural = true;
        }
      }
      for (int i = 0; i < og::kNumTableSlots && !structural; ++i) {
        if (std::strcmp(p.tables[static_cast<size_t>(i)].source.data(),
                        panelSnap_.patch.tables[static_cast<size_t>(i)].source.data()) != 0) {
          structural = true;
        }
      }
      for (int i = 0; i < og::config::kNumUserWaves && !structural; ++i) {
        if (std::strcmp(p.waves[static_cast<size_t>(i)].source.data(),
                        panelSnap_.patch.waves[static_cast<size_t>(i)].source.data()) != 0) {
          structural = true;
        }
      }
    }
    if (!structural && synth.patternSlot() != panelSnap_.stepSlot) {
      structural = true;
    }

    auto refreshMatrixLabels = [&]() {
      for (int s = 0; s < og::config::kNumModSlots; ++s) {
        const og::ModSlot& ms = p.matrix[static_cast<size_t>(s)];
        panelSnap_.matrixSrc[static_cast<size_t>(s)] = og::ui::modSourceLabel(ms.source, ms.sourceCc);
        panelSnap_.matrixDst[static_cast<size_t>(s)] = og::ui::modDestLabel(p, ms.dest);
        panelSnap_.matrixVia[static_cast<size_t>(s)] = og::ui::modSourceLabel(ms.via, ms.viaCc);
      }
    };

    if (structural) {
      const bool wasInit = panelSnap_.initialized;
      panelSnap_.initialized = true;
      ++panelSnap_.panelRev;
      panelSnap_.synthPatchRev = synthRev;
      panelSnap_.patchIndex = pIdx;
      panelSnap_.patchName = synth.patchName();
      panelSnap_.edited = edited;
      panelSnap_.tempo = synth.tempo();
      panelSnap_.patch = p;
      for (int ch = 0; ch < 3; ++ch) panelSnap_.muted[static_cast<size_t>(ch)] = synth.muted(ch);
      for (int u = 0; u < og::kFxCount; ++u) panelSnap_.fxBypass[static_cast<size_t>(u)] = synth.fxBypassed(u);
      panelSnap_.dry = synth.dry();
      panelSnap_.arp = synth.arpSettings();
      panelSnap_.step = synth.stepPattern();
      panelSnap_.stepSlot = synth.patternSlot();
      panelSnap_.glitch = synth.glitchSettings();
      panelSnap_.tapeStop = synth.tapeStopSettings();
      panelSnap_.tapeHeld = synth.tapeHeld();
      panelSnap_.looper = synth.looperSettings();
      panelSnap_.maxVoices = synth.maxVoices();
      panelSnap_.effectiveVoices = synth.voiceCount();
      refreshMatrixLabels();
      pendingSseDiffs_.clear();
      webEditSource_.clear();
      {
        std::lock_guard<std::mutex> slk(snapMu_);
        snap_.panelRev = panelSnap_.panelRev;
      }
      if (wasInit && http_.sseClientCount() > 0) {
        fullEvent = jsonDumpSafe(json{{"panelRev", panelSnap_.panelRev}, {"patchIndex", pIdx}, {"edited", edited}});
      }
      vizNeedsUpdate = true;
      vizForceImmediate = true;
    } else {
      auto recordDiff = [&](PanelEditType t, uint8_t a, uint8_t b, uint8_t i, float val) {
        const uint64_t key = panelEditKey(t, a, b, i);
        PanelEdit d;
        d.type = t;
        d.a = a;
        d.b = b;
        d.i = i;
        d.value = val;
        auto it = webEditSource_.find(key);
        if (it != webEditSource_.end()) {
          d.clientId = it->second.first;
          d.seq = it->second.second;
        } else {
          d.clientId = "device";
          d.seq = 0;
        }
        pendingSseDiffs_[key] = std::move(d);
        if (t == PanelEditType::ModeParam || t == PanelEditType::SlotParam || t == PanelEditType::AmpParam ||
            t == PanelEditType::LfoField || t == PanelEditType::Tempo || t == PanelEditType::EnvField) {
          vizNeedsUpdate = true;
        }
      };

      // 1) Patch value diffs (only scanned when Synth patch revision changed)
      if (panelSnap_.synthPatchRev != synthRev) {
        panelSnap_.synthPatchRev = synthRev;
        panelSnap_.edited = edited;
        for (int ch = 0; ch < og::config::kNumChannels; ++ch) {
          const auto& cp = p.channels[static_cast<size_t>(ch)];
          auto& prevCp = panelSnap_.patch.channels[static_cast<size_t>(ch)];
          const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
          for (int i = 0; i < lay.count; ++i) {
            const float nv = cp.params[static_cast<size_t>(i)];
            if (floatDiff(nv, prevCp.params[static_cast<size_t>(i)])) {
              prevCp.params[static_cast<size_t>(i)] = nv;
              recordDiff(PanelEditType::ModeParam, static_cast<uint8_t>(ch), 0, static_cast<uint8_t>(i), nv);
            }
          }
          for (int s = 0; s < og::config::kNumProcSlots; ++s) {
            const auto& sp = cp.slots[static_cast<size_t>(s)];
            auto& prevSp = prevCp.slots[static_cast<size_t>(s)];
            const og::ParamLayout& slay = *og::procOps(sp.type).layout;
            for (int i = 0; i < slay.count; ++i) {
              const float nv = sp.params[static_cast<size_t>(i)];
              if (floatDiff(nv, prevSp.params[static_cast<size_t>(i)])) {
                prevSp.params[static_cast<size_t>(i)] = nv;
                recordDiff(PanelEditType::SlotParam, static_cast<uint8_t>(ch), static_cast<uint8_t>(s),
                           static_cast<uint8_t>(i), nv);
              }
            }
            // v0.99.7: the Image Filter's line (GET /api/curve/state and the
            // panel state read it from here; the mini views follow the viz).
            if (sp.curve != prevSp.curve) {
              prevSp.curve = sp.curve;
              vizNeedsUpdate = true;
            }
          }
          for (int i = 0; i < 6; ++i) {
            const float nv = og::ampParam(p, ch, i);
            const float ov = og::ampParam(panelSnap_.patch, ch, i);
            if (floatDiff(nv, ov)) {
              og::setAmpParam(panelSnap_.patch, ch, i, nv);
              recordDiff(PanelEditType::AmpParam, static_cast<uint8_t>(ch), 0, static_cast<uint8_t>(i), nv);
            }
          }
          // v0.99.13: channel key/velocity split + fixed pitch diffs.
          bool splitChanged = false;
          for (int i = 0; i < og::kSplitParamCount; ++i) {
            const float nv = og::splitParam(p, ch, i);
            const float ov = og::splitParam(panelSnap_.patch, ch, i);
            if (floatDiff(nv, ov)) {
              splitChanged = true;
              recordDiff(PanelEditType::ChanSplit, static_cast<uint8_t>(ch), 0, static_cast<uint8_t>(i), nv);
            }
          }
          if (splitChanged) {
            auto& dst = panelSnap_.patch.channels[static_cast<size_t>(ch)];
            dst.keyLow = cp.keyLow;
            dst.keyHigh = cp.keyHigh;
            dst.keyFadeLo = cp.keyFadeLo;
            dst.keyFadeHi = cp.keyFadeHi;
            dst.velLow = cp.velLow;
            dst.velHigh = cp.velHigh;
            dst.velFadeLo = cp.velFadeLo;
            dst.velFadeHi = cp.velFadeHi;
            dst.keyTrack = cp.keyTrack;
            dst.fixedNote = cp.fixedNote;
          }
        }
        // Master ADSR (indices 6..9)
        for (int i = 6; i < og::kAmpParamCount; ++i) {
          const float nv = og::ampParam(p, 0, i);
          const float ov = og::ampParam(panelSnap_.patch, 0, i);
          if (floatDiff(nv, ov)) {
            og::setAmpParam(panelSnap_.patch, 0, i, nv);
            recordDiff(PanelEditType::AmpParam, 0, 0, static_cast<uint8_t>(i), nv);
          }
        }
        // LFOs
        for (int l = 0; l < og::config::kNumLfos; ++l) {
          for (int f = 0; f < og::kLfoFieldCount; ++f) {
            const auto lf = static_cast<og::LfoField>(f);
            const float nv = og::lfoField(p.lfos[static_cast<size_t>(l)], lf);
            const float ov = og::lfoField(panelSnap_.patch.lfos[static_cast<size_t>(l)], lf);
            if (floatDiff(nv, ov)) {
              og::setLfoField(panelSnap_.patch.lfos[static_cast<size_t>(l)], lf, nv);
              recordDiff(PanelEditType::LfoField, static_cast<uint8_t>(l), 0, static_cast<uint8_t>(f), nv);
            }
          }
        }
        // Matrix amounts
        for (int s = 0; s < og::config::kNumModSlots; ++s) {
          const float nv = p.matrix[static_cast<size_t>(s)].amount;
          if (floatDiff(nv, panelSnap_.patch.matrix[static_cast<size_t>(s)].amount)) {
            panelSnap_.patch.matrix[static_cast<size_t>(s)].amount = nv;
            recordDiff(PanelEditType::MatrixAmt, static_cast<uint8_t>(s), 0, 0, nv);
          }
        }
        // Master FX
        for (int u = 0; u < og::kFxCount; ++u) {
          const og::ParamLayout& lay = og::fxLayout(static_cast<og::FxType>(u));
          for (int i = 0; i < lay.count; ++i) {
            const float nv = p.fx.units[static_cast<size_t>(u)].params[static_cast<size_t>(i)];
            float& ov = panelSnap_.patch.fx.units[static_cast<size_t>(u)].params[static_cast<size_t>(i)];
            if (floatDiff(nv, ov)) {
              ov = nv;
              recordDiff(PanelEditType::FxParam, static_cast<uint8_t>(u), 0, static_cast<uint8_t>(i), nv);
            }
          }
        }
        // Patch Common (VOICES / MONO MODE / PATCH GAIN)
        if (p.voice.voices != panelSnap_.patch.voice.voices) {
          panelSnap_.patch.voice.voices = p.voice.voices;
          recordDiff(PanelEditType::PatchCommon, 0, 0, 0, static_cast<float>(p.voice.voices));
        }
        if (p.voice.monoMode != panelSnap_.patch.voice.monoMode) {
          panelSnap_.patch.voice.monoMode = p.voice.monoMode;
          recordDiff(PanelEditType::PatchCommon, 0, 0, 1, static_cast<float>(p.voice.monoMode));
        }
        if (floatDiff(p.gainDb, panelSnap_.patch.gainDb)) {
          panelSnap_.patch.gainDb = p.gainDb;
          recordDiff(PanelEditType::PatchCommon, 0, 0, 2, p.gainDb);
        }
        // PERF KEY (part of Patch::key)
        {
          const og::KeySettings& nk = p.key;
          og::KeySettings& ok = panelSnap_.patch.key;
          if (nk.lock != ok.lock) { ok.lock = nk.lock; recordDiff(PanelEditType::KeyField, 0, 0, 0, static_cast<float>(nk.lock)); }
          if (nk.rows != ok.rows) { ok.rows = nk.rows; recordDiff(PanelEditType::KeyField, 0, 0, 1, static_cast<float>(nk.rows)); }
          if (nk.root != ok.root) { ok.root = nk.root; recordDiff(PanelEditType::KeyField, 0, 0, 2, static_cast<float>(nk.root)); }
          if (nk.scale != ok.scale) { ok.scale = nk.scale; recordDiff(PanelEditType::KeyField, 0, 0, 3, static_cast<float>(nk.scale)); }
          if (nk.chord != ok.chord) { ok.chord = nk.chord; recordDiff(PanelEditType::KeyField, 0, 0, 4, static_cast<float>(nk.chord)); }
          if (nk.notes != ok.notes) { ok.notes = nk.notes; recordDiff(PanelEditType::KeyField, 0, 0, 5, static_cast<float>(nk.notes)); }
          if (nk.type != ok.type) { ok.type = nk.type; recordDiff(PanelEditType::KeyField, 0, 0, 6, static_cast<float>(nk.type)); }
          if (nk.voicing != ok.voicing) { ok.voicing = nk.voicing; recordDiff(PanelEditType::KeyField, 0, 0, 7, static_cast<float>(nk.voicing)); }
          if (nk.voiceLeading != ok.voiceLeading) { ok.voiceLeading = nk.voiceLeading; recordDiff(PanelEditType::KeyField, 0, 0, 8, nk.voiceLeading ? 1.0f : 0.0f); }
          if (nk.strumMs != ok.strumMs) { ok.strumMs = nk.strumMs; recordDiff(PanelEditType::KeyField, 0, 0, 9, static_cast<float>(nk.strumMs)); }
          if (nk.strumDir != ok.strumDir) { ok.strumDir = nk.strumDir; recordDiff(PanelEditType::KeyField, 0, 0, 10, static_cast<float>(nk.strumDir)); }
        }
        // Continuous envelope point fields (all 19 envelopes: 0..15 free, 16..18 AMP A..C)
        for (int eid = 0; eid < og::kEnvIdCount; ++eid) {
          const og::EnvelopeDef* ne = og::envelopeById(p, eid);
          og::EnvelopeDef* oe = og::envelopeById(panelSnap_.patch, eid);
          if (!ne || !oe || ne->numPoints != oe->numPoints) continue;
          for (int pt = 0; pt < ne->numPoints; ++pt) {
            for (int f = 0; f < og::kEnvFieldCount; ++f) {
              const auto ef = static_cast<og::EnvField>(f);
              const float nv = og::envField(*ne, pt, ef);
              const float ov = og::envField(*oe, pt, ef);
              if (floatDiff(nv, ov)) {
                og::setEnvField(*oe, pt, ef, nv);
                recordDiff(PanelEditType::EnvField, static_cast<uint8_t>(eid), static_cast<uint8_t>(pt),
                           static_cast<uint8_t>(f), nv);
              }
            }
          }
        }
      }

      if (synth.maxVoices() != panelSnap_.maxVoices) {
        panelSnap_.maxVoices = synth.maxVoices();
        recordDiff(PanelEditType::PatchCommon, 0, 0, 3, static_cast<float>(panelSnap_.maxVoices));
      }
      if (synth.voiceCount() != panelSnap_.effectiveVoices) {
        panelSnap_.effectiveVoices = synth.voiceCount();
        recordDiff(PanelEditType::PatchCommon, 0, 0, 4, static_cast<float>(panelSnap_.effectiveVoices));
      }

      // 2) Live non-patch states (mute, FX bypass, DRY, tempo, ARP, GLITCH, STEP)
      for (int ch = 0; ch < 3; ++ch) {
        const bool m = synth.muted(ch);
        if (m != panelSnap_.muted[static_cast<size_t>(ch)]) {
          panelSnap_.muted[static_cast<size_t>(ch)] = m;
          recordDiff(PanelEditType::ChanMute, static_cast<uint8_t>(ch), 0, 0, m ? 1.0f : 0.0f);
        }
      }
      for (int u = 0; u < og::kFxCount; ++u) {
        const bool b = synth.fxBypassed(u);
        if (b != panelSnap_.fxBypass[static_cast<size_t>(u)]) {
          panelSnap_.fxBypass[static_cast<size_t>(u)] = b;
          recordDiff(PanelEditType::FxBypass, static_cast<uint8_t>(u), 0, 0, b ? 1.0f : 0.0f);
        }
      }
      if (synth.dry() != panelSnap_.dry) {
        panelSnap_.dry = synth.dry();
        recordDiff(PanelEditType::FxDry, 0, 0, 0, panelSnap_.dry ? 1.0f : 0.0f);
      }
      if (std::fabs(synth.tempo() - panelSnap_.tempo) > 0.05) {
        panelSnap_.tempo = synth.tempo();
        recordDiff(PanelEditType::Tempo, 0, 0, 0, static_cast<float>(panelSnap_.tempo));
      }

      const og::ArpSettings& arp = synth.arpSettings();
      const og::StepPattern& step = synth.stepPattern();
      const og::ParamLayout& arpLay = og::ui::arpParamLayout();
      for (int i = 0; i < arpLay.count; ++i) {
        const float nv = og::ui::arpParamValue(arp, step, i);
        const float ov = og::ui::arpParamValue(panelSnap_.arp, panelSnap_.step, i);
        if (floatDiff(nv, ov)) {
          recordDiff(PanelEditType::ArpParam, 0, 0, static_cast<uint8_t>(i), nv);
        }
      }
      panelSnap_.arp = arp;

      const og::GlitchSettings& gl = synth.glitchSettings();
      const og::ParamLayout& glLay = og::ui::glitchParamLayout();
      for (int i = 0; i < glLay.count; ++i) {
        const float nv = og::ui::glitchParamValue(gl, i);
        const float ov = og::ui::glitchParamValue(panelSnap_.glitch, i);
        if (floatDiff(nv, ov)) {
          recordDiff(PanelEditType::GlitchParam, 0, 0, static_cast<uint8_t>(i), nv);
        }
      }
      panelSnap_.glitch = gl;

      for (int s = 0; s < og::kStepCount; ++s) {
        const auto& ns = step.steps[static_cast<size_t>(s)];
        auto& os = panelSnap_.step.steps[static_cast<size_t>(s)];
        if (ns.note != os.note) { os.note = ns.note; recordDiff(PanelEditType::StepField, static_cast<uint8_t>(s), 0, 0, static_cast<float>(ns.note)); }
        if (ns.oct != os.oct)   { os.oct = ns.oct;   recordDiff(PanelEditType::StepField, static_cast<uint8_t>(s), 0, 1, static_cast<float>(ns.oct)); }
        if (ns.vel != os.vel)   { os.vel = ns.vel;   recordDiff(PanelEditType::StepField, static_cast<uint8_t>(s), 0, 2, static_cast<float>(ns.vel)); }
        if (ns.gate != os.gate) { os.gate = ns.gate; recordDiff(PanelEditType::StepField, static_cast<uint8_t>(s), 0, 3, static_cast<float>(ns.gate)); }
        if (ns.tie != os.tie)   { os.tie = ns.tie;   recordDiff(PanelEditType::StepField, static_cast<uint8_t>(s), 0, 4, ns.tie ? 1.0f : 0.0f); }
        if (ns.prob != os.prob) { os.prob = ns.prob; recordDiff(PanelEditType::StepField, static_cast<uint8_t>(s), 0, 5, static_cast<float>(ns.prob)); }
      }
      panelSnap_.step.length = step.length;
      panelSnap_.step.wrap = step.wrap;

      // PERF TAPE & LOOP device settings diffs
      {
        const og::TapeStopSettings& nt = synth.tapeStopSettings();
        og::TapeStopSettings& ot = panelSnap_.tapeStop;
        if (nt.mode != ot.mode) { ot.mode = nt.mode; recordDiff(PanelEditType::TapeField, 0, 0, 0, static_cast<float>(nt.mode)); }
        if (nt.stopMs != ot.stopMs) { ot.stopMs = nt.stopMs; recordDiff(PanelEditType::TapeField, 0, 0, 1, static_cast<float>(nt.stopMs)); }
        if (nt.startMs != ot.startMs) { ot.startMs = nt.startMs; recordDiff(PanelEditType::TapeField, 0, 0, 2, static_cast<float>(nt.startMs)); }
        if (nt.curve != ot.curve) { ot.curve = nt.curve; recordDiff(PanelEditType::TapeField, 0, 0, 3, static_cast<float>(nt.curve)); }
        panelSnap_.tapeHeld = synth.tapeHeld();
      }
      {
        const og::LooperSettings& nl = synth.looperSettings();
        og::LooperSettings& ol = panelSnap_.looper;
        if (nl.source != ol.source) { ol.source = nl.source; recordDiff(PanelEditType::LoopField, 0, 0, 0, static_cast<float>(nl.source)); }
        if (nl.length != ol.length) { ol.length = nl.length; recordDiff(PanelEditType::LoopField, 0, 0, 1, static_cast<float>(nl.length)); }
        if (nl.quantize != ol.quantize) { ol.quantize = nl.quantize; recordDiff(PanelEditType::LoopField, 0, 0, 2, static_cast<float>(nl.quantize)); }
        if (nl.feedback != ol.feedback) { ol.feedback = nl.feedback; recordDiff(PanelEditType::LoopField, 0, 0, 3, static_cast<float>(nl.feedback)); }
        if (nl.level != ol.level) { ol.level = nl.level; recordDiff(PanelEditType::LoopField, 0, 0, 4, static_cast<float>(nl.level)); }
        if (nl.mute != ol.mute) { ol.mute = nl.mute; recordDiff(PanelEditType::LoopField, 0, 0, 5, nl.mute ? 1.0f : 0.0f); }
        if (nl.click != ol.click) { ol.click = nl.click; recordDiff(PanelEditType::LoopField, 0, 0, 6, static_cast<float>(nl.click)); }
        if (nl.clickLevel != ol.clickLevel) { ol.clickLevel = nl.clickLevel; recordDiff(PanelEditType::LoopField, 0, 0, 7, static_cast<float>(nl.clickLevel)); }
        if (nl.countIn != ol.countIn) { ol.countIn = nl.countIn; recordDiff(PanelEditType::LoopField, 0, 0, 8, static_cast<float>(nl.countIn)); }
      }

      webEditSource_.clear();

      if (!pendingSseDiffs_.empty()) {
        if (http_.sseClientCount() <= 0) {
          ++panelSnap_.panelRev;
          pendingSseDiffs_.clear();
          std::lock_guard<std::mutex> slk(snapMu_);
          snap_.panelRev = panelSnap_.panelRev;
        } else if (ms - lastParamSseMs_ >= 50.0) {
          lastParamSseMs_ = ms;
          ++panelSnap_.panelRev;
          {
            std::lock_guard<std::mutex> slk(snapMu_);
            snap_.panelRev = panelSnap_.panelRev;
          }
          json deltas = json::array();
          for (const auto& kv : pendingSseDiffs_) {
            const PanelEdit& d = kv.second;
            json item = {{"t", editTypeTag(static_cast<uint8_t>(d.type))}, {"v", d.value}, {"src", d.clientId}};
            if (d.seq > 0) item["seq"] = d.seq;
            switch (d.type) {
              case PanelEditType::ModeParam:
              case PanelEditType::AmpParam:
              case PanelEditType::ChanSplit:
                item["ch"] = d.a;
                item["i"] = d.i;
                break;
              case PanelEditType::SlotParam:
                item["ch"] = d.a;
                item["sl"] = d.b;
                item["i"] = d.i;
                break;
              case PanelEditType::EnvField:
                item["id"] = d.a;
                item["pt"] = d.b;
                item["f"] = d.i;
                break;
              case PanelEditType::FxParam:
              case PanelEditType::LfoField:
              case PanelEditType::StepField:
                item["u"] = d.a;
                item["i"] = d.i;
                break;
              case PanelEditType::MatrixAmt:
              case PanelEditType::FxBypass:
                item["u"] = d.a;
                break;
              case PanelEditType::ChanMute:
                item["ch"] = d.a;
                break;
              case PanelEditType::ArpParam:
              case PanelEditType::GlitchParam:
              case PanelEditType::KeyField:
              case PanelEditType::TapeField:
              case PanelEditType::LoopField:
              case PanelEditType::PatchCommon:
                item["i"] = d.i;
                break;
              case PanelEditType::FxDry:
              case PanelEditType::Tempo:
                break;
            }
            deltas.push_back(std::move(item));
          }
          pendingSseDiffs_.clear();
          paramEvent = jsonDumpSafe(json{{"rev", panelSnap_.panelRev}, {"edited", edited}, {"d", std::move(deltas)}});
        }
      }
    }
  }

  if (vizNeedsUpdate) {
    const bool hasClients = http_.sseClientCount() > 0;
    const bool shouldRebuild = vizForceImmediate || !hasClients || cachedVizJson_.empty() || (ms - lastVizSseMs_ >= 50.0);
    if (shouldRebuild) {
      vizDirty_ = false;
      ++vizRev_;
      std::string nextViz = buildPanelVizJson(synth, vizRev_);
      {
        std::lock_guard<std::mutex> lk(panelMu_);
        cachedVizJson_ = nextViz;
      }
      if (hasClients) {
        lastVizSseMs_ = ms;
        vizEvent = std::move(nextViz);
      }
    } else {
      vizDirty_ = true;
    }
  }

  if (!fullEvent.empty()) http_.broadcastSse("panel", fullEvent);
  if (!paramEvent.empty()) http_.broadcastSse("param", paramEvent);
  if (!vizEvent.empty()) http_.broadcastSse("viz", vizEvent);
}

namespace {

int q1000(float v) { return static_cast<int>(std::lround(std::clamp(v, -1.0f, 1.0f) * 1000.0f)); }
int q1000u(float v) { return static_cast<int>(std::lround(std::clamp(v, 0.0f, 1.0f) * 1000.0f)); }
float r3(float v) { return std::round(v * 1000.0f) / 1000.0f; }

std::string vizNoteName(int midi) {
  static const char* const kNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  const int m = std::clamp(midi, 0, 127);
  return std::string(kNames[m % 12]) + std::to_string(m / 12 - 1);
}

std::string shortFileName(const char* src) {
  if (!src || !*src) return {};
  std::string s = src;
  const size_t sl = s.find_last_of("/\\");
  return sl != std::string::npos ? s.substr(sl + 1) : s;
}

float modeParamOf(const og::ChannelPatch& cp, const char* key) {
  const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
  const int idx = lay.find(key);
  return idx >= 0 ? cp.params[static_cast<size_t>(idx)] : 0.0f;
}

// The value of an enum parameter, within the names it has in the mode's own table.
int modeEnumOf(const og::ChannelPatch& cp, const char* key) {
  const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
  const int idx = lay.find(key);
  if (idx < 0) return 0;
  return std::clamp(static_cast<int>(std::lround(cp.params[static_cast<size_t>(idx)])), 0,
                    std::max(0, lay.params[idx].nameCount - 1));
}

json serializeVoiceMouth(const og::ui::VoiceMouthViz& m) {
  auto packPts = [](const std::vector<std::pair<float, float>>& pts) {
    json a = json::array();
    for (const auto& pt : pts) a.push_back(json::array({q1000u(pt.first), q1000u(pt.second)}));
    return a;
  };
  return json{
      {"dx", q1000u(m.dotX)},
      {"dy", q1000u(m.dotY)},
      {"pose", json::array({q1000u(m.pose.open), q1000u(m.pose.tongueFront), q1000u(m.pose.tongueHigh),
                            q1000u(m.pose.lipRound), q1000u(m.pose.nasal)})},
      {"jaw", q1000u(m.jawOpen)},
      {"fr", q1000u(m.tongueFront)},
      {"hi", q1000u(m.tongueHigh)},
      {"rnd", q1000u(m.lipRound)},
      {"nas", m.nasal ? 1 : 0},
      {"lx", q1000u(m.lipX)},
      {"uly", q1000u(m.upperLipY)},
      {"lly", q1000u(m.lowerLipY)},
      {"tx", q1000u(m.toothX)},
      {"ty0", q1000u(m.toothY0)},
      {"ty1", q1000u(m.toothY1)},
      {"nose", packPts(m.nose)},
      {"np", packPts(m.nasalP)},
      {"roof", packPts(m.roof)},
      {"jawP", packPts(m.jaw)},
      {"tng", packPts(m.tongue)},
      {"flr", packPts(m.floor)},
  };
}

json serializeEnvViz(const og::EnvelopeDef& env, const og::MasterAdsr& adsr, double tempo) {
  og::ui::EnvVizData d;
  og::ui::sampleEnvelopeCurve(env, adsr, tempo, 72, d);
  json pts = json::array();
  for (const auto& pt : d.points) pts.push_back(json::array({q1000u(pt.first), q1000(pt.second)}));
  json cx = json::array();
  json cy = json::array();
  for (size_t i = 0; i < d.curveX.size(); ++i) {
    cx.push_back(q1000u(d.curveX[i]));
    cy.push_back(q1000(d.curveY[i]));
  }
  return json{
      {"bp", d.bipolar},
      {"ms", std::round(d.totalMs * 10.0f) / 10.0f},
      {"n", d.numPoints},
      {"sus", d.sustainX >= 0.0f ? q1000u(d.sustainX) : -1},
      {"ls", d.loopStartX >= 0.0f ? q1000u(d.loopStartX) : -1},
      {"le", d.loopEndX >= 0.0f ? q1000u(d.loopEndX) : -1},
      {"pts", std::move(pts)},
      {"cx", std::move(cx)},
      {"cy", std::move(cy)},
  };
}

}  // namespace

void WebServer::refreshImageGridSnaps(const og::ui::Synth& synth, const og::PatchResources* res, uint64_t resRev,
                                      bool& anyChanged) {
  anyChanged = false;
  const bool resChanged = (resRev != lastImgSnapResRev_);
  lastImgSnapResRev_ = resRev;
  for (int i = 0; i < og::kNumImageSlots; ++i) {
    const size_t si = static_cast<size_t>(i);
    const uint64_t pxRev = synth.imagePixelsRevision(i);
    const bool pxChanged = (pxRev != lastImgSnapPxRev_[si]);
    if (!resChanged && !pxChanged) continue;
    lastImgSnapPxRev_[si] = pxRev;

    const og::ImageGrid* g = res ? res->image(i + 1) : nullptr;
    int w = 0, h = 0;
    std::vector<uint8_t> rgb;
    float aspect = 0.0f;
    if (g && !g->empty()) {
      og::ui::sampleImageGridRgb(*g, 160, 100, w, h, rgb);
      aspect = g->aspect();
    }

    std::lock_guard<std::mutex> lk(panelMu_);
    auto& sn = imgGridSnaps_[si];
    if (sn.w == w && sn.h == h && std::fabs(sn.aspect - aspect) <= 1e-4f && sn.rgb == rgb) continue;
    if (imgSnapRevSeq_ == 0) {
      // Seed monotonically from wall clock so imgRev does not collide with
      // open browser tabs across server restarts (fits inside JS safe integer).
      const auto sec = std::chrono::duration_cast<std::chrono::seconds>(
                           std::chrono::system_clock::now().time_since_epoch())
                           .count();
      imgSnapRevSeq_ = (sec > 0 ? static_cast<uint64_t>(sec) : 1ull) * 100000ull;
    }
    sn.rev = ++imgSnapRevSeq_;
    sn.w = w;
    sn.h = h;
    sn.aspect = aspect;
    sn.rgb = std::move(rgb);
    anyChanged = true;
  }
}

std::string WebServer::buildPanelVizJson(og::ui::Synth& synth, uint64_t rev) {
  const og::Patch& p = synth.patch();
  const og::PatchResources* res = synth.resources();
  static const og::PatchResources kEmptyRes;
  const og::PatchResources& safeRes = res ? *res : kEmptyRes;
  const double sr = synth.engine().sampleRate() > 0.0 ? synth.engine().sampleRate() : 48000.0;
  const double tempo = synth.tempo();

  std::array<uint64_t, og::kNumImageSlots> imgRevs{};
  std::array<float, og::kNumImageSlots> imgAspects{};
  std::array<bool, og::kNumImageSlots> imgPresent{};
  {
    std::lock_guard<std::mutex> lk(panelMu_);
    for (int i = 0; i < og::kNumImageSlots; ++i) {
      const auto& sn = imgGridSnaps_[static_cast<size_t>(i)];
      imgRevs[static_cast<size_t>(i)] = sn.rev;
      imgAspects[static_cast<size_t>(i)] = sn.aspect;
      imgPresent[static_cast<size_t>(i)] = sn.w > 0 && sn.h > 0;
    }
  }

  auto cachedPeaks96 = [&](const og::SampleData* sd) -> json {
    if (!sd || sd->frames() <= 0) return json::array();
    auto it = sampleVizPeakCache_.find(sd);
    if (it == sampleVizPeakCache_.end()) {
      std::vector<float> norm;
      og::ui::sampleOverviewPeakNormalized(sd, 96, norm);
      std::vector<int> q(norm.size());
      for (size_t k = 0; k < norm.size(); ++k) q[k] = q1000u(norm[k]);
      it = sampleVizPeakCache_.emplace(sd, std::move(q)).first;
    }
    return it->second;
  };

  json channels = json::array();
  for (int ch = 0; ch < og::config::kNumChannels; ++ch) {
    const og::ChannelPatch& cp = p.channels[static_cast<size_t>(ch)];
    const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
    json src = json::object();

    if (cp.enabled) {
      switch (cp.mode) {
        case og::SynthMode::VA: {
          const int mWave = static_cast<int>(modeParamOf(cp, "main_wave"));
          const float mShape = modeParamOf(cp, "main_pw");
          const int mUserRef = static_cast<int>(std::lround(modeParamOf(cp, "main_user")));
          const og::MipWave* mUser =
              mWave == 6 && res && mUserRef >= 1 && mUserRef <= 8 ? res->waves[static_cast<size_t>(mUserRef - 1)] : nullptr;
          const int dWave = static_cast<int>(modeParamOf(cp, "mod_wave"));
          const float dShape = modeParamOf(cp, "mod_pw");
          const int dUserRef = static_cast<int>(std::lround(modeParamOf(cp, "mod_user")));
          const og::MipWave* dUser =
              dWave == 6 && res && dUserRef >= 1 && dUserRef <= 8 ? res->waves[static_cast<size_t>(dUserRef - 1)] : nullptr;
          std::array<float, 96> mainBuf{}, modBuf{};
          og::ui::sampleVaWave(mWave, mShape, mUser, 3, 96, mainBuf.data(), 1u, false);
          og::ui::sampleVaWave(dWave, dShape, dUser, 3, 96, modBuf.data(), 1u, false);
          json mainQ = json::array(), modQ = json::array();
          for (float v : mainBuf) mainQ.push_back(q1000(v));
          for (float v : modBuf) modQ.push_back(q1000(v));
          auto waveText = [&](const char* wk, int wv, float sh) {
            std::string t = og::formatParam(lay.params[lay.find(wk)], static_cast<float>(wv));
            if (wv == 1 || (wv != 4 && wv != 5 && std::fabs(sh - 0.5f) > 0.005f))
              t += " " + std::to_string(static_cast<int>(std::lround(sh * 100.0f))) + "%";
            return t;
          };
          src = {
              {"kind", "va"},
              {"cfg", static_cast<int>(std::lround(modeParamOf(cp, "config")))},
              {"mainLabel", waveText("main_wave", mWave, mShape)},
              {"modLabel", waveText("mod_wave", dWave, dShape)},
              {"main", std::move(mainQ)},
              {"mod", std::move(modQ)},
          };
          break;
        }
        case og::SynthMode::FM: {
          const int g0 = og::kFmOps * og::kFmOpParams;
          const int algo = std::clamp(static_cast<int>(std::lround(cp.params[static_cast<size_t>(g0)])), 0, og::fmAlgoCount() - 1);
          const og::FmAlgoInfo al = og::fmAlgo(algo);
          const uint8_t act = al.active();
          json ops = json::array(), cars = json::array(), fbs = json::array(), mods = json::array();
          for (int k = 0; k < og::kFmOps; ++k) {
            if (act & (1u << k)) ops.push_back(k);
            if (al.carriers & (1u << k)) cars.push_back(k);
            if (al.feedback & (1u << k)) fbs.push_back(k);
            json mlist = json::array();
            for (int m = 0; m < og::kFmOps; ++m)
              if (al.mods[static_cast<size_t>(k)] & (1u << m)) mlist.push_back(m);
            mods.push_back(std::move(mlist));
          }
          src = {
              {"kind", "fm"},
              {"algo", algo},
              {"ops", std::move(ops)},
              {"carriers", std::move(cars)},
              {"mods", std::move(mods)},
              {"fb", std::move(fbs)},
              {"fbAmt", r3(cp.params[static_cast<size_t>(g0 + 1)])},
          };
          break;
        }
        case og::SynthMode::Wavetable: {
          const float pos = std::clamp(modeParamOf(cp, "position"), 0.0f, 1.0f);
          const int tableRef = static_cast<int>(std::lround(modeParamOf(cp, "table")));
          const og::WavetableData* wt = res ? res->table(tableRef) : nullptr;
          json frames = json::array();
          json curWave = json::array();
          int count = 0, cur = 0;
          if (wt && wt->frameCount() > 0) {
            count = wt->frameCount();
            cur = static_cast<int>(std::lround(pos * static_cast<float>(count - 1)));
            const int m = std::min(count, 14);
            const int sz = og::WavetableData::levelSize(0);
            auto sampleFrame = [&](int fi) {
              const float* fr = wt->frame(0, fi);
              json arr = json::array();
              for (int i = 0; i <= 32; ++i) {
                const float v = fr[static_cast<size_t>(i * sz / 32) % static_cast<size_t>(sz)];
                arr.push_back(q1000(v));
              }
              return arr;
            };
            for (int k = 0; k < m; ++k) {
              const int f = m > 1 ? static_cast<int>(std::lround(static_cast<double>(k) * (count - 1) / (m - 1))) : 0;
              frames.push_back(sampleFrame(f));
            }
            curWave = sampleFrame(cur);
          }
          src = {
              {"kind", "wt"},
              {"pos", r3(pos)},
              {"count", count},
              {"cur", cur},
              {"frames", std::move(frames)},
              {"curWave", std::move(curWave)},
          };
          break;
        }
        case og::SynthMode::Additive: {
          const float morph = std::clamp(modeParamOf(cp, "morph"), 0.0f, 1.0f);
          float now[og::kAdditiveMaxPartials]{}, a[og::kAdditiveMaxPartials]{}, b[og::kAdditiveMaxPartials]{};
          const int n = og::additivePartials(cp.params.data(), morph, now);
          og::additivePartials(cp.params.data(), 0.0f, a);
          og::additivePartials(cp.params.data(), 1.0f, b);
          const int shownN = std::min(n, 32);
          json nowQ = json::array(), aQ = json::array(), bQ = json::array();
          for (int k = 0; k < shownN; ++k) {
            nowQ.push_back(q1000u(now[k]));
            aQ.push_back(q1000u(a[k]));
            bQ.push_back(q1000u(b[k]));
          }
          auto shortShape = [](std::string s) {
            if (s == "SQUARE") return std::string("SQR");
            if (s == "TRIANGLE") return std::string("TRI");
            return s.substr(0, 4);
          };
          src = {
              {"kind", "add"},
              {"n", n},
              {"morph", r3(morph)},
              {"shapeA", shortShape(og::formatParam(lay.params[lay.find("shape_a")], modeParamOf(cp, "shape_a")))},
              {"shapeB", shortShape(og::formatParam(lay.params[lay.find("shape_b")], modeParamOf(cp, "shape_b")))},
              {"now", std::move(nowQ)},
              {"a", std::move(aQ)},
              {"b", std::move(bQ)},
          };
          break;
        }
        case og::SynthMode::Granular: {
          const bool live = modeParamOf(cp, "source") >= 0.5f;
          const int sampleRef = static_cast<int>(std::lround(modeParamOf(cp, "sample")));
          const og::SampleData* sd = nullptr;
          std::string name;
          double dur = 0.0;
          if (!live && res) {
            if (const og::SampleZone* z = res->sample(sampleRef)) sd = z->data;
            const int sIdx = std::clamp(sampleRef - 1, 0, og::kNumSampleSlots - 1);
            name = shortFileName(p.samples[static_cast<size_t>(sIdx)].source.data());
            if (sd && sd->frames() > 0) dur = static_cast<double>(sd->frames()) / sr;
          }
          src = {
              {"kind", "gran"},
              {"live", live},
              {"name", name},
              {"durSec", std::round(dur * 10.0) / 10.0},
              {"pos", r3(std::clamp(modeParamOf(cp, "position"), 0.0f, 1.0f))},
              {"jitter", r3(std::clamp(modeParamOf(cp, "jitter"), 0.0f, 1.0f))},
              {"peaks", cachedPeaks96(sd)},
          };
          break;
        }
        case og::SynthMode::Sampler: {
          const int g = std::clamp(static_cast<int>(std::lround(modeParamOf(cp, "group"))), 0, 3);
          std::vector<int> zs;
          for (int i = 0; i < og::kNumSampleSlots; ++i) {
            const auto& sl = p.samples[static_cast<size_t>(i)];
            if (sl.group == g && !sl.empty()) zs.push_back(i);
          }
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
          const int cur = zs.empty() ? -1 : zs.front();
          const og::SampleData* sd = nullptr;
          if (res && cur >= 0) {
            if (const og::SampleZone* z = res->sample(cur + 1)) sd = z->data;
          }
          json zArr = json::array();
          for (int i : zs) {
            const auto& z = p.samples[static_cast<size_t>(i)];
            zArr.push_back({{"lo", z.lowKey}, {"hi", z.highKey}, {"root", z.root}, {"name", vizNoteName(z.root)}, {"sel", i == cur}});
          }
          src = {
              {"kind", "samp"},
              {"name", cur >= 0 ? shortFileName(p.samples[static_cast<size_t>(cur)].source.data()) : std::string("--")},
              {"loop", modeParamOf(cp, "play_mode") >= 0.5f},
              {"start", r3(modeParamOf(cp, "start"))},
              {"end", r3(modeParamOf(cp, "end"))},
              {"ls", r3(modeParamOf(cp, "loop_start"))},
              {"le", r3(modeParamOf(cp, "loop_end"))},
              {"loKey", lo},
              {"hiKey", hi},
              {"zones", std::move(zArr)},
              {"peaks", cachedPeaks96(sd)},
          };
          break;
        }
        case og::SynthMode::Tape: {
          const int g = std::clamp(static_cast<int>(std::lround(modeParamOf(cp, "group"))), 0, 3);
          int zCount = 0;
          for (int i = 0; i < og::kNumSampleSlots; ++i) {
            const auto& sl = p.samples[static_cast<size_t>(i)];
            if (sl.group == g && !sl.empty()) ++zCount;
          }
          src = {
              {"kind", "tape"},
              {"group", g},
              {"groupName", p.groupName(g)},
              {"count", zCount},
              {"lenSec", std::round(modeParamOf(cp, "tape_length") * 10.0f) / 10.0f},
              {"speed", r3(modeParamOf(cp, "speed"))},
              {"wow", r3(modeParamOf(cp, "wow"))},
              {"flutter", r3(modeParamOf(cp, "flutter"))},
          };
          break;
        }
        case og::SynthMode::ImageSynth: {
          const int slot = std::clamp(static_cast<int>(std::lround(modeParamOf(cp, "image"))), 1, og::kNumImageSlots);
          const size_t si = static_cast<size_t>(slot - 1);
          src = {
              {"kind", "img"},
              {"slot", slot},
              {"hasImg", imgPresent[si]},
              {"aspect", r3(imgAspects[si])},
              {"imgRev", imgRevs[si]},
              {"start", r3(modeParamOf(cp, "start"))},
              {"end", r3(modeParamOf(cp, "end"))},
              {"pos", r3(modeParamOf(cp, "position"))},
          };
          break;
        }
        case og::SynthMode::Voice: {
          json kana = json::array(), romaji = json::array();
          for (int i = 0; i < p.lyrics.count; ++i) {
            const og::Syllable& s = p.lyrics.syllables[static_cast<size_t>(i)];
            kana.push_back(og::syllableKana(s));
            romaji.push_back(og::syllableRomaji(s));
          }
          const float vVal = modeParamOf(cp, "vowel");
          const float f1t = modeParamOf(cp, "f1_trim");
          const float f2t = modeParamOf(cp, "f2_trim");
          og::ui::VoiceMouthViz mv;
          og::ui::computeVoiceMouth(vVal, f1t, f2t, false, mv);
          src = {
              {"kind", "voice"},
              {"vowel", r3(vVal)},
              {"f1Trim", r3(f1t)},
              {"f2Trim", r3(f2t)},
              {"mouth", serializeVoiceMouth(mv)},
              {"count", p.lyrics.count},
              {"end", p.lyrics.end == og::LyricsEnd::Stop ? 1 : 0},
              {"text", p.lyrics.text.data()},
              {"kana", std::move(kana)},
              {"romaji", std::move(romaji)},
          };
          break;
        }
        case og::SynthMode::Vector: {
          static const char* const kWave[7] = {"SAW", "PULSE", "TRI", "SINE", "WHITE", "PINK", "USER"};
          const bool pathOn = modeParamOf(cp, "path") >= 0.5f;
          const bool pathLoop = modeParamOf(cp, "path_loop") >= 0.5f;
          const int nPts = std::clamp(static_cast<int>(std::lround(modeParamOf(cp, "path_points"))), 2, 8);
          const int p0 = lay.find("p1_x");
          json pathArr = json::array();
          if (p0 >= 0) {
            for (int i = 0; i < nPts; ++i) {
              const float px = cp.params[static_cast<size_t>(p0 + i * 4)];
              const float py = cp.params[static_cast<size_t>(p0 + i * 4 + 1)];
              pathArr.push_back(json::array({r3(px), r3(py)}));
            }
          }
          float x = modeParamOf(cp, "x"), y = modeParamOf(cp, "y");
          if (pathOn && p0 >= 0) {
            x += cp.params[static_cast<size_t>(p0)];
            y += cp.params[static_cast<size_t>(p0 + 1)];
          }
          x = std::clamp(x, -1.0f, 1.0f);
          y = std::clamp(y, -1.0f, 1.0f);
          json corners = json::array();
          for (int k = 0; k < 4; ++k) {
            const int base = k * 6;
            const int wv = std::clamp(static_cast<int>(std::lround(cp.params[static_cast<size_t>(base)])), 0, 6);
            const int uRef = static_cast<int>(std::lround(cp.params[static_cast<size_t>(base + 1)]));
            const float sh = cp.params[static_cast<size_t>(base + 2)];
            const og::MipWave* user =
                wv == 6 && res && uRef >= 1 && uRef <= 8 ? res->waves[static_cast<size_t>(uRef - 1)] : nullptr;
            std::array<float, 32> wbuf{};
            og::ui::sampleVaWave(wv, sh, user, 1, 32, wbuf.data(), 7u + static_cast<uint32_t>(k), true);
            json wq = json::array();
            for (float fv : wbuf) wq.push_back(q1000(fv));
            std::string nm = kWave[wv];
            if (wv == 6 && uRef >= 1) nm += " " + std::to_string(uRef);
            corners.push_back({{"name", nm}, {"wave", std::move(wq)}});
          }
          src = {
              {"kind", "vector"},
              {"x", r3(x)},
              {"y", r3(y)},
              {"pathOn", pathOn},
              {"pathLoop", pathLoop},
              {"path", std::move(pathArr)},
              {"corners", std::move(corners)},
          };
          break;
        }
        case og::SynthMode::West: {
          og::ui::WestVizData wd;
          og::ui::sampleWestCurves(cp, 48, 64, 48, 48, wd);
          auto packS = [](const std::vector<float>& v) {
            json a = json::array();
            for (float x : v) a.push_back(q1000(x));
            return a;
          };
          auto packU = [](const std::vector<float>& v) {
            json a = json::array();
            for (float x : v) a.push_back(q1000u(x));
            return a;
          };
          const float fm = modeParamOf(cp, "fm"), am = modeParamOf(cp, "am");
          const bool fixed = modeParamOf(cp, "mod_track") >= 0.5f;
          const char* mKey = fixed ? "mod_freq" : "mod_ratio";
          const std::string mv = og::formatParam(lay.params[lay.find(mKey)], modeParamOf(cp, mKey));
          static const char* const kLpg[3] = {"VCA", "LPF", "BOTH"};
          const int lpg = std::clamp(static_cast<int>(std::lround(modeParamOf(cp, "lpg_mode"))), 0, 2);
          src = {
              {"kind", "west"},
              {"fold", r3(modeParamOf(cp, "fold"))},
              {"sym", r3(modeParamOf(cp, "symmetry"))},
              {"stages", static_cast<int>(std::lround(modeParamOf(cp, "stages")))},
              {"modOn", fm > 0.0f || am > 0.0f},
              {"modLabel", "MOD " + mv},
              {"modDir", (fm > 0.0f || am <= 0.0f) ? "FM→" : "AM→"},
              {"lpgLabel", std::string("LPG · ") + kLpg[lpg]},
              {"open", r3(modeParamOf(cp, "open"))},
              {"strike", r3(modeParamOf(cp, "strike"))},
              {"decayMs", std::round(modeParamOf(cp, "decay_ms"))},
              {"curve", packS(wd.curve)},
              {"raw", packS(wd.raw)},
              {"folded", packS(wd.folded)},
              {"mod", packS(wd.mod)},
              {"gate", packU(wd.gate)},
          };
          break;
        }
        case og::SynthMode::Grand: {  // the plan of the piano (ui/viz_data), the knobs its picture shows
          const og::ui::GrandPlan& g = og::ui::grandPlan();
          json kx = json::array(), ke = json::array(), rim = json::array();
          for (size_t k = 0; k < g.x.size(); ++k) kx.push_back(q1000u(g.x[k])), ke.push_back(q1000u(g.end[k]));
          for (const auto& pt : g.rim) rim.push_back(json::array({q1000u(pt.first), q1000u(pt.second)}));
          src = {
              {"kind", "grand"},
              {"voices", std::clamp(synth.maxVoices(), 1, og::grand::kMaxVoices)},
              {"bright", r3(modeParamOf(cp, "bright"))},
              {"hammer", r3(modeParamOf(cp, "hammer"))},
              {"body", r3(modeParamOf(cp, "body"))},
              {"x", std::move(kx)},
              {"end", std::move(ke)},
              {"rim", std::move(rim)},
          };
          break;
        }
        case og::SynthMode::Modal: {
          float ratio[og::kModalMaxModes]{}, gain[og::kModalMaxModes]{};
          const int n = og::modalPicture(cp.params.data(), 60.0, sr, ratio, gain);
          float top = 1e-6f;
          for (int k = 0; k < n; ++k) top = std::max(top, std::fabs(gain[k]));
          json rArr = json::array(), gArr = json::array();
          for (int k = 0; k < n; ++k) {
            rArr.push_back(r3(ratio[k]));
            gArr.push_back(q1000u(std::fabs(gain[k]) / top));
          }
          src = {
              {"kind", "modal"},
              {"material", modeEnumOf(cp, "material")},
              {"exciter", modeEnumOf(cp, "exciter")},
              {"modes", 8 * (std::clamp(static_cast<int>(std::lround(modeParamOf(cp, "modes"))), 0, 3) + 1)},
              {"pos", r3(std::clamp(modeParamOf(cp, "position"), 0.0f, 1.0f))},
              {"ratios", std::move(rArr)},
              {"gains", std::move(gArr)},
          };
          break;
        }
        case og::SynthMode::Vocoder: {
          const int bands = og::vocoder::bandCount(modeParamOf(cp, "bands"));
          const float lo = modeParamOf(cp, "range_lo");
          const float hi = std::max(modeParamOf(cp, "range_hi"), lo * 1.5f);
          src = {
              {"kind", "vocoder"},
              {"src", std::clamp(static_cast<int>(std::lround(modeParamOf(cp, "source"))), 0, og::vocoder::kSourceCount - 1)},
              {"bands", bands},
              {"formant", r3(modeParamOf(cp, "formant"))},
              {"loHz", std::round(lo)},
              {"hiHz", std::round(hi)},
              {"freeze", modeParamOf(cp, "freeze") >= 0.5f},
          };
          break;
        }
      }
    }

    json slots = json::array();
    for (int s = 0; s < og::config::kNumProcSlots; ++s) {
      const og::ProcSlotPatch& sp = cp.slots[static_cast<size_t>(s)];
      const og::ProcOps& po = og::procOps(sp.type);
      const og::ParamLayout& slay = *po.layout;
      json sj = {{"kind", "off"}};
      if (sp.type == og::ProcType::Filter || sp.type == og::ProcType::Comb || sp.type == og::ProcType::Formant) {
        std::array<float, 160> db{};
        og::ui::sampleSlotResponseDb(sp, sr, 60.0, 160, db.data());
        json dbQ = json::array();
        for (float v : db) dbQ.push_back(static_cast<int>(std::lround(v * 10.0f)));
        std::string label;
        if (sp.type == og::ProcType::Filter) {
          label = og::formatParam(slay.params[slay.find("filter_type")],
                                  sp.params[static_cast<size_t>(slay.find("filter_type"))]) +
                  " " +
                  og::formatParam(slay.params[slay.find("cutoff")],
                                  sp.params[static_cast<size_t>(slay.find("cutoff"))]);
        } else if (sp.type == og::ProcType::Comb) {
          label = og::formatParam(slay.params[slay.find("freq")], sp.params[static_cast<size_t>(slay.find("freq"))]);
        } else {
          static const char* const kVowels[5] = {"A", "E", "I", "O", "U"};
          label = std::string("VOWEL ") + kVowels[std::clamp(static_cast<int>(std::lround(sp.params[0] * 4.0f)), 0, 4)];
        }
        sj = {{"kind", "resp"}, {"label", label}, {"db", std::move(dbQ)}};
      } else if (sp.type == og::ProcType::Ring) {
        std::array<float, 64> wv{};
        og::ui::sampleSlotRing(sp, safeRes, 64, wv.data());
        json wq = json::array();
        for (float v : wv) wq.push_back(q1000(v));
        const bool fixed = sp.params[static_cast<size_t>(slay.find("freq_mode"))] >= 0.5f;
        const char* key = fixed ? "freq" : "ratio";
        const std::string label =
            og::formatParam(slay.params[slay.find(key)], sp.params[static_cast<size_t>(slay.find(key))]);
        sj = {{"kind", "ring"}, {"label", label}, {"wave", std::move(wq)}};
      } else if (sp.type == og::ProcType::Shaper) {
        og::ui::ShaperVizData sd;
        og::ui::sampleSlotShaper(sp, safeRes, 48, 64, sd);
        json cq = json::array(), iq = json::array(), oq = json::array();
        for (float v : sd.curve) cq.push_back(q1000(v));
        for (float v : sd.inWave) iq.push_back(q1000(v));
        for (float v : sd.outWave) oq.push_back(q1000(v));
        sj = {{"kind", "shaper"}, {"curve", std::move(cq)}, {"in", std::move(iq)}, {"out", std::move(oq)}};
      } else if (og::isCurveSource(sp)) {
        // v0.99.7: the CURVE: the drawn line and the line that acts (SHIFT,
        // DEPTH), 64 points over 20 Hz .. 20 kHz, in tenths of a dB.
        json dq = json::array(), aq = json::array();
        const float shift = sp.params[static_cast<size_t>(og::kImgFltPositionParam)];
        const float depth = sp.params[static_cast<size_t>(og::kImgFltDepthParam)];
        for (int i = 0; i < 64; ++i) {
          const double x = i / 63.0;
          dq.push_back(static_cast<int>(std::lround(og::curveDb(sp.curve, x) * 10.0f)));
          aq.push_back(static_cast<int>(std::lround(og::curveBandDb(sp.curve, og::curveXToHz(x), shift, depth) * 10.0f)));
        }
        sj = {{"kind", "imgcurve"}, {"drawn", std::move(dq)}, {"acts", std::move(aq)}};
      } else if (sp.type == og::ProcType::ImageFilter) {
        const int slot = std::clamp(static_cast<int>(std::lround(sp.params[static_cast<size_t>(slay.find("image"))])),
                                    1, og::kNumImageSlots);
        const size_t si = static_cast<size_t>(slot - 1);
        sj = {{"kind", "imgflt"}, {"slot", slot}, {"hasImg", imgPresent[si]}, {"aspect", r3(imgAspects[si])}, {"imgRev", imgRevs[si]}};
      }
      slots.push_back(std::move(sj));
    }

    channels.push_back({
        {"enabled", cp.enabled},
        {"mode", static_cast<int>(cp.mode)},
        {"src", std::move(src)},
        {"slots", std::move(slots)},
        {"ampEnv", serializeEnvViz(cp.amp.env, p.masterAdsr, tempo)},
    });
  }

  json lfos = json::array();
  for (int l = 0; l < og::config::kNumLfos; ++l) {
    std::array<float, 64> lv{};
    og::ui::sampleLfoCurve(p.lfos[static_cast<size_t>(l)], res, 64, lv.data());
    json lq = json::array();
    for (float v : lv) lq.push_back(q1000(v));
    lfos.push_back(std::move(lq));
  }

  json envs = json::array();
  for (int e = 0; e < og::config::kNumFreeEnvelopes; ++e) {
    const auto& ev = p.envelopes[static_cast<size_t>(e)];
    if (ev.numPoints >= 2) {
      json ej = serializeEnvViz(ev, p.masterAdsr, tempo);
      ej["id"] = e;
      envs.push_back(std::move(ej));
    } else {
      envs.push_back(nullptr);
    }
  }

  return jsonDumpSafe(json{
      {"rev", rev},
      {"channels", std::move(channels)},
      {"lfos", std::move(lfos)},
      {"envs", std::move(envs)},
  });
}

void WebServer::handleGetPanelViz(HttpResponse& resp) const {
  std::lock_guard<std::mutex> lk(panelMu_);
  resp.contentType = "application/json; charset=utf-8";
  resp.setHeader("Cache-Control", "no-store");
  if (cachedVizJson_.empty()) {
    resp.body = "{\"rev\":0,\"channels\":[],\"lfos\":[],\"envs\":[]}";
  } else {
    resp.body = cachedVizJson_;
  }
}

void WebServer::handleGetPanelImage(const HttpRequest& req, HttpResponse& resp) const {
  int slot = 0;
  try {
    slot = std::stoi(req.queryParam("slot"));
  } catch (...) {
    slot = 0;
  }
  if (slot < 1 || slot > og::kNumImageSlots) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"invalid slot\"}";
    return;
  }
  const size_t si = static_cast<size_t>(slot - 1);

  uint64_t snapRev = 0;
  int w = 0, h = 0;
  std::vector<uint8_t> rgb;
  {
    std::lock_guard<std::mutex> lk(panelMu_);
    const auto& sn = imgGridSnaps_[si];
    if (sn.w <= 0 || sn.h <= 0 || sn.rgb.empty()) {
      resp.status = 404;
      resp.body = "{\"ok\":false,\"error\":\"no image in slot\"}";
      return;
    }
    snapRev = sn.rev;
    w = sn.w;
    h = sn.h;
    // Check PNG cache before copying RGB if possible.
    std::lock_guard<std::mutex> plk(imgPngMu_);
    if (imgPngCaches_[si].rev == snapRev && !imgPngCaches_[si].png.empty()) {
      resp.contentType = "image/png";
      resp.setHeader("Content-Security-Policy", "sandbox; default-src 'none'; img-src 'self'");
      resp.setHeader("Cache-Control", "no-store");
      char hdr[32];
      std::snprintf(hdr, sizeof hdr, "%.2f", imgPngCaches_[si].encodeMs);
      resp.setHeader("X-OG-Encode-Ms", hdr);
      resp.setHeader("X-OG-Cache", "hit");
      if (req.method != "HEAD") {
        resp.body.assign(reinterpret_cast<const char*>(imgPngCaches_[si].png.data()), imgPngCaches_[si].png.size());
      } else {
        resp.headContentLength = static_cast<int64_t>(imgPngCaches_[si].png.size());
      }
      return;
    }
    rgb = sn.rgb;
  }

  // Encode PNG strictly off the UI and audio threads (on this HTTP worker thread).
  const auto t0 = std::chrono::steady_clock::now();
  std::vector<uint8_t> png;
  if (!og::encodePngRgb(w, h, rgb, png)) {
    resp.status = 500;
    resp.body = "{\"ok\":false,\"error\":\"png encode failed\"}";
    return;
  }
  const double encMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

  {
    std::lock_guard<std::mutex> plk(imgPngMu_);
    if (imgPngCaches_[si].rev <= snapRev) {
      imgPngCaches_[si].rev = snapRev;
      imgPngCaches_[si].png = png;
      imgPngCaches_[si].encodeMs = encMs;
    }
  }

  resp.contentType = "image/png";
  resp.setHeader("Content-Security-Policy", "sandbox; default-src 'none'; img-src 'self'");
  resp.setHeader("Cache-Control", "no-store");
  char hdr[32];
  std::snprintf(hdr, sizeof hdr, "%.2f", encMs);
  resp.setHeader("X-OG-Encode-Ms", hdr);
  resp.setHeader("X-OG-Cache", "miss");
  if (req.method != "HEAD") {
    resp.body.assign(reinterpret_cast<const char*>(png.data()), png.size());
  } else {
    resp.headContentLength = static_cast<int64_t>(png.size());
  }
}

// --- 15 Hz PANEL / KNOBS Live Animation Stream (v0.99.1.1 Stage 2) ----------

void WebServer::handlePostPanelLive(const HttpRequest& req, HttpResponse& resp) {
  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  const std::string cid = jsonStr(j, "clientId");
  if (cid.empty() || cid.size() > 64) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"missing clientId\"}";
    return;
  }
  const bool active = jsonBool(j, "active", true);
  const auto now = std::chrono::steady_clock::now();
  const auto timeout = std::chrono::milliseconds(std::max(100, cfg_.liveTimeoutMs));
  int count = 0;
  {
    std::lock_guard<std::mutex> lk(liveMu_);
    for (auto it = liveClients_.begin(); it != liveClients_.end();) {
      if (now - it->second >= timeout) it = liveClients_.erase(it);
      else ++it;
    }
    if (active) {
      if (liveClients_.size() < 32 || liveClients_.count(cid) > 0) {
        liveClients_[cid] = now;
      }
    } else {
      liveClients_.erase(cid);
    }
    count = static_cast<int>(liveClients_.size());
  }
  resp.status = 200;
  resp.contentType = "application/json; charset=utf-8";
  resp.body = json{{"ok", true}, {"active", active}, {"subscribers", count}}.dump();
}

int WebServer::liveSubscriberCount() const {
  const auto now = std::chrono::steady_clock::now();
  const auto timeout = std::chrono::milliseconds(std::max(100, cfg_.liveTimeoutMs));
  std::lock_guard<std::mutex> lk(liveMu_);
  int n = 0;
  for (const auto& kv : liveClients_) {
    if (now - kv.second < timeout) ++n;
  }
  return n;
}

void WebServer::pumpPanelLive(og::ui::Synth& synth, double ms) {
  const auto now = std::chrono::steady_clock::now();
  const auto timeout = std::chrono::milliseconds(std::max(100, cfg_.liveTimeoutMs));
  int subscribers = 0;
  {
    std::lock_guard<std::mutex> lk(liveMu_);
    for (auto it = liveClients_.begin(); it != liveClients_.end();) {
      if (now - it->second >= timeout) it = liveClients_.erase(it);
      else ++it;
    }
    subscribers = static_cast<int>(liveClients_.size());
  }

  if (subscribers <= 0 || http_.sseClientCount() <= 0) {
    lastLiveHash_ = 0;
    lastLiveHadMotion_ = false;
    return;
  }

  // Keep lock-free DisplayTap armed while at least one PANEL/KNOBS browser is active.
  og::DisplayTap& tap = synth.engine().display();
  tap.touch();

  // Emit at ~15 Hz (65 ms cadence).
  if (ms - lastLiveSseMs_ < 65.0) return;

  const og::Patch& p = synth.patch();
  const og::PatchResources* res = synth.resources();
  static const og::PatchResources kEmptyRes;
  const og::PatchResources& safeRes = res ? *res : kEmptyRes;
  const double sr = synth.engine().sampleRate() > 0.0 ? synth.engine().sampleRate() : 48000.0;

  std::array<og::ModeDisplay, og::config::kNumChannels> md{};
  std::array<bool, og::config::kNumChannels> mdOn{};
  std::array<og::ChannelView, og::config::kNumChannels> cv{};
  std::array<bool, og::config::kNumChannels> cvOn{};
  for (int ch = 0; ch < og::config::kNumChannels; ++ch) {
    mdOn[static_cast<size_t>(ch)] = tap.modeDisplay(ch, md[static_cast<size_t>(ch)]);
    cvOn[static_cast<size_t>(ch)] = tap.channelView(ch, cv[static_cast<size_t>(ch)]);
  }
  og::ModView mv{};
  const bool mvOn = tap.modView(mv);
  const int syl = synth.lyricSyllable();

  // FNV-1a dirty check over all active live fields (0 bytes sent while idle/unchanged).
  uint64_t h = 1469598103934665603ull;
  auto mixU32 = [&h](uint32_t v) { h = (h ^ v) * 1099511628211ull; };
  auto mixQ = [&mixU32](int v) { mixU32(static_cast<uint32_t>(v)); };
  bool anyMotion = false;

  auto vocBar = [](float x) -> int {
    const float lv = std::clamp((20.0f * std::log10(std::max(x, 1e-5f)) + 48.0f) / 42.0f, 0.0f, 1.0f);
    return q1000u(lv);
  };

  json chArr = json::array();
  for (int ch = 0; ch < og::config::kNumChannels; ++ch) {
    const size_t ci = static_cast<size_t>(ch);
    const og::ChannelPatch& cp = p.channels[ci];
    const bool mOn = cp.enabled && mdOn[ci];
    const bool cOn = cp.enabled && cvOn[ci];
    mixU32(mOn ? 1u : 0u);
    mixU32(cOn ? 1u : 0u);

    if (!mOn && !cOn) {
      chArr.push_back(nullptr);
      continue;
    }

    json cj = json::object();
    if (mOn) {
      anyMotion = true;
      const og::ModeDisplay& d = md[ci];
      switch (cp.mode) {
        case og::SynthMode::Grand: {  // every sounding string: key, level, velocity, ms since the strike, held
          json ks = json::array();
          const int n = std::clamp(d.heads, 0, og::ModeDisplay::kMaxHeads);
          mixQ(n);
          for (int i = 0; i < n; ++i) {
            const size_t k = static_cast<size_t>(i);
            const int key = std::clamp(d.headNote[k] + cp.transpose, og::grand::kFirstKey, og::grand::kLastKey) - og::grand::kFirstKey;
            const int lvl = static_cast<int>(std::lround(std::clamp(d.headLevel[k], 0.0f, 1.0f) * 100.0f));
            const int vel = static_cast<int>(std::lround(std::clamp(d.headVel[k], 0.0f, 1.0f) * 100.0f));
            // The age stops at 300 ms: a note that only rings changes nothing but its level.
            const int age = static_cast<int>(std::lround(std::clamp(d.headAge[k], 0.0f, 0.3f) * 1000.0f));
            const int held = d.headHeld[k] ? 1 : 0;
            for (const int q : {key, lvl, vel, age, held}) mixQ(q);
            ks.push_back(json::array({key, lvl, vel, age, held}));
          }
          cj["k"] = std::move(ks);
          break;
        }
        case og::SynthMode::Wavetable:
        case og::SynthMode::Additive: {
          const int qv = q1000u(d.value);
          mixQ(qv);
          cj["v"] = qv;
          if (cp.mode == og::SynthMode::Additive) {
            float nowP[og::kAdditiveMaxPartials]{};
            const int n = std::min(og::additivePartials(cp.params.data(), std::clamp(d.value, 0.0f, 1.0f), nowP), 32);
            json arr = json::array();
            for (int k = 0; k < n; ++k) {
              const int q = q1000u(nowP[k]);
              mixQ(q);
              arr.push_back(q);
            }
            cj["now"] = std::move(arr);
          }
          break;
        }
        case og::SynthMode::Granular: {
          const int qp = q1000u(d.pos);
          mixQ(qp);
          cj["p"] = qp;
          json gs = json::array();
          const int n = std::clamp(d.grains, 0, og::ModeDisplay::kMaxGrains);
          mixQ(n);
          for (int i = 0; i < n; ++i) {
            const int qg = q1000u(d.grainPos[static_cast<size_t>(i)]);
            mixQ(qg);
            gs.push_back(qg);
          }
          cj["g"] = std::move(gs);
          break;
        }
        case og::SynthMode::Sampler: {
          json hs = json::array();
          const int n = std::clamp(d.heads, 0, og::ModeDisplay::kMaxHeads);
          mixQ(n);
          for (int i = 0; i < n; ++i) {
            const float hp = d.headPos[static_cast<size_t>(i)];
            if (hp < 0.0f) continue;
            const int qh = q1000u(hp);
            mixQ(qh);
            hs.push_back(qh);
          }
          cj["h"] = std::move(hs);
          break;
        }
        case og::SynthMode::Tape: {
          json hs = json::array();
          const int n = std::clamp(d.heads, 0, og::ModeDisplay::kMaxHeads);
          mixQ(n);
          for (int i = 0; i < n; ++i) {
            const int qh = q1000u(d.headPos[static_cast<size_t>(i)]);
            const int nt = d.headNote[static_cast<size_t>(i)];
            mixQ(qh);
            mixQ(nt);
            hs.push_back(json::array({qh, vizNoteName(nt)}));
          }
          cj["h"] = std::move(hs);
          break;
        }
        case og::SynthMode::ImageSynth: {
          if (d.pos >= 0.0f) {
            const int qp = q1000u(d.pos);
            mixQ(qp);
            cj["p"] = qp;
          }
          break;
        }
        case og::SynthMode::Voice: {
          const bool isNasal = d.value < 0.0f;
          const int qv = isNasal ? -1000 : static_cast<int>(std::lround(std::clamp(d.value, 0.0f, 4.0f) * 1000.0f));
          const float envLvl = cOn ? std::clamp(cv[ci].envLevel, 0.0f, 1.0f) : 0.0f;
          const int qlvl = q1000u(envLvl);
          const int con = std::clamp(static_cast<int>(std::lround(d.pos)), 0, og::kConsonantCount - 1);
          // Clamp onset age at 250 ms so steady sustained notes stop changing the diff hash.
          const int ageMs = std::clamp(static_cast<int>(std::lround(std::max(0.0f, d.value2))), 0, 250);
          og::ui::VoiceMouthPose bp;
          float dx = 0.5f, dy = 0.5f;
          og::ui::voiceMouthTargetPose(isNasal ? 0.0f : d.value, modeParamOf(cp, "f1_trim"), modeParamOf(cp, "f2_trim"),
                                       isNasal, bp, dx, dy);
          const int qdx = q1000u(dx);
          const int qdy = q1000u(dy);
          mixQ(qv);
          mixQ(syl);
          mixQ(qlvl);
          mixQ(con);
          mixQ(ageMs);
          mixQ(qdx);
          mixQ(qdy);
          // Compact ~85-byte payload (client computes Bezier curves & 60 fps consonant->vowel transition).
          cj["v"] = qv;
          cj["syl"] = syl;
          cj["lvl"] = qlvl;
          if (con > 0) cj["con"] = con;
          cj["age"] = ageMs;
          cj["dx"] = qdx;
          cj["dy"] = qdy;
          cj["vp"] = json::array({q1000u(bp.open), q1000u(bp.tongueFront), q1000u(bp.tongueHigh), q1000u(bp.lipRound),
                                  q1000u(bp.nasal)});
          break;
        }
        case og::SynthMode::Vector: {
          const int qx = q1000(d.value);
          const int qy = q1000(d.value2);
          mixQ(qx);
          mixQ(qy);
          cj["x"] = qx;
          cj["y"] = qy;
          break;
        }
        case og::SynthMode::West: {
          const int qv = q1000u(d.value);
          const float span = std::max(0.001f, modeParamOf(cp, "decay_ms") * 0.0015f);
          const int qt = q1000u(d.value2 / span);
          mixQ(qv);
          mixQ(qt);
          cj["v"] = qv;
          cj["t"] = qt;
          break;
        }
        case og::SynthMode::Modal: {
          const int qv = q1000u(d.value);
          mixQ(qv);
          cj["v"] = qv;
          const int mCount = 8 * (std::clamp(static_cast<int>(std::lround(modeParamOf(cp, "modes"))), 0, 3) + 1);
          json lvls = json::array();
          for (int k = 0; k < mCount && k < 32; ++k) {
            const float lv = k < 16 ? d.grainPos[static_cast<size_t>(k)] : d.grainLen[static_cast<size_t>(k - 16)];
            const int ql = q1000u(lv);
            mixQ(ql);
            lvls.push_back(ql);
          }
          cj["m"] = std::move(lvls);
          break;
        }
        case og::SynthMode::Vocoder: {
          const int qf = static_cast<int>(std::lround(d.value * 10.0f));
          const int gt = d.gateOpen ? 1 : 0;
          const int nb = std::clamp(d.bands, 0, og::ModeDisplay::kMaxBands);
          mixQ(qf);
          mixQ(gt);
          mixQ(nb);
          json bi = json::array(), bo = json::array();
          for (int k = 0; k < nb; ++k) {
            const int qi = vocBar(d.bandIn[static_cast<size_t>(k)]);
            const int qo = vocBar(d.bandOut[static_cast<size_t>(k)]);
            mixQ(qi);
            mixQ(qo);
            bi.push_back(qi);
            bo.push_back(qo);
          }
          cj["v"] = qf;
          cj["gt"] = gt;
          cj["bi"] = std::move(bi);
          cj["bo"] = std::move(bo);
          break;
        }
        case og::SynthMode::VA:
        case og::SynthMode::FM:
          break;
      }
    }

    if (cOn) {
      const og::ChannelView& v = cv[ci];
      // AMP ENV playhead
      if (v.envSegment >= 0) {
        anyMotion = true;
        const int seg = v.envSegment;
        const int frac = q1000u(v.envFraction);
        const int lvl = q1000(v.envLevel);
        const int sus = v.envSustain ? 1 : 0;
        mixQ(seg);
        mixQ(frac);
        mixQ(lvl);
        mixQ(sus);
        cj["e"] = json::array({seg, frac, lvl, sus});
      }
      // Live modulated SLOT curves / ImgFlt scanline
      json slArr = json::array();
      bool anySlotLive = false;
      for (int s = 0; s < og::config::kNumProcSlots; ++s) {
        const og::ProcSlotPatch& sp = cp.slots[static_cast<size_t>(s)];
        if (sp.type == og::ProcType::Off) {
          slArr.push_back(nullptr);
          continue;
        }
        if (sp.type == og::ProcType::ImageFilter) {
          const float spPos = v.slotPos[static_cast<size_t>(s)];
          if (spPos >= 0.0f) {
            anyMotion = true;
            anySlotLive = true;
            const int qp = q1000u(spPos);
            mixQ(qp);
            slArr.push_back(json{{"p", qp}});
          } else {
            slArr.push_back(nullptr);
          }
          continue;
        }
        // Check if modulated slot parameters (or pitch for keytracked Filter/Comb) differ from static.
        const og::ParamLayout& slay = *og::procOps(sp.type).layout;
        bool differs = (std::fabs(v.note - 60.0f) > 0.25f) &&
                       (sp.type == og::ProcType::Filter || sp.type == og::ProcType::Comb);
        for (int k = 0; k < slay.count && !differs; ++k) {
          if (std::fabs(v.slot[static_cast<size_t>(s)][static_cast<size_t>(k)] - sp.params[static_cast<size_t>(k)]) > 1e-3f) {
            differs = true;
          }
        }
        if (!differs) {
          slArr.push_back(nullptr);
          continue;
        }
        anyMotion = true;
        anySlotLive = true;
        og::ProcSlotPatch liveSp = sp;
        liveSp.params = v.slot[static_cast<size_t>(s)];
        if (sp.type == og::ProcType::Filter || sp.type == og::ProcType::Comb || sp.type == og::ProcType::Formant) {
          std::array<float, 80> db{};
          og::ui::sampleSlotResponseDb(liveSp, sr, static_cast<double>(v.note), 80, db.data());
          json dbQ = json::array();
          for (float dv : db) {
            const int q = static_cast<int>(std::lround(dv * 10.0f));
            mixQ(q);
            dbQ.push_back(q);
          }
          slArr.push_back(json{{"db", std::move(dbQ)}});
        } else if (sp.type == og::ProcType::Ring) {
          std::array<float, 64> wv{};
          og::ui::sampleSlotRing(liveSp, safeRes, 64, wv.data());
          json wq = json::array();
          for (float fv : wv) {
            const int q = q1000(fv);
            mixQ(q);
            wq.push_back(q);
          }
          slArr.push_back(json{{"w", std::move(wq)}});
        } else if (sp.type == og::ProcType::Shaper) {
          og::ui::ShaperVizData sd;
          og::ui::sampleSlotShaper(liveSp, safeRes, 48, 64, sd);
          json cq = json::array(), oq = json::array();
          for (float fv : sd.curve) {
            const int q = q1000(fv);
            mixQ(q);
            cq.push_back(q);
          }
          for (float fv : sd.outWave) {
            const int q = q1000(fv);
            mixQ(q);
            oq.push_back(q);
          }
          slArr.push_back(json{{"c", std::move(cq)}, {"o", std::move(oq)}});
        } else {
          slArr.push_back(nullptr);
        }
      }
      if (anySlotLive) cj["sl"] = std::move(slArr);
    }

    if (cj.empty()) chArr.push_back(nullptr);
    else chArr.push_back(std::move(cj));
  }

  // LFO 1..4 phases, Free ENV playheads, and MATRIX live source activity.
  json lfoArr = json::array();
  json feObj = json::object();
  json mxArr = json::array();
  bool anyMx = false;
  if (mvOn) {
    for (int l = 0; l < og::config::kNumLfos; ++l) {
      const float ph = mv.lfoPhase[static_cast<size_t>(l)];
      const int qp = ph >= 0.0f ? q1000u(ph) : -1;
      if (qp >= 0) anyMotion = true;
      mixQ(qp);
      lfoArr.push_back(qp);
    }
    for (int e = 0; e < og::config::kNumFreeEnvelopes; ++e) {
      const int seg = mv.envSegment[static_cast<size_t>(e)];
      if (seg >= 0) {
        anyMotion = true;
        const int frac = q1000u(mv.envFraction[static_cast<size_t>(e)]);
        const int lvl = q1000(mv.envValue[static_cast<size_t>(e)]);
        const int sus = mv.envSustain[static_cast<size_t>(e)] ? 1 : 0;
        mixQ(e);
        mixQ(seg);
        mixQ(frac);
        mixQ(lvl);
        mixQ(sus);
        feObj[std::to_string(e)] = json::array({seg, frac, lvl, sus});
      }
    }
    for (int s = 0; s < og::config::kNumModSlots; ++s) {
      const bool assigned = p.matrix[static_cast<size_t>(s)].source != og::ModSource::None &&
                            p.matrix[static_cast<size_t>(s)].dest != og::ModDest::None;
      const int q = assigned ? q1000(mv.slotSource[static_cast<size_t>(s)]) : 0;
      if (q != 0) {
        anyMx = true;
        anyMotion = true;
      }
      mixQ(q);
      mxArr.push_back(q);
    }
  } else {
    lfoArr = {-1, -1, -1, -1};
  }

  // PERF live telemetry: Tape Stop speed/phase & Phrase Looper state/progress.
  json tapeLive = nullptr;
  const auto tv = synth.tapeView();
  if (tv.phase != og::ui::Synth::TapeView::Idle || synth.tapeHeld()) {
    anyMotion = true;
    const int ph = static_cast<int>(tv.phase);
    const int sp = q1000(tv.speed);
    const int hd = synth.tapeHeld() ? 1 : 0;
    mixQ(ph);
    mixQ(sp);
    mixQ(hd);
    tapeLive = json{{"ph", ph}, {"sp", sp}, {"held", hd}};
  }
  json loopLive = nullptr;
  const og::LooperView lv = synth.looperView();
  if (lv.state != og::LooperState::Empty || lv.undoAvailable) {
    if (lv.state == og::LooperState::Rec || lv.state == og::LooperState::Play ||
        lv.state == og::LooperState::Overdub || lv.state == og::LooperState::CountIn ||
        lv.state == og::LooperState::Waiting) {
      anyMotion = true;
    }
    const int st = static_cast<int>(lv.state);
    const int pos = q1000u(lv.progress);
    const int ci = lv.countIn;
    const int undo = lv.undoAvailable ? 1 : 0;
    mixQ(st);
    mixQ(pos);
    mixQ(lv.bars);
    mixQ(ci);
    mixQ(undo);
    loopLive = {
        {"st", st},
        {"pos", pos},
        {"bars", lv.bars},
        {"ci", ci},
        {"undo", undo},
        {"sec", std::round(lv.loopSeconds * 10.0) / 10.0},
    };
  }

  // Idle suppression: emit once when returning to silence, then 0 bytes while idle/unchanged.
  if (!anyMotion && !lastLiveHadMotion_) return;
  if (h == lastLiveHash_ && anyMotion == lastLiveHadMotion_) return;

  lastLiveHash_ = h;
  lastLiveHadMotion_ = anyMotion;
  lastLiveSseMs_ = ms;

  json payload = {{"ch", std::move(chArr)}, {"lfo", std::move(lfoArr)}};
  if (!feObj.empty()) payload["fe"] = std::move(feObj);
  if (anyMx) payload["mx"] = std::move(mxArr);
  if (!tapeLive.is_null()) payload["tape"] = std::move(tapeLive);
  if (!loopLive.is_null()) payload["loop"] = std::move(loopLive);
  http_.broadcastSse("live", payload.dump());
}

}  // namespace og::platform
