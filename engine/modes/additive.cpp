// Additive mode, SPEC 6.4: up to 64 partials per voice (8..64 per patch);
// partials above Nyquist are not computed. Two spectra A / B, each built from
// a basic shape (saw / square / triangle / sine series), odd / even balance,
// tilt and stretch (inharmonic partials); a morph between them (modulatable,
// e.g. by a multi-point envelope), plus global tilt / odd-even / stretch
// offsets for modulation and GLITCH Chaos.
#include <algorithm>
#include <cmath>

#include "core/dsp_util.h"
#include "core/sine_bank.h"
#include "modes/additive.h"
#include "modes/mode.h"

namespace og {
namespace {

constexpr int kMaxPartials = 64;
const char* const kShapeNames[4] = {"saw", "square", "triangle", "sine"};
enum Shape { Saw, Square, Triangle, Sine };
enum P {
  Partials, ShapeA, OddEvenA, TiltA, StretchA, ShapeB, OddEvenB, TiltB, StretchB, Morph,
  Tilt, OddEven, Stretch, RandomPhase, kCount
};

const ParamDesc kParams[kCount] = {
    pInt("partials", 8.0f, 64.0f, 32.0f),
    pEnum("shape_a", kShapeNames, 4, Saw),
    pFloat("odd_even_a", -1.0f, 1.0f, 0.0f),
    pFloat("tilt_a", -1.0f, 1.0f, 0.0f),
    pFloat("stretch_a", -0.2f, 0.5f, 0.0f),
    pEnum("shape_b", kShapeNames, 4, Square),
    pFloat("odd_even_b", -1.0f, 1.0f, 0.0f),
    pFloat("tilt_b", -1.0f, 1.0f, -0.5f),
    pFloat("stretch_b", -0.2f, 0.5f, 0.0f),
    pFloat("morph", 0.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f),
    pFloat("tilt", -1.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f, true),
    pFloat("odd_even", -1.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f, true),
    pFloat("stretch", -0.2f, 0.5f, 0.0f, ParamScale::Linear, 0.5f, true),
    pBool("random_phase", 1.0f),
};
const ParamLayout kLayout = {kParams, kCount, {Morph, Tilt, OddEven, Stretch, -1, -1, -1, -1, -1}};

struct State {
  SineBank bank;
  // Cache (recomputed only when the spectrum parameters change).
  float* ampA;      // kMaxPartials, in work memory
  float* ampB;
  float* ratio;     // h^(1 + stretch)
  float* globalMul; // global tilt / odd-even factor per partial
  float key[8];     // parameter snapshot of the cache
  bool fresh;
};

size_t workFloats(double) { return SineBank::floatsFor(kMaxPartials) + 4 * kMaxPartials; }

// log2(h) for h = 1..64.
float log2h(int h) {
  static const struct Table {
    float v[kMaxPartials + 1];
    Table() {
      for (int i = 1; i <= kMaxPartials; ++i) v[i] = static_cast<float>(std::log2(static_cast<double>(i)));
      v[0] = 0.0f;
    }
  } t;
  return t.v[h];
}

// Amplitude of partial h (1-based) for a shape with odd / even balance and
// tilt (tilt 1 = +6 dB per octave, i.e. x h).
float partialAmp(int shape, int h, float oddEven, float tilt) {
  float a = 0.0f;
  const bool odd = (h & 1) != 0;
  switch (shape) {
    case Saw: a = 1.0f / h; break;
    case Square: a = odd ? 1.0f / h : 0.0f; break;
    case Triangle: a = odd ? 1.0f / (static_cast<float>(h) * h) : 0.0f; break;
    default: a = h == 1 ? 1.0f : 0.0f; break;
  }
  if (h > 1) {
    // Balance: > 0 removes even partials, < 0 removes odd ones (the
    // fundamental is always kept).
    if (odd && oddEven < 0.0f) a *= 1.0f + oddEven;
    if (!odd && oddEven > 0.0f) a *= 1.0f - oddEven;
    if (tilt != 0.0f) a *= std::exp2(tilt * log2h(h));
  }
  return a;
}

void noteOn(ModeVoiceState& ms, const ModeContext& ctx) {
  State& s = ms.as<State>();
  if (ctx.legato) return;
  s = State{};
  s.bank.attach(ms.work, kMaxPartials);
  s.bank.resetPeriod();
  float* extra = ms.work + SineBank::floatsFor(kMaxPartials);
  s.ampA = extra;
  s.ampB = extra + kMaxPartials;
  s.ratio = extra + 2 * kMaxPartials;
  s.globalMul = extra + 3 * kMaxPartials;
  for (float& k : s.key) k = NAN;  // force the first computation
  uint32_t rng = ctx.seed ? ctx.seed : 1u;
  const bool random = ctx.params[RandomPhase] >= 0.5f;
  for (int k = 0; k < kMaxPartials; ++k) {
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    s.bank.setPhase(k, random ? rng : 0u);
  }
  s.fresh = true;
}

void control(ModeVoiceState& ms, const ModeContext& ctx) {
  State& s = ms.as<State>();
  const float* p = ctx.params;
  const int n = std::clamp(static_cast<int>(p[Partials]), 8, kMaxPartials);
  const float m = clampf(p[Morph], 0.0f, 1.0f);
  const float stretch = std::max(-0.9f, (p[StretchA] + (p[StretchB] - p[StretchA]) * m) + p[Stretch]);
  // Spectra A / B, the stretch ratios and the global factors are cached.
  const float key[8] = {p[ShapeA], p[OddEvenA], p[TiltA], p[ShapeB], p[OddEvenB], p[TiltB], stretch,
                        p[Tilt] * 4.0f + p[OddEven]};
  if (key[0] != s.key[0] || key[1] != s.key[1] || key[2] != s.key[2] || key[3] != s.key[3] ||
      key[4] != s.key[4] || key[5] != s.key[5]) {
    for (int k = 0; k < kMaxPartials; ++k) {
      s.ampA[k] = partialAmp(static_cast<int>(p[ShapeA]), k + 1, p[OddEvenA], p[TiltA]);
      s.ampB[k] = partialAmp(static_cast<int>(p[ShapeB]), k + 1, p[OddEvenB], p[TiltB]);
    }
  }
  if (key[6] != s.key[6]) {
    for (int k = 0; k < kMaxPartials; ++k) s.ratio[k] = std::exp2((1.0f + stretch) * log2h(k + 1));
  }
  if (key[7] != s.key[7]) {
    for (int k = 0; k < kMaxPartials; ++k) {
      const int h = k + 1;
      float g = 1.0f;
      if (h > 1) {
        const bool odd = (h & 1) != 0;
        if (odd && p[OddEven] < 0.0f) g *= 1.0f + p[OddEven];
        if (!odd && p[OddEven] > 0.0f) g *= 1.0f - p[OddEven];
        if (p[Tilt] != 0.0f) g *= std::exp2(p[Tilt] * log2h(h));
      }
      s.globalMul[k] = g;
    }
  }
  for (int i = 0; i < 8; ++i) s.key[i] = key[i];

  const double f0 = 440.0 * std::exp2((ctx.pitch - 69.0) / 12.0);
  const double incScale = f0 / ctx.sampleRate;
  const double maxInc = 0.48;
  float amps[kMaxPartials];
  double sumSq = 0.0;
  int active = 0;
  for (int k = 0; k < n; ++k) {
    if (incScale * s.ratio[k] >= maxInc) break;  // above Nyquist: not computed
    const float amp = (s.ampA[k] + (s.ampB[k] - s.ampA[k]) * m) * s.globalMul[k];
    amps[k] = amp;
    sumSq += static_cast<double>(amp) * amp;
    active = k + 1;
  }
  // Loudness: a single sine at amplitude 1; richer spectra keep the same
  // power.
  const float norm = sumSq > 1e-12 ? static_cast<float>(1.0 / std::sqrt(sumSq)) : 0.0f;
  const int count = std::max(active, s.bank.count());
  for (int k = 0; k < count; ++k) {
    const bool on = k < active;
    const uint32_t inc = on ? static_cast<uint32_t>(incScale * s.ratio[k] * 4294967296.0) : 0u;
    const float a = on ? amps[k] * norm : 0.0f;
    s.bank.update(k, inc, a, a, ctx.period, s.fresh);
  }
  s.bank.setCount(count);
  s.bank.endUpdate(ctx.period);
  s.fresh = false;
}

bool render(ModeVoiceState& ms, const PatchResources&, float* l, float*, int n) {
  State& s = ms.as<State>();
  std::fill(l, l + n, 0.0f);
  s.bank.render(l, nullptr, n);
  return false;
}

// CPU cost (og_bench --calibrate on the CardputerZero, governor performance (1000 MHz), v0.98.2): per partial (worst
// case: all partials below Nyquist).
float cpuCost(const float* p, const PatchResources*) {
  return 85.3f + 13.31f * static_cast<float>(std::clamp(static_cast<int>(p[Partials]), 8, kMaxPartials));
}

bool stereoOut(const float*, const PatchResources*) { return false; }

// v0.90: the modulated morph for the screen.
void display(const ModeVoiceState&, const float* p, const PatchResources&, ModeDisplay& out) { out.value = p[Morph]; }

}  // namespace

int additivePartials(const float* p, float morph, float* out) {
  const int n = std::clamp(static_cast<int>(p[Partials]), 8, kMaxPartials);
  const float m = clampf(morph, 0.0f, 1.0f);
  float peak = 0.0f;
  for (int k = 0; k < kAdditiveMaxPartials; ++k) {
    const int h = k + 1;
    float a = 0.0f;
    if (k < n) {
      const float aa = partialAmp(static_cast<int>(p[ShapeA]), h, p[OddEvenA], p[TiltA]);
      const float bb = partialAmp(static_cast<int>(p[ShapeB]), h, p[OddEvenB], p[TiltB]);
      a = aa + (bb - aa) * m;
      if (h > 1) {
        const bool odd = (h & 1) != 0;
        if (odd && p[OddEven] < 0.0f) a *= 1.0f + p[OddEven];
        if (!odd && p[OddEven] > 0.0f) a *= 1.0f - p[OddEven];
        if (p[Tilt] != 0.0f) a *= std::exp2(p[Tilt] * log2h(h));
      }
    }
    out[k] = a;
    peak = std::max(peak, a);
  }
  if (peak > 0.0f)
    for (int k = 0; k < kAdditiveMaxPartials; ++k) out[k] /= peak;
  return n;
}

extern const ModeOps kAdditiveModeOps = {
    "additive", &kLayout, cpuCost, true, workFloats, noteOn, control, render, stereoOut, display,
};

}  // namespace og
