// Comb slot: feedback comb filter with positive or negative feedback, a
// damping low-pass in the loop and key tracking (SPEC 5.3).
#include <algorithm>
#include <cmath>
#include <complex>

#include "core/dsp_util.h"
#include "proc/proc.h"

namespace og {
namespace {

enum P { Freq, Keytrack, Feedback, Damping, Mix, kCount };
const ParamDesc kParams[kCount] = {
    pFloat("freq", 20.0f, 5000.0f, 261.63f, ParamScale::Log, 4.0f),
    pFloat("keytrack", 0.0f, 1.0f, 1.0f),
    pFloat("feedback", -0.99f, 0.99f, 0.7f, ParamScale::Linear, 1.0f),
    pFloat("damping", 0.0f, 1.0f, 0.2f, ParamScale::Linear, 1.0f),
    pFloat("mix", 0.0f, 1.0f, 0.5f, ParamScale::Linear, 1.0f),
};
const ParamLayout kLayout = {kParams, kCount, {Freq, Feedback, Damping, Mix, -1, -1, -1, -1, -1}};

constexpr double kMinFreq = 20.0;

struct State {
  int size;              // delay length per channel (floats)
  int pos;
  float delay, ddelay;   // delay in samples, ramped
  float fb, dfb, damp, ddamp, mix, dmix;
  float lp[2];
  bool fresh;
};

size_t workFloats(double sr) {
  return 2 * static_cast<size_t>(std::ceil(sr / kMinFreq) + 4);
}

void reset(ProcState& ps, const ProcContext& ctx) {
  State& s = ps.as<State>();
  s = State{};
  s.size = static_cast<int>(ps.workSize / 2);
  if (ps.work) std::fill(ps.work, ps.work + ps.workSize, 0.0f);
  (void)ctx;
  s.fresh = true;
}

void control(ProcState& ps, const ProcContext& ctx) {
  State& s = ps.as<State>();
  const float* p = ctx.params;
  double f = p[Freq] * std::exp2(p[Keytrack] * (ctx.pitch - 60.0) / 12.0);
  f = std::clamp(f, kMinFreq, ctx.sampleRate * 0.25);
  const float dT = static_cast<float>(std::min(ctx.sampleRate / f, s.size - 3.0));
  const float inv = 1.0f / static_cast<float>(ctx.period);
  if (s.fresh) {
    s.delay = dT;
    s.fb = p[Feedback];
    s.damp = p[Damping];
    s.mix = p[Mix];
    s.ddelay = s.dfb = s.ddamp = s.dmix = 0.0f;
    s.fresh = false;
  } else {
    s.ddelay = (dT - s.delay) * inv;
    s.dfb = (p[Feedback] - s.fb) * inv;
    s.ddamp = (p[Damping] - s.damp) * inv;
    s.dmix = (p[Mix] - s.mix) * inv;
  }
}

void process(ProcState& ps, const PatchResources&, float* l, float* r, int n) {
  State& s = ps.as<State>();
  if (!ps.work || s.size < 8) return;
  const int chans = r ? 2 : 1;
  float* io[2] = {l, r};
  const int start = s.pos;
  const float d0 = s.delay, fb0 = s.fb, dm0 = s.damp, mx0 = s.mix;
  for (int c = 0; c < chans; ++c) {
    float* line = ps.work + static_cast<size_t>(c) * s.size;
    float* x = io[c];
    int pos = start;
    float d = d0, fb = fb0, dm = dm0, mx = mx0;
    float lp = s.lp[c];
    for (int i = 0; i < n; ++i) {
      // Fractional read (linear interpolation).
      float rp = static_cast<float>(pos) - d;
      if (rp < 0.0f) rp += static_cast<float>(s.size);
      const int i0 = static_cast<int>(rp);
      const float fr = rp - static_cast<float>(i0);
      const int i1 = i0 + 1 < s.size ? i0 + 1 : 0;
      const float del = line[i0] + (line[i1] - line[i0]) * fr;
      lp = del + dm * (lp - del);  // damping low-pass in the loop
      const float y = x[i] + fb * lp;
      line[pos] = y;
      if (++pos >= s.size) pos = 0;
      // Power-normalized wet signal (white noise keeps its level).
      const float wet = y * std::sqrt(std::max(0.0f, 1.0f - fb * fb));
      x[i] = x[i] + mx * (wet - x[i]);
      d += s.ddelay;
      fb += s.dfb;
      dm += s.ddamp;
      mx += s.dmix;
    }
    s.lp[c] = lp;
    if (c == chans - 1) {
      s.pos = pos;
      s.delay = d;
      s.fb = fb;
      s.damp = dm;
      s.mix = mx;
    }
  }
}

// CPU cost (og_bench --calibrate on the CardputerZero, governor performance (1000 MHz), v0.98.2).
float cpuCost(const float*) { return 116.9f; }

// The screen's curve (v0.91): the loop y = x + fb * LP(z^-D y) with the
// one-pole damping LP(z) = (1 - d) / (1 - d z^-1), the wet signal scaled by
// sqrt(1 - fb^2) and mixed with the dry one.
float responseDb(const float* p, double hz, double sr, double pitch) {
  double f = p[Freq] * std::exp2(p[Keytrack] * (pitch - 60.0) / 12.0);
  f = std::clamp(f, kMinFreq, sr * 0.25);
  const double delay = sr / f;
  const double w = 2.0 * kPi * std::min(hz, sr * 0.5) / sr;
  const std::complex<double> z1 = std::polar(1.0, -w);  // z^-1
  const double fb = p[Feedback], dm = p[Damping], mix = p[Mix];
  const std::complex<double> lp = (1.0 - dm) / (1.0 - dm * z1);
  const std::complex<double> y = 1.0 / (1.0 - fb * lp * std::polar(1.0, -w * delay));
  const std::complex<double> h = (1.0 - mix) + mix * std::sqrt(std::max(0.0, 1.0 - fb * fb)) * y;
  return static_cast<float>(20.0 * std::log10(std::max(std::abs(h), 1e-6)));
}

}  // namespace

extern const ProcOps kCombProcOps = {"comb", &kLayout, workFloats, reset, control, process, cpuCost,
                                     responseDb, nullptr, nullptr};

}  // namespace og
