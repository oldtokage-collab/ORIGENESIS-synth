// Ring modulator and wave shaper slots (SPEC 5.3).
//
// Ring: internal oscillator (sine / triangle / saw / square, or a shared
// wave table), at a ratio of the note pitch or a fixed frequency.
// Shaper: transfer curve taken from a shared wave table (SPEC 7.4); without
// a table, the built-in soft clip curve. A DC blocker follows the curve.
#include <algorithm>
#include <cmath>

#include "core/dsp_util.h"
#include "proc/proc.h"

namespace og {
namespace {

// --- Ring -------------------------------------------------------------------

enum RingWave { RSine, RTri, RSaw, RSquare, RUser, kRingWaveCount };
const char* const kRingWaveNames[kRingWaveCount] = {"sine", "triangle", "saw", "square", "user"};
const char* const kFreqModeNames[2] = {"ratio", "fixed"};
enum RP { RWaveP, RUserP, RFreqMode, RRatio, RFreq, RMix, kRingCount };
const ParamDesc kRingParams[kRingCount] = {
    pEnum("wave", kRingWaveNames, kRingWaveCount, RSine),
    pWaveRef("user"),
    pEnum("freq_mode", kFreqModeNames, 2, 0),
    pFloat("ratio", 0.125f, 16.0f, 1.5f, ParamScale::Log, 4.0f),
    pFloat("freq", 1.0f, 20000.0f, 440.0f, ParamScale::Log, 4.0f),
    pFloat("mix", 0.0f, 1.0f, 1.0f, ParamScale::Linear, 1.0f),
};
const ParamLayout kRingLayout = {kRingParams, kRingCount, {RRatio, RFreq, RMix, -1, -1, -1, -1, -1, -1}};

struct RingState {
  double ph, inc, dinc;
  float mix, dmix;
  int wave, user, mip;
  bool fresh;
};

size_t noWork(double) { return 0; }

void ringReset(ProcState& ps, const ProcContext&) {
  RingState& s = ps.as<RingState>();
  s = RingState{};
  s.fresh = true;
}

void ringControl(ProcState& ps, const ProcContext& ctx) {
  RingState& s = ps.as<RingState>();
  const float* p = ctx.params;
  s.wave = static_cast<int>(p[RWaveP]);
  s.user = static_cast<int>(p[RUserP]);
  const double hz = p[RFreqMode] >= 0.5f
                        ? p[RFreq]
                        : 440.0 * std::exp2((ctx.pitch - 69.0) / 12.0) * p[RRatio];
  const double incT = std::min(hz / ctx.sampleRate, 0.49);
  s.mip = MipWave::levelFor(incT);
  const double inv = 1.0 / ctx.period;
  if (s.fresh) {
    s.inc = incT;
    s.mix = p[RMix];
    s.dinc = 0.0;
    s.dmix = 0.0f;
    s.fresh = false;
  } else {
    s.dinc = (incT - s.inc) * inv;
    s.dmix = static_cast<float>((p[RMix] - s.mix) * inv);
  }
}

void ringProcess(ProcState& ps, const PatchResources& res, float* l, float* r, int n) {
  RingState& s = ps.as<RingState>();
  const WaveLibrary& lib = waveLibrary();
  const MipWave* w = nullptr;
  switch (s.wave) {
    case RTri: w = &lib.builtin[1]; break;
    case RSaw: w = &lib.builtin[2]; break;
    case RSquare: w = &lib.builtin[3]; break;
    case RUser: w = res.wave(s.user); break;
    default: break;
  }
  if (!w) w = &lib.sine;
  for (int i = 0; i < n; ++i) {
    const float o = w->read(s.mip, s.ph);
    const float g = (1.0f - s.mix) + s.mix * o;
    l[i] *= g;
    if (r) r[i] *= g;
    s.ph += s.inc;
    s.ph -= static_cast<double>(static_cast<int>(s.ph));
    s.inc += s.dinc;
    s.mix += s.dmix;
  }
}

// --- Shaper -----------------------------------------------------------------

enum SP { SWave, SDrive, SBias, SMix, kShaperCount };
const ParamDesc kShaperParams[kShaperCount] = {
    pWaveRef("wave"),
    pFloat("drive", 0.0f, 1.0f, 0.3f, ParamScale::Linear, 1.0f),
    pFloat("bias", -1.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f),
    pFloat("mix", 0.0f, 1.0f, 1.0f, ParamScale::Linear, 1.0f),
};
const ParamLayout kShaperLayout = {
    kShaperParams, kShaperCount, {SDrive, SBias, SMix, -1, -1, -1, -1, -1, -1}};

struct ShaperState {
  float gain, dgain, bias, dbias, mix, dmix;
  float dcx[2], dcy[2];  // DC blocker
  float dcCoef;
  int wave;
  bool fresh;
};

void shaperReset(ProcState& ps, const ProcContext& ctx) {
  ShaperState& s = ps.as<ShaperState>();
  s = ShaperState{};
  s.dcCoef = static_cast<float>(1.0 - 2.0 * kPi * 10.0 / ctx.sampleRate);  // ~10 Hz
  s.fresh = true;
}

void shaperControl(ProcState& ps, const ProcContext& ctx) {
  ShaperState& s = ps.as<ShaperState>();
  const float* p = ctx.params;
  s.wave = static_cast<int>(p[SWave]);
  const float gT = 1.0f + 15.0f * p[SDrive];
  const float inv = 1.0f / static_cast<float>(ctx.period);
  if (s.fresh) {
    s.gain = gT;
    s.bias = p[SBias];
    s.mix = p[SMix];
    s.dgain = s.dbias = s.dmix = 0.0f;
    s.fresh = false;
  } else {
    s.dgain = (gT - s.gain) * inv;
    s.dbias = (p[SBias] - s.bias) * inv;
    s.dmix = (p[SMix] - s.mix) * inv;
  }
}

inline float curveRead(const float* t, float x) {
  // x in -1..1 -> table index 0..kWaveSize-1, clamped (not wrapped).
  float idx = (clampf(x, -1.0f, 1.0f) + 1.0f) * 0.5f * static_cast<float>(kWaveSize - 1);
  const int i = std::min(static_cast<int>(idx), kWaveSize - 2);
  const float f = idx - static_cast<float>(i);
  return t[i] + (t[i + 1] - t[i]) * f;
}

void shaperProcess(ProcState& ps, const PatchResources& res, float* l, float* r, int n) {
  ShaperState& s = ps.as<ShaperState>();
  const MipWave* w = res.wave(s.wave);
  const float* curve = w ? w->raw() : waveLibrary().builtin[5].raw();  // soft_clip
  const int chans = r ? 2 : 1;
  float* io[2] = {l, r};
  const float g0 = s.gain, b0 = s.bias, m0 = s.mix;
  for (int c = 0; c < chans; ++c) {
    float* x = io[c];
    float g = g0, b = b0, m = m0;
    float px = s.dcx[c], py = s.dcy[c];
    for (int i = 0; i < n; ++i) {
      const float shaped = curveRead(curve, x[i] * g + b);
      // DC blocker (the bias and asymmetric curves add DC).
      const float y = shaped - px + s.dcCoef * py;
      px = shaped;
      py = y;
      x[i] = x[i] + m * (y - x[i]);
      g += s.dgain;
      b += s.dbias;
      m += s.dmix;
    }
    s.dcx[c] = px;
    s.dcy[c] = py;
    if (c == chans - 1) {
      s.gain = g;
      s.bias = b;
      s.mix = m;
    }
  }
}

// --- Off / pass-through -------------------------------------------------------

const ParamLayout kEmptyLayout = {nullptr, 0, {-1, -1, -1, -1, -1, -1, -1, -1, -1}};
void noReset(ProcState&, const ProcContext&) {}
void noControl(ProcState&, const ProcContext&) {}
void noProcess(ProcState&, const PatchResources&, float*, float*, int) {}

// The screen's curves (v0.91).
float ringShape(const float* p, const PatchResources& res, float x) {
  const WaveLibrary& lib = waveLibrary();
  const MipWave* w = nullptr;
  switch (static_cast<int>(p[RWaveP])) {
    case RTri: w = &lib.builtin[1]; break;
    case RSaw: w = &lib.builtin[2]; break;
    case RSquare: w = &lib.builtin[3]; break;
    case RUser: w = res.wave(static_cast<int>(p[RUserP])); break;
    default: break;
  }
  if (!w) w = &lib.sine;
  return (1.0f - p[RMix]) + p[RMix] * w->readRaw(static_cast<double>(x));
}

float shaperShape(const float* p, const PatchResources& res, float x) {
  const MipWave* w = res.wave(static_cast<int>(p[SWave]));
  const float* curve = w ? w->raw() : waveLibrary().builtin[5].raw();
  const float shaped = curveRead(curve, x * (1.0f + 15.0f * p[SDrive]) + p[SBias]);
  return x + p[SMix] * (shaped - x);
}

// CPU costs (og_bench --calibrate on the CardputerZero, governor performance (1000 MHz), v0.98.2).
float ringCost(const float*) { return 71.3f; }
float shaperCost(const float*) { return 86.3f; }
float offCost(const float*) { return 0.0f; }

}  // namespace

extern const ProcOps kRingProcOps = {"ring", &kRingLayout, noWork, ringReset, ringControl, ringProcess, ringCost,
                                     nullptr, ringShape, nullptr};
extern const ProcOps kShaperProcOps = {"shaper", &kShaperLayout, noWork, shaperReset, shaperControl,
                                       shaperProcess, shaperCost, nullptr, shaperShape, nullptr};
extern const ProcOps kOffProcOps = {"off", &kEmptyLayout, noWork, noReset, noControl, noProcess, offCost,
                                    nullptr, nullptr, nullptr};
}  // namespace og
