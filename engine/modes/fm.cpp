// FM mode, SPEC 6.2: 6 operators, 16 algorithms (MORPHASE's 14 using OP1-4,
// plus two 6-operator ones), one feedback amount, per-operator waveform
// (continuous morph through the 8 MORPHASE waveforms, or a shared wave
// table), ratio / fixed frequency, detune, level, velocity, key scaling,
// a multi-point envelope per operator (one of the 16 free envelopes) and a
// common pitch envelope.
//
// Each algorithm is a separate sample loop (template on the algorithm), so
// the routing costs nothing per sample (MORPHASE design).
#include <algorithm>
#include <cmath>

#include "core/dsp_util.h"
#include "modes/fm.h"
#include "modes/mode.h"

namespace og {
namespace {

constexpr int kOps = 6;
constexpr int kAlgoCount = 16;
// MORPHASE FM_MOD_DEPTH: a full-level modulator moves the carrier's phase by
// +-1 cycle (beta = 2 pi x level), v0.71 (was 2 cycles).
constexpr float kFmIndex = 1.0f;
constexpr float kFbDepth = 0.35f;  // MORPHASE FM_FB_DEPTH (max ~0.7 cycle of self-modulation)
constexpr double kMaxInc = 0.49;

struct Algo {
  uint8_t mods[kOps];  // bit j set in mods[k]: OP(j+1) modulates OP(k+1)
  uint8_t carriers;
  uint8_t fb;
  const char* name;
};

constexpr uint8_t B(int op) { return static_cast<uint8_t>(1u << (op - 1)); }

// Modulators always have a higher number than what they modulate, so the
// loop evaluates OP6 -> OP1.
constexpr Algo kAlgos[kAlgoCount] = {
    // MORPHASE 1-14 (OP5 / OP6 unused)
    {{B(2), B(3), B(4), 0, 0, 0}, B(1), B(4), "4>3>2>1"},
    {{B(2), B(3) | B(4), 0, 0, 0, 0}, B(1), B(4), "(4,3)>2>1"},
    {{B(2) | B(3), B(4), 0, 0, 0, 0}, B(1), B(4), "4>2>1+3>1"},
    {{B(2) | B(3) | B(4), 0, 0, 0, 0, 0}, B(1), B(4), "(4,3,2)>1"},
    {{B(2), 0, B(4), 0, 0, 0}, B(1) | B(3), B(4), "4>3+2>1"},
    {{0, B(3), B(4), 0, 0, 0}, B(1) | B(2), B(4), "4>3>2+1"},
    {{B(4), B(4), B(4), 0, 0, 0}, B(1) | B(2) | B(3), B(4), "4>(3,2,1)"},
    {{0, 0, 0, 0, 0, 0}, B(1) | B(2) | B(3) | B(4), B(4), "1+2+3+4"},
    {{B(2), B(3), B(4), 0, 0, 0}, B(1), B(1), "SerSaw"},
    {{B(2), B(3), B(4), 0, 0, 0}, B(1), B(2), "Growl"},
    {{B(2), 0, B(4), 0, 0, 0}, B(1) | B(3), B(4) | B(2), "DualFB"},
    {{B(2), B(3), 0, 0, 0, 0}, B(1) | B(4), B(4), "StkSaw"},
    {{B(2), 0, 0, 0, 0, 0}, B(1) | B(3) | B(4), B(2), "Pair+2"},
    {{B(2) | B(3), B(4), B(4), 0, 0, 0}, B(1), B(4), "Diamond"},
    // 6-operator algorithms
    {{B(2), 0, B(4), 0, B(6), 0}, B(1) | B(3) | B(5), B(6), "2>1+4>3+6>5"},
    {{B(2), B(3), 0, B(5), B(6), 0}, B(1) | B(4), B(6), "3>2>1+6>5>4"},
};

constexpr uint8_t activeMask(const Algo& a) {
  uint8_t m = a.carriers | a.fb;
  for (int k = 0; k < kOps; ++k) {
    if (a.mods[k]) m |= static_cast<uint8_t>(a.mods[k] | (1u << k));
  }
  return m;
}
constexpr int popcount(uint8_t v) {
  int c = 0;
  for (; v; v &= static_cast<uint8_t>(v - 1)) ++c;
  return c;
}

const char* const kAlgoNames[kAlgoCount] = {
    kAlgos[0].name,  kAlgos[1].name,  kAlgos[2].name,  kAlgos[3].name,
    kAlgos[4].name,  kAlgos[5].name,  kAlgos[6].name,  kAlgos[7].name,
    kAlgos[8].name,  kAlgos[9].name,  kAlgos[10].name, kAlgos[11].name,
    kAlgos[12].name, kAlgos[13].name, kAlgos[14].name, kAlgos[15].name,
};

// Parameters: 10 per operator, then the global ones.
enum OpP { OMorph, OWave, ORatio, OFixed, OFreq, ODetune, OLevel, OVel, OKeyScale, OEnv, kOpParams };
enum GP { Algorithm = kOps * kOpParams, Feedback, MorphOffset, PitchEnv, PitchEnvDepth, kCount };

// Screen labels (v0.89) leave out the operator: the screen shows it.
#define OG_FM_OP(n, level)                                                                                    \
  labelled(pFloat("op" #n "_morph", 0.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f), "MORPH", ParamUnit::Percent, 0.01f), \
      labelled(pWaveRef("op" #n "_wave"), "USER WAVE"),                                                                 \
      labelled(pFloat("op" #n "_ratio", 0.0625f, 32.0f, 1.0f, ParamScale::Log, 3.0f, true), "RATIO", ParamUnit::Ratio, \
         0.01f, 0.5f),                                                                                        \
      labelled(pBool("op" #n "_fixed", 0.0f), "FIXED"),                                                             \
      labelled(pFloat("op" #n "_freq", 1.0f, 20000.0f, 440.0f, ParamScale::Log, 4.0f), "FREQ", ParamUnit::Hz),      \
      labelled(pFloat("op" #n "_detune", -100.0f, 100.0f, 0.0f, ParamScale::Linear, 100.0f), "DETUNE", ParamUnit::Cent, \
         1.0f, 10.0f),                                                                                        \
      labelled(pFloat("op" #n "_level", 0.0f, 2.0f, level, ParamScale::Linear, 1.0f), "LEVEL", ParamUnit::None, 0.01f, \
         0.1f),                                                                                               \
      labelled(pFloat("op" #n "_vel", 0.0f, 1.0f, 0.0f), "VELOCITY", ParamUnit::Percent, 0.01f),                    \
      labelled(pFloat("op" #n "_keyscale", -1.0f, 1.0f, 0.0f), "KEY SCALE", ParamUnit::Percent, 0.01f),             \
      labelled(pEnvRef("op" #n "_env"), "ENV")

const ParamDesc kParams[kCount] = {
    OG_FM_OP(1, 1.0f), OG_FM_OP(2, 0.0f), OG_FM_OP(3, 0.0f),
    OG_FM_OP(4, 0.0f), OG_FM_OP(5, 0.0f), OG_FM_OP(6, 0.0f),
    labelled(pEnum("algorithm", kAlgoNames, kAlgoCount, 0, true), "ALGO"),
    labelled(pFloat("feedback", 0.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f, true), "FEEDBACK", ParamUnit::Percent, 0.01f),
    labelled(pFloat("morph", -1.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f), "MORPH OFS", ParamUnit::Percent, 0.01f),
    labelled(pEnvRef("pitch_env"), "PITCH ENV"),
    labelled(pFloat("pitch_env_depth", -48.0f, 48.0f, 0.0f), "PITCH DEPTH", ParamUnit::Semi, 1.0f, 12.0f),
};
#undef OG_FM_OP

constexpr int8_t opLevel(int op) { return static_cast<int8_t>((op - 1) * kOpParams + OLevel); }
const ParamLayout kLayout = {kParams,
                             kCount,
                             {opLevel(1), opLevel(2), opLevel(3), opLevel(4), opLevel(5), opLevel(6),
                              static_cast<int8_t>(Feedback), static_cast<int8_t>(MorphOffset), -1}};

// Phases are 32-bit fixed point (one cycle = 2^32): wrapping is free and
// there is no floor() per sample.
struct Op {
  uint32_t ph;
  uint32_t inc;
  int32_t dinc;
  float amp, damp;
  float raw, prev;
  float frac;          // morph blend between tA and tB
  const float* tA;     // band-limited table (kWaveSize + 1)
  const float* tB;
};

struct State {
  Op op[kOps];
  int algo;
  float fb, dfb;
  float dcX, dcY, dcCoef;  // DC blocker: ratios like 1:1 put a sideband at 0 Hz
  bool fresh;
};

constexpr int kIndexShift = 32 - 11;  // kWaveSize = 2048
static_assert(kWaveSize == 2048, "FM phase format assumes 2048-sample tables");
constexpr float kFracScale = 1.0f / static_cast<float>(1u << kIndexShift);
constexpr float kCyclesToPhase = 4294967296.0f;

inline float readTable(const float* t, uint32_t ph) {
  const uint32_t i = ph >> kIndexShift;
  const float f = static_cast<float>(ph & ((1u << kIndexShift) - 1)) * kFracScale;
  return t[i] + (t[i + 1] - t[i]) * f;
}

inline uint32_t incFromCycles(double inc) {
  return static_cast<uint32_t>(inc * 4294967296.0);
}

template <int A>
void renderAlgo(State& s, float* out, int n) {
  constexpr Algo al = kAlgos[A];
  constexpr uint8_t active = activeMask(al);
  // Carriers summed x 1/sqrt(N) (MORPHASE carrierScale), v0.71 (was 1/N).
  constexpr float kNorm[7] = {1.0f, 1.0f, 0.70710678f, 0.57735027f, 0.5f, 0.44721360f, 0.40824829f};
  constexpr float norm = kNorm[popcount(al.carriers)];
  for (int i = 0; i < n; ++i) {
    float sum = 0.0f;
    const float fbAmt = s.fb * kFbDepth;
    for (int k = kOps - 1; k >= 0; --k) {
      if (!((active >> k) & 1)) continue;
      Op& o = s.op[k];
      float pm = 0.0f;
      for (int j = kOps - 1; j > k; --j) {
        if ((al.mods[k] >> j) & 1) pm += s.op[j].raw;
      }
      pm *= kFmIndex;
      if ((al.fb >> k) & 1) pm += fbAmt * (o.raw + o.prev);
      const uint32_t ph = o.ph + static_cast<uint32_t>(static_cast<int64_t>(pm * kCyclesToPhase));
      float w = readTable(o.tA, ph);
      if (o.frac > 0.0f) w += o.frac * (readTable(o.tB, ph) - w);
      o.prev = o.raw;
      o.raw = w * o.amp;
      o.ph += o.inc;
      o.inc = static_cast<uint32_t>(static_cast<int32_t>(o.inc) + o.dinc);
      o.amp += o.damp;
      if ((al.carriers >> k) & 1) sum += o.raw;
    }
    s.fb += s.dfb;
    out[i] = sum * norm;
  }
}

size_t workFloats(double) { return 0; }

void noteOn(ModeVoiceState& ms, const ModeContext& ctx) {
  State& s = ms.as<State>();
  if (ctx.legato) return;
  s = State{};
  const MipWave& sine = waveLibrary().morph[0];
  for (Op& o : s.op) o.tA = o.tB = sine.level(0);
  s.dcCoef = static_cast<float>(1.0 - 2.0 * kPi * 5.0 / ctx.sampleRate);  // ~5 Hz
  s.fresh = true;
}

inline float envValue(const ModeContext& ctx, float ref) {
  const int e = static_cast<int>(ref);
  return (e >= 1 && e <= 16) ? ctx.env[e - 1] : 1.0f;
}

void control(ModeVoiceState& ms, const ModeContext& ctx) {
  State& s = ms.as<State>();
  const float* p = ctx.params;
  const double sr = ctx.sampleRate;
  s.algo = std::clamp(static_cast<int>(p[Algorithm]), 0, kAlgoCount - 1);
  const uint8_t active = activeMask(kAlgos[s.algo]);
  const double pitch =
      ctx.pitch + (p[PitchEnv] >= 1.0f ? envValue(ctx, p[PitchEnv]) * p[PitchEnvDepth] : 0.0f);
  const double baseHz = 440.0 * std::exp2((pitch - 69.0) / 12.0);
  // Key scaling (MORPHASE): modulators only, above C4 only.
  const float octaves = std::max(0.0f, (static_cast<float>(ctx.note) - 60.0f) / 12.0f);
  const uint8_t carriers = kAlgos[s.algo].carriers;
  const WaveLibrary& lib = waveLibrary();
  const double inv = 1.0 / ctx.period;

  for (int k = 0; k < kOps; ++k) {
    Op& o = s.op[k];
    if (!((active >> k) & 1)) {
      o.amp = o.damp = 0.0f;
      continue;
    }
    const float* q = p + k * kOpParams;
    const double det = std::exp2(q[ODetune] / 1200.0);
    const double hz = q[OFixed] >= 0.5f ? q[OFreq] * det : baseHz * q[ORatio] * det;
    const double incT = std::min(hz / sr, kMaxInc);
    // Level (linear, 0..2 since v0.72): base x envelope x velocity x key
    // scaling. 0..1 is the MORPHASE range (a modulator at 1 = +-1 cycle);
    // up to 2 gives back the deeper modulation of v0.2..v0.7. Key scaling:
    // 0.5^(keyscale x octaves above C4) on modulators (MORPHASE); negative
    // values (ORIGENESIS) brighten instead.
    const float vel = 1.0f - q[OVel] + q[OVel] * ctx.velocity;
    const float ks = ((carriers >> k) & 1) ? 1.0f : std::pow(0.5f, q[OKeyScale] * octaves);
    const float ampT = q[OLevel] * envValue(ctx, q[OEnv]) * vel * std::min(ks, 4.0f);

    // Waveform: shared wave table, or the morph chain.
    const int mip = MipWave::levelFor(incT);
    const MipWave* user = ctx.res ? ctx.res->wave(static_cast<int>(q[OWave])) : nullptr;
    if (user) {
      o.tA = o.tB = user->level(mip);
      o.frac = 0.0f;
    } else {
      const float m = clampf(q[OMorph] + p[MorphOffset], 0.0f, 1.0f) * (kMorphWaveCount - 1);
      const int a = std::min(static_cast<int>(m), kMorphWaveCount - 2);
      o.frac = m - static_cast<float>(a);
      o.tA = lib.morph[a].level(mip);
      o.tB = lib.morph[a + 1].level(mip);
    }

    const uint32_t incI = incFromCycles(incT);
    if (s.fresh) {
      o.inc = incI;
      o.amp = ampT;
      o.dinc = 0;
      o.damp = 0.0f;
    } else {
      o.dinc = static_cast<int32_t>((static_cast<int64_t>(incI) - static_cast<int64_t>(o.inc)) / ctx.period);
      o.damp = static_cast<float>((ampT - o.amp) * inv);
    }
  }
  const float fbT = p[Feedback];
  if (s.fresh) {
    s.fb = fbT;
    s.dfb = 0.0f;
  } else {
    s.dfb = static_cast<float>((fbT - s.fb) * inv);
  }
  s.fresh = false;
}

bool render(ModeVoiceState& ms, const PatchResources&, float* l, float*, int n) {
  State& s = ms.as<State>();
  switch (s.algo) {
    case 0: renderAlgo<0>(s, l, n); break;
    case 1: renderAlgo<1>(s, l, n); break;
    case 2: renderAlgo<2>(s, l, n); break;
    case 3: renderAlgo<3>(s, l, n); break;
    case 4: renderAlgo<4>(s, l, n); break;
    case 5: renderAlgo<5>(s, l, n); break;
    case 6: renderAlgo<6>(s, l, n); break;
    case 7: renderAlgo<7>(s, l, n); break;
    case 8: renderAlgo<8>(s, l, n); break;
    case 9: renderAlgo<9>(s, l, n); break;
    case 10: renderAlgo<10>(s, l, n); break;
    case 11: renderAlgo<11>(s, l, n); break;
    case 12: renderAlgo<12>(s, l, n); break;
    case 13: renderAlgo<13>(s, l, n); break;
    case 14: renderAlgo<14>(s, l, n); break;
    default: renderAlgo<15>(s, l, n); break;
  }
  float x1 = s.dcX, y1 = s.dcY;
  for (int i = 0; i < n; ++i) {
    const float y = l[i] - x1 + s.dcCoef * y1;
    x1 = l[i];
    y1 = y;
    l[i] = y;
  }
  s.dcX = x1;
  s.dcY = y1;
  return false;
}

// CPU cost (og_bench --calibrate on the CardputerZero, governor performance (1000 MHz), v0.98.2): per active operator,
// more when waveforms are morphed (two table reads).
float cpuCost(const float* p, const PatchResources*) {
  const int a = std::clamp(static_cast<int>(p[Algorithm]), 0, kAlgoCount - 1);
  const int ops = popcount(activeMask(kAlgos[a]));
  bool morph = p[MorphOffset] != 0.0f;
  for (int k = 0; k < kOps; ++k) morph = morph || p[k * kOpParams + OMorph] > 0.0f;
  return 203.3f + static_cast<float>(ops) * (44.2f + (morph ? 28.6f : 0.0f));
}

bool stereoOut(const float*, const PatchResources*) { return false; }

}  // namespace

uint8_t FmAlgoInfo::active() const {
  uint8_t m = carriers | feedback;
  for (int k = 0; k < kFmOps; ++k)
    if (mods[static_cast<size_t>(k)]) m |= static_cast<uint8_t>(mods[static_cast<size_t>(k)] | (1u << k));
  return m;
}

int fmAlgoCount() { return kAlgoCount; }

FmAlgoInfo fmAlgo(int index) {
  const Algo& a = kAlgos[std::clamp(index, 0, kAlgoCount - 1)];
  FmAlgoInfo f;
  for (int k = 0; k < kFmOps; ++k) f.mods[static_cast<size_t>(k)] = a.mods[k];
  f.carriers = a.carriers;
  f.feedback = a.fb;
  f.name = a.name;
  return f;
}

extern const ModeOps kFmModeOps = {
    "fm", &kLayout, cpuCost, true, workFloats, noteOn, control, render, stereoOut, nullptr,
};

}  // namespace og
