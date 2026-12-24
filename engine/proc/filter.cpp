// Filter slot: TPT state-variable filter LP / HP / BP / Notch at 12 or
// 24 dB/oct, and a zero-delay-feedback ladder LP24 (SPEC 5.3). Linear unless
// `drive` is raised (drive 0 is an exact bypass of the saturation).
#include <algorithm>
#include <cmath>
#include <complex>

#include "core/dsp_util.h"
#include "proc/proc.h"

namespace og {
namespace {

enum Type { LP12, HP12, BP12, Notch12, LP24, HP24, BP24, Notch24, Ladder24, kTypeCount };
const char* const kTypeNames[kTypeCount] = {"lp12", "hp12", "bp12", "notch12", "lp24",
                                            "hp24", "bp24", "notch24", "ladder24"};
enum P { FType, Cutoff, Reso, Keytrack, Drive, kCount };

const ParamDesc kParams[kCount] = {
    pEnum("filter_type", kTypeNames, kTypeCount, LP24),
    pFloat("cutoff", 20.0f, 20000.0f, 2000.0f, ParamScale::Log, 8.0f, true),
    pFloat("reso", 0.0f, 1.0f, 0.2f, ParamScale::Linear, 1.0f),
    pFloat("keytrack", 0.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f),
    pFloat("drive", 0.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f),
};
const ParamLayout kLayout = {kParams, kCount, {Cutoff, Reso, Drive, Keytrack, -1, -1, -1, -1, -1}};

struct Svf {
  float ic1, ic2;
};

struct State {
  Svf a[2], b[2];       // [channel]: stage 1 and 2
  float lad[2][4];      // ladder stages
  float g, dg;          // tan(pi fc / fs), ramped per sample
  float k;              // SVF damping (1 / Q)
  float lk;             // ladder feedback 0..4
  float drive;
  int type;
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
  s.type = static_cast<int>(p[FType]);
  double fc = p[Cutoff] * std::exp2(p[Keytrack] * (ctx.pitch - 60.0) / 12.0);
  fc = std::clamp(fc, 10.0, ctx.sampleRate * 0.45);
  const float gT = static_cast<float>(std::tan(kPi * fc / ctx.sampleRate));
  const float reso = p[Reso];
  s.k = 2.0f - 1.96f * reso;      // Q 0.5 .. 25
  s.lk = 3.9f * reso;             // ladder: just below self-oscillation
  s.drive = p[Drive];
  if (s.fresh) {
    s.g = gT;
    s.dg = 0.0f;
    s.fresh = false;
  } else {
    s.dg = (gT - s.g) / static_cast<float>(ctx.period);
  }
}

inline float saturate(float x, float drive) {
  if (drive <= 0.0f) return x;
  return (1.0f - drive) * x + drive * std::tanh(3.0f * x) * (1.0f / 0.99505f);
}

// One TPT SVF step; returns the selected response.
inline float svfStep(Svf& f, float x, float a1, float a2, float a3, float k, int resp) {
  const float v3 = x - f.ic2;
  const float v1 = a1 * f.ic1 + a2 * v3;
  const float v2 = f.ic2 + a2 * f.ic1 + a3 * v3;
  f.ic1 = 2.0f * v1 - f.ic1;
  f.ic2 = 2.0f * v2 - f.ic2;
  switch (resp) {
    case 0: return v2;                   // LP
    case 1: return x - k * v1 - v2;      // HP
    case 2: return k * v1;               // BP (unity gain at the center)
    default: return x - k * v1;          // Notch
  }
}

void process(ProcState& ps, const PatchResources&, float* l, float* r, int n) {
  State& s = ps.as<State>();
  const int chans = r ? 2 : 1;
  float* io[2] = {l, r};
  const float g0 = s.g, dg = s.dg;
  float gEnd = g0;  // the per-sample accumulated value (keeps block-size invariance)
  if (s.type == Ladder24) {
    for (int c = 0; c < chans; ++c) {
      float g = g0;
      float* st = s.lad[c];
      float* x = io[c];
      for (int i = 0; i < n; ++i) {
        g += dg;
        const float G = g / (1.0f + g);
        const float b = 1.0f - G;
        // y4 = G^4 u + S, u = x - k y4
        const float S = G * G * G * b * st[0] + G * G * b * st[1] + G * b * st[2] + b * st[3];
        const float G4 = G * G * G * G;
        const float in = saturate(x[i], s.drive) * (1.0f + 0.5f * s.lk);
        const float y4 = (G4 * in + S) / (1.0f + s.lk * G4);
        float u = in - s.lk * y4;
        for (int k = 0; k < 4; ++k) {
          const float v = (u - st[k]) * G;
          const float y = v + st[k];
          st[k] = y + v;
          u = y;
        }
        x[i] = u;
      }
      gEnd = g;
    }
  } else {
    const int resp = s.type % 4;
    const bool two = s.type >= LP24;
    const float k = s.k;
    // Second stage of the 24 dB types: milder resonance so the peak stays
    // similar to the 12 dB types.
    const float k2 = two ? std::min(2.0f, k * 1.6f + 0.4f) : k;
    for (int c = 0; c < chans; ++c) {
      float g = g0;
      float* x = io[c];
      for (int i = 0; i < n; ++i) {
        g += dg;
        const float a1 = 1.0f / (1.0f + g * (g + k));
        const float a2 = g * a1;
        const float a3 = g * a2;
        float y = svfStep(s.a[c], saturate(x[i], s.drive), a1, a2, a3, k, resp);
        if (two) {
          const float b1 = 1.0f / (1.0f + g * (g + k2));
          const float b2 = g * b1;
          const float b3 = g * b2;
          y = svfStep(s.b[c], y, b1, b2, b3, k2, resp);
        }
        x[i] = y;
      }
      gEnd = g;
    }
  }
  s.g = gEnd;
}

// CPU cost (og_bench --calibrate on the CardputerZero, governor performance (1000 MHz), v0.98.2): LP12 91.6,
// LP24 142.5 (the other types counted as LP24), LADDER24 167.4.
float cpuCost(const float* p) { return static_cast<int>(p[FType]) == Ladder24 ? 167.4f : 142.5f; }

// The screen's curve (v0.91): the TPT SVF and the ladder are the bilinear
// transforms of their analog prototypes with the cutoff pre-warped, so the
// prototype at w = tan(pi f / fs) / tan(pi fc / fs) gives the exact level
// (drive left out).
float responseDb(const float* p, double hz, double sr, double pitch) {
  double fc = p[Cutoff] * std::exp2(p[Keytrack] * (pitch - 60.0) / 12.0);
  fc = std::clamp(fc, 10.0, sr * 0.45);
  const double w = std::tan(kPi * std::min(hz, sr * 0.499) / sr) / std::tan(kPi * fc / sr);
  const std::complex<double> s(0.0, w);
  const int type = static_cast<int>(p[FType]);
  const double reso = p[Reso];
  std::complex<double> h;
  if (type == Ladder24) {
    const double lk = 3.9 * reso;
    const std::complex<double> l4 = std::pow(1.0 / (1.0 + s), 4);
    h = (1.0 + 0.5 * lk) * l4 / (1.0 + lk * l4);
  } else {
    auto stage = [&](double k) {
      const std::complex<double> d = s * s + k * s + 1.0;
      switch (type % 4) {
        case 0: return 1.0 / d;
        case 1: return s * s / d;
        case 2: return k * s / d;
        default: return (s * s + 1.0) / d;
      }
    };
    const double k = 2.0 - 1.96 * reso;
    h = stage(k);
    if (type >= LP24) h *= stage(std::min(2.0, k * 1.6 + 0.4));
  }
  return static_cast<float>(20.0 * std::log10(std::max(std::abs(h), 1e-6)));
}

}  // namespace

extern const ProcOps kFilterProcOps = {"filter", &kLayout, workFloats, reset, control, process, cpuCost,
                                       responseDb, nullptr, nullptr};

}  // namespace og
