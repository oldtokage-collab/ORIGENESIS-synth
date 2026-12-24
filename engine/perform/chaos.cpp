#include "perform/chaos.h"

#include <cstring>

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/patch.h"
#include "modes/mode.h"
#include "proc/proc.h"

namespace og {
namespace {

using K = ChaosKind;

// SPEC 10.3, per mode. Tier 1 = pitch-like / mild, 2 = timbre, 3 = wild.
const ChaosPoolItem kVa[] = {
    {"mod_detune", 1, K::Lin, 0.0f, false},
    {"unison_detune", 1, K::Lin, 0.0f, false},
    {"cutoff", 2, K::Mul, 3.0f, true},
    {"main_wave", 3, K::Enum, 0.0f, false},
    {"mod_wave", 3, K::Enum, 0.0f, false},
};
// FM: the operator ratios are expanded per operator in buildChaos().
const ChaosPoolItem kFm[] = {
    {"op1_ratio", 1, K::Mul, 3.0f, false}, {"op2_ratio", 1, K::Mul, 3.0f, false},
    {"op3_ratio", 1, K::Mul, 3.0f, false}, {"op4_ratio", 1, K::Mul, 3.0f, false},
    {"op5_ratio", 1, K::Mul, 3.0f, false}, {"op6_ratio", 1, K::Mul, 3.0f, false},
    {"feedback", 2, K::Up, 0.0f, false},
    {"algorithm", 3, K::Enum, 0.0f, false},
};
const ChaosPoolItem kWavetable[] = {{"position", 1, K::Lin, 0.0f, false}};
const ChaosPoolItem kAdditive[] = {
    {"stretch", 1, K::Lin, 0.0f, false},
    {"tilt", 2, K::Lin, 0.0f, false},
    {"odd_even", 2, K::Lin, 0.0f, false},
};
const ChaosPoolItem kGranular[] = {
    {"position", 1, K::Lin, 0.0f, false},
    {"size_ms", 2, K::Mul, 2.0f, false},
    {"density", 2, K::Mul, 2.0f, false},
};
const ChaosPoolItem kSampler[] = {
    {"speed", 1, K::Mul, 1.0f, false},
    {"position", 2, K::Lin, 0.0f, false},
};
const ChaosPoolItem kTape[] = {
    {"speed", 1, K::Mul, 1.0f, false},
    {"position", 2, K::Lin, 0.0f, false},
    {"dropout", 3, K::Up, 0.0f, false},
};
const ChaosPoolItem kImageSynth[] = {
    {"position", 1, K::Lin, 0.0f, false},
    {"spread", 2, K::Lin, 0.0f, false},
};
const ChaosPoolItem kVoice[] = {  // v0.79
    {"vowel", 1, K::Lin, 0.0f, false},
    {"shift", 2, K::Lin, 0.0f, false},
};

// v0.96.1 (SPEC 19 #85): the spread, the position, the corners' waves.
const ChaosPoolItem kVector[] = {
    {"spread", 1, K::Up, 0.0f, false},
    {"x", 2, K::Lin, 0.0f, false},      {"y", 2, K::Lin, 0.0f, false},
    {"a_wave", 3, K::Enum, 0.0f, false}, {"b_wave", 3, K::Enum, 0.0f, false},
    {"c_wave", 3, K::Enum, 0.0f, false}, {"d_wave", 3, K::Enum, 0.0f, false},
};

// v0.96.2 (SPEC 19 #86): the MOD OSC's frequency (the ratio, or the fixed
// frequency with TRACK FIXED), fold / symmetry / FM, MOD WAVE / LPG MODE.
const ChaosPoolItem kWest[] = {
    {"mod_ratio", 1, K::Mul, 1.0f, false}, {"mod_freq", 1, K::Mul, 2.0f, false},
    {"fold", 2, K::Lin, 0.0f, false},      {"symmetry", 2, K::Lin, 0.0f, false}, {"fm", 2, K::Lin, 0.0f, false},
    {"mod_wave", 3, K::Enum, 0.0f, false}, {"lpg_mode", 3, K::Enum, 0.0f, false},
};

// v0.96.3 (SPEC 19 #88): STRUCTURE, then BRIGHT / DAMP / POSITION, then
// MATERIAL / EXCITER.
const ChaosPoolItem kModal[] = {
    {"structure", 1, K::Lin, 0.0f, false},
    {"bright", 2, K::Lin, 0.0f, false},   {"damp", 2, K::Lin, 0.0f, false}, {"position", 2, K::Lin, 0.0f, false},
    {"material", 3, K::Enum, 0.0f, false}, {"exciter", 3, K::Enum, 0.0f, false},
};

// v0.96.4 (SPEC 19 #89): FORMANT, then Q / RELEASE / TILT, then WAVE / BANDS.
const ChaosPoolItem kVocoder[] = {
    {"formant", 1, K::Lin, 0.0f, false},
    {"q", 2, K::Lin, 0.0f, false},     {"release_ms", 2, K::Mul, 3.0f, false}, {"tilt", 2, K::Lin, 0.0f, false},
    {"wave", 3, K::Enum, 0.0f, false}, {"bands", 3, K::Enum, 0.0f, false},
};

template <size_t N>
int pool(const ChaosPoolItem (&a)[N], const ChaosPoolItem** out) {
  *out = a;
  return static_cast<int>(N);
}

struct Candidate {
  int8_t channel, slot;
  int16_t param;
  const ChaosPoolItem* item;
};

float randBi(uint32_t& rng) { return rand01(rng) * 2.0f - 1.0f; }

}  // namespace

int chaosPool(int mode, const ChaosPoolItem** items) {
  switch (static_cast<SynthMode>(mode)) {
    case SynthMode::VA: return pool(kVa, items);
    case SynthMode::FM: return pool(kFm, items);
    case SynthMode::Wavetable: return pool(kWavetable, items);
    case SynthMode::Additive: return pool(kAdditive, items);
    case SynthMode::Granular: return pool(kGranular, items);
    case SynthMode::Sampler: return pool(kSampler, items);
    case SynthMode::Tape: return pool(kTape, items);
    case SynthMode::ImageSynth: return pool(kImageSynth, items);
    case SynthMode::Voice: return pool(kVoice, items);
    case SynthMode::Vector: return pool(kVector, items);
    case SynthMode::West: return pool(kWest, items);
    case SynthMode::Modal: return pool(kModal, items);
    case SynthMode::Vocoder: return pool(kVocoder, items);
    case SynthMode::Grand: break;  // nothing for Chaos to move yet
  }
  *items = nullptr;
  return 0;
}

void buildChaos(const Patch& patch, GlitchChaos level, int amount, uint32_t& rng, ChaosState& out) {
  out.count = 0;
  const int maxTier = static_cast<int>(level);  // Ratio 1, Timbre 2, Wild 3
  if (maxTier <= 0) return;
  // Candidates of every enabled channel (fixed-size, no allocation).
  std::array<Candidate, 64> cand{};
  int n = 0;
  for (int c = 0; c < config::kNumChannels && n < 64; ++c) {
    const ChannelPatch& ch = patch.channels[c];
    if (!ch.enabled || ch.mute) continue;
    const ParamLayout& ml = *modeOps(ch.mode).layout;
    const ChaosPoolItem* items = nullptr;
    const int count = chaosPool(static_cast<int>(ch.mode), &items);
    for (int k = 0; k < count && n < 64; ++k) {
      const ChaosPoolItem& it = items[k];
      if (it.tier > maxTier) continue;
      if (it.filterCutoff) {
        for (int s = 0; s < config::kNumProcSlots && n < 64; ++s) {
          if (ch.slots[s].type != ProcType::Filter) continue;
          const int i = procOps(ProcType::Filter).layout->find(it.key);
          if (i >= 0) cand[static_cast<size_t>(n++)] = Candidate{static_cast<int8_t>(c), static_cast<int8_t>(s), static_cast<int16_t>(i), &it};
        }
        continue;
      }
      const int i = ml.find(it.key);
      if (i < 0) continue;
      if (ch.mode == SynthMode::FM && it.kind == K::Mul) {
        // Operator ratio: not for fixed-frequency or silent operators.
        char key[16];
        std::snprintf(key, sizeof key, "%.3s_fixed", it.key);
        const int fixed = ml.find(key);
        std::snprintf(key, sizeof key, "%.3s_level", it.key);
        const int lvl = ml.find(key);
        if (fixed >= 0 && ch.params[static_cast<size_t>(fixed)] >= 0.5f) continue;
        if (lvl >= 0 && ch.params[static_cast<size_t>(lvl)] <= 0.0f) continue;
      }
      if (ch.mode == SynthMode::West && it.tier == 1) {
        // The MOD OSC's frequency: the one TRACK uses.
        const bool fixed = ch.params[static_cast<size_t>(ml.find("mod_track"))] >= 0.5f;
        if (fixed != (std::strcmp(it.key, "mod_freq") == 0)) continue;
      }
      cand[static_cast<size_t>(n++)] = Candidate{static_cast<int8_t>(c), -1, static_cast<int16_t>(i), &it};
    }
  }
  const float a = std::clamp(amount, 0, 100) / 100.0f;
  const int want = std::min({1 + static_cast<int>(std::floor(a * 3.0f)), n, ChaosState::kMax});
  for (int k = 0; k < want; ++k) {
    // Distinct picks: swap the chosen candidate out of the remaining range.
    const int j = k + static_cast<int>(xorshift32(rng) % static_cast<uint32_t>(n - k));
    std::swap(cand[static_cast<size_t>(k)], cand[static_cast<size_t>(j)]);
    const Candidate& cd = cand[static_cast<size_t>(k)];
    const ChannelPatch& ch = patch.channels[cd.channel];
    const ParamLayout& lay = cd.slot < 0 ? *modeOps(ch.mode).layout : *procOps(ch.slots[cd.slot].type).layout;
    const ParamDesc& d = lay.params[cd.param];
    const float base = cd.slot < 0 ? ch.params[static_cast<size_t>(cd.param)]
                                   : ch.slots[cd.slot].params[static_cast<size_t>(cd.param)];
    float v = base;
    switch (cd.item->kind) {
      case K::Mul: v = base * std::exp2(randBi(rng) * a * cd.item->octaves); break;
      case K::Lin: v = base + randBi(rng) * a * (d.max - d.min) * 0.5f; break;
      case K::Up: v = base + rand01(rng) * a * (d.max - base); break;
      case K::Enum: {
        const int count = std::max(1, d.nameCount);
        if (count > 1) {
          const int cur = static_cast<int>(base);
          int pick = static_cast<int>(xorshift32(rng) % static_cast<uint32_t>(count - 1));
          if (pick >= cur) ++pick;  // a different value
          v = static_cast<float>(pick);
        }
        break;
      }
    }
    ChaosOverride& o = out.items[static_cast<size_t>(k)];
    o.channel = cd.channel;
    o.slot = cd.slot;
    o.param = cd.param;
    o.value = lay.clampValue(cd.param, v);
  }
  out.count = want;
}

}  // namespace og
