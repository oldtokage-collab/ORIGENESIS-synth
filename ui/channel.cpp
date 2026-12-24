#include "channel.h"
#include "modes/vocoder.h"
#include "i18n.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cctype>
#include <cstdio>

#include "core/amp_params.h"
#include "core/mode_order.h"
#include "core/random_patch.h"
#include "core/wavetable.h"
#include "modes/fm.h"
#include "modes/mode.h"
#include "proc/proc.h"
#include "mod.h"

namespace og::ui {

namespace {

const char* const kPageNames[] = {"SOURCE", "SLOT 1", "SLOT 2", "AMP"};
constexpr Rect kBodyArea{68, kHeaderH + 1, kScreenW - 68 - 4, kSoftTop - kHeaderH - 2};
constexpr Rect kGraph{68, 30, kScreenW - 68 - 6, 38};
constexpr int kRowH = 10;
constexpr int kFmGlobals[] = {og::kFmOps * og::kFmOpParams + 0, og::kFmOps * og::kFmOpParams + 1,
                              og::kFmOps* og::kFmOpParams + 2, og::kFmOps* og::kFmOpParams + 3,
                              og::kFmOps* og::kFmOpParams + 4};
enum FmOp { kOpMorph, kOpWave, kOpRatio, kOpFixed, kOpFreq, kOpDetune, kOpLevel };

Color channelColor(int ch) { return ch == 0 ? theme::chA : ch == 1 ? theme::chB : theme::chC; }

const og::ParamLayout& layoutOf(const og::ChannelPatch& cp) { return *og::modeOps(cp.mode).layout; }

int findParam(const og::ChannelPatch& cp, const char* key) { return layoutOf(cp).find(key); }

// Soft keys of the modes (v0.93: the mockups' labels and icons, UI_SPEC
// 7.2). Each jumps to a row: a parameter, a matrix route (the route's source
// or amount) or a Sampler zone field; a feature still to come shows when.
enum class KeyAct : uint8_t { None, Param, RouteSrc, RouteAmt, Zone, Message, Image };
struct KeyDef {
  const char* label;
  KeyAct act;
  const char* key;  // Param: the parameter; Message: the text
  int arg;          // RouteSrc / RouteAmt: the route; Zone: the ZoneField
};
using ModeKeys = std::array<KeyDef, 5>;
const ModeKeys& modeKeys(og::SynthMode m) {
  using A = KeyAct;
  static const ModeKeys kNone{};
  static const ModeKeys kVa{{{"CONFIG", A::Param, "config", 0}, {"MAIN", A::Param, "main_wave", 0},
                             {"MOD", A::Param, "mod_wave", 0}, {"UNISON", A::Param, "unison", 0},
                             {"SYNC", A::Param, "sync", 0}}};
  // WT: the mockup's INTERP has no counterpart in the engine (and none is
  // planned): AMT, the position route's amount, instead.
  static const ModeKeys kWt{{{"TABLE", A::Param, "table", 0}, {"POS", A::Param, "position", 0},
                             {"IMAGE", A::Image, nullptr, 0},  // v0.97: the table's image on IMG
                             {"AMT", A::RouteAmt, nullptr, 0}, {"MOD", A::RouteSrc, nullptr, 0}}};
  static const ModeKeys kAdd{{{"SPEC A", A::Param, "shape_a", 0}, {"SPEC B", A::Param, "shape_b", 0},
                              {"MORPH", A::Param, "morph", 0}, {"TILT", A::Param, "tilt", 0},
                              {"STRETCH", A::Param, "stretch", 0}}};
  static const ModeKeys kGran{{{"SOURCE", A::Param, "source", 0}, {"POS", A::Param, "position", 0},
                               {"GRAIN", A::Param, "size_ms", 0}, {"PITCH", A::Param, "pitch", 0},
                               {"FREEZE", A::Param, "freeze", 0}}};
  static const ModeKeys kSamp{{{"ZONES", A::Zone, nullptr, 0}, {"LOOP", A::Param, "loop_start", 0},
                               {"START", A::Param, "start", 0}, {"END", A::Param, "end", 0},
                               {"ROOT", A::Zone, nullptr, 1}}};
  static const ModeKeys kTape{{{"TAPESET", A::Param, "group", 0}, {"AGE", A::Param, "age", 0},
                               {"WOW/FLT", A::Param, "wow", 0}, {"TONE", A::Param, "tone", 0},
                               {"RELEASE", A::Param, "release_mode", 0}}};
  static const ModeKeys kImg{{{"IMAGE", A::Param, "image", 0}, {"ROWS", A::Param, "rows", 0},
                              {"MAP", A::Param, "mapping", 0}, {"TIME", A::Param, "duration", 0},
                              {"CURVE", A::Param, "level_curve", 0}}};
  // v0.96.2 (Mode_WEST): LPG and STRIKE go to those rows.
  static const ModeKeys kWest{{{"FOLD", A::Param, "fold", 0}, {"SYM", A::Param, "symmetry", 0},
                               {"FM", A::Param, "fm", 0}, {"LPG", A::Param, "lpg_mode", 0},
                               {"STRIKE", A::Param, "strike", 0}}};
  // v0.96.3 (Mode_MODAL): MATERIAL and EXCITER step, the others go to their rows.
  static const ModeKeys kModal{{{"MATERIAL", A::Param, "material", 0}, {"EXCITER", A::Param, "exciter", 0},
                                {"POSITION", A::Param, "position", 0}, {"BRIGHT", A::Param, "bright", 0},
                                {"DECAY", A::Param, "decay_ms", 0}}};
  // v0.96.4 (Mode_VOCODER): SOURCE steps, FREEZE toggles, the others go to their rows.
  static const ModeKeys kVocoder{{{"SOURCE", A::Param, "source", 0}, {"BANDS", A::Param, "bands", 0},
                                  {"FORMANT", A::Param, "formant", 0}, {"WAVE", A::Param, "wave", 0},
                                  {"FREEZE", A::Param, "freeze", 0}}};
  static const ModeKeys kGrand{{{"BRIGHT", A::Param, "bright", 0}, {"HAMMER", A::Param, "hammer", 0},
                                {"DECAY", A::Param, "decay", 0}, {"BODY", A::Param, "body", 0},
                                {"MOTION", A::Param, "motion", 0}}};
  switch (m) {
    case og::SynthMode::Grand: return kGrand;
    case og::SynthMode::VA: return kVa;
    case og::SynthMode::Vocoder: return kVocoder;
    case og::SynthMode::West: return kWest;
    case og::SynthMode::Modal: return kModal;
    case og::SynthMode::Wavetable: return kWt;
    case og::SynthMode::Additive: return kAdd;
    case og::SynthMode::Granular: return kGran;
    case og::SynthMode::Sampler: return kSamp;
    case og::SynthMode::Tape: return kTape;
    case og::SynthMode::ImageSynth: return kImg;
    default: return kNone;
  }
}

// Matrix destinations of a channel's mode target / slot target (mod_types.h).
og::ModDest modeTargetDest(int ch, int target) { return og::modDestForModeTarget(ch, target); }
og::ModDest slotTargetDest(int ch, int slot, int target) {
  return static_cast<og::ModDest>(16 + ch * 16 + 8 + slot * 4 + target);
}
int targetOf(const og::ParamLayout& lay, int index) {
  for (int k = 0; k < og::kModeTargets; ++k)
    if (lay.targets[static_cast<size_t>(k)] == index) return k;
  return -1;
}

// Soft keys 5 .. 7 of the SLOT pages: jumps to each type's main rows
// (UI_SPEC 7.5; key 4 TYPE and key 8 SWAP are the same for every type). A
// null key with a label: ENV (the MOD screen, v0.92).
struct SlotKeys {
  const char* label[3];
  const char* key[3];
};
const SlotKeys& slotKeys(og::ProcType t) {
  static const SlotKeys kOff{{nullptr, nullptr, nullptr}, {nullptr, nullptr, nullptr}};
  static const SlotKeys kFilter{{"CUTOFF", "RESO", "ENV"}, {"cutoff", "reso", nullptr}};
  static const SlotKeys kComb{{"FREQ", "FB", "DAMP"}, {"freq", "feedback", "damping"}};
  static const SlotKeys kFormant{{"VOWEL", "SHIFT", "RESO"}, {"vowel", "shift", "reso"}};
  static const SlotKeys kRing{{"WAVE", "RATIO", "MIX"}, {"wave", "ratio", "mix"}};
  static const SlotKeys kShaper{{"CURVE", "DRIVE", "BIAS"}, {"wave", "drive", "bias"}};
  static const SlotKeys kImgFlt{{"IMAGE", "BANDS", "TIME"}, {"image", "bands", "time_mode"}};
  switch (t) {
    case og::ProcType::Filter: return kFilter;
    case og::ProcType::Comb: return kComb;
    case og::ProcType::Formant: return kFormant;
    case og::ProcType::Ring: return kRing;
    case og::ProcType::Shaper: return kShaper;
    case og::ProcType::ImageFilter: return kImgFlt;
    default: return kOff;
  }
}

}  // namespace

ChannelScreen::ChannelScreen(Fonts& fonts, Synth* synth) : fonts_(fonts), synth_(synth) {
  local_ = og::makeInitPatch();
}

const og::Patch& ChannelScreen::patch() const { return synth_ ? synth_->patch() : local_; }

og::ModDest ChannelScreen::selectedDest(int ch) const {
  if (ch < 0 || ch > 2) return og::ModDest::None;
  const State& s = st_[static_cast<size_t>(ch)];
  if (s.focus != Focus::Body) return og::ModDest::None;
  const std::vector<Row> r = rows(ch);
  if (s.row < 0 || s.row >= static_cast<int>(r.size())) return og::ModDest::None;
  const Row& row = r[static_cast<size_t>(s.row)];
  switch (row.kind) {
    case Row::Param: return Synth::modeParamDest(patch(), ch, row.index);
    case Row::SlotParam: return Synth::slotParamDest(patch(), ch, s.page - 1, row.index);
    case Row::Amp: return Synth::ampParamDest(ch, row.index);
    default: return og::ModDest::None;
  }
}

std::vector<ChannelScreen::Row> ChannelScreen::rows(int ch) const {
  const og::ChannelPatch& cp = channel(ch);
  const State& s = st_[static_cast<size_t>(ch)];
  std::vector<Row> r;
  auto addRoutes = [&]() {
    const std::vector<RouteDef> rd = routes(ch);
    for (int i = 0; i < static_cast<int>(rd.size()); ++i) {
      if (rd[static_cast<size_t>(i)].fixed != og::ModSource::None) {
        r.push_back({Row::RouteAmt, i});
      } else if (rd[static_cast<size_t>(i)].amtLabel) {
        r.push_back({Row::RouteSrc, i});
        r.push_back({Row::RouteAmt, i});
      } else {
        r.push_back({Row::RouteBoth, i});
      }
    }
  };
  if (s.page == 1 || s.page == 2) {
    // SLOT (UI_SPEC 7.5, v0.93 as the mockup): the type's parameters (the
    // slot type is soft key TYPE and the buttons above), then the routes.
    const og::ProcType t = cp.slots[static_cast<size_t>(s.page - 1)].type;
    const og::ParamLayout& lay = *og::procOps(t).layout;
    // v0.99.7: the Image Filter's SOURCE first (it decides which rows act).
    const int first = t == og::ProcType::ImageFilter ? og::kImgFltSourceParam : -1;
    if (first >= 0) r.push_back({Row::SlotParam, first});
    for (int i = 0; i < lay.count; ++i)
      if (i != first) r.push_back({Row::SlotParam, i});
    addRoutes();
    return r;
  }
  if (s.page == 3) {  // AMP + v0.99.13 key/velocity split & fixed pitch (UI_SPEC 7.6) + v0.99.24 COPY TO
    for (int i = 0; i < 6; ++i) r.push_back({Row::Amp, i});
    r.push_back({Row::Split, static_cast<int>(og::SplitParam::KeyTrack)});
    if (!cp.keyTrack) r.push_back({Row::Split, static_cast<int>(og::SplitParam::FixedNote)});
    for (int i = static_cast<int>(og::SplitParam::KeyLow); i < og::kSplitParamCount; ++i)
      r.push_back({Row::Split, i});
    for (int i = 6; i < og::kAmpParamCount; ++i) r.push_back({Row::Amp, i});
    r.push_back({Row::Random, 0});
    r.push_back({Row::CopyTo, 0});
    r.push_back({Row::Heading, 0});  // v0.99.35: PATCH, the same from A, B and C; the rows above stay where they were
    for (int i = 0; i < PatchFieldCount; ++i) r.push_back({Row::PatchCommon, i});
    return r;
  }
  if (s.op > 0) {  // FM operator page: its ten parameters
    for (int k = 0; k < og::kFmOpParams; ++k) r.push_back({Row::Param, (s.op - 1) * og::kFmOpParams + k});
    return r;
  }
  r.push_back({Row::Mode, 0});
  if (!cp.enabled) return r;
  const og::ParamLayout& lay = layoutOf(cp);
  if (cp.mode == og::SynthMode::FM) {
    for (int g : kFmGlobals) r.push_back({Row::Param, g});
    for (int op = 1; op <= og::kFmOps; ++op) r.push_back({Row::Op, op});
  } else {
    if (cp.mode == og::SynthMode::Sampler) {  // the zone first (v0.93, the mockup's ZONE header)
      r.push_back({Row::Zone, ZoneSelect});
      r.push_back({Row::Zone, ZoneRoot});
      r.push_back({Row::Zone, ZoneFine});
      r.push_back({Row::Zone, ZoneLow});
      r.push_back({Row::Zone, ZoneHigh});
      r.push_back({Row::Zone, ZoneLowVel});  // v0.98.8.1
      r.push_back({Row::Zone, ZoneHighVel});
      r.push_back({Row::Zone, ZoneGain});
    }
    if (cp.mode == og::SynthMode::VA) {
      // v0.93: in the mockup's reading order: the configuration, MAIN, MOD,
      // then the unison chips (the rest of the layout after them).
      static const char* const kOrder[] = {"config",   "main_wave",  "main_pw",   "main_user",     "mod_wave",
                                           "mod_ratio_mode", "mod_ratio", "mod_freq", "mod_detune", "mod_level",
                                           "mod_pw",   "mod_user",   "unison",    "unison_detune", "unison_spread",
                                           "sync",     "drift"};
      std::vector<bool> used(static_cast<size_t>(lay.count), false);
      // v0.95.1: OSC1 / OSC2 USER WAVE only while that WAVE is USER.
      for (const char* uk : {"main_user", "mod_user"}) {
        const int u = lay.find(uk), w = lay.find(uk[1] == 'a' ? "main_wave" : "mod_wave");
        if (u >= 0 && w >= 0 && std::lround(cp.params[static_cast<size_t>(w)]) != static_cast<long>(lay.params[w].nameCount - 1))
          used[static_cast<size_t>(u)] = true;  // left out
      }
      for (const char* k : kOrder) {
        const int i = lay.find(k);
        if (i >= 0 && !used[static_cast<size_t>(i)]) {
          r.push_back({Row::Param, i});
          used[static_cast<size_t>(i)] = true;
        }
      }
      for (int i = 0; i < lay.count; ++i)
        if (!used[static_cast<size_t>(i)]) r.push_back({Row::Param, i});
      return r;
    }
    if (cp.mode == og::SynthMode::Vector) {
      // v0.96.1 (the mockup's table): the plane and the path, then CORNER and
      // the values of that corner only. The path's points are edited on the
      // picture (soft key PATH), not as rows.
      for (const char* k : {"x", "y", "mix_law", "spread", "path", "path_points", "path_loop", "path_rate", "path_sync"})
        r.push_back({Row::Param, lay.find(k)});
      r.push_back({Row::Corner, 0});
      const int base = std::clamp(s.corner, 0, 3) * 6;  // WAVE, USER WAVE, SHAPE, TUNE, FINE, LEVEL
      const bool user = std::lround(cp.params[static_cast<size_t>(base)]) == static_cast<long>(lay.params[base].nameCount - 1);
      for (int k = 0; k < 6; ++k)
        if (k != 1 || user) r.push_back({Row::Param, base + k});
      return r;
    }
    if (cp.mode == og::SynthMode::Vocoder) {
      // v0.96.4: the instruction's order (modulator, bands, carrier), FREEZE last. SAMPLE only
      // with SOURCE SAMPLE, USER WAVE only with WAVE USER, SHAPE not for noise, DETUNE from UNISON 2.
      auto val = [&](const char* k) { return std::lround(cp.params[static_cast<size_t>(lay.find(k))]); };
      const long wave = val("wave");
      for (const char* k : {"source", "sample", "input_gain", "gate", "gate_auto", "bands", "range_lo", "range_hi", "q", "attack_ms",
                            "release_ms", "formant", "tilt", "unvoiced", "wave", "user_wave", "shape", "unison", "detune",
                            "noise_mix", "freeze"}) {
        if (std::strcmp(k, "sample") == 0 && val("source") != og::vocoder::kSample) continue;
        if (std::strcmp(k, "user_wave") == 0 && wave != 4) continue;
        if (std::strcmp(k, "shape") == 0 && (wave == 2 || wave == 3)) continue;
        if (std::strcmp(k, "detune") == 0 && val("unison") < 2) continue;
        r.push_back({Row::Param, lay.find(k)});
      }
      return r;
    }
    if (cp.mode == og::SynthMode::Modal) {
      // v0.96.3 (the mockup's table): BOW PRESSURE only with the bow.
      const bool bow = std::lround(cp.params[static_cast<size_t>(lay.find("exciter"))]) == 2;
      for (const char* k : {"material", "structure", "exciter", "hardness", "bow_pressure", "decay_ms", "damp", "bright",
                            "position", "modes", "space", "exc_level"})
        if (bow || std::strcmp(k, "bow_pressure") != 0) r.push_back({Row::Param, lay.find(k)});
      return r;
    }
    if (cp.mode == og::SynthMode::West) {
      // v0.96.2 (the mockup's table): RATIO or FREQ, the one TRACK uses; the tuning last.
      const bool fixed = cp.params[static_cast<size_t>(lay.find("mod_track"))] >= 0.5f;
      for (const char* k : {"shape", "mod_wave", "mod_track", fixed ? "mod_freq" : "mod_ratio", "fm", "am", "fold", "symmetry",
                            "stages", "lpg_mode", "strike", "decay_ms", "open", "tune", "fine"})
        r.push_back({Row::Param, lay.find(k)});
      return r;
    }
    // v0.98.8.6.1: Image Synth's TIME (FIXED / BY WIDTH) under BEATS.
    const int timeRow = cp.mode == og::SynthMode::ImageSynth ? lay.find("time_mode") : -1;
    const int timeAfter = timeRow >= 0 ? lay.find("beats") : -1;
    for (int i = 0; i < lay.count; ++i) {
      if (i == timeRow) continue;
      r.push_back({Row::Param, i});
      if (i == timeAfter) r.push_back({Row::Param, timeRow});
    }
    if (cp.mode == og::SynthMode::Voice) r.push_back({Row::End, 0});  // the lyrics' end (UI_SPEC 7.3)
    addRoutes();
  }
  return r;
}

// --- Matrix routes as rows (v0.93) ---------------------------------------------

std::vector<ChannelScreen::RouteDef> ChannelScreen::routes(int ch) const {
  const og::ChannelPatch& cp = channel(ch);
  const State& s = st_[static_cast<size_t>(ch)];
  std::vector<RouteDef> out;
  if (s.page == 0 && s.op == 0 && cp.enabled) {
    const og::ParamLayout& lay = layoutOf(cp);
    auto modeRoute = [&](const char* key, const char* src) {
      const int k = targetOf(lay, lay.find(key));
      if (k >= 0)
        out.push_back({src, "MOD AMT", modeTargetDest(ch, k), og::ModSource::None, false, og::ModSource::Lfo1});
    };
    if (cp.mode == og::SynthMode::Wavetable) modeRoute("position", "POS MOD");
    if (cp.mode == og::SynthMode::Additive) modeRoute("morph", "MORPH MOD");
  } else if (s.page == 1 || s.page == 2) {
    const int slot = s.page - 1;
    const og::ProcSlotPatch& sp = cp.slots[static_cast<size_t>(slot)];
    if (sp.type == og::ProcType::Filter) {  // the mockup: ENV 2 +0.40, VELOCITY 0.30 (to the cutoff)
      const og::ParamLayout& lay = *og::procOps(sp.type).layout;
      const int k = targetOf(lay, lay.find("cutoff"));
      if (k >= 0) {
        const og::ModDest d = slotTargetDest(ch, slot, k);
        out.push_back({"ENV", nullptr, d, og::ModSource::None, true, og::ModSource::Env1});
        out.push_back({nullptr, "VELOCITY", d, og::ModSource::Velocity, false, og::ModSource::Velocity});
      }
    }
  }
  return out;
}

int ChannelScreen::routeSlot(int ch, int i) const {
  const std::vector<RouteDef> rd = routes(ch);
  if (i < 0 || i >= static_cast<int>(rd.size())) return -1;
  const RouteDef& d = rd[static_cast<size_t>(i)];
  const og::Patch& p = patch();
  for (int s = 0; s < og::config::kNumModSlots; ++s) {
    const og::ModSlot& m = p.matrix[static_cast<size_t>(s)];
    if (m.dest != d.dest || m.source == og::ModSource::None) continue;
    if (d.fixed != og::ModSource::None ? m.source == d.fixed
                                       : (d.envOnly ? og::modSourceEnvIndex(m.source) >= 0 : m.source != og::ModSource::Velocity))
      return s;
  }
  return -1;
}

og::ModSource ChannelScreen::routeSource(int ch, int i) const {
  const std::vector<RouteDef> rd = routes(ch);
  if (i < 0 || i >= static_cast<int>(rd.size())) return og::ModSource::None;
  const int s = routeSlot(ch, i);
  if (s >= 0) return patch().matrix[static_cast<size_t>(s)].source;
  const RouteDef& d = rd[static_cast<size_t>(i)];
  if (d.fixed != og::ModSource::None) return d.fixed;
  const og::ModSource pending = routeSrc_[static_cast<size_t>(ch * 6 + std::min(st_[static_cast<size_t>(ch)].page, 2) * 2 + i)];
  return pending != og::ModSource::None ? pending : d.def;
}

void ChannelScreen::setMatrixSlot(int slot, const og::ModSlot& m) {
  if (synth_)
    synth_->setMatrixSlot(slot, m);
  else
    local_.matrix[static_cast<size_t>(slot)] = m;
}

void ChannelScreen::setRouteAmount(int ch, int i, float amount) {
  // The author's rules (v0.93): a slot is made only when the amount leaves 0,
  // a slot this screen made goes when the amount is back at 0, and a full
  // matrix says so.
  const int patchKey = synth_ ? synth_->patchIndex() : -1;
  if (patchKey != createdFor_) {
    createdSlots_ = 0;
    createdFor_ = patchKey;
  }
  const std::vector<RouteDef> rd = routes(ch);
  const RouteDef& d = rd[static_cast<size_t>(i)];
  amount = std::clamp(std::round(amount * 100.0f) / 100.0f, -1.0f, 1.0f);
  int s = routeSlot(ch, i);
  if (s >= 0) {
    if (amount == 0.0f && (createdSlots_ & (1u << s))) {
      setMatrixSlot(s, og::ModSlot{});
      createdSlots_ = static_cast<uint16_t>(createdSlots_ & ~(1u << s));
      return;
    }
    og::ModSlot m = patch().matrix[static_cast<size_t>(s)];
    m.amount = amount;
    setMatrixSlot(s, m);
    return;
  }
  if (amount == 0.0f) return;
  for (s = 0; s < og::config::kNumModSlots; ++s) {
    const og::ModSlot& m = patch().matrix[static_cast<size_t>(s)];
    if (m.source == og::ModSource::None && m.dest == og::ModDest::None) break;
  }
  if (s == og::config::kNumModSlots) {
    message_ = tr("ch.matrix_full");
    return;
  }
  og::ModSlot m;
  m.source = routeSource(ch, i);
  m.dest = d.dest;
  m.amount = amount;
  setMatrixSlot(s, m);
  createdSlots_ = static_cast<uint16_t>(createdSlots_ | (1u << s));
}

void ChannelScreen::changeRoute(int ch, const Row& r, int dir, bool big) {
  const std::vector<RouteDef> rd = routes(ch);
  const RouteDef& d = rd[static_cast<size_t>(r.index)];
  const int s = routeSlot(ch, r.index);
  if (r.kind == Row::RouteSrc) {  // the source: LFO 1 .. (or ENV 1..16)
    const og::ModSource cur = routeSource(ch, r.index);
    int v = static_cast<int>(cur);
    do {
      v = std::clamp(v + dir, 1, og::kModSourceCount - 1);
    } while (v > 1 && v < og::kModSourceCount - 1 && static_cast<og::ModSource>(v) == og::ModSource::Velocity &&
             d.fixed == og::ModSource::None);
    const og::ModSource ns = static_cast<og::ModSource>(v);
    if (s >= 0) {
      og::ModSlot m = patch().matrix[static_cast<size_t>(s)];
      m.source = ns;
      setMatrixSlot(s, m);
    } else {
      routeSrc_[static_cast<size_t>(ch * 6 + std::min(st_[static_cast<size_t>(ch)].page, 2) * 2 + r.index)] = ns;
    }
    return;
  }
  const float cur = s >= 0 ? patch().matrix[static_cast<size_t>(s)].amount : 0.0f;
  setRouteAmount(ch, r.index, cur + static_cast<float>(dir) * (big ? 0.1f : 0.01f));
}

// --- Sampler zones (v0.93) -----------------------------------------------------

std::vector<int> ChannelScreen::zones(int ch) const {
  const og::ChannelPatch& cp = channel(ch);
  const int g = static_cast<int>(std::lround(cp.param("group")));
  std::vector<int> z;
  const og::Patch& p = patch();
  for (int i = 0; i < og::kNumSampleSlots; ++i)
    if (!p.samples[static_cast<size_t>(i)].empty() && p.samples[static_cast<size_t>(i)].group == g) z.push_back(i);
  return z;
}

int ChannelScreen::zone(int ch) const {
  const std::vector<int> z = zones(ch);
  if (z.empty()) return -1;
  return z[static_cast<size_t>(std::clamp(zoneSel_[static_cast<size_t>(ch)], 0, static_cast<int>(z.size()) - 1))];
}

void ChannelScreen::changeZone(int ch, int field, int dir, bool big) {
  const std::vector<int> z = zones(ch);
  if (z.empty()) {
    message_ = tr("ch.group_empty");
    return;
  }
  int& sel = zoneSel_[static_cast<size_t>(ch)];
  sel = std::clamp(sel, 0, static_cast<int>(z.size()) - 1);
  if (field == ZoneSelect) {
    sel = std::clamp(sel + dir, 0, static_cast<int>(z.size()) - 1);
    return;
  }
  const int i = z[static_cast<size_t>(sel)];
  og::SampleSlot s = patch().samples[static_cast<size_t>(i)];
  const int step = big ? 12 : 1;
  switch (field) {
    case ZoneRoot: s.root = static_cast<uint8_t>(std::clamp(s.root + dir * step, 0, 127)); break;
    case ZoneFine: s.fine = std::clamp(s.fine + static_cast<float>(dir * (big ? 10 : 1)), -100.0f, 100.0f); break;
    case ZoneLow: s.lowKey = static_cast<uint8_t>(std::clamp(s.lowKey + dir * step, 0, static_cast<int>(s.highKey))); break;
    case ZoneHigh: s.highKey = static_cast<uint8_t>(std::clamp(s.highKey + dir * step, static_cast<int>(s.lowKey), 127)); break;
    case ZoneGain: s.gainDb = std::clamp(s.gainDb + static_cast<float>(dir) * (big ? 6.0f : 0.5f), -48.0f, 24.0f); break;
    case ZoneLowVel: s.lowVel = static_cast<uint8_t>(std::clamp(s.lowVel + dir * (big ? 16 : 1), 1, static_cast<int>(s.highVel))); break;
    case ZoneHighVel: s.highVel = static_cast<uint8_t>(std::clamp(s.highVel + dir * (big ? 16 : 1), static_cast<int>(s.lowVel), 127)); break;
    default: return;
  }
  if (synth_)
    synth_->setSampleSlot(i, s);
  else
    local_.samples[static_cast<size_t>(i)] = s;
}

void ChannelScreen::keepVisible(State& s, int count) const {
  (void)count;
  const int shown = kChannelRowsShown;
  if (s.row < s.top) s.top = s.row;
  if (s.row >= s.top + shown) s.top = s.row - shown + 1;
  s.top = std::max(0, s.top);
}

void ChannelScreen::setParam(int ch, int index, float v) {
  if (synth_) {
    const int before = synth_->voiceCount();
    synth_->setParam(ch, index, v);
    if (synth_->voiceCount() != before)  // v0.98.2 (UI_SPEC 7.1): an edit changed the most voices
      message_ = trf("ch.max_voices", {std::to_string(before), std::to_string(synth_->voiceCount())});
  } else {
    og::ChannelPatch& cp = local_.channels[static_cast<size_t>(ch)];
    cp.params[static_cast<size_t>(index)] = layoutOf(cp).clampValue(index, v);
  }
}

void ChannelScreen::setMode(int ch, bool enabled, og::SynthMode m) {
  const int was = channel(ch).enabled ? static_cast<int>(channel(ch).mode) : -1;
  const int now = enabled ? static_cast<int>(m) : -1;
  if (synth_) {
    synth_->setChannelMode(ch, enabled, m);
  } else {
    og::ChannelPatch& cp = local_.channels[static_cast<size_t>(ch)];
    if (enabled && cp.mode != m) cp.setMode(m);
    cp.enabled = enabled;
  }
  State& s = st_[static_cast<size_t>(ch)];
  s.op = 0;
  s.pathEdit = false;
  s.curveEdit = false;
  if (was != now) tiltRoutes(ch, was, now);  // v0.96.1: the tilt moves the VECTOR plane; v0.96.2: WEST's FOLD
}

void ChannelScreen::setSlotType(int ch, int slot, og::ProcType t) {
  if (synth_)
    synth_->setSlotType(ch, slot, t);
  else
    local_.channels[static_cast<size_t>(ch)].slots[static_cast<size_t>(slot)].setType(t);
}

void ChannelScreen::setSlotParam(int ch, int slot, int index, float v) {
  if (synth_) {
    synth_->setSlotParam(ch, slot, index, v);
  } else {
    og::ProcSlotPatch& sp = local_.channels[static_cast<size_t>(ch)].slots[static_cast<size_t>(slot)];
    sp.params[static_cast<size_t>(index)] = og::procOps(sp.type).layout->clampValue(index, v);
  }
}

void ChannelScreen::setAmp(int ch, int index, float v) {
  if (synth_)
    synth_->setAmpParam(ch, index, v);
  else
    og::setAmpParam(local_, ch, index, v);
}

void ChannelScreen::setSplit(int ch, int index, float v) {
  if (synth_)
    synth_->setSplitParam(ch, index, v);
  else
    og::setSplitParam(local_, ch, index, v);
}

bool ChannelScreen::splitRowSelected(int ch) const {
  const State& s = st_[static_cast<size_t>(ch)];
  if (s.page != 3 || s.focus != Focus::Body) return false;
  const std::vector<Row> rs = rows(ch);
  return s.row >= 0 && s.row < static_cast<int>(rs.size()) && rs[static_cast<size_t>(s.row)].kind == Row::Split;
}

bool ChannelScreen::ampOrSplitUnused(int ch, const Row& r) const {
  const og::ChannelPatch& cp = channel(ch);
  if (r.kind == Row::Amp && r.index == static_cast<int>(og::AmpParam::Transpose)) return !cp.keyTrack;
  if (r.kind == Row::Split) {
    switch (static_cast<og::SplitParam>(r.index)) {
      case og::SplitParam::KeyFadeLo: return cp.keyLow == 0;
      case og::SplitParam::KeyFadeHi: return cp.keyHigh == 127;
      case og::SplitParam::VelFadeLo: return cp.velLow <= 1;
      case og::SplitParam::VelFadeHi: return cp.velHigh >= 127;
      default: break;
    }
  }
  return false;
}

bool ChannelScreen::learnSplitNote(int note) {
  if (!splitLearn_) return false;
  const int n = std::clamp(note, 0, 127);
  setSplit(splitLearnCh_, splitLearnParam_, static_cast<float>(n));
  const std::string lbl = og::paramLabel(og::splitLayout().params[splitLearnParam_]);
  message_ = trf("ch.split_learnt", {lbl, noteName(n)});
  splitLearn_ = false;
  return true;
}

void ChannelScreen::swapSlots(int ch) {
  if (synth_) {
    synth_->swapSlots(ch);
  } else {
    og::ChannelPatch& cp = local_.channels[static_cast<size_t>(ch)];
    std::swap(cp.slots[0], cp.slots[1]);
  }
}

void ChannelScreen::setPage(int ch, int page) {
  State& s = st_[static_cast<size_t>(ch)];
  page = std::clamp(page, 0, 3);
  if (page == s.page) return;
  knobOverlay_.clear();
  splitLearn_ = false;
  s.curveEdit = false;  // v0.99.7
  s.saved[static_cast<size_t>(s.page)] = {s.row, s.top};  // each page keeps its row
  s.page = page;
  s.row = s.saved[static_cast<size_t>(page)].first;
  s.top = s.saved[static_cast<size_t>(page)].second;
}

int ChannelScreen::waveRefOf(int ch, const Row& r) const {
  // v0.95.1: the value of a wave reference row (0 none, 1..8), -1 for other rows.
  const og::ChannelPatch& cp = channel(ch);
  if (r.kind == Row::Param) {
    const og::ParamLayout& lay = layoutOf(cp);
    if (r.index >= 0 && r.index < lay.count && lay.params[r.index].kind == og::ParamKind::WaveRef)
      return static_cast<int>(std::lround(cp.params[static_cast<size_t>(r.index)]));
  } else if (r.kind == Row::SlotParam) {
    const int slot = st_[static_cast<size_t>(ch)].page - 1;
    if (slot < 0 || slot > 1) return -1;
    const og::ProcSlotPatch& sp = cp.slots[static_cast<size_t>(slot)];
    const og::ParamLayout& lay = *og::procOps(sp.type).layout;
    if (r.index >= 0 && r.index < lay.count && lay.params[r.index].kind == og::ParamKind::WaveRef)
      return static_cast<int>(std::lround(sp.params[static_cast<size_t>(r.index)]));
  }
  return -1;
}

int ChannelScreen::imageRefOf(int ch, const Row& r) const {
  const og::ChannelPatch& cp = channel(ch);
  if (r.kind == Row::Param && cp.mode == og::SynthMode::ImageSynth) {
    const og::ParamLayout& lay = layoutOf(cp);
    if (r.index >= 0 && r.index < lay.count && std::string(lay.params[r.index].key) == "image")
      return static_cast<int>(std::lround(cp.params[static_cast<size_t>(r.index)])) - 1;
  } else if (r.kind == Row::SlotParam) {
    const int slot = st_[static_cast<size_t>(ch)].page - 1;
    if (slot < 0 || slot > 1) return -1;
    const og::ProcSlotPatch& sp = cp.slots[static_cast<size_t>(slot)];
    if (sp.type != og::ProcType::ImageFilter) return -1;
    const og::ParamLayout& lay = *og::procOps(sp.type).layout;
    if (r.index >= 0 && r.index < lay.count && std::string(lay.params[r.index].key) == "image")
      return static_cast<int>(std::lround(sp.params[static_cast<size_t>(r.index)])) - 1;
  }
  return -1;
}

void ChannelScreen::changeValue(int ch, const Row& r, int dir, bool big) {
  if (r.kind == Row::RouteSrc || r.kind == Row::RouteAmt || r.kind == Row::RouteBoth) {
    changeRoute(ch, r.kind == Row::RouteBoth ? Row{Row::RouteAmt, r.index} : r, dir, big);  // ENV: the amount
    return;
  }
  if (r.kind == Row::Zone) {
    changeZone(ch, r.index, dir, big);
    return;
  }
  if (r.kind == Row::Corner) {
    State& s = st_[static_cast<size_t>(ch)];
    s.corner = std::clamp(s.corner + dir, 0, 3);
    return;
  }
  const og::ChannelPatch& cp = channel(ch);
  const int page = st_[static_cast<size_t>(ch)].page;
  if (r.kind == Row::SlotType) {
    // OFF FILTER COMB FORMANT RING SHAPER IMG FLT (UI_SPEC 7.5, the enum order).
    const int slot = page - 1;
    const int t = std::clamp(static_cast<int>(cp.slots[static_cast<size_t>(slot)].type) + dir, 0, og::kProcTypeCount - 1);
    setSlotType(ch, slot, static_cast<og::ProcType>(t));
    return;
  }
  if (r.kind == Row::SlotParam) {
    const og::ProcSlotPatch& sp = cp.slots[static_cast<size_t>(page - 1)];
    const og::ParamDesc& d = og::procOps(sp.type).layout->params[r.index];
    setSlotParam(ch, page - 1, r.index, og::stepParam(d, sp.params[static_cast<size_t>(r.index)], dir, big));
    return;
  }
  if (r.kind == Row::Amp) {
    const og::ParamDesc& d = og::ampLayout().params[r.index];
    setAmp(ch, r.index, og::stepParam(d, og::ampParam(patch(), ch, r.index), dir, big));
    return;
  }
  if (r.kind == Row::Split) {
    const og::ParamDesc& d = og::splitLayout().params[r.index];
    setSplit(ch, r.index, og::stepParam(d, og::splitParam(patch(), ch, r.index), dir, big));
    return;
  }
  if (r.kind == Row::Random) {
    const int n = (synth_ && synth_->randomHistoryCount() > 0) ? 3 : 2;
    int& rc = st_[static_cast<size_t>(ch)].randChoice;
    rc = (rc + dir + n) % n;
    return;
  }
  if (r.kind == Row::CopyTo) {
    st_[static_cast<size_t>(ch)].copyTarget = (st_[static_cast<size_t>(ch)].copyTarget + 1) & 1;
    return;
  }
  if (r.kind == Row::PatchCommon) {
    setPatchValue(r.index, og::stepParam(patchDesc(r.index), patchValue(r.index), dir, big));
    return;
  }
  if (r.kind == Row::Heading) return;
  if (r.kind == Row::End) {
    setLyricsLoop(patch().lyrics.end != og::LyricsEnd::Loop);
    return;
  }
  if (r.kind == Row::Mode) {
    // OFF, then the modes in the order they are shown (core/mode_order.h).
    int pos = cp.enabled ? og::modePlace(cp.mode) + 1 : 0;
    pos = std::clamp(pos + dir, 0, og::kSynthModeCount);
    setMode(ch, pos > 0, og::kModeOrder[static_cast<size_t>(std::max(0, pos - 1))]);
    return;
  }
  const int index = r.kind == Row::Op ? (r.index - 1) * og::kFmOpParams + kOpLevel : r.index;
  const og::ParamDesc& d = layoutOf(cp).params[index];
  if (cp.mode == og::SynthMode::Vocoder && r.kind == Row::Param && index == findParam(cp, "source")) {
    // v0.96.4: a VOCODER cannot listen to its own channel: stepped over.
    int v = static_cast<int>(std::lround(cp.params[static_cast<size_t>(index)])) + dir;
    if (v == og::vocoder::kChA + ch) v += dir;
    if (v >= 0 && v < og::vocoder::kSourceCount) setParam(ch, index, static_cast<float>(v));
    return;
  }
  setParam(ch, index, og::stepParam(d, cp.params[static_cast<size_t>(index)], dir, big));
}

void ChannelScreen::resetValue(int ch, const Row& r) {
  if (r.kind == Row::RouteAmt || r.kind == Row::RouteBoth) {
    setRouteAmount(ch, r.index, 0.0f);
    return;
  }
  if (r.kind == Row::RouteSrc) return;
  if (r.kind == Row::Zone) {
    if (r.index == ZoneFine || r.index == ZoneGain) {
      const int i = zone(ch);
      if (i < 0) return;
      og::SampleSlot s = patch().samples[static_cast<size_t>(i)];
      (r.index == ZoneFine ? s.fine : s.gainDb) = 0.0f;
      if (synth_)
        synth_->setSampleSlot(i, s);
      else
        local_.samples[static_cast<size_t>(i)] = s;
    }
    return;
  }
  if (r.kind == Row::Mode || r.kind == Row::SlotType || r.kind == Row::Corner || r.kind == Row::Random || r.kind == Row::CopyTo ||
      r.kind == Row::Heading)
    return;
  if (r.kind == Row::PatchCommon) {
    setPatchValue(r.index, patchDesc(r.index).def);
    return;
  }
  if (r.kind == Row::SlotParam) {
    const int slot = st_[static_cast<size_t>(ch)].page - 1;
    const og::ProcSlotPatch& sp = channel(ch).slots[static_cast<size_t>(slot)];
    setSlotParam(ch, slot, r.index, og::procOps(sp.type).layout->params[r.index].def);
    return;
  }
  if (r.kind == Row::Amp) {
    setAmp(ch, r.index, og::ampLayout().params[r.index].def);
    return;
  }
  if (r.kind == Row::Split) {
    setSplit(ch, r.index, og::splitLayout().params[r.index].def);
    return;
  }
  if (r.kind == Row::End) {
    setLyricsLoop(true);
    return;
  }
  const og::ChannelPatch& cp = channel(ch);
  const int index = r.kind == Row::Op ? (r.index - 1) * og::kFmOpParams + kOpLevel : r.index;
  setParam(ch, index, layoutOf(cp).params[index].def);
}

void ChannelScreen::jumpTo(int ch, int index, Row::Kind kind) {
  State& s = st_[static_cast<size_t>(ch)];
  const std::vector<Row> rs = rows(ch);
  for (int i = 0; i < static_cast<int>(rs.size()); ++i) {
    if (rs[static_cast<size_t>(i)].kind == kind && rs[static_cast<size_t>(i)].index == index) {
      s.row = i;
      s.focus = Focus::Body;
      keepVisible(s, static_cast<int>(rs.size()));
      return;
    }
  }
}

void ChannelScreen::handle(int ch, const KeyAction& a) {
  if (a.type == KeyAction::Release) return;
  if (a.ms >= 0.0) nowMs_ = a.ms;
  if (pickerOpen()) {  // v0.98.8.1: "choose material" takes the keys
    if (a.key != Key::Space) {
      message_.clear();
      pickerResult(picker_->handle(a, a.ms));
    }
    return;
  }
  message_.clear();
  State& s = st_[static_cast<size_t>(ch)];
  if (octave_.checking) {  // v0.98.8.6: AUTO looks at the octave; ESC stops it
    if (a.type == KeyAction::Press && a.key == Key::Esc) dropAuto();
    return;
  }
  if (octave_.asking) {  // v0.98.8.6: fix the ROOTs?
    if (a.type == KeyAction::Press) {
      octave_.asking = false;
      if (a.key == Key::Enter) finishAuto(octave_.ch, octave_.folder, octave_.shift);
      else if (a.key != Key::Esc) finishAuto(octave_.ch, octave_.folder, 0);
    }
    return;
  }
  if (pending_.active) {  // v0.98.8.3.1: free the groups no channel plays?
    if (a.type == KeyAction::Press) {
      PendingReplace p = pending_;
      pending_ = PendingReplace{};
      if (a.key == Key::Enter && replaceGroup(p.ch, p.tapes, p.name, true)) {
        st_[static_cast<size_t>(p.ch)].tapeChooser = false;
        st_[static_cast<size_t>(p.ch)].autoList = false;
      }
    }
    return;
  }
  if (copyAsk_.active) {  // v0.99.24: overwrite an enabled destination channel?
    if (a.type == KeyAction::Press) {
      const CopyConfirm req = copyAsk_;
      copyAsk_ = CopyConfirm{};
      if (a.key == Key::Enter) executeCopyChannel(req.src, req.dst);
    }
    return;
  }
  if (undoAsk_) {  // v0.99.29 (R2)
    if (a.type == KeyAction::Press) {
      undoAsk_ = false;
      if (a.key == Key::Enter) undoRandom(ch);
    }
    return;
  }
  if (setPreview_ && setPreview_->playing() && a.type == KeyAction::Press &&
      (arrowOf(a.key) == Arrow::Up || arrowOf(a.key) == Arrow::Down || a.key == Key::Esc || a.key == Key::Enter))
    setPreview_->stop();  // v0.98.8.3.1: another row: the preview stops
  if (!overwriteAsk_.empty()) {  // v0.98.8.3: SAVE over a set of the same name?
    if (a.type == KeyAction::Press) {
      const std::string n = overwriteAsk_;
      overwriteAsk_.clear();
      if (a.key == Key::Enter) saveTapeSetAs(ch, n);
    }
    return;
  }
  const bool sampler = channel(ch).enabled && channel(ch).mode == og::SynthMode::Sampler;
  if ((s.tapeChooser || s.autoList) && (s.page != 0 || !isTape(ch))) s.tapeChooser = s.autoList = false;
  if (s.tapeChooser) {  // v0.98.8.3: TAPESET
    handleTapeChooser(ch, a);
    return;
  }
  if (s.autoList) {
    handleAutoList(ch, a);
    return;
  }
  if (s.zoneList && (s.page != 0 || !(sampler || isTape(ch)))) s.zoneList = false;
  if (s.zoneList && s.focus == Focus::Body) {
    if (isTape(ch))
      handleTapeList(ch, a);  // v0.98.8.3: the tape set's list
    else
      handleZoneList(ch, a);
    return;
  }
  const Arrow ar = arrowOf(a.key);  // F / Z / X / C, with or without fn (UI_SPEC 5.3)
  if (s.focus == Focus::Pages) {
    if (ar == Arrow::Up || ar == Arrow::Down) {
      setPage(ch, (s.page + (ar == Arrow::Up ? 3 : 1)) % 4);  // v0.98.9.4: the pages wrap around
    } else if (a.type == KeyAction::Press && (ar == Arrow::Right || a.key == Key::Enter)) {
      s.focus = Focus::Body;
    }
    return;
  }
  // Body.
  if (pathEditing(ch)) {  // VECTOR: the path's own keys
    handlePath(ch, a);
    return;
  }
  if (curveEditing(ch)) {  // v0.99.7: the Image Filter CURVE's own keys
    handleCurve(ch, a);
    return;
  }
  if (a.key == Key::Esc) {
    if (a.type != KeyAction::Press) return;
    knobOverlay_.clear();
    if (splitLearn_) {
      splitLearn_ = false;
      return;
    }
    if (s.op > 0) {
      s.op = 0;
      s.row = s.listRow;
      s.top = 0;
      keepVisible(s, static_cast<int>(rows(ch).size()));
    } else {
      s.focus = Focus::Pages;  // ESC: one level up (UI_SPEC 4)
    }
    return;
  }
  std::vector<Row> rs = rows(ch);
  const int n = static_cast<int>(rs.size());
  if (n == 0) return;  // an OFF slot: nothing to choose (TYPE switches it on)
  s.row = std::clamp(s.row, 0, n - 1);
  if (rs[static_cast<size_t>(s.row)].kind == Row::Heading) ++s.row;  // the rows changed under it (KEY TRACK)
  const Row r = rs[static_cast<size_t>(s.row)];
  if (ar == Arrow::Up || ar == Arrow::Down) {
    knobOverlay_.clear();
    s.row = std::clamp(s.row + (ar == Arrow::Up ? -1 : 1), 0, n - 1);
    if (rs[static_cast<size_t>(s.row)].kind == Row::Heading) s.row += ar == Arrow::Up ? -1 : 1;  // never the last row
    keepVisible(s, n);
  } else if (ar == Arrow::Left || ar == Arrow::Right) {
    changeValue(ch, r, ar == Arrow::Left ? -1 : 1, a.shift());
    const int m = static_cast<int>(rows(ch).size());  // the mode row can change the rows
    s.row = std::clamp(s.row, 0, m - 1);
    keepVisible(s, m);
    triggerKnobOverlay(ch, r, nowMs_);
  } else if (a.key == Key::Del && a.type == KeyAction::Press) {
    resetValue(ch, r);
    triggerKnobOverlay(ch, r, nowMs_);
  } else if (a.key == Key::Enter && a.type == KeyAction::Press && r.kind == Row::Random) {
    executeRandomChannel(ch, s.randChoice);
  } else if (a.key == Key::Enter && a.type == KeyAction::Press && r.kind == Row::CopyTo) {
    requestCopyChannel(ch, otherChannel(ch, s.copyTarget));
  } else if (a.key == Key::Enter && a.type == KeyAction::Press && r.kind == Row::Split) {
    const auto sp = static_cast<og::SplitParam>(r.index);
    if (sp == og::SplitParam::KeyTrack) {
      setSplit(ch, r.index, channel(ch).keyTrack ? 0.0f : 1.0f);
      const int m = static_cast<int>(rows(ch).size());
      s.row = std::clamp(s.row, 0, m - 1);
      keepVisible(s, m);
    } else if (sp == og::SplitParam::FixedNote || sp == og::SplitParam::KeyLow || sp == og::SplitParam::KeyHigh) {
      splitLearn_ = !splitLearn_ || splitLearnCh_ != ch || splitLearnParam_ != r.index;
      if (splitLearn_) {
        splitLearnCh_ = ch;
        splitLearnParam_ = r.index;
        message_ = tr("ch.split_learn");
      }
    }
  } else if (a.key == Key::Enter && a.type == KeyAction::Press && r.kind == Row::SlotParam && (s.page == 1 || s.page == 2) &&
             og::isCurveSource(channel(ch).slots[static_cast<size_t>(s.page - 1)])) {
    s.curveEdit = true;  // v0.99.7: ENTER edits the CURVE
    s.curveFlatAsk = false;
  } else if (a.key == Key::Enter && a.type == KeyAction::Press && r.kind == Row::Zone) {
    openZoneList(ch);  // v0.98.8.1: the zone list (ADD, DEL, FILE, SPLIT, PITCH)
  } else if (a.key == Key::Enter && a.type == KeyAction::Press && isTape(ch) && r.kind == Row::Param &&
             r.index == findParam(channel(ch), "group")) {
    openTapeChooser(ch);  // v0.98.8.3: the GROUP row: TAPESET
  } else if (a.key == Key::Enter && a.type == KeyAction::Press && pickRow(ch, r)) {
    // v0.98.8.1: a Granular's SAMPLE / a WT's TABLE: the picker opened
  } else if (a.key == Key::Enter && a.type == KeyAction::Press && r.kind == Row::RouteBoth) {
    changeRoute(ch, Row{Row::RouteSrc, r.index}, 1, false);  // ENV: Enter steps the envelope
  } else if (a.key == Key::Enter && a.type == KeyAction::Press && imageRefOf(ch, r) >= 0) {
    imageJump_ = imageRefOf(ch, r);  // v0.97: the image row opens its develop on IMG
  } else if (a.key == Key::Enter && a.type == KeyAction::Press && waveRefOf(ch, r) >= 0) {
    // v0.95.1: a USER WAVE row opens PATCH > WAVES on its wave (0: the first free one).
    waveJump_ = waveRefOf(ch, r);
  } else if (a.key == Key::Enter && a.type == KeyAction::Press && r.kind == Row::Op) {
    s.listRow = s.row;
    s.op = r.index;
    s.row = 0;
    s.top = 0;
  }
}

SoftKeys ChannelScreen::softKeys(int ch) const {
  // v0.93: the mockups' labels; the icons come by label (icons.h).
  SoftKeys k{};
  const State& s = st_[static_cast<size_t>(ch)];
  const og::ChannelPatch& cp = channel(ch);
  const theme::Accent ac = theme::accentFor(channelColor(ch));
  auto key = [&](const char* label) { return SoftKey{label, Icon::None, false, ac.main}; };
  if (pickerOpen()) return picker_->softKeys();  // v0.98.8.1
  if (s.page == 0 && isTape(ch) && s.tapeChooser) {  // v0.98.8.3
    if (s.chooserCol == 0) {  // v0.98.11.3: this patch's groups: MOVE, CLEAR
      k = {key("EDIT"), key("NEW"), key("MOVE"), key("CLEAR"), key("LOAD")};
      k[2].on = s.groupMove;
      k[3].on = s.groupClear >= 0;
    } else {
      k = {key("EDIT"), key("NEW"), SoftKey{}, key("DEL"), key("LOAD")};
      k[3].on = s.setDel >= 0;
    }
    k[4].on = true;
    return k;
  }
  if (s.page == 0 && isTape(ch) && s.autoList) return k;
  if (s.zoneList && s.page == 0 && isTape(ch)) {
    k = {key("ADD"), key("DEL"), key("MOVE"), key("AUTO"), key("SAVE")};
    k[1].on = s.zoneDel >= 0;
    k[2].on = s.tapeMove;
    return k;
  }
  if (s.zoneList && s.page == 0 && cp.enabled && cp.mode == og::SynthMode::Sampler) {
    k = {key("ADD"), key("DEL"), key("FILE"), key("SPLIT"), key("PITCH")};
    k[1].on = s.zoneDel >= 0;
    return k;
  }
  if (s.page == 1 || s.page == 2) {
    if (curveEditing(ch)) {  // v0.99.7
      k = {key("+ PT"), key("− PT"), key("FLAT"), SoftKey{}, key("ESC")};
      k[2].on = s.curveFlatAsk;
      return k;
    }
    if (og::isCurveSource(cp.slots[static_cast<size_t>(s.page - 1)])) {
      k = {key("TYPE"), key("SOURCE"), key("EDIT"), key("DEPTH"), key("SWAP")};
      return k;
    }
    const SlotKeys& sk = slotKeys(cp.slots[static_cast<size_t>(s.page - 1)].type);
    k[0] = key("TYPE");
    for (int i = 0; i < 3; ++i)
      if (sk.label[i]) k[static_cast<size_t>(i + 1)] = key(sk.label[i]);
    k[4] = key("SWAP");
    return k;
  }
  if (s.page == 3) {
    k = {key("LEVEL"), key("PAN"), key("SPLIT"), key("ADSR"), key("ENV")};
    if (splitRowSelected(ch) || splitLearn_) k[2].on = true;
    return k;
  }
  if (s.page == 0 && !cp.enabled) {
    // v0.99.24: OFF channel SOURCE screen offers one-press copy from the other two channels.
    for (int i = 0; i < 2; ++i) {
      const int src = otherChannel(ch, i);
      const std::string lbl = std::string("FROM ") + static_cast<char>('A' + src);
      k[static_cast<size_t>(i)] = SoftKey{lbl, Icon::None, false, channelColor(src), nullptr, !channel(src).enabled};
    }
    // v0.99.28: one-press random layer into this OFF channel.
    k[2] = SoftKey{"RANDOM", Icon::None, false, ac.main};
    return k;
  }
  if (s.page != 0 || !cp.enabled) return k;
  if (s.op > 0) {
    k = {key("◀ OP"), key("OP ▶"), key("WAVE"), key("ENV"), key("LIST")};
  } else if (cp.mode == og::SynthMode::FM) {
    k = {key("ALGO"), key("◀ OP"), key("OP ▶"), key("WAVE"), key("ENV")};
  } else if (cp.mode == og::SynthMode::Voice) {
    k = {key("LYRICS"), key("VOWEL"), key("SHIFT"), key("BREATH"), key("RESET")};
  } else if (cp.mode == og::SynthMode::Vector) {
    if (pathEditing(ch)) {
      k = {key("◀ PT"), key("PT ▶"), key("+ PT"), key("− PT"), key("LOOP")};
    } else {
      k = {key("CORNER"), key("WAVE"), key("TUNE"), key("PATH"), key("LOOP")};
      const std::vector<Row> rs = rows(ch);
      if (s.focus == Focus::Body && s.row >= 0 && s.row < static_cast<int>(rs.size())) {
        const Row& r = rs[static_cast<size_t>(s.row)];
        k[0].on = r.kind == Row::Corner;
        k[1].on = r.kind == Row::Param && r.index < 24 && r.index % 6 == 0;
        k[2].on = r.kind == Row::Param && r.index < 24 && r.index % 6 == 3;
      }
    }
    return k;
  } else {
    const ModeKeys& mk = modeKeys(cp.mode);
    for (int i = 0; i < 5; ++i)
      if (mk[static_cast<size_t>(i)].label) k[static_cast<size_t>(i)] = key(mk[static_cast<size_t>(i)].label);
  }
  if (cp.mode == og::SynthMode::Vocoder && cp.params[static_cast<size_t>(findParam(cp, "freeze"))] >= 0.5f)
    k[4].on = true;  // v0.96.4: lit while the bands are held
  // The key whose row is selected is lit (the mockups).
  if (s.focus == Focus::Body && s.op == 0 && cp.mode != og::SynthMode::FM && cp.mode != og::SynthMode::Voice) {
    const std::vector<Row> rs = rows(ch);
    if (s.row >= 0 && s.row < static_cast<int>(rs.size())) {
      const Row& r = rs[static_cast<size_t>(s.row)];
      const ModeKeys& mk = modeKeys(cp.mode);
      for (int i = 0; i < 5; ++i) {
        const KeyDef& d = mk[static_cast<size_t>(i)];
        const bool on = (d.act == KeyAct::Param && r.kind == Row::Param && d.key && r.index == findParam(cp, d.key)) ||
                        (d.act == KeyAct::RouteSrc && r.kind == Row::RouteSrc && r.index == d.arg) ||
                        (d.act == KeyAct::RouteAmt && r.kind == Row::RouteAmt && r.index == d.arg) ||
                        (d.act == KeyAct::Zone && r.kind == Row::Zone && r.index == d.arg);
        if (on) k[static_cast<size_t>(i)].on = true;
      }
    }
  }
  return k;
}

void ChannelScreen::leave(bool keepPicker) {
  knobOverlay_.clear();
  splitLearn_ = false;
  overwriteAsk_.clear();
  pending_ = PendingReplace{};
  copyAsk_ = CopyConfirm{};
  undoAsk_ = false;
  dropAuto();  // v0.98.8.6
  if (pickerOpen() && !keepPicker) {
    picker_->close();
    pick_ = Pick::None;
  }
  if (setPreview_) {
    setPreview_->stop();
    setPreview_->update();  // the clips the engine is done with go now
  }
}

void ChannelScreen::softKey(int ch, int index, const KeyAction& a) {
  if (a.type != KeyAction::Press) return;
  knobOverlay_.clear();
  if (pickerOpen()) {  // v0.98.8.1
    message_.clear();
    pickerResult(picker_->softKey(index, a, a.ms));
    return;
  }
  if (pending_.active) {  // v0.98.8.3.1: a soft key answers "no"
    pending_ = PendingReplace{};
    return;
  }
  if (octave_.checking || octave_.asking) {  // v0.98.8.6: as ESC, nothing is loaded
    dropAuto();
    return;
  }
  if (!overwriteAsk_.empty()) {  // v0.98.8.5.1 (review #10): as "no", nothing behind it acts
    overwriteAsk_.clear();
    return;
  }
  if (setPreview_) setPreview_->stop();  // v0.98.8.5.1 (review #5): a soft key ends the list's preview
  message_.clear();
  State& s = st_[static_cast<size_t>(ch)];
  const og::ChannelPatch& cp = channel(ch);
  if (s.page == 0 && isTape(ch)) {  // v0.98.8.3: TAPESET, the chooser, the list
    if (s.tapeChooser) {
      tapeChooserKey(ch, index);
      return;
    }
    if (s.autoList) return;
    if (s.zoneList) {
      s.focus = Focus::Body;
      tapeListKey(ch, index);
      return;
    }
    if (index == 0) {  // TAPESET
      openTapeChooser(ch);
      return;
    }
  }
  if (s.zoneList && s.page == 0 && cp.enabled && cp.mode == og::SynthMode::Sampler) {
    s.focus = Focus::Body;
    zoneListKey(ch, index);
    return;
  }
  if (s.page == 1 || s.page == 2) {
    const int slot = s.page - 1;
    const og::ProcType t = cp.slots[static_cast<size_t>(slot)].type;
    if (curveEditing(ch)) {  // v0.99.7
      curveKey(ch, index);
      return;
    }
    if (og::isCurveSource(cp.slots[static_cast<size_t>(slot)]) && index >= 1 && index <= 3) {
      if (index == 1) jumpTo(ch, og::kImgFltSourceParam, Row::SlotParam);
      if (index == 3) jumpTo(ch, og::kImgFltDepthParam, Row::SlotParam);
      if (index == 2) {  // EDIT
        s.curveEdit = true;
        s.curveFlatAsk = false;
        s.focus = Focus::Body;
      }
      return;
    }
    if (index == 0) {  // TYPE: the next slot type (Shift: the previous), as the buttons above
      const int n = (static_cast<int>(t) + (a.shift() ? og::kProcTypeCount - 1 : 1)) % og::kProcTypeCount;
      setSlotType(ch, slot, static_cast<og::ProcType>(n));
      s.row = 0;
      s.top = 0;
    } else if (index == 4) {
      swapSlots(ch);
      message_ = tr("ch.slots_swapped");
    } else {
      const SlotKeys& sk = slotKeys(t);
      if (sk.key[index - 1])
        jumpTo(ch, og::procOps(t).layout->find(sk.key[index - 1]), Row::SlotParam);
      else if (sk.label[index - 1])
        jumpTo(ch, 0, Row::RouteBoth);  // FILTER ENV: the envelope route to the cutoff
    }
    return;
  }
  if (s.page == 3) {
    splitLearn_ = false;
    if (index == 0) {
      jumpTo(ch, static_cast<int>(og::AmpParam::Level), Row::Amp);
    } else if (index == 1) {
      jumpTo(ch, static_cast<int>(og::AmpParam::Pan), Row::Amp);
    } else if (index == 2) {
      // SPLIT cycles: KEY LO -> VEL LO -> KEY TRACK -> KEY LO.
      const std::vector<Row> rs = rows(ch);
      int next = static_cast<int>(og::SplitParam::KeyLow);
      if (s.focus == Focus::Body && s.row >= 0 && s.row < static_cast<int>(rs.size()) &&
          rs[static_cast<size_t>(s.row)].kind == Row::Split) {
        const int cur = rs[static_cast<size_t>(s.row)].index;
        if (cur >= static_cast<int>(og::SplitParam::KeyLow) && cur <= static_cast<int>(og::SplitParam::KeyFadeHi))
          next = static_cast<int>(og::SplitParam::VelLow);
        else if (cur >= static_cast<int>(og::SplitParam::VelLow))
          next = static_cast<int>(og::SplitParam::KeyTrack);
      }
      jumpTo(ch, next, Row::Split);
    } else if (index == 3) {
      jumpTo(ch, static_cast<int>(og::AmpParam::AdsrA), Row::Amp);
    } else {
      envJump_ = og::kAmpEnvId + ch;  // ENV: the amp envelope on the MOD tab
    }
    return;
  }
  if (s.page == 0 && !cp.enabled) {
    // v0.99.24: FROM A / B / C on an OFF channel's SOURCE screen; v0.99.28: RANDOM.
    if (index == 0 || index == 1) requestCopyChannel(otherChannel(ch, index), ch);
    else if (index == 2) executeRandomChannel(ch, 1);
    return;
  }
  if (s.page != 0 || !cp.enabled) return;
  // The envelope of operator `op` on the MOD tab (or its ENV row when none).
  auto opEnv = [&](int op) {
    const int env = static_cast<int>(cp.params[static_cast<size_t>((op - 1) * og::kFmOpParams + og::kFmOpParams - 1)]);
    if (env > 0) {
      envJump_ = env - 1;
    } else {
      s.listRow = s.op > 0 ? s.listRow : s.row;
      s.op = op;
      s.row = og::kFmOpParams - 1;
      s.top = 0;
      s.focus = Focus::Body;
      message_ = tr("ch.op_no_env");
    }
  };
  if (s.op > 0) {
    switch (index) {
      case 0:
      case 1:
        s.op = (s.op - 1 + (index == 0 ? og::kFmOps - 1 : 1)) % og::kFmOps + 1;  // neighbour operator
        break;
      case 2: s.row = kOpMorph; s.top = 0; s.focus = Focus::Body; break;
      case 3: opEnv(s.op); break;
      case 4:
        s.op = 0;
        s.row = s.listRow;
        s.top = 0;
        keepVisible(s, static_cast<int>(rows(ch).size()));
        break;
      default: break;
    }
    return;
  }
  if (cp.mode == og::SynthMode::Voice) {
    switch (index) {
      case 0: beginLyrics(ch); break;
      case 1: jumpTo(ch, findParam(cp, "vowel")); break;
      case 2: jumpTo(ch, findParam(cp, "shift")); break;
      case 3: jumpTo(ch, findParam(cp, "breath")); break;
      default:
        if (synth_) synth_->lyricsReset();
        message_ = tr("ch.lyrics_reset");
        break;
    }
    return;
  }
  if (cp.mode == og::SynthMode::FM) {
    // ALGO, ◀ OP / OP ▶ (the operator rows), WAVE (the operator's waves), ENV.
    const std::vector<Row> rs = rows(ch);
    const Row cur = rs[static_cast<size_t>(std::clamp(s.row, 0, static_cast<int>(rs.size()) - 1))];
    const int op = cur.kind == Row::Op ? cur.index : 1;
    switch (index) {
      case 0: jumpTo(ch, kFmGlobals[0]); break;
      case 1:
      case 2: jumpTo(ch, cur.kind == Row::Op ? (op + (index == 1 ? og::kFmOps - 2 : 0)) % og::kFmOps + 1 : 1, Row::Op); break;
      case 3:
        s.listRow = cur.kind == Row::Op ? s.row : s.row;
        s.op = op;
        s.row = kOpMorph;
        s.top = 0;
        s.focus = Focus::Body;
        break;
      default: opEnv(op); break;
    }
    return;
  }
  if (cp.mode == og::SynthMode::Vector) {
    vectorKey(ch, index, a);
    return;
  }
  if (cp.mode == og::SynthMode::Vocoder && (index == 0 || index == 4)) {
    // v0.96.4 (README_vocoder): SOURCE steps round (never to this channel), FREEZE toggles.
    const int i = findParam(cp, index == 0 ? "source" : "freeze");
    if (index == 0) {
      int v = static_cast<int>(std::lround(cp.params[static_cast<size_t>(i)]));
      do v = (v + 1) % og::vocoder::kSourceCount;
      while (v == og::vocoder::kChA + ch);
      setParam(ch, i, static_cast<float>(v));
      jumpTo(ch, i);
    } else {
      setParam(ch, i, cp.params[static_cast<size_t>(i)] >= 0.5f ? 0.0f : 1.0f);
    }
    return;
  }
  if (cp.mode == og::SynthMode::Modal && index < 2) {
    // v0.96.3 (README_modal): MATERIAL and EXCITER step to the next value, round.
    const int i = findParam(cp, index == 0 ? "material" : "exciter");
    const og::ParamDesc& pd = og::modeOps(cp.mode).layout->params[i];
    const float v = cp.params[static_cast<size_t>(i)] + 1.0f;
    setParam(ch, i, v > pd.max ? pd.min : v);
    jumpTo(ch, i);
    return;
  }
  const KeyDef& d = modeKeys(cp.mode)[static_cast<size_t>(index)];
  switch (d.act) {
    case KeyAct::Param: jumpTo(ch, findParam(cp, d.key)); break;
    case KeyAct::RouteSrc: jumpTo(ch, d.arg, Row::RouteSrc); break;
    case KeyAct::RouteAmt: jumpTo(ch, d.arg, Row::RouteAmt); break;
    case KeyAct::Zone: {
      if (d.arg == ZoneSelect) {  // v0.98.8.1: ZONES opens the zone list (ADD, DEL, FILE, SPLIT, PITCH)
        openZoneList(ch);
        break;
      }
      jumpTo(ch, d.arg, Row::Zone);
      break;
    }
    case KeyAct::Message: message_ = tr(d.key); break;
    case KeyAct::Image: {
      // v0.97: a table made from an image slot ("image:N") opens its develop.
      const int t = static_cast<int>(std::lround(cp.params[static_cast<size_t>(findParam(cp, "table"))]));
      int slot = 0;
      if (t >= 1 && t <= og::kNumTableSlots && og::parseImageRef(patch().tables[static_cast<size_t>(t - 1)].source.data(), slot))
        imageJump_ = slot - 1;
      else
        message_ = tr("ch.wt_no_image");
      break;
    }
    case KeyAct::None: break;
  }
}

std::string ChannelScreen::rowLabel(int ch, const Row& r) const {
  if (r.kind == Row::Mode) return "MODE";
  if (r.kind == Row::RouteSrc || r.kind == Row::RouteBoth || r.kind == Row::RouteAmt) {
    const std::vector<RouteDef> rd = routes(ch);
    if (r.index >= static_cast<int>(rd.size())) return "";
    const RouteDef& d = rd[static_cast<size_t>(r.index)];
    return r.kind == Row::RouteAmt ? d.amtLabel : d.srcLabel;
  }
  if (r.kind == Row::Zone) {
    static const char* const kZone[] = {"ZONE", "ROOT", "FINE", "LO KEY", "HI KEY", "GAIN", "LO VEL", "HI VEL"};
    return kZone[r.index];
  }
  if (r.kind == Row::SlotType) return "TYPE";
  if (r.kind == Row::SlotParam) {
    const og::ProcSlotPatch& sp = channel(ch).slots[static_cast<size_t>(st_[static_cast<size_t>(ch)].page - 1)];
    if (og::isCurveSource(sp) && r.index == og::kImgFltPositionParam) return "SHIFT";  // v0.99.7: POSITION moves the line
    return og::paramLabel(og::procOps(sp.type).layout->params[r.index]);
  }
  if (r.kind == Row::Amp) return og::paramLabel(og::ampLayout().params[r.index]);
  if (r.kind == Row::Split) return og::paramLabel(og::splitLayout().params[r.index]);
  if (r.kind == Row::Random) return "RANDOM";
  if (r.kind == Row::CopyTo) return "COPY TO";
  if (r.kind == Row::Heading) return "PATCH";
  if (r.kind == Row::PatchCommon) return og::paramLabel(patchDesc(r.index));
  if (r.kind == Row::End) return "END";
  if (r.kind == Row::Op) return "OP" + std::to_string(r.index);
  if (r.kind == Row::Corner) return "CORNER";
  if (channel(ch).mode == og::SynthMode::Vector && r.index < 24) {  // "B WAVE": the corner's values
    static const char* const kName[6] = {"WAVE", "USER", "SHAPE", "TUNE", "FINE", "LEVEL"};
    return std::string(1, static_cast<char>('A' + r.index / 6)) + " " + kName[r.index % 6];
  }
  return og::paramLabel(layoutOf(channel(ch)).params[r.index]);
}

std::string ChannelScreen::rowValue(int ch, const Row& r) const {
  const og::ChannelPatch& cp = channel(ch);
  if (r.kind == Row::RouteSrc || r.kind == Row::RouteBoth || r.kind == Row::RouteAmt) {
    const int s = routeSlot(ch, r.index);
    const float amt = s >= 0 ? patch().matrix[static_cast<size_t>(s)].amount : 0.0f;
    char buf[16];
    std::snprintf(buf, sizeof buf, "%+.2f", static_cast<double>(amt));
    if (r.kind == Row::RouteAmt) return buf;
    const std::string src = modSourceLabel(routeSource(ch, r.index), 1);
    return r.kind == Row::RouteSrc ? src : src + " " + buf;
  }
  if (r.kind == Row::Zone) {
    const int i = zone(ch);
    if (i < 0) return "--";
    const og::SampleSlot& z = patch().samples[static_cast<size_t>(i)];
    char buf[32];
    switch (r.index) {
      case ZoneSelect:
        std::snprintf(buf, sizeof buf, "%d/%d %s-%s", std::clamp(zoneSel_[static_cast<size_t>(ch)], 0, static_cast<int>(zones(ch).size()) - 1) + 1,
                      static_cast<int>(zones(ch).size()), noteName(z.lowKey).c_str(), noteName(z.highKey).c_str());
        return buf;
      case ZoneRoot: return noteName(z.root);
      case ZoneFine: std::snprintf(buf, sizeof buf, "%+.0f ct", static_cast<double>(z.fine)); return buf;
      case ZoneLow: return noteName(z.lowKey);
      case ZoneHigh: return noteName(z.highKey);
      case ZoneLowVel: return std::to_string(z.lowVel);  // v0.98.8.1
      case ZoneHighVel: return std::to_string(z.highVel);
      default: std::snprintf(buf, sizeof buf, "%+.1f dB", static_cast<double>(z.gainDb)); return buf;
    }
  }
  if (r.kind == Row::Corner) return std::string(1, static_cast<char>('A' + std::clamp(st_[static_cast<size_t>(ch)].corner, 0, 3)));
  if (r.kind == Row::Mode) return cp.enabled ? (cp.mode == og::SynthMode::Vector ? "VECTOR" : modeShortName(cp.mode)) : "OFF";
  if (r.kind == Row::SlotType || r.kind == Row::SlotParam) {
    const og::ProcSlotPatch& sp = cp.slots[static_cast<size_t>(st_[static_cast<size_t>(ch)].page - 1)];
    if (r.kind == Row::SlotType) return procShortName(sp.type);
    return og::formatParam(og::procOps(sp.type).layout->params[r.index], sp.params[static_cast<size_t>(r.index)]);
  }
  if (r.kind == Row::Amp) return og::formatParam(og::ampLayout().params[r.index], og::ampParam(patch(), ch, r.index));
  if (r.kind == Row::Split) return og::formatParam(og::splitLayout().params[r.index], og::splitParam(patch(), ch, r.index));
  if (r.kind == Row::Random) {
    const int histN = synth_ ? synth_->randomHistoryCount() : 0;
    const int rc = st_[static_cast<size_t>(ch)].randChoice;
    if (rc == 2 && histN > 0) return "UNDO PATCH(" + std::to_string(histN) + ")";  // v0.99.29: all of it, not only this channel
    return rc == 1 ? "ANY MODE" : "SAME MODE";
  }
  if (r.kind == Row::CopyTo) {
    const int dst = otherChannel(ch, st_[static_cast<size_t>(ch)].copyTarget);
    return std::string("→ ") + static_cast<char>('A' + dst);
  }
  if (r.kind == Row::Heading) return "A·B·C";
  if (r.kind == Row::PatchCommon) return og::formatParam(patchDesc(r.index), patchValue(r.index));
  if (r.kind == Row::End) return patch().lyrics.end == og::LyricsEnd::Loop ? "LOOP" : "STOP";
  const og::ParamLayout& lay = layoutOf(cp);
  if (r.kind == Row::Op) {
    const int b = (r.index - 1) * og::kFmOpParams;
    char buf[64];
    if (cp.params[static_cast<size_t>(b + kOpFixed)] >= 0.5f)
      std::snprintf(buf, sizeof buf, "%s  L%.2f  M%s", og::formatParam(lay.params[b + kOpFreq], cp.params[static_cast<size_t>(b + kOpFreq)]).c_str(),
                    static_cast<double>(cp.params[static_cast<size_t>(b + kOpLevel)]),
                    og::formatParam(lay.params[b + kOpMorph], cp.params[static_cast<size_t>(b + kOpMorph)]).c_str());
    else
      std::snprintf(buf, sizeof buf, "x%.2f  L%.2f  M%s", static_cast<double>(cp.params[static_cast<size_t>(b + kOpRatio)]),
                    static_cast<double>(cp.params[static_cast<size_t>(b + kOpLevel)]),
                    og::formatParam(lay.params[b + kOpMorph], cp.params[static_cast<size_t>(b + kOpMorph)]).c_str());
    return buf;
  }
  if (r.kind == Row::Param && cp.enabled &&
      (((cp.mode == og::SynthMode::Granular || cp.mode == og::SynthMode::Vocoder) && r.index == findParam(cp, "sample")) ||  // v0.98.8.6.1: the Vocoder too
       (cp.mode == og::SynthMode::Wavetable && r.index == findParam(cp, "table")))) {
    // v0.98.8.1: the slot and what it holds ("1 voice_ph"; ENTER chooses).
    const int n = static_cast<int>(std::lround(cp.params[static_cast<size_t>(r.index)]));
    const bool wt = cp.mode == og::SynthMode::Wavetable;
    std::string src;
    if (n >= 1 && n <= (wt ? og::kNumTableSlots : og::kNumSampleSlots))
      src = wt ? patch().tables[static_cast<size_t>(n - 1)].source.data() : patch().samples[static_cast<size_t>(n - 1)].source.data();
    std::string name = src.rfind("builtin:", 0) == 0 ? src.substr(8) : src.rfind("image:", 0) == 0 ? src : std::string();
    if (name.empty() && !src.empty()) {
      name = src.substr(src.find_last_of('/') + 1);
      name = name.substr(0, name.find_last_of('.'));
    }
    // Truncate on UTF-8 codepoint boundaries (wide chars count as 2 columns).
    {
      size_t i = 0;
      int cols = 0;
      while (i < name.size()) {
        size_t next = i;
        const uint32_t cp = nextCodepoint(name, next);
        const int w = cp < 0x80u ? 1 : 2;
        if (cols + w > 8) break;
        cols += w;
        i = next;
      }
      if (i < name.size()) name.resize(i);
    }
    return std::to_string(n) + (name.empty() ? " --" : " " + name);
  }
  return og::formatParam(lay.params[r.index], cp.params[static_cast<size_t>(r.index)]);
}

KnobSpec ChannelScreen::rowKnob(int ch, const Row& r) const {
  const og::ChannelPatch& cp = channel(ch);
  const bool unused = slotRowUnused(ch, r) || ampOrSplitUnused(ch, r);
  switch (r.kind) {
    case Row::Random:
    case Row::Heading:
    case Row::CopyTo: return KnobSpec{};
    case Row::PatchCommon: return knobFromParam(patchDesc(r.index), patchValue(r.index), patchRowUnused(r));
    case Row::Mode: {
      const int pos = cp.enabled ? og::modePlace(cp.mode) + 1 : 0;
      return knobChoice(pos, og::kSynthModeCount + 1, false);
    }
    case Row::SlotType: {
      const og::ProcSlotPatch& sp = cp.slots[static_cast<size_t>(st_[static_cast<size_t>(ch)].page - 1)];
      return knobChoice(static_cast<int>(sp.type), og::kProcTypeCount, false);
    }
    case Row::SlotParam: {
      const og::ProcSlotPatch& sp = cp.slots[static_cast<size_t>(st_[static_cast<size_t>(ch)].page - 1)];
      const og::ParamLayout& lay = *og::procOps(sp.type).layout;
      if (r.index < 0 || r.index >= lay.count) return KnobSpec{};
      return knobFromParam(lay.params[r.index], sp.params[static_cast<size_t>(r.index)], unused);
    }
    case Row::Amp: {
      const og::ParamLayout& lay = og::ampLayout();
      if (r.index < 0 || r.index >= lay.count) return KnobSpec{};
      return knobFromParam(lay.params[r.index], og::ampParam(patch(), ch, r.index), unused);
    }
    case Row::Split: {
      const og::ParamLayout& lay = og::splitLayout();
      if (r.index < 0 || r.index >= lay.count) return KnobSpec{};
      return knobFromParam(lay.params[r.index], og::splitParam(patch(), ch, r.index), unused);
    }
    case Row::End: return knobBool(patch().lyrics.end == og::LyricsEnd::Loop, false);
    case Row::Corner: return knobChoice(std::clamp(st_[static_cast<size_t>(ch)].corner, 0, 3), 4, false);
    case Row::RouteSrc: {
      const bool dim = routeSlot(ch, r.index) < 0;
      return knobChoice(static_cast<int>(routeSource(ch, r.index)), og::kModSourceCount, dim);
    }
    case Row::RouteAmt:
    case Row::RouteBoth: {
      const int s = routeSlot(ch, r.index);
      const float amt = s >= 0 ? patch().matrix[static_cast<size_t>(s)].amount : 0.0f;
      return knobLinear(amt, -1.0f, 1.0f, true, r.kind == Row::RouteBoth && s < 0);
    }
    case Row::Zone: {
      const int zi = zone(ch);
      if (zi < 0) return KnobSpec{};
      const og::SampleSlot& z = patch().samples[static_cast<size_t>(zi)];
      switch (r.index) {
        case ZoneSelect: {
          const int cnt = static_cast<int>(zones(ch).size());
          return knobChoice(std::clamp(zoneSel_[static_cast<size_t>(ch)], 0, std::max(0, cnt - 1)), std::max(1, cnt));
        }
        case ZoneRoot: return knobLinear(static_cast<float>(z.root), 0.0f, 127.0f);
        case ZoneFine: return knobLinear(z.fine, -100.0f, 100.0f, true);
        case ZoneLow: return knobLinear(static_cast<float>(z.lowKey), 0.0f, 127.0f);
        case ZoneHigh: return knobLinear(static_cast<float>(z.highKey), 0.0f, 127.0f);
        case ZoneLowVel: return knobLinear(static_cast<float>(z.lowVel), 1.0f, 127.0f);
        case ZoneHighVel: return knobLinear(static_cast<float>(z.highVel), 1.0f, 127.0f);
        default: return knobLinear(z.gainDb, -48.0f, 24.0f, true);
      }
    }
    case Row::Op: {
      const og::ParamLayout& lay = layoutOf(cp);
      const int idx = (r.index - 1) * og::kFmOpParams + kOpLevel;
      if (idx < 0 || idx >= lay.count) return KnobSpec{};
      return knobFromParam(lay.params[idx], cp.params[static_cast<size_t>(idx)], false);
    }
    case Row::Param: {
      const og::ParamLayout& lay = layoutOf(cp);
      if (r.index < 0 || r.index >= lay.count) return KnobSpec{};
      return knobFromParam(lay.params[r.index], cp.params[static_cast<size_t>(r.index)], unused);
    }
  }
  return KnobSpec{};
}

void ChannelScreen::triggerKnobOverlay(int ch, const Row& r, double ms) {
  if (synth_ && !synth_->device().bigKnob) {
    knobOverlay_.clear();
    return;
  }
  if (r.kind == Row::Mode || r.kind == Row::SlotType || r.kind == Row::Random || r.kind == Row::CopyTo ||
      r.kind == Row::PatchCommon) {  // PATCH: the picture shows the numbers large already
    knobOverlay_.clear();
    return;
  }
  const og::ChannelPatch& cp = channel(ch);
  const State& s = st_[static_cast<size_t>(ch)];
  if (s.page == 0 && !cp.enabled) {
    knobOverlay_.clear();
    return;
  }
  const KnobSpec sp = rowKnob(ch, r);
  if (!sp.shown) {
    knobOverlay_.clear();
    return;
  }
  knobOverlayCh_ = ch;
  knobOverlayVaMain_ = false;
  if (s.page == 0 && cp.mode == og::SynthMode::VA && r.kind == Row::Param) {
    const og::ParamLayout& lay = layoutOf(cp);
    const char* key = (r.index >= 0 && r.index < lay.count) ? lay.params[r.index].key : "";
    knobOverlayVaMain_ = std::strcmp(key, "main_wave") == 0 || std::strcmp(key, "main_pw") == 0 ||
                         std::strcmp(key, "main_user") == 0;
  }
  knobOverlay_.trigger(rowLabel(ch, r), rowValue(ch, r), sp, channelColor(ch), ms);
}

int ChannelScreen::otherChannel(int ch, int idx) {
  if (ch == 0) return idx == 0 ? 1 : 2;
  if (ch == 1) return idx == 0 ? 0 : 2;
  return idx == 0 ? 0 : 1;
}

void ChannelScreen::requestCopyChannel(int src, int dst) {
  if (src < 0 || src > 2 || dst < 0 || dst > 2 || src == dst) return;
  const std::string srcName(1, static_cast<char>('A' + src));
  if (!channel(src).enabled) {
    message_ = trf("ch.copy_src_off", {srcName});
    return;
  }
  if (channel(dst).enabled) {
    copyAsk_ = {true, src, dst};
    return;
  }
  executeCopyChannel(src, dst);
}

void ChannelScreen::executeCopyChannel(int src, int dst) {
  og::ChannelCopyResult res;
  if (synth_) {
    res = synth_->copyChannel(src, dst);
  } else {
    res = og::copyChannel(local_, src, dst);
  }
  if (!res.copied) return;
  const std::string sn(1, static_cast<char>('A' + src));
  const std::string dn(1, static_cast<char>('A' + dst));
  if (res.modSkipped > 0) {
    message_ = trf("ch.copied_mod_full", {sn, dn, std::to_string(res.modSkipped)});
  } else if (res.modCopied > 0) {
    message_ = trf("ch.copied_mod", {sn, dn, std::to_string(res.modCopied)});
  } else {
    message_ = trf("ch.copied", {sn, dn});
  }
}

void ChannelScreen::undoRandom(int ch) {
  if (synth_ && synth_->refuseWhileSaving()) return;  // v0.99.29 (S1)
  if (synth_ && synth_->undoRandomPatch()) {
    message_ = trf("ch.rand_undone", {synth_->patchName()});
    if (synth_->randomHistoryCount() == 0) st_[static_cast<size_t>(ch)].randChoice = 0;
  } else {
    message_ = tr("patch.rand_undo_empty");
  }
}

void ChannelScreen::executeRandomChannel(int ch, int choice) {
  if (ch < 0 || ch >= og::config::kNumChannels) return;
  if (synth_ && synth_->refuseWhileSaving()) return;  // v0.99.29 (S1)
  if (choice == 2) {
    if (synth_ && synth_->undoRandomLosesEdits())  // nothing edited since RANDOM: no question
      undoAsk_ = true;
    else
      undoRandom(ch);
    return;
  }
  const bool keepMode = (choice == 0);
  og::RandomChannelResult res;
  if (synth_) {
    res = synth_->randomizeChannel(ch, keepMode);
  } else {
    res = og::randomizeChannel(local_, ch, keepMode, static_cast<uint32_t>(nowMs_ * 1000.0) | 1u);
  }
  if (!res.ok) return;
  const std::string chName(1, static_cast<char>('A' + ch));
  message_ = trf("ch.randomized", {chName, modeShortName(res.mode)});
}

}  // namespace og::ui
