// VA (subtractive) mode, SPEC 6.1.
//
// Main and Mod oscillators (Absynth style), each Saw / Pulse / Triangle /
// Sine / Noise (white, pink) / shared wave table. PolyBLEP / PolyBLAMP
// anti-aliasing; band-limited mipmaps for wave tables. Configurations:
// Single, Double (mix), FM (Mod phase-modulates Main), Ring. Hard sync
// (Mod resets Main) with a BLEP-corrected reset. Unison 1..7 with detune and
// stereo spread, analog-style drift.
//
// v0.96 SHAPE (was PW; SPEC 6.1, 19 #84): the pulse width for Pulse, as
// before; for Saw / Triangle / Sine / the user wave a piecewise-linear phase
// warp (phase distortion, as Casio CZ): the first half of the cycle is
// squeezed into [0, SHAPE), the second half stretched over [SHAPE, 1). At 50 %
// the old code runs unchanged (bit for bit). The corners the warp makes are
// band-limited with PolyBLAMP (slope change x inc / 2, as the triangle's);
// the user wave reads a mip level for the steepest segment. Noise ignores it.
#include <algorithm>
#include <cmath>

#include "core/cpu_cost.h"
#include "core/dsp_util.h"
#include "modes/mode.h"
#include "modes/va_osc.h"

