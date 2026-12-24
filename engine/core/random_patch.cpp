// Musical random patch generator (v0.99.28).
#include "core/random_patch.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "core/wavetable.h"
#include "modes/fm.h"
#include "modes/grand.h"
#include "modes/mode.h"
#include "proc/proc.h"

namespace og {
namespace {

uint32_t splitmix32(uint32_t x) {
  x += 0x9E3779B9u;
  x = (x ^ (x >> 16)) * 0x85EBCA6Bu;
  x = (x ^ (x >> 13)) * 0xC2B2AE35u;
  return x ^ (x >> 16);
}

struct Rng {
  uint32_t s = 0x2545F491u;

  explicit Rng(uint32_t seed) {
    s = splitmix32(seed);
    if (s == 0) s = 0x2545F491u;
    for (int i = 0; i < 4; ++i) u32();
  }

  uint32_t u32() {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
  }

  float f01() { return static_cast<float>(u32() >> 8) * (1.0f / 16777216.0f); }
  float uniform(float lo, float hi) { return lo + (hi - lo) * f01(); }
  float logUniform(float lo, float hi) { return std::exp(uniform(std::log(lo), std::log(hi))); }
  int randint(int lo, int hi) { return lo + static_cast<int>(u32() % static_cast<uint32_t>(hi - lo + 1)); }
  bool chance(float p) { return f01() < p; }

