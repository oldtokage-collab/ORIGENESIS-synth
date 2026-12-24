// WEST (west coast synthesis) mode, SPEC 6.12 (v0.96.2, SPEC 19 #86).
//
//   MOD OSC --FM / AM--> PRIMARY OSC --> WAVEFOLDER --> LOW PASS GATE
//
// PRIMARY: SHAPE crossfades sine -> triangle -> saw (PolyBLAMP / PolyBLEP).
// MOD OSC: sine / triangle / saw / square at a ratio of the pitch or at a
// fixed frequency. FM is linear and through zero (the frequency itself is
// multiplied by 1 + 8 FM^2 x mod, so a slow MOD OSC bends the pitch); AM
// scales the level before the folder (1 at the top of the MOD wave).
// WAVEFOLDER: one memoryless curve - a triangle fold reflecting at +-1, at
// most STAGES reflections a side, flat beyond - fed with gain 1 + 12 FOLD and
// an offset SYMMETRY x min(1, 4 FOLD). Its output stays within +-1.
// Aliasing: oscillators and folder run 2x oversampled, the folder with first
// order antiderivative anti-aliasing (one closed-form antiderivative because
// the folder is a single curve); a half-band FIR brings it back.
// LOW PASS GATE: one vactrol-like level c in 0..1. It rises in about 1 ms
// towards OPEN + the strike pulse (STRIKE x velocity, 5 ms at note-on) and
// falls the slower the more it is closed. VCA: gain c^2; LPF: a 12 dB / oct
// low-pass from 30 Hz to 18 kHz; BOTH: that low-pass and gain c.
#include <algorithm>
#include <cmath>

#include "core/dsp_util.h"
#include "modes/mode.h"
#include "modes/va_osc.h"
#include "modes/west.h"

