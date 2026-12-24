// Formant slot: three parallel band-pass filters that morph between the
// vowels a / e / i / o / u (SPEC 5.3).
#include <algorithm>
#include <cmath>
#include <complex>

#include "core/dsp_util.h"
#include "proc/proc.h"

namespace og {
namespace {

enum P { Vowel, Shift, Reso, Mix, kCount };
const ParamDesc kParams[kCount] = {
    pFloat("vowel", 0.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f),
    pFloat("shift", -12.0f, 12.0f, 0.0f, ParamScale::Linear, 12.0f),
    pFloat("reso", 0.0f, 1.0f, 0.5f, ParamScale::Linear, 1.0f),
    pFloat("mix", 0.0f, 1.0f, 1.0f, ParamScale::Linear, 1.0f),
};
const ParamLayout kLayout = {kParams, kCount, {Vowel, Shift, Reso, Mix, -1, -1, -1, -1, -1}};

// Formant frequencies (Hz) and gains (dB), adult voice: a e i o u.
const float kFreq[5][3] = {
    {700, 1220, 2600}, {400, 1700, 2600}, {280, 2250, 2900}, {450, 800, 2830}, {325, 700, 2530}};
const float kGainDb[5][3] = {{0, -5, -12}, {0, -9, -12}, {0, -12, -14}, {0, -6, -18}, {0, -12, -24}};
const float kBandwidth[3] = {80.0f, 100.0f, 130.0f};

struct Band {
  float ic1, ic2;
};

struct Coef {
  float a1, a2, a3, k, gain;
};

struct State {
  Band b[2][3];
  Coef c[3], dc[3];  // current and per-sample change (coefficients are ramped)
  float mix, dmix;
  bool fresh;
};

size_t workFloats(double) { return 0; }

void reset(ProcState& ps, const ProcContext&) {
  State& s = ps.as<State>();
  s = State{};
  s.fresh = true;
}

void control(ProcState& ps, const ProcContext& ctx) {
  State& s = ps.as<State>();
  const float* p = ctx.params;
  const float v = clampf(p[Vowel], 0.0f, 1.0f) * 4.0f;
  const int a = std::min(static_cast<int>(v), 3);
  const float t = v - static_cast<float>(a);
  const float shift = std::exp2(p[Shift] / 12.0f);
  const float bwScale = 1.6f - 1.3f * p[Reso];
  const float inv = 1.0f / static_cast<float>(ctx.period);
  for (int f = 0; f < 3; ++f) {
    const float hz = std::min((kFreq[a][f] + (kFreq[a + 1][f] - kFreq[a][f]) * t) * shift,
                              static_cast<float>(ctx.sampleRate) * 0.45f);
    const float db = kGainDb[a][f] + (kGainDb[a + 1][f] - kGainDb[a][f]) * t;
    const float q = hz / (kBandwidth[f] * bwScale);
    Coef c;
    const float g = static_cast<float>(std::tan(kPi * hz / ctx.sampleRate));
    c.k = 1.0f / std::max(q, 0.5f);
    c.a1 = 1.0f / (1.0f + g * (g + c.k));
    c.a2 = g * c.a1;
    c.a3 = g * c.a2;
    c.gain = dbToGain(db);
    if (s.fresh) {
      s.c[f] = c;
      s.dc[f] = Coef{};
    } else {
      s.dc[f] = Coef{(c.a1 - s.c[f].a1) * inv, (c.a2 - s.c[f].a2) * inv, (c.a3 - s.c[f].a3) * inv,
                     (c.k - s.c[f].k) * inv, (c.gain - s.c[f].gain) * inv};
    }
  }
  if (s.fresh) {
    s.mix = p[Mix];
    s.dmix = 0.0f;
  } else {
    s.dmix = (p[Mix] - s.mix) * inv;
  }
  s.fresh = false;
}

void process(ProcState& ps, const PatchResources&, float* l, float* r, int n) {
  State& s = ps.as<State>();
  const int chans = r ? 2 : 1;
  float* io[2] = {l, r};
  Coef start[3];
  for (int f = 0; f < 3; ++f) start[f] = s.c[f];
  const float mix0 = s.mix;
  for (int ch = 0; ch < chans; ++ch) {
    float* x = io[ch];
    Coef c[3] = {start[0], start[1], start[2]};
    float mix = mix0;
    for (int i = 0; i < n; ++i) {
      const float in = x[i];
      float sum = 0.0f;
      for (int f = 0; f < 3; ++f) {
        Band& b = s.b[ch][f];
        const float v3 = in - b.ic2;
        const float v1 = c[f].a1 * b.ic1 + c[f].a2 * v3;
        const float v2 = b.ic2 + c[f].a2 * b.ic1 + c[f].a3 * v3;
        b.ic1 = 2.0f * v1 - b.ic1;
        b.ic2 = 2.0f * v2 - b.ic2;
        sum += c[f].k * v1 * c[f].gain;
        c[f].a1 += s.dc[f].a1;
        c[f].a2 += s.dc[f].a2;
        c[f].a3 += s.dc[f].a3;
        c[f].k += s.dc[f].k;
        c[f].gain += s.dc[f].gain;
      }
      x[i] = in + mix * (sum - in);
      mix += s.dmix;
    }
    if (ch == chans - 1) {
      for (int f = 0; f < 3; ++f) s.c[f] = c[f];
      s.mix = mix;
    }
  }
}

// CPU cost (og_bench --calibrate on the CardputerZero, governor performance (1000 MHz), v0.98.2).
float cpuCost(const float*) { return 115.9f; }

// The screen's curve (v0.91): the three band-passes (the same coefficients
// as control(), as analog prototypes) summed, mixed with the dry signal.
float responseDb(const float* p, double hz, double sr, double) {
  const float v = clampf(p[Vowel], 0.0f, 1.0f) * 4.0f;
  const int a = std::min(static_cast<int>(v), 3);
  const float t = v - static_cast<float>(a);
  const float shift = std::exp2(p[Shift] / 12.0f);
  const float bwScale = 1.6f - 1.3f * p[Reso];
  const double wx = std::tan(kPi * std::min(hz, sr * 0.499) / sr);
  std::complex<double> sum = 0.0;
  for (int f = 0; f < 3; ++f) {
    const float fhz = std::min((kFreq[a][f] + (kFreq[a + 1][f] - kFreq[a][f]) * t) * shift,
                               static_cast<float>(sr) * 0.45f);
    const float db = kGainDb[a][f] + (kGainDb[a + 1][f] - kGainDb[a][f]) * t;
    const double k = 1.0 / std::max(fhz / (kBandwidth[f] * bwScale), 0.5f);
    const std::complex<double> s(0.0, wx / std::tan(kPi * fhz / sr));
    sum += k * s / (s * s + k * s + 1.0) * static_cast<double>(dbToGain(db));
  }
  const std::complex<double> h = 1.0 + static_cast<double>(p[Mix]) * (sum - 1.0);
  return static_cast<float>(20.0 * std::log10(std::max(std::abs(h), 1e-6)));
}

}  // namespace

extern const ProcOps kFormantProcOps = {"formant", &kLayout, workFloats, reset, control, process, cpuCost,
                                        responseDb, nullptr, nullptr};

}  // namespace og