  template <typename T, size_t N>
  T weighted(const std::array<std::pair<T, int>, N>& items) {
    int total = 0;
    for (const auto& it : items) total += it.second;
    int r = static_cast<int>(u32() % static_cast<uint32_t>(std::max(1, total)));
    int acc = 0;
    for (const auto& it : items) {
      acc += it.second;
      if (r < acc) return it.first;
    }
    return items.back().first;
  }
};

// Binary-exact quantizers (1/16 and 1/8) for clean UI values and compact QR cards
// (exact IEEE-754 floats serialize as "0.375" instead of "0.3499999940395355").
float q05(float v) { return std::round(v * 16.0f) * 0.0625f; }
float q10(float v) { return std::round(v * 8.0f) * 0.125f; }
float qInt(float v, int step = 1) { return std::round(v / static_cast<float>(step)) * static_cast<float>(step); }

constexpr const char* kBuiltinTables[4] = {"builtin:basic", "builtin:pwm", "builtin:harmonics", "builtin:formant"};
constexpr const char* kBuiltinWaves[6] = {"builtin:organ", "builtin:bright", "builtin:vocal",
                                          "builtin:fold",  "builtin:pulse25", "builtin:soft_clip"};

// Find or allocate a built-in TableSlot (1-based) without clobbering existing non-matching slots.
int allocBuiltinTable(Patch& p, const char* src) {
  for (int i = 0; i < kNumTableSlots; ++i) {
    if (std::strcmp(p.tables[static_cast<size_t>(i)].source.data(), src) == 0) return i + 1;
  }
  for (int i = 0; i < kNumTableSlots; ++i) {
    if (p.tables[static_cast<size_t>(i)].empty()) {
      p.tables[static_cast<size_t>(i)].set(src);
      return i + 1;
    }
  }
  return 1;
}

// Find or allocate a built-in WaveSlot (1-based), returning 0 if full.
int allocBuiltinWave(Patch& p, const char* src) {
  for (int i = 0; i < config::kNumUserWaves; ++i) {
    if (std::strcmp(p.waves[static_cast<size_t>(i)].source.data(), src) == 0) return i + 1;
  }
  for (int i = 0; i < config::kNumUserWaves; ++i) {
    if (p.waves[static_cast<size_t>(i)].empty()) {
      p.waves[static_cast<size_t>(i)].set(src);
      return i + 1;
    }
  }
  return 0;
}

// Allocate an unused free envelope index (1-based, 1..maxEnvs), or 0 if full.
int allocFreeEnv(const Patch& p, std::array<bool, config::kNumFreeEnvelopes>& used, int maxEnvs = 2) {
  (void)p;
  const int lim = std::min(maxEnvs, config::kNumFreeEnvelopes);
  for (int i = 0; i < lim; ++i) {
    if (!used[static_cast<size_t>(i)]) {
      used[static_cast<size_t>(i)] = true;
      return i + 1;
    }
  }
  return 0;
}

// Allocate an unused LFO index (1-based, 1..4), or 0 if full.
int allocLfo(std::array<bool, config::kNumLfos>& used, int maxLfos = 3) {
  const int lim = std::min(maxLfos, config::kNumLfos);
  for (int i = 0; i < lim; ++i) {
    if (!used[static_cast<size_t>(i)]) {
      used[static_cast<size_t>(i)] = true;
      return i + 1;
    }
  }
  return 0;
}

bool addMatrixRoute(Patch& p, ModSource src, ModDest dest, float amt, ModSource via = ModSource::None) {
  if (src == ModSource::None || dest == ModDest::None) return false;
  for (ModSlot& m : p.matrix) {
    if (m.source == ModSource::None || m.dest == ModDest::None) {
      m = ModSlot{};
      m.source = src;
      m.dest = dest;
      m.amount = std::clamp(q05(amt), -1.0f, 1.0f);
      m.via = via;
      return true;
    }
  }
  return false;
}

EnvelopeDef makeAdsrDef(float a, float d, float s, float r, float slope = 0.35f) {
  const float ai = std::max(2.0f, qInt(a, a < 20.0f ? 1 : 5));
  const float di = std::max(40.0f, qInt(d, 10));
  const float ri = std::max(60.0f, qInt(r, 10));
  const float si = std::clamp(q05(s), 0.0f, 1.0f);
  const float sl = q05(slope);
  EnvelopeDef e = envAdsr(ai, di, si, ri);
  e.points[2].slope = sl;
  e.points[3].slope = sl;
  return e;
}

EnvelopeDef makeDecayDef(float a, float d, float s = 0.0f, float slope = 0.45f) {
  const float ai = std::max(2.0f, qInt(a, a < 20.0f ? 1 : 5));
  const float di = std::max(50.0f, qInt(d, 10));
  const float sl = q05(slope);
  if (s <= 0.05f) {
    EnvelopeDef e = envPercussive(ai, di);
    e.points[2].slope = sl;
    return e;
  }
  const float ri = std::max(80.0f, qInt(d * 0.5f, 10));
  return makeAdsrDef(ai, di, s, ri, sl);
}

void setEnumParam(ChannelPatch& ch, const char* key, const char* name) {
  const ParamLayout& lay = *modeOps(ch.mode).layout;
  const int idx = lay.find(key);
  if (idx < 0) return;
  float v = 0.0f;
  if (lay.enumFromName(idx, name, v)) ch.params[static_cast<size_t>(idx)] = v;
}

void setSlotEnumParam(ProcSlotPatch& slot, const char* key, const char* name) {
  const ParamLayout& lay = *procOps(slot.type).layout;
  const int idx = lay.find(key);
  if (idx < 0) return;
  float v = 0.0f;
  if (lay.enumFromName(idx, name, v)) slot.params[static_cast<size_t>(idx)] = v;
}

void setSlotFloatParam(ProcSlotPatch& slot, const char* key, float v) {
  const ParamLayout& lay = *procOps(slot.type).layout;
  const int idx = lay.find(key);
  if (idx >= 0) slot.params[static_cast<size_t>(idx)] = lay.clampValue(idx, v);
}

ModDest channelModeDest(int ch, int target0) {
  return modDestForModeTarget(ch, target0);
}

ModDest channelSlotDest(int ch, int slot, int target0) {
  return static_cast<ModDest>(16 + ch * 16 + 8 + slot * 4 + target0);
}

struct ModeFillInfo {
  bool pwmTable = false;
  bool lpFilter = false;
};

ModeFillInfo fillChannelMode(Rng& rng, Patch& patch, ChannelPatch& ch, SynthMode mode, RandomArchetype arch,
                             bool multiChannel, std::array<bool, config::kNumFreeEnvelopes>& envUsed) {
  ModeFillInfo info;
  ch.setMode(mode);
  const bool isBass = arch == RandomArchetype::Bass;
  const bool isPad = arch == RandomArchetype::Pad;
  const bool isPluck = arch == RandomArchetype::Pluck;

  switch (mode) {
    case SynthMode::VA: {
      const auto cfg = rng.weighted(std::array<std::pair<const char*, int>, 4>{
          {{"single", 30}, {"double", 45}, {"fm", 15}, {"ring", 10}}});
      if (std::strcmp(cfg, "single") != 0) setEnumParam(ch, "config", cfg);

      // Bass uses rich Saw / Pulse waves so upper harmonics project clearly on small speakers.
      const char* mainWave = isBass
          ? rng.weighted(std::array<std::pair<const char*, int>, 2>{{{"saw", 55}, {"pulse", 45}}})
          : rng.weighted(std::array<std::pair<const char*, int>, 5>{
                {{"saw", 34}, {"pulse", 30}, {"triangle", 20}, {"sine", 10}, {"user", 6}}});
      if (std::strcmp(mainWave, "user") == 0) {
        const int slot = allocBuiltinWave(patch, kBuiltinWaves[rng.randint(0, 5)]);
        if (slot > 0) {
          setEnumParam(ch, "main_wave", "user");
          ch.setParam("main_user", static_cast<float>(slot));
        }
      } else if (std::strcmp(mainWave, "saw") != 0) {
        setEnumParam(ch, "main_wave", mainWave);
      }
      if (std::strcmp(mainWave, "pulse") == 0) {
        ch.setParam("main_pw", q05(rng.uniform(0.20f, 0.80f)));
      } else if (rng.chance(0.30f)) {
        ch.setParam("main_pw", q05(rng.uniform(0.25f, 0.75f)));
      }

      if (std::strcmp(cfg, "single") != 0) {
        const char* modWave = nullptr;
        if (std::strcmp(cfg, "double") == 0) {
          modWave = isBass
              ? rng.weighted(std::array<std::pair<const char*, int>, 4>{
                    {{"saw", 35}, {"pulse", 35}, {"triangle", 18}, {"sine", 12}}})
              : rng.weighted(std::array<std::pair<const char*, int>, 6>{
                    {{"saw", 28}, {"pulse", 26}, {"triangle", 20}, {"sine", 16},
                     {"noise_pink", 7}, {"noise_white", 3}}});
        } else {
          modWave = rng.weighted(std::array<std::pair<const char*, int>, 4>{
              {{"sine", 38}, {"triangle", 28}, {"saw", 20}, {"pulse", 14}}});
        }
        if (std::strcmp(modWave, "saw") != 0) setEnumParam(ch, "mod_wave", modWave);
        const bool isNoise = std::strcmp(modWave, "noise_pink") == 0 || std::strcmp(modWave, "noise_white") == 0;
        if (isNoise) {
          ch.setParam("mod_level", q05(rng.uniform(0.05f, 0.20f)));
        } else {
          if (std::strcmp(modWave, "pulse") == 0) ch.setParam("mod_pw", q05(rng.uniform(0.20f, 0.80f)));
          if (std::strcmp(cfg, "double") == 0) {
            const float ratio = rng.weighted(std::array<std::pair<float, int>, 5>{
                {{0.5f, 22}, {1.0f, 48}, {2.0f, 20}, {1.5f, 6}, {3.0f, 4}}});
            if (ratio != 1.0f) ch.setParam("mod_ratio", ratio);
            const float det = qInt(rng.uniform(-16.0f, 16.0f), 2);
            if (det != 0.0f) ch.setParam("mod_detune", det);
            ch.setParam("mod_level", q05(rng.uniform(0.25f, 0.85f)));
            if (rng.chance(0.12f)) ch.setParam("sync", 1.0f);
          } else if (std::strcmp(cfg, "fm") == 0) {
            const float ratio = rng.weighted(std::array<std::pair<float, int>, 6>{
                {{0.5f, 15}, {1.0f, 35}, {2.0f, 28}, {3.0f, 12}, {4.0f, 6}, {1.5f, 4}}});
            if (ratio != 1.0f) ch.setParam("mod_ratio", ratio);
            ch.setParam("mod_level", q05(rng.uniform(0.10f, 0.45f)));
          } else {  // ring
            const float ratio = rng.weighted(std::array<std::pair<float, int>, 5>{
                {{0.5f, 20}, {1.0f, 25}, {1.5f, 25}, {2.0f, 20}, {3.0f, 10}}});
            if (ratio != 1.0f) ch.setParam("mod_ratio", ratio);
            ch.setParam("mod_level", q05(rng.uniform(0.20f, 0.55f)));
          }
        }
      }

      const int uni = multiChannel
          ? rng.weighted(std::array<std::pair<int, int>, 3>{{{1, 60}, {2, 28}, {3, 12}}})
          : rng.weighted(std::array<std::pair<int, int>, 4>{{{1, 45}, {2, 25}, {3, 22}, {4, 8}}});
      if (uni > 1) {
        ch.setParam("unison", static_cast<float>(uni));
        ch.setParam("unison_detune", qInt(rng.uniform(6.0f, 24.0f), 2));
        ch.setParam("unison_spread", q05(rng.uniform(0.30f, 0.85f)));
      }
      if (rng.chance(0.45f)) ch.setParam("drift", q05(rng.uniform(0.05f, 0.25f)));
      break;
    }

    case SynthMode::FM: {
      // Keep multi-channel FM to 4-op algorithms for compact QR cards and fast CPU.
      const int algo = multiChannel
          ? rng.weighted(std::array<std::pair<int, int>, 12>{
                {{0, 9}, {1, 8}, {2, 11}, {3, 12}, {4, 16}, {5, 11},
                 {6, 8}, {7, 6}, {10, 5}, {11, 5}, {12, 5}, {13, 4}}})
          : rng.weighted(std::array<std::pair<int, int>, 14>{
                {{0, 8}, {1, 7}, {2, 10}, {3, 11}, {4, 15}, {5, 10}, {6, 8},
                 {7, 6}, {10, 5}, {11, 5}, {12, 6}, {13, 4}, {14, 3}, {15, 2}}});
      if (algo != 0) ch.setParam("algorithm", static_cast<float>(algo));
      const FmAlgoInfo ai = fmAlgo(algo);
      const uint8_t active = ai.active();
      const bool inharmonic = !isBass && rng.chance(0.12f);
      if (rng.chance(0.65f)) ch.setParam("feedback", q05(rng.uniform(0.05f, 0.45f)));

      const int modEnvIdx = allocFreeEnv(patch, envUsed);
      if (modEnvIdx > 0) {
        if (isPluck) {
          patch.envelopes[static_cast<size_t>(modEnvIdx - 1)] =
              makeDecayDef(rng.uniform(2.0f, 8.0f), rng.logUniform(160.0f, 750.0f), rng.uniform(0.0f, 0.15f));
        } else if (isPad) {
          patch.envelopes[static_cast<size_t>(modEnvIdx - 1)] =
              makeAdsrDef(rng.uniform(150.0f, 800.0f), rng.uniform(400.0f, 1300.0f),
                          rng.uniform(0.35f, 0.80f), rng.uniform(400.0f, 1000.0f));
        } else {
          patch.envelopes[static_cast<size_t>(modEnvIdx - 1)] =
              makeDecayDef(rng.uniform(2.0f, 18.0f), rng.logUniform(180.0f, 950.0f), rng.uniform(0.15f, 0.45f));
        }
      }

      static constexpr std::array<std::pair<float, int>, 11> kHarmRatios = {{
          {0.5f, 12}, {1.0f, 32}, {2.0f, 22}, {3.0f, 12}, {4.0f, 8},
          {5.0f, 4},  {6.0f, 3},  {7.0f, 2},  {8.0f, 2},  {1.5f, 2}, {2.5f, 1},
      }};
      static constexpr float kInharmRatios[6] = {1.41f, 2.76f, 3.14f, 3.5f, 5.18f, 6.23f};

      // Note: fm.cpp already normalizes carrier sum internally by 1 / carrierCount,
      // so keep primary carrier near 1.0 and secondary carriers 0.65..1.0.
      bool firstCarrier = true;
      for (int op = 1; op <= kFmOps; ++op) {
        if (!((active >> (op - 1)) & 1)) continue;
        const bool isCar = ((ai.carriers >> (op - 1)) & 1) != 0;
        char kLvl[16], kRat[16], kMrp[16], kDet[16], kEnv[16], kVel[16];
        std::snprintf(kLvl, sizeof kLvl, "op%d_level", op);
        std::snprintf(kRat, sizeof kRat, "op%d_ratio", op);
        std::snprintf(kMrp, sizeof kMrp, "op%d_morph", op);
        std::snprintf(kDet, sizeof kDet, "op%d_detune", op);
        std::snprintf(kEnv, sizeof kEnv, "op%d_env", op);
        std::snprintf(kVel, sizeof kVel, "op%d_vel", op);

        if (isCar) {
          const float lvl = firstCarrier ? q05(rng.uniform(0.95f, 1.15f)) : q05(rng.uniform(0.65f, 1.00f));
          const float ratio = firstCarrier
              ? 1.0f
              : rng.weighted(std::array<std::pair<float, int>, 4>{{{0.5f, 18}, {1.0f, 45}, {2.0f, 27}, {3.0f, 10}}});
          ch.setParam(kLvl, lvl);
          if (ratio != 1.0f) ch.setParam(kRat, ratio);
          if (rng.chance(0.40f)) ch.setParam(kMrp, q05(rng.uniform(0.05f, 0.35f)));
          if (!firstCarrier) {
            const float det = qInt(rng.uniform(-8.0f, 8.0f), 2);
            if (det != 0.0f) ch.setParam(kDet, det);
          }
          firstCarrier = false;
        } else {
          // Bass keeps strong modulation so 2nd-6th harmonics remain audible on small speakers.
          const float loMod = isBass ? 0.25f : (isPad ? 0.08f : 0.12f);
          const float hiMod = isBass ? 0.70f : (isPad ? 0.45f : 0.65f);
          ch.setParam(kLvl, q05(rng.uniform(loMod, hiMod)));
          const float ratio = (inharmonic && rng.chance(0.45f))
              ? kInharmRatios[rng.randint(0, 5)]
              : rng.weighted(kHarmRatios);
          if (ratio != 1.0f) ch.setParam(kRat, ratio);
          if (rng.chance(0.35f)) ch.setParam(kMrp, q05(rng.uniform(0.05f, 0.45f)));
          if (rng.chance(0.35f)) {
            const float det = qInt(rng.uniform(-8.0f, 8.0f), 2);
            if (det != 0.0f) ch.setParam(kDet, det);
          }
          if (modEnvIdx > 0 && rng.chance(0.75f)) ch.setParam(kEnv, static_cast<float>(modEnvIdx));
          ch.setParam(kVel, q05(rng.uniform(0.25f, 0.65f)));
        }
      }
      break;
    }

    case SynthMode::Wavetable: {
      const int tidx = rng.randint(0, 3);
      const int slot = allocBuiltinTable(patch, kBuiltinTables[tidx]);
      if (slot != 1) ch.setParam("table", static_cast<float>(slot));
      info.pwmTable = (tidx == 1);
      // Avoid razor-thin PWM spikes (high crest factor -> limiter GR) and sine-only bass.
      const float posLo = isBass ? 0.35f : (info.pwmTable ? 0.15f : 0.10f);
      const float posHi = info.pwmTable ? 0.50f : 0.85f;
      ch.setParam("position", q05(rng.uniform(posLo, posHi)));
      break;
    }

    case SynthMode::Additive: {
      static constexpr const char* kShapes[4] = {"saw", "square", "triangle", "sine"};
      const int ia = isBass ? rng.randint(0, 1) : rng.randint(0, 3);
      int ib = isBass ? rng.randint(0, 2) : rng.randint(0, 3);
      if (ib == ia) ib = (ia + 1) % (isBass ? 3 : 4);
      const int partials = multiChannel
          ? rng.weighted(std::array<std::pair<int, int>, 2>{{{16, 55}, {24, 45}}})
          : rng.weighted(std::array<std::pair<int, int>, 3>{{{16, 40}, {24, 40}, {32, 20}}});
      if (partials != 32) ch.setParam("partials", static_cast<float>(partials));
      if (ia != 0) setEnumParam(ch, "shape_a", kShapes[ia]);
      if (ib != 1) setEnumParam(ch, "shape_b", kShapes[ib]);
      const float oeRange = isBass ? 0.35f : 0.60f;
      const float oea = q10(rng.uniform(-oeRange, oeRange));
      const float oeb = q10(rng.uniform(-oeRange, oeRange));
      if (oea != 0.0f) ch.setParam("odd_even_a", oea);
      if (oeb != 0.0f) ch.setParam("odd_even_b", oeb);
      // Bass keeps tilt >= -0.35 so upper harmonics remain audible on small speakers.
      const float tiltLo = isBass ? -0.35f : -0.70f;
      const float tiltHi = isBass ? 0.15f : 0.10f;
      ch.setParam("tilt_a", q10(rng.uniform(tiltLo, tiltHi)));
      ch.setParam("tilt_b", q10(rng.uniform(tiltLo, tiltHi)));
      if (!isBass && rng.chance(0.25f)) {
        const float st = q05(rng.uniform(-0.05f, 0.10f));
        if (st != 0.0f) {
          ch.setParam("stretch_a", st);
          ch.setParam("stretch_b", st);
        }
      }
      ch.setParam("morph", q05(rng.uniform(0.0f, 1.0f)));
      ch.setParam("random_phase", 1.0f);
      break;
    }

    case SynthMode::Vector: {
      static constexpr const char* kDefW[4] = {"saw", "pulse", "triangle", "sine"};
      static constexpr const char* kCornerPrefix[4] = {"a", "b", "c", "d"};
      for (int c = 0; c < 4; ++c) {
        const char* w = (isBass && c < 2)
            ? rng.weighted(std::array<std::pair<const char*, int>, 2>{{{"saw", 55}, {"pulse", 45}}})
            : rng.weighted(std::array<std::pair<const char*, int>, 5>{
                  {{"saw", 28}, {"pulse", 24}, {"triangle", 22}, {"sine", 18}, {"user", 8}}});
        char kW[16], kU[16], kS[16], kT[16], kF[16];
        std::snprintf(kW, sizeof kW, "%s_wave", kCornerPrefix[c]);
        std::snprintf(kU, sizeof kU, "%s_user", kCornerPrefix[c]);
        std::snprintf(kS, sizeof kS, "%s_shape", kCornerPrefix[c]);
        std::snprintf(kT, sizeof kT, "%s_tune", kCornerPrefix[c]);
        std::snprintf(kF, sizeof kF, "%s_fine", kCornerPrefix[c]);
        if (std::strcmp(w, "user") == 0) {
          const int slot = allocBuiltinWave(patch, kBuiltinWaves[rng.randint(0, 5)]);
          if (slot > 0) {
            setEnumParam(ch, kW, "user");
            ch.setParam(kU, static_cast<float>(slot));
          } else if (std::strcmp("saw", kDefW[c]) != 0) {
            setEnumParam(ch, kW, "saw");
          }
        } else if (std::strcmp(w, kDefW[c]) != 0) {
          setEnumParam(ch, kW, w);
        }
        if (std::strcmp(w, "pulse") == 0) ch.setParam(kS, q05(rng.uniform(0.20f, 0.80f)));
        if (c > 0 && rng.chance(0.22f)) {
          const int tune = rng.weighted(std::array<std::pair<int, int>, 3>{{{-12, 35}, {12, 40}, {7, 25}}});
          ch.setParam(kT, static_cast<float>(tune));
        }
        if (c > 0 && rng.chance(0.45f)) {
          const float fine = qInt(rng.uniform(-10.0f, 10.0f), 2);
          if (fine != 0.0f) ch.setParam(kF, fine);
        }
      }
      ch.setParam("x", q10(rng.uniform(-0.5f, 0.5f)));
      ch.setParam("y", q10(rng.uniform(-0.5f, 0.5f)));
      if (rng.chance(0.65f)) ch.setParam("spread", qInt(rng.uniform(6.0f, 22.0f), 2));
      if (rng.chance(0.60f)) {
        ch.setParam("path", 1.0f);
        ch.setParam("path_rate", q05(rng.logUniform(0.5f, 2.0f)));
        for (int pi = 1; pi <= 4; ++pi) {
          const float ang = 6.2831853f * static_cast<float>(pi - 1) / 4.0f + rng.uniform(-0.4f, 0.4f);
          const float rad = rng.uniform(0.45f, 0.90f);
          char kx[16], ky[16], kt[16];
          std::snprintf(kx, sizeof kx, "p%d_x", pi);
          std::snprintf(ky, sizeof ky, "p%d_y", pi);
          std::snprintf(kt, sizeof kt, "p%d_time_ms", pi);
          ch.setParam(kx, std::clamp(q10(std::cos(ang) * rad), -1.0f, 1.0f));
          ch.setParam(ky, std::clamp(q10(std::sin(ang) * rad), -1.0f, 1.0f));
          ch.setParam(kt, qInt(rng.logUniform(400.0f, 2000.0f), 50));
        }
      }
      break;
    }

    case SynthMode::West: {
      ch.setParam("shape", q05(rng.uniform(isBass ? 0.20f : 0.0f, 0.85f)));
      const char* mw = rng.weighted(std::array<std::pair<const char*, int>, 4>{
          {{"sine", 50}, {"triangle", 30}, {"saw", 12}, {"square", 8}}});
      if (std::strcmp(mw, "sine") != 0) setEnumParam(ch, "mod_wave", mw);
      const float mr = rng.weighted(std::array<std::pair<float, int>, 6>{
          {{0.5f, 20}, {1.0f, 30}, {2.0f, 28}, {3.0f, 12}, {4.0f, 6}, {1.5f, 4}}});
      if (mr != 2.0f) ch.setParam("mod_ratio", mr);
      if (rng.chance(0.55f)) ch.setParam("fm", q05(rng.uniform(0.05f, 0.35f)));
      if (rng.chance(0.25f)) ch.setParam("am", q05(rng.uniform(0.10f, 0.35f)));
      ch.setParam("fold", q05(rng.uniform(isBass ? 0.28f : 0.15f, 0.65f)));
      if (rng.chance(0.45f)) ch.setParam("symmetry", q10(rng.uniform(-0.4f, 0.4f)));
      const int st = rng.randint(2, 5);
      if (st != 4) ch.setParam("stages", static_cast<float>(st));
      const char* lm = rng.weighted(std::array<std::pair<const char*, int>, 3>{
          {{"both", 55}, {"lpf", 30}, {"vca", 15}}});
      if (std::strcmp(lm, "both") != 0) setEnumParam(ch, "lpg_mode", lm);
      if (isPluck) {
        ch.setParam("strike", q05(rng.uniform(0.65f, 0.95f)));
        ch.setParam("open", q05(rng.uniform(0.18f, 0.42f)));
        ch.setParam("decay_ms", qInt(rng.logUniform(240.0f, 950.0f), 20));
      } else {
        ch.setParam("strike", q05(rng.uniform(0.25f, 0.65f)));
        ch.setParam("open", q05(rng.uniform(isBass ? 0.55f : 0.48f, 0.88f)));
        ch.setParam("decay_ms", qInt(rng.logUniform(350.0f, 1800.0f), 50));
      }
      break;
    }

    case SynthMode::Modal: {
      const char* mat = rng.weighted(std::array<std::pair<const char*, int>, 8>{
          {{"string", 20}, {"piano", 18}, {"bar", 16}, {"bell", 14},
           {"glass", 12},  {"tube", 10},  {"plate", 6}, {"drum", 4}}});
      if (std::strcmp(mat, "bell") != 0) setEnumParam(ch, "material", mat);
      if (rng.chance(0.25f))
        ch.setParam("structure", q05(rng.uniform(0.35f, 0.65f)));
      else if (rng.chance(0.50f))
        ch.setParam("structure", q05(rng.uniform(0.45f, 0.55f)));

      const char* exc = isPad
          ? rng.weighted(std::array<std::pair<const char*, int>, 3>{{{"bow", 70}, {"noise", 20}, {"mallet", 10}}})
          : (isPluck
                 ? rng.weighted(std::array<std::pair<const char*, int>, 2>{{{"mallet", 85}, {"noise", 15}}})
                 : rng.weighted(std::array<std::pair<const char*, int>, 3>{{{"mallet", 55}, {"bow", 30}, {"noise", 15}}}));
      if (std::strcmp(exc, "mallet") != 0) setEnumParam(ch, "exciter", exc);
      ch.setParam("hardness", q05(rng.uniform(0.30f, 0.80f)));
      if (std::strcmp(exc, "bow") == 0) ch.setParam("bow_pressure", q05(rng.uniform(0.35f, 0.70f)));
      ch.setParam("decay_ms", qInt(rng.logUniform(900.0f, 4500.0f), 100));
      ch.setParam("damp", q05(rng.uniform(0.15f, 0.55f)));
      ch.setParam("bright", q05(rng.uniform(0.35f, 0.80f)));
      ch.setParam("position", q05(rng.uniform(0.15f, 0.55f)));
      if (rng.chance(0.35f)) setEnumParam(ch, "modes", "8");
      ch.setParam("space", q05(rng.uniform(0.15f, 0.65f)));
      ch.setParam("exc_level", q05(rng.uniform(0.75f, 0.95f)));
      break;
    }

    case SynthMode::Voice: {
      ch.setParam("vowel", q10(rng.uniform(0.0f, 4.0f)));
      const float sh = qInt(rng.uniform(-5.0f, 5.0f), 1);
      if (sh != 0.0f) ch.setParam("shift", sh);
      ch.setParam("breath", q05(rng.uniform(0.05f, 0.20f)));
      ch.setParam("tense", q05(rng.uniform(0.30f, 0.75f)));
      ch.setParam("jitter", q05(rng.uniform(0.05f, 0.15f)));
      if (rng.chance(0.75f)) {
        ch.setParam("vib_rate", q10(rng.uniform(4.5f, 6.2f)));
        ch.setParam("vib_depth", qInt(rng.uniform(8.0f, 24.0f), 2));
        ch.setParam("vib_delay", qInt(rng.uniform(250.0f, 600.0f), 50));
      }
      break;
    }

    default: break;
  }
  return info;
}

struct SlotFillInfo {
  bool isLp = false;
  float makeupDb = 0.0f;
};

SlotFillInfo fillProcSlot(Rng& rng, ProcSlotPatch& slot, SynthMode mode, RandomArchetype arch, int slotIdx,
                          bool allowHp, ProcType avoidType) {
  SlotFillInfo info;
  slot.setType(ProcType::Off);
  const bool isBass = arch == RandomArchetype::Bass;
  const bool isPad = arch == RandomArchetype::Pad;

  ProcType pt = ProcType::Off;
  if (slotIdx == 1) {
    if (!rng.chance(0.10f)) return info;
    pt = rng.weighted(std::array<std::pair<ProcType, int>, 4>{
        {{ProcType::Formant, 35}, {ProcType::Shaper, 30}, {ProcType::Comb, 20}, {ProcType::Filter, 15}}});
  } else if (mode == SynthMode::VA || mode == SynthMode::Wavetable || mode == SynthMode::Additive ||
             mode == SynthMode::Vector) {
    pt = rng.weighted(std::array<std::pair<ProcType, int>, 6>{
        {{ProcType::Filter, 68}, {ProcType::Off, 16}, {ProcType::Formant, 7},
         {ProcType::Comb, 5},    {ProcType::Shaper, 3}, {ProcType::Ring, 1}}});
  } else {
    pt = rng.weighted(std::array<std::pair<ProcType, int>, 6>{
        {{ProcType::Off, 55},  {ProcType::Filter, 30}, {ProcType::Formant, 6},
         {ProcType::Comb, 5},  {ProcType::Shaper, 3},  {ProcType::Ring, 1}}});
  }
  if (pt == ProcType::Off || pt == avoidType) return info;
  slot.setType(pt);

  switch (pt) {
    case ProcType::Filter: {
      const char* ft = nullptr;
      if (isBass || !allowHp) {
        ft = rng.weighted(std::array<std::pair<const char*, int>, 3>{
            {{"lp24", 48}, {"lp12", 26}, {"ladder24", 26}}});
      } else {
        ft = rng.weighted(std::array<std::pair<const char*, int>, 5>{
            {{"lp24", 44}, {"lp12", 26}, {"ladder24", 20}, {"bp12", 6}, {"hp12", 4}}});
      }
      if (std::strcmp(ft, "lp24") != 0) setSlotEnumParam(slot, "filter_type", ft);
      if (std::strcmp(ft, "hp12") == 0) {
        setSlotFloatParam(slot, "cutoff", qInt(rng.logUniform(80.0f, 240.0f), 10));
        setSlotFloatParam(slot, "reso", q05(rng.uniform(0.0625f, 0.25f)));
        info.makeupDb = 1.5f;
      } else if (std::strcmp(ft, "bp12") == 0) {
        setSlotFloatParam(slot, "cutoff", qInt(rng.logUniform(700.0f, 2200.0f), 20));
        setSlotFloatParam(slot, "reso", q05(rng.uniform(0.0625f, 0.25f)));
        info.makeupDb = 4.5f;
      } else {
        const float cutLo = isBass ? 750.0f : (isPad ? 1100.0f : 1100.0f);
        const float cutHi = isBass ? 2800.0f : (isPad ? 5000.0f : 7200.0f);
        setSlotFloatParam(slot, "cutoff", qInt(rng.logUniform(cutLo, cutHi), 50));
        const float reso = rng.chance(0.80f) ? q05(rng.uniform(0.0625f, 0.4375f)) : q05(rng.uniform(0.4375f, 0.625f));
        setSlotFloatParam(slot, "reso", reso);
        info.isLp = true;
        info.makeupDb = 1.5f;
      }
      setSlotFloatParam(slot, "keytrack", q05(rng.uniform(0.25f, 0.75f)));
      if (rng.chance(0.30f)) setSlotFloatParam(slot, "drive", q05(rng.uniform(0.0625f, 0.25f)));
      return info;
    }
    case ProcType::Comb: {
      float fb = q05(rng.uniform(0.25f, 0.5625f));
      if (rng.chance(0.35f)) fb = -fb;
      setSlotFloatParam(slot, "freq", qInt(rng.logUniform(140.0f, 680.0f), 10));
      setSlotFloatParam(slot, "feedback", fb);
      setSlotFloatParam(slot, "damping", q05(rng.uniform(0.25f, 0.75f)));
      setSlotFloatParam(slot, "mix", q05(rng.uniform(0.1875f, 0.4375f)));
      info.makeupDb = 0.5f;
      return info;
    }
    case ProcType::Formant:
      setSlotFloatParam(slot, "vowel", q05(rng.uniform(0.0f, 1.0f)));
      setSlotFloatParam(slot, "shift", qInt(rng.uniform(-5.0f, 5.0f), 1));
      setSlotFloatParam(slot, "reso", q05(rng.uniform(0.1875f, 0.4375f)));
      setSlotFloatParam(slot, "mix", q05(rng.uniform(0.25f, 0.5625f)));
      info.makeupDb = 2.5f;
      return info;
    case ProcType::Shaper:
      setSlotFloatParam(slot, "drive", q05(rng.uniform(0.125f, 0.375f)));
      setSlotFloatParam(slot, "mix", q05(rng.uniform(0.1875f, 0.50f)));
      return info;
    case ProcType::Ring: {
      const char* rw = rng.weighted(std::array<std::pair<const char*, int>, 3>{
          {{"sine", 65}, {"triangle", 25}, {"saw", 10}}});
      if (std::strcmp(rw, "sine") != 0) setSlotEnumParam(slot, "wave", rw);
      const float rr = rng.weighted(std::array<std::pair<float, int>, 5>{
          {{0.5f, 25}, {1.0f, 20}, {1.5f, 25}, {2.0f, 20}, {3.0f, 10}}});
      setSlotFloatParam(slot, "ratio", rr);
      setSlotFloatParam(slot, "mix", q05(rng.uniform(0.125f, 0.375f)));
      return info;
    }
    default: return info;
  }
}

void addChannelModRoutes(Rng& rng, Patch& patch, int chIdx, SynthMode mode, RandomArchetype arch,
                         bool slot0IsLp, bool isPrimary, int& modAdded,
                         std::array<bool, config::kNumFreeEnvelopes>& envUsed,
                         std::array<bool, config::kNumLfos>& lfoUsed) {
  const bool isPad = arch == RandomArchetype::Pad;
  if (slot0IsLp) {
    if (rng.chance(0.65f)) {
      const int e = allocFreeEnv(patch, envUsed);
      if (e > 0) {
        const float fa = isPad ? rng.logUniform(150.0f, 750.0f) : rng.uniform(2.0f, 16.0f);
        patch.envelopes[static_cast<size_t>(e - 1)] =
            makeDecayDef(fa, rng.logUniform(160.0f, 820.0f), rng.uniform(0.05f, 0.35f));
        if (addMatrixRoute(patch, static_cast<ModSource>(static_cast<int>(ModSource::Env1) + e - 1),
                           channelSlotDest(chIdx, 0, 0), rng.uniform(0.15f, 0.42f))) {
          ++modAdded;
        }
      }
    }
    if (isPrimary && rng.chance(0.45f)) {
      if (addMatrixRoute(patch, ModSource::Velocity, channelSlotDest(chIdx, 0, 0), rng.uniform(0.12f, 0.28f))) {
        ++modAdded;
      }
    }
  }

  if (mode == SynthMode::Wavetable) {
    if (rng.chance(0.50f)) {
      const int e = allocFreeEnv(patch, envUsed);
      if (e > 0) {
        patch.envelopes[static_cast<size_t>(e - 1)] =
            makeDecayDef(rng.uniform(5.0f, 90.0f), rng.logUniform(300.0f, 1300.0f), rng.uniform(0.15f, 0.50f));
        if (addMatrixRoute(patch, static_cast<ModSource>(static_cast<int>(ModSource::Env1) + e - 1),
                           channelModeDest(chIdx, 0), rng.uniform(-0.30f, 0.38f))) {
          ++modAdded;
        }
      }
    } else {
      const int l = allocLfo(lfoUsed, 3);
      if (l > 0) {
        LfoPatch& lp = patch.lfos[static_cast<size_t>(l - 1)];
        lp.wave = rng.weighted(std::array<std::pair<LfoWave, int>, 3>{
            {{LfoWave::Sine, 50}, {LfoWave::Triangle, 35}, {LfoWave::SmoothRandom, 15}}});
        lp.rateHz = q10(rng.logUniform(0.2f, 2.2f));
        lp.poly = true;
        if (addMatrixRoute(patch, static_cast<ModSource>(static_cast<int>(ModSource::Lfo1) + l - 1),
                           channelModeDest(chIdx, 0), rng.uniform(0.12f, 0.30f))) {
          ++modAdded;
        }
      }
    }
  } else if (mode == SynthMode::Additive && rng.chance(0.65f)) {
    const int l = allocLfo(lfoUsed, 3);
    if (l > 0) {
      LfoPatch& lp = patch.lfos[static_cast<size_t>(l - 1)];
      lp.wave = rng.weighted(std::array<std::pair<LfoWave, int>, 3>{
          {{LfoWave::Sine, 55}, {LfoWave::Triangle, 30}, {LfoWave::SmoothRandom, 15}}});
      lp.rateHz = q10(rng.logUniform(0.2f, 2.0f));
      lp.poly = true;
      if (addMatrixRoute(patch, static_cast<ModSource>(static_cast<int>(ModSource::Lfo1) + l - 1),
                         channelModeDest(chIdx, 0), rng.uniform(0.18f, 0.40f))) {
        ++modAdded;
      }
    }
  } else if (mode == SynthMode::West && isPrimary && rng.chance(0.55f)) {
    if (addMatrixRoute(patch, ModSource::Velocity, channelModeDest(chIdx, 0), rng.uniform(0.15f, 0.35f))) {
      ++modAdded;
    }
  } else if (mode == SynthMode::Voice && rng.chance(0.55f)) {
    const int l = allocLfo(lfoUsed, 3);
    if (l > 0) {
      LfoPatch& lp = patch.lfos[static_cast<size_t>(l - 1)];
      lp.wave = LfoWave::Sine;
      lp.rateHz = q10(rng.logUniform(0.2f, 1.2f));
      lp.poly = true;
      if (addMatrixRoute(patch, static_cast<ModSource>(static_cast<int>(ModSource::Lfo1) + l - 1),
                         channelModeDest(chIdx, 0), rng.uniform(0.15f, 0.30f))) {
        ++modAdded;
      }
    }
  }
}

SynthMode pickPrimaryMode(Rng& rng) {
  return rng.weighted(std::array<std::pair<SynthMode, int>, 8>{{
      {SynthMode::VA, 24},
      {SynthMode::FM, 20},
      {SynthMode::Wavetable, 16},
      {SynthMode::Additive, 12},
      {SynthMode::Vector, 10},
      {SynthMode::West, 9},
      {SynthMode::Modal, 6},
      {SynthMode::Voice, 3},
  }});
}

SynthMode pickSubMode(Rng& rng) {
  return rng.weighted(std::array<std::pair<SynthMode, int>, 4>{{
      {SynthMode::VA, 40},
      {SynthMode::Wavetable, 26},
      {SynthMode::FM, 20},
      {SynthMode::West, 14},
  }});
}

}  // namespace

const char* randomArchetypeName(RandomArchetype a) {
  switch (a) {
    case RandomArchetype::Pluck: return "Pluck";
    case RandomArchetype::Lead: return "Lead";
    case RandomArchetype::Pad: return "Pad";
    case RandomArchetype::Bass: return "Bass";
  }
  return "Synth";
}

bool isRandomizableMode(SynthMode m) {
  switch (m) {
    case SynthMode::VA:
    case SynthMode::FM:
    case SynthMode::Wavetable:
    case SynthMode::Additive:
    case SynthMode::Voice:
    case SynthMode::Vector:
    case SynthMode::West:
    case SynthMode::Modal:
      return true;
    default:
      return false;
  }
}

RandomPatchResult makeRandomPatch(uint32_t seed, int serial) {
  Rng rng(seed);
  RandomPatchResult out;
  Patch& p = out.patch;
  p = Patch{};
  p.seed = seed ? seed : 1u;

  const RandomArchetype arch = rng.weighted(std::array<std::pair<RandomArchetype, int>, 4>{{
      {RandomArchetype::Pluck, 28},
      {RandomArchetype::Lead, 30},
      {RandomArchetype::Pad, 27},
      {RandomArchetype::Bass, 15},
  }});
  out.archetype = arch;

  // 58% 1-ch, 38% 2-ch, 4% 3-ch: high voice budget & near-100% single-QR fit.
  int nCh = rng.weighted(std::array<std::pair<int, int>, 3>{{{1, 58}, {2, 38}, {3, 4}}});
  std::array<SynthMode, 3> modes = {pickPrimaryMode(rng), SynthMode::VA, SynthMode::VA};
  if (modes[0] == SynthMode::Voice || modes[0] == SynthMode::Vector || modes[0] == SynthMode::Modal ||
      modes[0] == SynthMode::FM) {
    nCh = std::min(nCh, 2);
  }
  for (int i = 1; i < nCh; ++i) {
    SynthMode sm = pickSubMode(rng);
    // Keep 3-channel patches compact enough to always fit on a single QR card.
    if (nCh >= 3 && sm == SynthMode::FM) sm = SynthMode::VA;
    modes[static_cast<size_t>(i)] = sm;
  }
  out.activeChannels = nCh;

  float baseA = 5.0f, baseD = 300.0f, baseS = 0.7f, baseR = 250.0f;
  switch (arch) {
    case RandomArchetype::Pluck:
      baseA = rng.uniform(2.0f, 8.0f);
      baseD = rng.logUniform(400.0f, 1150.0f);
      baseS = rng.uniform(0.1875f, 0.4375f);
      baseR = rng.logUniform(240.0f, 720.0f);
      break;
    case RandomArchetype::Lead:
      baseA = rng.uniform(3.0f, 28.0f);
      baseD = rng.logUniform(180.0f, 750.0f);
      baseS = rng.uniform(0.60f, 0.90f);
      baseR = rng.logUniform(120.0f, 480.0f);
      break;
    case RandomArchetype::Pad:
      baseA = rng.logUniform(120.0f, 780.0f);
      baseD = rng.logUniform(400.0f, 1400.0f);
      baseS = rng.uniform(0.68f, 0.92f);
      baseR = rng.logUniform(450.0f, 1500.0f);
      break;
    case RandomArchetype::Bass:
      baseA = rng.uniform(2.0f, 8.0f);
      baseD = rng.logUniform(200.0f, 600.0f);
      baseS = rng.uniform(0.45f, 0.85f);
      baseR = rng.logUniform(80.0f, 240.0f);
      break;
  }

  std::array<bool, config::kNumFreeEnvelopes> envUsed{};
  std::array<bool, config::kNumLfos> lfoUsed{};
  const float levelScale = 1.0f / std::sqrt(static_cast<float>(nCh));
  bool primaryLp = false;
  bool primaryPwm = false;
  float primarySlotMakeup = 0.0f;
  int modAdded = 0;

  for (int ci = 0; ci < nCh; ++ci) {
    ChannelPatch& ch = p.channels[static_cast<size_t>(ci)];
    ch.enabled = true;
    const SynthMode m = modes[static_cast<size_t>(ci)];
    const ModeFillInfo mi = fillChannelMode(rng, p, ch, m, arch, nCh > 1, envUsed);
    if (ci == 0) primaryPwm = mi.pwmTable;

    // Transpose before slots so we never put HP filter on a -12 octave channel.
    if (ci == 0) {
      ch.level = std::min(0.9375f, q05(levelScale * rng.uniform(0.80f, 0.92f)));
      ch.pan = nCh == 1 ? 0.0f : q05(rng.uniform(-0.1875f, 0.1875f));
      ch.transpose = (arch == RandomArchetype::Bass && rng.chance(0.45f)) ? -12 : 0;
      ch.fine = 0.0f;
    } else {
      ch.level = std::min(0.8125f, q05(levelScale * rng.uniform(0.50f, 0.72f)));
      ch.pan = q05(rng.uniform(-0.375f, 0.375f));
      if (arch == RandomArchetype::Bass) {
        ch.transpose = rng.weighted(std::array<std::pair<int, int>, 3>{{{-12, 35}, {0, 50}, {12, 15}}});
      } else {
        ch.transpose = rng.weighted(std::array<std::pair<int, int>, 4>{{{0, 62}, {12, 22}, {-12, 12}, {7, 4}}});
      }
      ch.fine = qInt(rng.uniform(-10.0f, 10.0f), 2);
    }

    const bool allowHp = (ch.transpose >= 0);
    const SlotFillInfo s0 = fillProcSlot(rng, ch.slots[0], m, arch, 0, allowHp, ProcType::Off);
    if (nCh == 1) {
      fillProcSlot(rng, ch.slots[1], m, arch, 1, allowHp, ch.slots[0].type);
    }
    if (ci == 0) {
      primaryLp = s0.isLp;
      primarySlotMakeup = s0.makeupDb;
    }

    float a = baseA * (ci == 0 ? 1.0f : rng.uniform(0.8f, 1.35f));
    float d = baseD * (ci == 0 ? 1.0f : rng.uniform(0.8f, 1.3f));
    float s = ci == 0 ? baseS : std::clamp(baseS * rng.uniform(0.8f, 1.1f), 0.1875f, 0.9375f);
    float r = baseR * (ci == 0 ? 1.0f : rng.uniform(0.8f, 1.3f));
    if (m == SynthMode::Modal) {
      s = std::max(s, 0.50f);
      d = std::max(d, 600.0f);
      r = std::max(r, 450.0f);
    }
    if (m == SynthMode::West && arch == RandomArchetype::Pluck) {
      s = std::max(s, 0.4375f);
      r = std::max(r, 280.0f);
    }
    ch.amp.velSens = q05(rng.uniform(0.3125f, 0.5625f));
    ch.amp.env = makeAdsrDef(a, d, s, r, 0.5f);

    if (ci < 2 || modAdded < 4) {
      addChannelModRoutes(rng, p, ci, m, arch, s0.isLp, ci == 0, modAdded, envUsed, lfoUsed);
    }
  }

  // Global expressive movement LFO (70% chance).
  if (rng.chance(0.70f)) {
    const int l = allocLfo(lfoUsed, 3);
    if (l > 0) {
      LfoPatch& lp = p.lfos[static_cast<size_t>(l - 1)];
      lp.wave = rng.weighted(std::array<std::pair<LfoWave, int>, 4>{
          {{LfoWave::Sine, 55}, {LfoWave::Triangle, 25}, {LfoWave::SmoothRandom, 15}, {LfoWave::SampleHold, 5}}});
      lp.rateHz = q10(rng.logUniform(0.2f, 5.0f));
      lp.poly = rng.chance(0.5f);
      const ModSource lsrc = static_cast<ModSource>(static_cast<int>(ModSource::Lfo1) + l - 1);
      if (primaryLp && rng.chance(0.55f)) {
        addMatrixRoute(p, lsrc, channelSlotDest(0, 0, 0), rng.uniform(0.05f, 0.16f));
      } else if (rng.chance(0.55f)) {
        addMatrixRoute(p, lsrc, ModDest::Pan, rng.uniform(0.10f, 0.28f));
      } else {
        lp.rateHz = q10(rng.uniform(4.4f, 6.0f));
        addMatrixRoute(p, lsrc, ModDest::ChAFine, rng.uniform(0.20f, 0.35f), ModSource::ModWheel);
      }
    }
  }

  const bool isMono = (arch == RandomArchetype::Bass && rng.chance(0.40f));
  p.voice.voices = isMono ? 1 : 8;
  p.voice.monoMode = MonoMode::Legato;

  // Master FX (up to 2 units for 3-ch patches to preserve QR space, up to 3 otherwise).
  const int maxFx = (nCh >= 3) ? 2 : 3;
  int fxCount = 0;
  if (rng.chance(0.65f) && fxCount < maxFx) {
    p.fx.setParam(FxType::Reverb, "size", q05(rng.uniform(0.35f, 0.75f)));
    p.fx.setParam(FxType::Reverb, "damping", q05(rng.uniform(0.30f, 0.70f)));
    p.fx.setParam(FxType::Reverb, "mix", q05(rng.uniform(0.15f, arch == RandomArchetype::Pad ? 0.35f : 0.28f)));
    ++fxCount;
  }
  // Avoid chorus on mono bass to prevent mono fold comb-cancellation.
  const float chorusProb = (arch == RandomArchetype::Bass && isMono) ? 0.0f : 0.45f;
  if (rng.chance(chorusProb) && fxCount < maxFx) {
    p.fx.setParam(FxType::Chorus, "rate", q10(rng.logUniform(0.3f, 1.5f)));
    p.fx.setParam(FxType::Chorus, "depth", q05(rng.uniform(0.25f, 0.55f)));
    p.fx.setParam(FxType::Chorus, "mix", q05(rng.uniform(0.15f, 0.35f)));
    ++fxCount;
  }
  if (rng.chance(0.30f) && fxCount < maxFx) {
    p.fx.setParam(FxType::Delay, "sync", 1.0f);
    p.fx.setParam(FxType::Delay, "beats",
                  rng.weighted(std::array<std::pair<float, int>, 3>{{{0.375f, 45}, {0.5f, 30}, {0.75f, 25}}}));
    p.fx.setParam(FxType::Delay, "feedback", q05(rng.uniform(0.20f, 0.42f)));
    p.fx.setParam(FxType::Delay, "pingpong", rng.chance(0.55f) ? 1.0f : 0.0f);
    p.fx.setParam(FxType::Delay, "mix", q05(rng.uniform(0.12f, 0.24f)));
    ++fxCount;
  }
  if (rng.chance(arch == RandomArchetype::Bass ? 0.28f : 0.16f) && fxCount < maxFx) {
    p.fx.setParam(FxType::Tape, "wow", q05(rng.uniform(0.08f, 0.22f)));
    p.fx.setParam(FxType::Tape, "flutter", q05(rng.uniform(0.05f, 0.18f)));
    p.fx.setParam(FxType::Tape, "saturation", q05(rng.uniform(0.15f, 0.35f)));
    p.fx.setParam(FxType::Tape, "hiss", 0.0f);
    p.fx.setParam(FxType::Tape, "age", q05(rng.uniform(0.10f, 0.28f)));
    p.fx.setParam(FxType::Tape, "mix", q05(rng.uniform(0.25f, 0.50f)));
    ++fxCount;
  }
  if (rng.chance(arch == RandomArchetype::Bass ? 0.22f : 0.10f) && fxCount < maxFx) {
    p.fx.setParam(FxType::Drive, "drive", q05(rng.uniform(0.15f, 0.35f)));
    p.fx.setParam(FxType::Drive, "mix", q05(rng.uniform(0.15f, 0.35f)));
    ++fxCount;
  }
  if (rng.chance(0.05f) && fxCount < maxFx) {
    p.fx.setParam(FxType::MultiComb, "count", static_cast<float>(rng.randint(2, 4)));
    p.fx.setParam(FxType::MultiComb, "freq", qInt(rng.logUniform(140.0f, 560.0f), 20));
    p.fx.setParam(FxType::MultiComb, "feedback", q05(rng.uniform(0.30f, 0.55f)));
    p.fx.setParam(FxType::MultiComb, "mix", q05(rng.uniform(0.10f, 0.22f)));
    ++fxCount;
  }
  if (rng.chance(0.04f) && fxCount < maxFx) {
    p.fx.setParam(FxType::Crush, "bits", qInt(rng.uniform(7.0f, 11.0f), 1));
    p.fx.setParam(FxType::Crush, "downsample", qInt(rng.uniform(2.0f, 5.0f), 1));
    p.fx.setParam(FxType::Crush, "mix", q05(rng.uniform(0.15f, 0.30f)));
    ++fxCount;
  }

  // Calibrated gain_db targeting ~ -17.5 LUFS stereo (-24..-12 LUFS >= 95%, GR > 4 dB near 0).
  float modeGain = 0.0f;
  switch (modes[0]) {
    case SynthMode::VA: {
      modeGain = -0.8f;
      const int cfg = static_cast<int>(std::lround(p.channels[0].param("config")));
      const int uni = static_cast<int>(std::lround(p.channels[0].param("unison")));
      if (uni > 1) modeGain += 2.0f;
      if (cfg == 1) modeGain += 1.0f;
      if (cfg == 3) modeGain += 1.0f;
      break;
    }
    case SynthMode::FM: modeGain = -0.5f; break;
    case SynthMode::Wavetable: modeGain = primaryPwm ? -0.5f : 0.5f; break;
    case SynthMode::Additive: modeGain = -1.5f; break;
    case SynthMode::Vector: modeGain = -1.5f; break;
    case SynthMode::West: modeGain = 0.0f; break;
    case SynthMode::Modal: modeGain = 7.0f; break;
    case SynthMode::Voice: modeGain = -1.5f; break;
    default: break;
  }
  float archGain = 0.0f;
  switch (arch) {
    case RandomArchetype::Pluck: archGain = 2.5f; break;
    case RandomArchetype::Lead: archGain = -2.0f; break;
    case RandomArchetype::Pad: archGain = -2.8f; break;
    case RandomArchetype::Bass: archGain = isMono ? 2.0f : -0.5f; break;
  }
  const float chGain = nCh == 1 ? 0.0f : (nCh == 2 ? 0.5f : 1.5f);
  const float driveTrim = (p.fx.param(FxType::Drive, "mix") > 0.01f) ? -1.0f : 0.0f;
  const float maxGain = (modes[0] == SynthMode::Modal) ? 6.5f : 5.0f;
  p.gainDb = std::clamp(std::round((modeGain + archGain + primarySlotMakeup + chGain + driveTrim) * 2.0f) * 0.5f,
                        -4.5f, maxGain);

  const int num = (serial > 0 ? ((serial - 1) % 99) + 1 : static_cast<int>(seed % 99u) + 1);
  char nameBuf[kPatchNameMax];
  std::snprintf(nameBuf, sizeof nameBuf, "Rand %s #%02d", randomArchetypeName(arch), num);
  p.setName(nameBuf);

  sanitize(p);
  return out;
}

RandomChannelResult randomizeChannel(Patch& p, int channel, bool keepMode, uint32_t seed) {
  RandomChannelResult res;
  if (channel < 0 || channel >= config::kNumChannels) return res;
  Rng rng(seed);

  ChannelPatch& ch = p.channels[static_cast<size_t>(channel)];
  if (keepMode && ch.enabled && ch.mode == SynthMode::Grand) {
    // The piano stays a piano: its seven knobs move around the middle, the rest of the channel
    // (level, amp, slots, routes) is left as it is.
    static constexpr std::array<std::pair<float, float>, grand::kParamCount> kRange{{
        {0.3125f, 0.6875f}, {0.375f, 0.625f}, {0.375f, 0.6875f}, {0.3125f, 0.6875f},  // BRIGHT HAMMER DECAY BODY
        {0.3125f, 0.6875f}, {0.25f, 0.6875f}, {0.375f, 0.6875f},                      // MOTION NOISE WIDTH
    }};
    for (size_t i = 0; i < kRange.size(); ++i)
      ch.params[i] = std::round(rng.uniform(kRange[i].first, kRange[i].second) * 32.0f) * 0.03125f;
    res.ok = true;
    res.mode = SynthMode::Grand;
    return res;
  }
  const SynthMode mode =
      (keepMode && ch.enabled && isRandomizableMode(ch.mode)) ? ch.mode : pickPrimaryMode(rng);

  // Pick a musical archetype biased toward Lead/Pluck/Pad for layer compatibility.
  const RandomArchetype arch = rng.weighted(std::array<std::pair<RandomArchetype, int>, 4>{{
      {RandomArchetype::Pluck, 30},
      {RandomArchetype::Lead, 35},
      {RandomArchetype::Pad, 25},
      {RandomArchetype::Bass, 10},
  }});

  // Clear only matrix routes targeting this channel and track used envelopes/LFOs.
  std::array<bool, config::kNumFreeEnvelopes> envUsed{};
  std::array<bool, config::kNumLfos> lfoUsed{};
  for (ModSlot& m : p.matrix) {
    if (m.dest != ModDest::None && modDestInfo(m.dest).channel == channel) {
      m = ModSlot{};
    }
  }
  for (const ModSlot& m : p.matrix) {
    if (m.source == ModSource::None || m.dest == ModDest::None) continue;
    for (const ModSource src : {m.source, m.via}) {  // v0.99.30: what scales a row is in use too
      const int ei = modSourceEnvIndex(src);
      if (ei >= 0 && ei < config::kNumFreeEnvelopes) envUsed[static_cast<size_t>(ei)] = true;
      const int li = modSourceLfoIndex(src);
      if (li >= 0 && li < config::kNumLfos) lfoUsed[static_cast<size_t>(li)] = true;
    }
  }
  for (int c = 0; c < config::kNumChannels; ++c) {
    if (c == channel) continue;
    const ChannelPatch& other = p.channels[static_cast<size_t>(c)];
    if (!other.enabled || other.mode != SynthMode::FM) continue;
    for (int op = 0; op < kFmOps; ++op) {
      const int e = static_cast<int>(std::lround(other.params[static_cast<size_t>(op * kFmOpParams + 9)]));
      if (e >= 1 && e <= config::kNumFreeEnvelopes) envUsed[static_cast<size_t>(e - 1)] = true;
    }
  }

  int enabledOthers = 0;
  for (int c = 0; c < config::kNumChannels; ++c) {
    if (c != channel && p.channels[static_cast<size_t>(c)].enabled) ++enabledOthers;
  }
  const int totalCh = enabledOthers + 1;

  ch = ChannelPatch{};
  ch.enabled = true;
  fillChannelMode(rng, p, ch, mode, arch, totalCh > 1, envUsed);

  const float scale = 1.0f / std::sqrt(static_cast<float>(totalCh));
  ch.level = std::min(0.90f, q05(scale * (enabledOthers == 0 ? rng.uniform(0.78f, 0.90f) : rng.uniform(0.50f, 0.72f))));
  ch.pan = enabledOthers == 0 ? 0.0f : q05(rng.uniform(-0.35f, 0.35f));
  ch.transpose = enabledOthers == 0 ? 0 : rng.weighted(std::array<std::pair<int, int>, 4>{{{0, 65}, {12, 20}, {-12, 11}, {7, 4}}});
  ch.fine = enabledOthers == 0 ? 0.0f : qInt(rng.uniform(-8.0f, 8.0f), 2);

  const bool allowHp = ch.transpose >= 0;
  const SlotFillInfo s0 = fillProcSlot(rng, ch.slots[0], mode, arch, 0, allowHp, ProcType::Off);
  if (totalCh == 1) fillProcSlot(rng, ch.slots[1], mode, arch, 1, allowHp, ch.slots[0].type);

  float a = 5.0f, d = 350.0f, s = 0.65f, r = 280.0f;
  if (arch == RandomArchetype::Pluck) {
    a = rng.uniform(2.0f, 8.0f);
    d = rng.logUniform(380.0f, 1100.0f);
    s = rng.uniform(0.1875f, 0.4375f);
    r = rng.logUniform(220.0f, 680.0f);
  } else if (arch == RandomArchetype::Pad) {
    a = rng.logUniform(120.0f, 750.0f);
    d = rng.logUniform(400.0f, 1300.0f);
    s = rng.uniform(0.6875f, 0.9375f);
    r = rng.logUniform(450.0f, 1400.0f);
  } else {
    a = rng.uniform(3.0f, 25.0f);
    d = rng.logUniform(180.0f, 720.0f);
    s = rng.uniform(0.5625f, 0.875f);
    r = rng.logUniform(120.0f, 450.0f);
  }
  if (mode == SynthMode::Modal) {
    s = std::max(s, 0.50f);
    d = std::max(d, 600.0f);
    r = std::max(r, 450.0f);
  }
  ch.amp.velSens = q05(rng.uniform(0.3125f, 0.5625f));
  ch.amp.env = makeAdsrDef(a, d, s, r, 0.5f);

  addChannelModRoutes(rng, p, channel, mode, arch, s0.isLp, enabledOthers == 0, res.modAdded, envUsed, lfoUsed);
  sanitize(p);
  res.ok = true;
  res.mode = mode;
  return res;
}

}  // namespace og