namespace og {
namespace {

using namespace vaosc;

enum Config { kSingle, kDouble, kFm, kRing, kConfigCount };
const char* const kConfigNames[kConfigCount] = {"single", "double", "fm", "ring"};
const char* const kRatioModeNames[2] = {"ratio", "fixed"};

enum P {
  MainWave, MainUser, MainPw,
  ModWave, ModUser, ModPw,
  Cfg, ModRatioMode, ModRatio, ModFreq, ModDetune, ModLevel,
  Sync, Unison, UniDetune, UniSpread, Drift,
  kCount
};

const ParamDesc kParams[kCount] = {
    labelled(pEnum("main_wave", kWaveNames, kWaveCount, kSaw, true), "OSC1 WAVE"),
    labelled(pWaveRef("main_user"), "OSC1 USER WAVE"),
    labelled(pFloat("main_pw", 0.02f, 0.98f, 0.5f, ParamScale::Linear, 0.48f), "OSC1 SHAPE", ParamUnit::Percent, 0.01f),
    labelled(pEnum("mod_wave", kWaveNames, kWaveCount, kSaw, true), "OSC2 WAVE"),
    labelled(pWaveRef("mod_user"), "OSC2 USER WAVE"),
    labelled(pFloat("mod_pw", 0.02f, 0.98f, 0.5f, ParamScale::Linear, 0.48f), "OSC2 SHAPE", ParamUnit::Percent, 0.01f),
    labelled(pEnum("config", kConfigNames, kConfigCount, kSingle), "CONFIG"),
    labelled(pEnum("mod_ratio_mode", kRatioModeNames, 2, 0), "OSC2 TUNE"),
    labelled(pFloat("mod_ratio", 0.125f, 16.0f, 1.0f, ParamScale::Log, 4.0f), "OSC2 RATIO", ParamUnit::Ratio, 0.01f, 0.5f),
    labelled(pFloat("mod_freq", 1.0f, 20000.0f, 440.0f, ParamScale::Log, 4.0f), "OSC2 FREQ", ParamUnit::Hz),
    labelled(pFloat("mod_detune", -100.0f, 100.0f, 0.0f, ParamScale::Linear, 100.0f, true), "OSC2 DETUNE", ParamUnit::Cent, 1.0f, 10.0f),
    labelled(pFloat("mod_level", 0.0f, 1.0f, 0.5f, ParamScale::Linear, 1.0f), "OSC2 LEVEL", ParamUnit::Percent, 0.01f),
    labelled(pBool("sync", 0.0f), "SYNC"),
    labelled(pInt("unison", 1.0f, 7.0f, 1.0f), "UNISON"),
    labelled(pFloat("unison_detune", 0.0f, 100.0f, 15.0f, ParamScale::Linear, 100.0f, true), "UNI DETUNE", ParamUnit::Cent, 1.0f, 10.0f),
    labelled(pFloat("unison_spread", 0.0f, 1.0f, 0.5f, ParamScale::Linear, 1.0f), "UNI SPREAD", ParamUnit::Percent, 0.01f),
    labelled(pFloat("drift", 0.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f), "DRIFT", ParamUnit::Percent, 0.01f),
};

const ParamLayout kLayout = {
    kParams, kCount, {MainPw, ModLevel, ModRatio, ModDetune, UniDetune, ModPw, Drift, UniSpread, -1}};

constexpr int kMaxUnison = 7;
constexpr float kFmIndex = 2.0f;         // cycles of phase modulation at mod_level 1
constexpr float kDriftCents = 12.0f;     // at drift 1
constexpr double kMaxInc = 0.45;

struct Uni {
  double mainPh;
  double modPh;
  float drift;
  float driftTarget;
  float mul;        // main frequency multiplier (detune + drift)
  float gl, gr;
  float held;       // one-sample delay used by hard sync
  float pink0, pink1, pink2;
  int driftCount;
};

struct State {
  Uni u[kMaxUnison];
  int n;
  double inc, dinc;            // main base increment
  double ratio, dratio;        // mod / main frequency ratio (ratio mode)
  double fixedInc, dfixedInc;  // mod increment (fixed mode)
  float pw, dpw, mpw, dmpw, lvl, dlvl;
  int mainWave, modWave, config, mainUser, modUser, mainMip, modMip;
  bool fixed, sync, stereo, fresh;
  uint32_t rng;
  float dcX[2], dcY[2];  // DC blocker (hard sync makes asymmetric waves)
  float dcCoef;
};

size_t workFloats(double) { return 0; }

void noteOn(ModeVoiceState& ms, const ModeContext& ctx) {
  State& s = ms.as<State>();
  if (ctx.legato) return;
  s = State{};
  s.rng = ctx.seed ? ctx.seed : 1u;
  s.dcCoef = static_cast<float>(1.0 - 2.0 * kPi * 5.0 / ctx.sampleRate);  // ~5 Hz
  s.n = std::clamp(static_cast<int>(ctx.params[Unison]), 1, kMaxUnison);
  for (int k = 0; k < s.n; ++k) {
    Uni& u = s.u[k];
    // One oscillator starts at phase 0; unison voices start at random phases
    // so the stack does not sound like one loud flanged wave.
    u.mainPh = s.n > 1 ? (rngBi(s.rng) + 1.0) * 0.5 : 0.0;
    u.modPh = s.n > 1 ? (rngBi(s.rng) + 1.0) * 0.5 : 0.0;
    u.mul = 1.0f;
    u.driftCount = k * 3;
  }
  s.fresh = true;
}

void control(ModeVoiceState& ms, const ModeContext& ctx) {
  State& s = ms.as<State>();
  const float* p = ctx.params;
  const double sr = ctx.sampleRate;
  s.mainWave = static_cast<int>(p[MainWave]);
  s.modWave = static_cast<int>(p[ModWave]);
  s.config = static_cast<int>(p[Cfg]);
  s.mainUser = static_cast<int>(p[MainUser]);
  s.modUser = static_cast<int>(p[ModUser]);
  s.fixed = p[ModRatioMode] >= 0.5f;
  // Hard sync is not combined with the FM configuration (the reset would
  // fight the phase modulation); in FM the sync switch is ignored.
  s.sync = p[Sync] >= 0.5f && static_cast<int>(p[Cfg]) != kFm;

  const double incT = std::min(modeNoteToInc(ctx.pitch, sr), kMaxInc);
  const double det = std::exp2(p[ModDetune] / 1200.0);
  const double ratioT = p[ModRatio] * det;
  const double fixedT = std::min(p[ModFreq] * det / sr, kMaxInc);
  const float pwT = p[MainPw], mpwT = p[ModPw], lvlT = p[ModLevel];

  // Unison detune, spread and drift.
  const float drift = p[Drift];
  const float spread = p[UniSpread];
  const float norm = 1.0f / std::sqrt(static_cast<float>(s.n));
  s.stereo = s.n > 1 && spread > 0.0f;
  float maxMul = 1.0f;
  for (int k = 0; k < s.n; ++k) {
    Uni& u = s.u[k];
    if (drift > 0.0f) {
      if (--u.driftCount <= 0) {
        u.driftTarget = rngBi(s.rng) * kDriftCents;
        u.driftCount = 24 + static_cast<int>((rngBi(s.rng) + 1.0f) * 12.0f);
      }
      u.drift += (u.driftTarget - u.drift) * 0.04f;
    }
    const float pos = s.n > 1 ? 2.0f * k / (s.n - 1) - 1.0f : 0.0f;
    const float cents = pos * p[UniDetune] * 0.5f + u.drift * drift;
    u.mul = std::exp2(cents / 1200.0f);
    maxMul = std::max(maxMul, u.mul);
    float pl = 1.0f, pr = 1.0f;
    if (s.stereo) panGains(pos * spread, pl, pr);
    u.gl = pl * norm;
    u.gr = pr * norm;
  }
  // v0.96: SHAPE squeezes half the cycle: the user wave reads the mip level of
  // the steepest segment (1 at 50 %).
  auto squeeze = [](float s) { return s == 0.5f ? 1.0 : std::max(0.5 / s, 0.5 / (1.0 - s)); };
  s.mainMip = MipWave::levelFor(incT * maxMul * squeeze(pwT));
  s.modMip = MipWave::levelFor((s.fixed ? fixedT : incT * ratioT) * maxMul * squeeze(mpwT));

  const double inv = 1.0 / ctx.period;
  if (s.fresh) {
    s.inc = incT;
    s.ratio = ratioT;
    s.fixedInc = fixedT;
    s.pw = pwT;
    s.mpw = mpwT;
    s.lvl = lvlT;
    s.dinc = s.dratio = s.dfixedInc = 0.0;
    s.dpw = s.dmpw = s.dlvl = 0.0f;
    s.fresh = false;
  } else {
    s.dinc = (incT - s.inc) * inv;
    s.dratio = (ratioT - s.ratio) * inv;
    s.dfixedInc = (fixedT - s.fixedInc) * inv;
    s.dpw = static_cast<float>((pwT - s.pw) * inv);
    s.dmpw = static_cast<float>((mpwT - s.mpw) * inv);
    s.dlvl = static_cast<float>((lvlT - s.lvl) * inv);
  }
}

bool render(ModeVoiceState& ms, const PatchResources& res, float* l, float* r, int n) {
  State& s = ms.as<State>();
  const MipWave* mainUser = res.wave(s.mainUser);
  const MipWave* modUser = res.wave(s.modUser);
  const bool needMod = s.config != kSingle || s.sync;
  for (int i = 0; i < n; ++i) {
    float sl = 0.0f, sr = 0.0f;
    const double modBase = s.fixed ? s.fixedInc : s.inc * s.ratio;
    for (int k = 0; k < s.n; ++k) {
      Uni& u = s.u[k];
      const double mi = std::min(s.inc * u.mul, kMaxInc);
      // Mod oscillator (also the hard-sync master).
      float modOut = 0.0f;
      bool wrapped = false;
      double d = 0.0;
      if (needMod) {
        const double modInc = std::min(modBase * u.mul, kMaxInc);
        u.modPh += modInc;
        if (u.modPh >= 1.0) {
          u.modPh -= 1.0;
          wrapped = true;
          d = modInc > 0.0 ? u.modPh / modInc : 0.0;  // samples since the wrap
        }
        modOut = osc(s.modWave, u.modPh, modInc, s.mpw, modUser, s.modMip, s.rng, u);
      }
      // Main oscillator.
      const double prevPh = u.mainPh;
      u.mainPh += mi;
      if (u.mainPh >= 1.0) u.mainPh -= 1.0;
      float mainOut;
      if (s.sync && wrapped) {
        const double atWrap = frac(prevPh + mi * (1.0 - d));
        const float before = naive(s.mainWave, atWrap, s.pw, mainUser, s.mainMip);
        const float after = naive(s.mainWave, 0.0, s.pw, mainUser, s.mainMip);
        u.mainPh = mi * d;
        const float jump = after - before;
        mainOut = naive(s.mainWave, u.mainPh, s.pw, mainUser, s.mainMip) -
                  jump * 0.5f * static_cast<float>((1.0 - d) * (1.0 - d));
        u.held += jump * 0.5f * static_cast<float>(d * d);
      } else if (s.config == kFm) {
        const double ph = frac(u.mainPh + modOut * s.lvl * kFmIndex);
        mainOut = osc(s.mainWave, ph, mi, s.pw, mainUser, s.mainMip, s.rng, u);
      } else {
        mainOut = osc(s.mainWave, u.mainPh, mi, s.pw, mainUser, s.mainMip, s.rng, u);
      }
      if (s.sync) {
        // Hard sync outputs one sample late so the BLEP can correct the
        // sample before the reset as well.
        const float o = u.held;
        u.held = mainOut;
        mainOut = o;
      }
      float v;
      switch (s.config) {
        case kDouble: v = (mainOut + s.lvl * modOut) / (1.0f + s.lvl); break;
        case kRing: v = mainOut * ((1.0f - s.lvl) + s.lvl * modOut); break;
        default: v = mainOut; break;
      }
      sl += v * u.gl;
      sr += v * u.gr;
    }
    if (s.sync) {
      const float yl = sl - s.dcX[0] + s.dcCoef * s.dcY[0];
      s.dcX[0] = sl;
      s.dcY[0] = yl;
      sl = yl;
      const float yr = sr - s.dcX[1] + s.dcCoef * s.dcY[1];
      s.dcX[1] = sr;
      s.dcY[1] = yr;
      sr = yr;
    }
    l[i] = sl;
    if (s.stereo) r[i] = sr;
    s.inc += s.dinc;
    s.ratio += s.dratio;
    s.fixedInc += s.dfixedInc;
    s.pw += s.dpw;
    s.mpw += s.dmpw;
    s.lvl += s.dlvl;
  }
  return s.stereo;
}

// CPU cost (og_bench --calibrate on the CardputerZero, governor performance (1000 MHz), v0.98.2): per unison voice,
// plus the Mod oscillator when it is used.
float cpuCost(const float* p, const PatchResources*) {
  const int uni = std::clamp(static_cast<int>(p[Unison]), 1, kMaxUnison);
  const bool mod = static_cast<int>(p[Cfg]) != kSingle || p[Sync] >= 0.5f;
  // v0.96.1: SHAPE away from 50 % on a warped wave (cost::kShapeNs per
  // oscillator and unison voice; a SHAPE moved by the matrix is added by
  // estimateVoices()).
  auto shaped = [&](int wave, int pw) {
    const int w = static_cast<int>(p[wave]);
    return (w == kSaw || w == kTri || w == kSine || w == kUser) && p[pw] != 0.5f;
  };
  const float shape = (shaped(MainWave, MainPw) ? cost::kShapeNs : 0.0f) + (mod && shaped(ModWave, ModPw) ? cost::kShapeNs : 0.0f);
  return 99.3f + static_cast<float>(uni) * (75.8f + (mod ? 67.5f : 0.0f) + shape);
}

bool stereoOut(const float* p, const PatchResources*) { return static_cast<int>(p[Unison]) > 1 && p[UniSpread] > 0.0f; }

}  // namespace

extern const ModeOps kVaModeOps = {
    "va", &kLayout, cpuCost, true, workFloats, noteOn, control, render, stereoOut, nullptr,
};

}  // namespace og