namespace og {
namespace {

using vaosc::polyBlamp;
using vaosc::polyBlep;

constexpr double kMaxInc = 0.45;
inline double wrap(double t) { return t >= 1.0 ? t - 1.0 : t; }  // t in [0, 2)

// 2^x for x in 0..10, within 0.3 % (the gate's cutoff; the library's float exp
// is slow on some targets).
inline float pow2(float x) {
  const int k = static_cast<int>(x);
  const float f = x - static_cast<float>(k);
  return static_cast<float>(1 << k) * (1.0f + f * (0.6565f + f * 0.3435f));
}
constexpr float kFoldGain = 12.0f;      // FOLD 1: gain 13 = six reflections of a full-scale wave
constexpr float kFmDepth = 8.0f;        // FM 1: the frequency swings +-8 times
constexpr float kPulseMs = 5.0f;        // the strike pulse
constexpr float kRiseMs = 1.0f;         // the gate's rise time constant
constexpr float kSlow = 3.0f;           // the fall is 1 + kSlow times slower when closed
// Time from c = 1 to c^2 = -60 dB in units of the fall's time constant:
// (1 + kSlow) ln(1 / c) - kSlow (1 - c) at c = 0.0316.
constexpr float kDecayUnits = 10.9f;
constexpr float kLpgLowHz = 30.0f, kLpgSpan = 600.0f;  // 30 Hz .. 18 kHz
constexpr int kLpgTick = 4;             // the low-pass coefficients: every 4 samples

const char* const kModWaveNames[4] = {"sine", "triangle", "saw", "square"};
const char* const kTrackNames[2] = {"ratio", "fixed"};
const char* const kLpgNames[3] = {"vca", "lpf", "both"};
enum ModWave { kMSine, kMTri, kMSaw, kMSquare };
enum Lpg { kVca, kLpf, kBoth };

enum P {
  Shape, Tune, Fine, MWave, Track, Ratio, Freq, Fm, Am, Fold, Sym, Stages, LpgMode, Strike, Decay, Open, kCount
};

const ParamDesc kParams[kCount] = {
    labelled(pFloat("shape", 0.0f, 1.0f, 0.0f), "SHAPE", ParamUnit::None, 0.01f, 0.1f),
    labelled(pInt("tune", -24.0f, 24.0f, 0.0f), "TUNE", ParamUnit::Semi),
    labelled(pFloat("fine", -100.0f, 100.0f, 0.0f), "FINE", ParamUnit::Cent, 1.0f, 10.0f),
    labelled(pEnum("mod_wave", kModWaveNames, 4, kMSine, true), "MOD WAVE"),
    labelled(pEnum("mod_track", kTrackNames, 2, 0), "TRACK"),
    labelled(pFloat("mod_ratio", 0.125f, 16.0f, 2.0f, ParamScale::Log, 3.0f, true), "RATIO", ParamUnit::Ratio, 0.01f, 0.5f),
    labelled(pFloat("mod_freq", 0.1f, 2000.0f, 2.0f, ParamScale::Log, 4.0f, true), "FREQ", ParamUnit::Hz),
    labelled(pFloat("fm", 0.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f, true), "FM", ParamUnit::None, 0.01f, 0.1f),
    labelled(pFloat("am", 0.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f), "AM", ParamUnit::None, 0.01f, 0.1f),
    labelled(pFloat("fold", 0.0f, 1.0f, 0.35f, ParamScale::Linear, 1.0f, true), "FOLD", ParamUnit::None, 0.01f, 0.1f),
    labelled(pFloat("symmetry", -1.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f, true), "SYMMETRY", ParamUnit::None, 0.01f, 0.1f),
    labelled(pInt("stages", 1.0f, 6.0f, 4.0f), "STAGES"),
    labelled(pEnum("lpg_mode", kLpgNames, 3, kBoth, true), "LPG MODE"),
    labelled(pFloat("strike", 0.0f, 1.0f, 0.5f), "STRIKE", ParamUnit::None, 0.01f, 0.1f),
    labelled(pFloat("decay_ms", 20.0f, 3000.0f, 400.0f, ParamScale::Log), "DECAY", ParamUnit::Ms),
    labelled(pFloat("open", 0.0f, 1.0f, 0.5f, ParamScale::Linear, 1.0f), "OPEN", ParamUnit::None, 0.01f, 0.1f),
};

// mode1 = FOLD, mode2 = SYMMETRY, mode3 = FM, mode4 = MOD RATIO (MOD FREQ
// with TRACK FIXED), mode5 = OPEN, mode6 = AM.
const ParamLayout kLayout = {kParams, kCount, {Fold, Sym, Fm, Ratio, Open, Am, -1, -1, -1}, 3, Freq, Track};

// The half-band low-pass of the 2:1 decimation: 4 kHalfPairs - 1 taps, Kaiser
// window (beta 7, about 72 dB); the odd taps and the centre 0.5 are the only
// non-zero ones. 63 taps: flat to 20.5 kHz, the stop band from 27.5 kHz (the
// part between folds above 20.5 kHz only).
constexpr int kHalfPairs = 16;  // a power of two
struct HalfTaps {
  float c[kHalfPairs];
  HalfTaps() {
    auto i0 = [](double x) {
      double s = 1.0, t = 1.0;
      for (int k = 1; k < 30; ++k) {
        t *= (x / (2.0 * k)) * (x / (2.0 * k));
        s += t;
      }
      return s;
    };
    const double beta = 7.0;
    double sum = 0.0, h[kHalfPairs];
    for (int p = 0; p < kHalfPairs; ++p) {
      const int j = 2 * p + 1;
      const double r = j / (2.0 * kHalfPairs);
      h[p] = ((p & 1) ? -1.0 : 1.0) / (kPi * j) * i0(beta * std::sqrt(1.0 - r * r)) / i0(beta);
      sum += 2.0 * h[p];
    }
    for (int p = 0; p < kHalfPairs; ++p) c[p] = static_cast<float>(h[p] * 0.5 / sum);  // DC gain 1
  }
};
const HalfTaps kHalf;

struct Half {
  float ev[4 * kHalfPairs];  // the even samples, written twice: the last 2 kHalfPairs are contiguous
  float od[kHalfPairs];
  int i;
  // `o` then `e`: two input samples in time order; returns one output.
  inline float push(float o, float e) {
    constexpr int n = 2 * kHalfPairs, mo = kHalfPairs - 1;
    const int j = i & (n - 1);
    ev[j] = ev[j + n] = e;
    od[i & mo] = o;
    const float* newest = ev + j + n;  // newest[-d]: the even sample d steps back, d < n
    const float* a = newest - kHalfPairs;      // going back
    const float* b = newest - (kHalfPairs - 1);  // going forward
    // Four sums side by side (one chain of 16 additions would wait on itself).
    float s0 = 0.5f * od[(i - mo) & mo], s1 = 0.0f, s2 = 0.0f, s3 = 0.0f;
    for (int p = 0; p < kHalfPairs; p += 4) {
      s0 += kHalf.c[p] * (a[-p] + b[p]);
      s1 += kHalf.c[p + 1] * (a[-p - 1] + b[p + 1]);
      s2 += kHalf.c[p + 2] * (a[-p - 2] + b[p + 2]);
      s3 += kHalf.c[p + 3] * (a[-p - 3] + b[p + 3]);
    }
    ++i;
    return (s0 + s1) + (s2 + s3);
  }
};

struct State {
  double phP, phM;
  double incP, dincP, incM, dincM;  // cycles per output sample, ramped
  double u1, f1;                    // ADAA: the folder's last input and antiderivative
  double limit;                     // 2 STAGES + 1
  float top;                        // the folder's value at +limit
  float fm, dfm, am, dam, gain, dgain, off, doff, shape, dshape;
  Half h0, h1;
  float dcX, dcY, dcR;
  // Low pass gate
  float c, open, dopen, pulse, rise, fall;
  float ic1, ic2, a1, a2, a3;
  int pulseLeft, tick, sinceStrike;
  int modWave, lpg;
  float sr;
  bool fresh;
};

int gOversample = 2;
bool gAdaa = true;

inline float modOsc(int wave, double ph, double inc) {
  switch (wave) {
    case kMTri: {
      const double t = wrap(ph + 0.25);
      const float v = static_cast<float>(t < 0.5 ? 4.0 * t - 1.0 : 3.0 - 4.0 * t);
      return v + static_cast<float>(4.0 * inc) * (polyBlamp(t, inc) - polyBlamp(wrap(t + 0.5), inc));
    }
    case kMSaw: {
      const double t = wrap(ph + 0.5);
      return static_cast<float>(2.0 * t - 1.0) - polyBlep(t, inc);
    }
    case kMSquare: return (ph < 0.5 ? 1.0f : -1.0f) + polyBlep(ph, inc) - polyBlep(wrap(ph + 0.5), inc);
    default: return sineLookup(ph);
  }
}

// The primary wave at `ph`, `dt` = |phase step| (the phase may run backwards
// with through-zero FM; the corrections are symmetric in the phase). All three
// waves cross zero upwards at phase 0, so the crossfade keeps the fundamental.
inline float primary(double ph, double dt, float shape) {
  if (shape <= 0.0f) return sineLookup(ph);
  const double t = wrap(ph + 0.25);
  const float tri = static_cast<float>(t < 0.5 ? 4.0 * t - 1.0 : 3.0 - 4.0 * t) +
                    static_cast<float>(4.0 * dt) * (polyBlamp(t, dt) - polyBlamp(wrap(t + 0.5), dt));
  if (shape < 0.5f) {
    const float a = shape * 2.0f;
    return sineLookup(ph) * (1.0f - a) + tri * a;
  }
  const double w = wrap(ph + 0.5);
  const float saw = static_cast<float>(2.0 * w - 1.0) - polyBlep(w, dt);
  const float b = shape * 2.0f - 1.0f;
  return tri * (1.0f - b) + saw * b;
}

// The triangle fold (period 4, reflecting at +-1) and its antiderivative.
inline double fold(double u, double limit) {
  u = u > limit ? limit : (u < -limit ? -limit : u);
  double v = (u + 1.0) * 0.25 + 4.0;  // > 0 (|u| <= 13)
  v = (v - static_cast<int>(v)) * 4.0 - 1.0;
  return v <= 1.0 ? v : 2.0 - v;
}
inline double foldInt(double u, double limit, double top) {
  if (u > limit) return 0.5 + top * (u - limit);
  if (u < -limit) return 0.5 - top * (u + limit);
  double v = (u + 1.0) * 0.25 + 4.0;
  v = (v - static_cast<int>(v)) * 4.0 - 1.0;
  return v <= 1.0 ? 0.5 * v * v : 2.0 * v - 0.5 * v * v - 1.0;
}

size_t noWork(double) { return 0; }

void noteOn(ModeVoiceState& ms, const ModeContext& ctx) {
  State& s = ms.as<State>();
  if (!ctx.legato) {
    s = State{};
    s.fresh = true;
  }
  // The strike (also on a mono retrigger, on top of where the gate is).
  const float hit = ctx.params[Strike] * ctx.velocity;
  if (hit > 0.0f) {
    s.pulse = std::min(hit, 1.0f);
    s.pulseLeft = static_cast<int>(kPulseMs * 0.001 * ctx.sampleRate);
  }
  s.sinceStrike = 0;
}

void control(ModeVoiceState& ms, const ModeContext& ctx) {
  State& s = ms.as<State>();
  const float* p = ctx.params;
  const double sr = ctx.sampleRate;
  const double incP = std::min(modeNoteToInc(ctx.pitch + p[Tune] + p[Fine] / 100.0, sr), kMaxInc);
  const double incM =
      std::min(p[Track] >= 0.5f ? static_cast<double>(p[Freq]) / sr : incP * static_cast<double>(p[Ratio]), kMaxInc);
  const float fm = kFmDepth * p[Fm] * p[Fm];
  const float gain = 1.0f + kFoldGain * p[Fold];
  const float off = p[Sym] * std::min(1.0f, 4.0f * p[Fold]);
  const int stages = std::clamp(static_cast<int>(p[Stages]), 1, 6);
  s.limit = 2.0 * stages + 1.0;
  s.top = (stages & 1) ? -1.0f : 1.0f;
  s.modWave = static_cast<int>(p[MWave]);
  s.lpg = static_cast<int>(p[LpgMode]);
  if (s.sr != static_cast<float>(sr)) {  // once per note
    s.sr = static_cast<float>(sr);
    s.dcR = 1.0f - static_cast<float>(kTwoPi * 10.0 / sr);
    s.rise = 1.0f - std::exp(-1.0f / (kRiseMs * 0.001f * s.sr));
  }
  s.fall = kDecayUnits / (p[Decay] * 0.001f * s.sr);
  if (s.fresh) {
    s.incP = incP;
    s.incM = incM;
    s.fm = fm;
    s.am = p[Am];
    s.gain = gain;
    s.off = off;
    s.shape = p[Shape];
    s.open = p[Open];
    s.dincP = s.dincM = 0.0;
    s.dfm = s.dam = s.dgain = s.doff = s.dshape = s.dopen = 0.0f;
    s.fresh = false;
    return;
  }
  const double inv = 1.0 / ctx.period;
  const float invF = static_cast<float>(inv);
  s.dincP = (incP - s.incP) * inv;
  s.dincM = (incM - s.incM) * inv;
  s.dfm = (fm - s.fm) * invF;
  s.dam = (p[Am] - s.am) * invF;
  s.dgain = (gain - s.gain) * invF;
  s.doff = (off - s.off) * invF;
  s.dshape = (p[Shape] - s.shape) * invF;
  s.dopen = (p[Open] - s.open) * invF;
}

template <int OS, bool ADAA>
void renderT(State& state, float* l, int n) {
  // A local copy: the compiler keeps it in registers (writes to `l` could
  // alias the state otherwise).
  State s = state;
  const bool useMod = s.fm != 0.0f || s.dfm != 0.0f || s.am != 0.0f || s.dam != 0.0f;
  const double limit = s.limit, top = s.top;
  const double osInv = 1.0 / OS;
  for (int i = 0; i < n; ++i) {
    const double incP = s.incP * osInv, incM = s.incM * osInv;
    const float shape = std::clamp(s.shape, 0.0f, 1.0f);
    float os[4];
    for (int k = 0; k < OS; ++k) {
      s.phM += incM;
      if (s.phM >= 1.0) s.phM -= 1.0;
      const float m = useMod ? modOsc(s.modWave, s.phM, incM) : 0.0f;
      double inc = incP * (1.0 + static_cast<double>(s.fm * m));
      inc = inc > kMaxInc ? kMaxInc : (inc < -kMaxInc ? -kMaxInc : inc);
      s.phP += inc;
      if (s.phP >= 1.0) s.phP -= 1.0;
      else if (s.phP < 0.0) s.phP += 1.0;
      const float x = primary(s.phP, std::fabs(inc), shape) * (1.0f - s.am * (1.0f - m) * 0.5f);
      const double u = static_cast<double>(s.gain) * x + s.off;
      if (ADAA) {
        const double f = foldInt(u, limit, top);
        const double du = u - s.u1;
        os[k] = static_cast<float>(std::fabs(du) > 1e-6 ? (f - s.f1) / du : fold(0.5 * (u + s.u1), limit));
        s.u1 = u;
        s.f1 = f;
      } else {
        os[k] = static_cast<float>(fold(u, limit));
      }
    }
    float v;
    if (OS == 1) v = os[0];
    else if (OS == 2) v = s.h0.push(os[0], os[1]);
    else {
      const float a = s.h1.push(os[0], os[1]);
      v = s.h0.push(a, s.h1.push(os[2], os[3]));
    }
    // The DC an offset fold makes (10 Hz high-pass).
    const float y = v - s.dcX + s.dcR * s.dcY;
    s.dcX = v;
    s.dcY = y;

    // Low pass gate.
    float d = s.open;
    if (s.pulseLeft > 0) {
      d += s.pulse;
      --s.pulseLeft;
    }
    d = d > 1.0f ? 1.0f : (d < 0.0f ? 0.0f : d);
    if (d > s.c) s.c += (d - s.c) * s.rise;
    else s.c += (d - s.c) * s.fall / (1.0f + kSlow * (1.0f - s.c));
    if (s.c < 1e-6f && d <= 0.0f) s.c = 0.0f;
    float out = y;
    if (s.lpg != kVca) {
      if ((s.tick & (kLpgTick - 1)) == 0) {
        const float fc = std::min(kLpgLowHz * pow2(s.c * 9.2288187f), 0.45f * s.sr);  // 600^c
        const float x = static_cast<float>(kPi) * fc / s.sr, x2 = x * x;  // <= 1.42
        const float g = x * (15.0f - x2) / (15.0f - 6.0f * x2);                // tan x within 3 %
        s.a1 = 1.0f / (1.0f + g * (g + 1.4142136f));
        s.a2 = g * s.a1;
        s.a3 = g * s.a2;
      }
      const float v3 = y - s.ic2;
      const float v1 = s.a1 * s.ic1 + s.a2 * v3;
      const float v2 = s.ic2 + s.a2 * s.ic1 + s.a3 * v3;
      s.ic1 = 2.0f * v1 - s.ic1;
      s.ic2 = 2.0f * v2 - s.ic2;
      out = s.lpg == kBoth ? v2 * s.c : v2;
    } else {
      out = y * s.c * s.c;
    }
    ++s.tick;
    l[i] = out;

    s.incP += s.dincP;
    s.incM += s.dincM;
    s.fm += s.dfm;
    s.am += s.dam;
    s.gain += s.dgain;
    s.off += s.doff;
    s.shape += s.dshape;
    s.open += s.dopen;
  }
  if (s.sinceStrike < (1 << 30)) s.sinceStrike += n;
  state = s;
}

bool render(ModeVoiceState& ms, const PatchResources&, float* l, float*, int n) {
  State& s = ms.as<State>();
  if (gOversample == 2 && gAdaa) renderT<2, true>(s, l, n);  // the product
  else if (gOversample == 1) gAdaa ? renderT<1, true>(s, l, n) : renderT<1, false>(s, l, n);
  else if (gOversample == 2) renderT<2, false>(s, l, n);
  else gAdaa ? renderT<4, true>(s, l, n) : renderT<4, false>(s, l, n);
  return false;
}

// og_bench: see docs/benchmarks.md (v0.96.2).
float cpuCost(const float* p, const PatchResources*) {
  const bool mod = p[Fm] > 0.0f || p[Am] > 0.0f;
  return kWestBaseNs + (mod ? kWestModNs : 0.0f) + (p[Shape] > 0.0f ? kWestShapeNs : 0.0f);
}

bool stereoOut(const float*, const PatchResources*) { return false; }

void display(const ModeVoiceState& ms, const float*, const PatchResources&, ModeDisplay& out) {
  const State& s = ms.as<State>();
  out.value = s.c;                                                  // the gate now
  out.value2 = s.sr > 0.0f ? static_cast<float>(s.sinceStrike) / s.sr : 0.0f;  // seconds since the strike
}

}  // namespace

void westSetQuality(int oversample, bool adaa) {
  gOversample = oversample == 1 || oversample == 4 ? oversample : 2;
  gAdaa = adaa;
}

float westFold(float x, float fold, float symmetry, int stages) {
  const int st = std::clamp(stages, 1, 6);
  return static_cast<float>(og::fold(static_cast<double>(1.0f + kFoldGain * fold) * x + symmetry * std::min(1.0f, 4.0f * fold),
                                     2.0 * st + 1.0));
}

float westGateFall(float c, float open, float seconds, float decayMs, int steps) {
  // The gate's level `seconds` after it stood at c, falling towards `open`.
  const float tau = decayMs * 0.001f / kDecayUnits;
  const float dt = seconds / steps;
  for (int i = 0; i < steps; ++i) c -= (c - open) * dt / (tau * (1.0f + kSlow * (1.0f - c)));
  return std::max(c, open);
}

extern const ModeOps kWestModeOps = {
    "west", &kLayout, cpuCost, true, noWork, noteOn, control, render, stereoOut, display,
};

}  // namespace og
