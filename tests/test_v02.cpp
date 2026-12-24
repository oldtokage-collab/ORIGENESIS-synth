// v0.2: parameter tables, wave tables, VA / FM modes, processing slots,
// LFOs, settings and the SPEC 19 decisions.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "alloc_guard.h"
#include "analysis.h"
#include "core/engine.h"
#include "core/fft.h"
#include "core/wavetable.h"
#include "mod/lfo.h"
#include "modes/mode.h"
#include "offline_render.h"
#include "patch_json.h"
#include "proc/proc.h"
#include "score.h"
#include "settings.h"
#include "test.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;

// Run a mode directly (no engine) for `n` samples at a fixed pitch.
struct ModeRun {
  std::vector<float> l, r;
  bool stereo = false;
};

ModeRun runMode(const ChannelPatch& ch, double pitch, int n, const PatchResources* res = nullptr,
                const float* env = nullptr) {
  initDspTables();
  const ModeOps& ops = modeOps(ch.mode);
  static ModeVoiceState st;
  std::vector<float> work(ops.workFloats(kSr) + 1);
  st.work = work.data();
  st.workSize = ops.workFloats(kSr);
  static const float kOnes[16] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
  PatchResources empty;
  ModeContext ctx;
  ctx.sampleRate = kSr;
  ctx.note = static_cast<int>(pitch);
  ctx.pitch = pitch;
  ctx.params = ch.params.data();
  ctx.env = env ? env : kOnes;
  ctx.res = res ? res : &empty;
  ctx.seed = 1234;
  ops.noteOn(st, ctx);
  ModeRun out;
  out.l.assign(static_cast<size_t>(n), 0.0f);
  out.r.assign(static_cast<size_t>(n), 0.0f);
  for (int i = 0; i < n; i += 32) {
    const int m = std::min(32, n - i);
    ops.control(st, ctx);
    const bool s = ops.render(st, *ctx.res, out.l.data() + i, out.r.data() + i, m);
    out.stereo = out.stereo || s;
  }
  if (!out.stereo) out.r = out.l;
  return out;
}

// Process a signal through one slot type.
std::vector<float> runSlot(const ProcSlotPatch& sp, const std::vector<float>& in, double pitch = 60.0) {
  initDspTables();
  const ProcOps& ops = procOps(sp.type);
  static ProcState st;
  std::vector<float> work(ops.workFloats(kSr) + 1);
  st.work = work.data();
  st.workSize = ops.workFloats(kSr);
  PatchResources res;
  ProcContext ctx;
  ctx.sampleRate = kSr;
  ctx.pitch = pitch;
  ctx.params = sp.params.data();
  ctx.res = &res;
  ops.reset(st, ctx);
  std::vector<float> x = in;
  for (size_t i = 0; i < x.size(); i += 32) {
    const int m = static_cast<int>(std::min<size_t>(32, x.size() - i));
    ops.control(st, ctx);
    ops.process(st, res, x.data() + i, nullptr, m);
  }
  return x;
}

std::vector<float> noise(int n, uint32_t seed = 7) {
  Rng r(seed);
  std::vector<float> x(static_cast<size_t>(n));
  for (float& v : x) v = r.bi() * 0.5f;
  return x;
}

// Power spectrum of the last 8192 samples (4-term Blackman-Harris window,
// sidelobes below -90 dB).
std::vector<double> spectrum(const std::vector<float>& x) {
  const int n = 8192;
  std::vector<double> re(n), im(n, 0.0);
  const size_t off = x.size() - n;
  for (int i = 0; i < n; ++i) {
    const double t = 2.0 * kPi * i / n;
    const double w = 0.35875 - 0.48829 * std::cos(t) + 0.14128 * std::cos(2 * t) - 0.01168 * std::cos(3 * t);
    re[i] = x[off + i] * w;
  }
  fft(re.data(), im.data(), n, false);
  std::vector<double> p(n / 2);
  for (int i = 0; i < n / 2; ++i) p[i] = re[i] * re[i] + im[i] * im[i];
  return p;
}

// Energy (dB, relative to total) outside +-5 bins of the harmonics of f0
// (the Blackman-Harris main lobe is +-4 bins).
double inharmonicDb(const std::vector<float>& x, double f0) {
  const std::vector<double> p = spectrum(x);
  const double binHz = kSr / 8192.0;
  double total = 0.0, bad = 0.0;
  for (size_t i = 1; i < p.size(); ++i) {
    const double f = i * binHz;
    if (f < 0.5 * f0) continue;  // DC and sub-harmonic region excluded
    const double h = std::round(f / f0);
    const bool harmonic = h >= 1.0 && std::fabs(f - h * f0) <= 5.0 * binHz;
    total += p[i];
    if (!harmonic) bad += p[i];
  }
  return 10.0 * std::log10(bad / total + 1e-30);
}

double bandEnergy(const std::vector<float>& x, double lo, double hi) {
  const std::vector<double> p = spectrum(x);
  const double binHz = kSr / 8192.0;
  double e = 0.0;
  for (size_t i = 1; i < p.size(); ++i) {
    const double f = i * binHz;
    if (f >= lo && f < hi) e += p[i];
  }
  return e;
}

float peakOf(const std::vector<float>& x) {
  float p = 0.0f;
  for (float v : x) p = std::max(p, std::fabs(v));
  return p;
}

bool allFinite(const std::vector<float>& x) {
  for (float v : x) {
    if (!std::isfinite(v)) return false;
  }
  return true;
}

ChannelPatch vaChannel(const char* wave) {
  ChannelPatch ch;
  ch.enabled = true;
  ch.setMode(SynthMode::VA);
  float v = 0.0f;
  const ParamLayout& l = *modeOps(SynthMode::VA).layout;
  l.enumFromName(l.find("main_wave"), wave, v);
  ch.setParam("main_wave", v);
  return ch;
}

RenderResult renderWith(const Patch& p, const char* score, int block = 128,
                        const std::vector<Patch>& changes = {}, Score* scoreOut = nullptr) {
  Score s;
  std::string err;
  if (!parseScore(score, s, err)) std::printf("score error: %s\n", err.c_str());
  if (scoreOut) {
    s.patchChanges = scoreOut->patchChanges;
  }
  RenderOptions o;
  o.blockSize = block;
  RenderResult r;
  renderOffline(p, s, o, r, err, changes);
  return r;
}

double measureHz(const std::vector<float>& x, double a, double b) {
  const size_t s = static_cast<size_t>(a * kSr), e = static_cast<size_t>(b * kSr);
  int crossings = 0;
  size_t first = 0, last = 0;
  for (size_t i = s + 1; i < e && i < x.size(); ++i) {
    if (x[i - 1] < 0.0f && x[i] >= 0.0f) {
      if (crossings == 0) first = i;
      last = i;
      ++crossings;
    }
  }
  return crossings < 2 ? 0.0 : (crossings - 1) * kSr / static_cast<double>(last - first);
}

}  // namespace

// --- Parameter tables ----------------------------------------------------------

TEST(params, layouts_are_consistent) {
  auto check = [](const ParamLayout& l, int maxCount, int targets, const char* who) {
    CHECK(l.count <= maxCount);
    std::set<std::string> keys;
    for (int i = 0; i < l.count; ++i) {
      const ParamDesc& d = l.params[i];
      if (!keys.insert(d.key).second) std::printf("    duplicate key %s in %s\n", d.key, who);
      CHECK(l.clampValue(i, d.def) == d.def);
      CHECK(d.min <= d.max);
      if (d.kind == ParamKind::Enum) CHECK(d.nameCount >= 1 && d.names != nullptr);
      if (d.scale == ParamScale::Log) CHECK(d.min > 0.0f);
    }
    CHECK(static_cast<int>(keys.size()) == l.count);
    for (int k = 0; k < kModeTargets; ++k) {
      const int t = l.targets[static_cast<size_t>(k)];
      CHECK(t >= -1 && t < l.count);
      if (k >= targets) CHECK(t == -1);
      if (t >= 0) CHECK(l.params[t].kind == ParamKind::Float || l.params[t].kind == ParamKind::Int);
    }
  };
  for (int m = 0; m < kSynthModeCount; ++m) {
    check(*modeOps(static_cast<SynthMode>(m)).layout, kMaxModeParams, kModeTargets,
          modeOps(static_cast<SynthMode>(m)).name);
  }
  for (int t = 0; t < kProcTypeCount; ++t) {
    check(*procOps(static_cast<ProcType>(t)).layout, kMaxProcParams, kProcTargets,
          procOps(static_cast<ProcType>(t)).name);
  }
  CHECK(modeOps(SynthMode::VA).implemented);
  CHECK(modeOps(SynthMode::FM).implemented);
  for (int m = 0; m < kSynthModeCount; ++m) CHECK(modeOps(static_cast<SynthMode>(m)).implemented);  // all modes since v0.4
}

TEST(params, clamp_and_modulate) {
  const ParamLayout& f = *procOps(ProcType::Filter).layout;
  const int cut = f.find("cutoff");
  REQUIRE(cut >= 0);
  CHECK_NEAR(f.modulate(cut, 1000.0f, 0.125f), 2000.0, 1e-2);  // +1 octave (modRange 8)
  CHECK_NEAR(f.modulate(cut, 1000.0f, -10.0f), 20.0, 1e-4);    // clamped
  CHECK_NEAR(f.clampValue(cut, 1e9f), 20000.0, 0);
  CHECK_NEAR(f.clampValue(cut, NAN), 2000.0, 0);
  const int type = f.find("filter_type");
  CHECK_NEAR(f.clampValue(type, 3.4f), 3.0, 0);
  CHECK_NEAR(f.clampValue(type, 99.0f), 8.0, 0);
  float v = -1.0f;
  CHECK(f.enumFromName(type, "ladder24", v) && v == 8.0f);
  // Matrix destination names for the generic targets.
  ModDest d;
  CHECK(modDestFromName("b_mode3", d) && d == ModDest::BMode3);
  CHECK(modDestFromName("c_slot2_p4", d) && d == ModDest::CSlot2P4);
  CHECK_EQ(static_cast<int>(ModDest::CSlot2P4), 63);
  CHECK(modDestInfo(ModDest::ASlot1P1).param == ChannelParam::Slot1Target);
}

// --- Wave tables -----------------------------------------------------------------

TEST(wavetable, mip_levels_are_band_limited) {
  const WaveLibrary& lib = waveLibrary();
  CHECK_EQ(MipWave::levelFor(0.0), 0);
  CHECK_EQ(MipWave::levelFor(1.0 / 2048.0), 0);  // 23 Hz: all 1024 harmonics fit
  CHECK_EQ(MipWave::levelFor(0.25), 9);  // 2 harmonics x 0.25 = Nyquist
  CHECK_EQ(MipWave::levelFor(0.4), kWaveLevels - 1);
  // The saw at level 4 keeps harmonics <= 64 only.
  const MipWave& saw = lib.builtin[2];
  std::vector<double> re(kWaveSize), im(kWaveSize, 0.0);
  for (int i = 0; i < kWaveSize; ++i) re[i] = saw.level(4)[i];
  fft(re.data(), im.data(), kWaveSize, false);
  double above = 0.0, below = 0.0;
  for (int h = 1; h < kWaveSize / 2; ++h) {
    const double e = re[h] * re[h] + im[h] * im[h];
    (h <= 64 ? below : above) += e;
  }
  CHECK(above < below * 1e-10);
  CHECK(findBuiltinWave("organ") != nullptr);
  CHECK(findBuiltinWave("nope") == nullptr);
  for (int i = 0; i < kMorphWaveCount; ++i) {
    float peak = 0.0f;
    for (int k = 0; k < kWaveSize; ++k) peak = std::max(peak, std::fabs(lib.morph[i].raw()[k]));
    CHECK_NEAR(peak, 1.0, 1e-5);
  }
}

// --- VA ----------------------------------------------------------------------------

TEST(va, polyblep_reduces_aliasing) {
  // A high saw (A7, 3520 Hz): compare against a naive saw.
  ChannelPatch ch = vaChannel("saw");
  const ModeRun run = runMode(ch, 105.0, 16384);
  std::vector<float> naive(16384);
  const double inc = 440.0 * std::exp2((105.0 - 69.0) / 12.0) / kSr;
  double ph = 0.0;
  for (float& v : naive) {
    v = static_cast<float>(2.0 * ph - 1.0);
    ph += inc;
    ph -= std::floor(ph);
  }
  const double blep = inharmonicDb(run.l, 3520.0);
  const double raw = inharmonicDb(naive, 3520.0);
  std::printf("    saw 3520 Hz inharmonic: polyBLEP %.1f dB, naive %.1f dB\n", blep, raw);
  CHECK(blep < raw - 10.0);
  CHECK(peakOf(run.l) < 1.2f);
}

TEST(va, waves_are_bounded_and_dc_free) {
  for (const char* w : {"saw", "pulse", "triangle", "sine", "noise_white", "noise_pink", "user"}) {
    ChannelPatch ch = vaChannel(w);
    ch.setParam("main_pw", 0.2f);
    const ModeRun run = runMode(ch, 57.0, 48000);
    double mean = 0.0;
    for (float v : run.l) mean += v;
    mean /= run.l.size();
    CHECK(allFinite(run.l));
    // A DC-free narrow pulse (width 0.2) peaks at 1 + |2 x 0.2 - 1| = 1.6.
    CHECK(peakOf(run.l) <= 1.65f);
    CHECK(peakOf(run.l) > 0.1f);
    if (std::fabs(mean) > 0.02) std::printf("    %s DC %.4f\n", w, mean);
    CHECK(std::fabs(mean) < 0.02);
  }
}

TEST(va, triangle_blamp_reduces_aliasing) {
  ChannelPatch ch = vaChannel("triangle");
  const ModeRun run = runMode(ch, 105.0, 16384);
  std::vector<float> naive(16384);
  const double inc = 440.0 * std::exp2((105.0 - 69.0) / 12.0) / kSr;
  double ph = 0.0;
  for (float& v : naive) {
    v = static_cast<float>(ph < 0.5 ? 4.0 * ph - 1.0 : 3.0 - 4.0 * ph);
    ph += inc;
    ph -= std::floor(ph);
  }
  CHECK(inharmonicDb(run.l, 3520.0) < inharmonicDb(naive, 3520.0) - 6.0);
}

TEST(va, configurations_unison_sync) {
  for (int cfg = 0; cfg < 4; ++cfg) {
    for (int sync = 0; sync < 2; ++sync) {
      ChannelPatch ch = vaChannel("saw");
      ch.setParam("config", static_cast<float>(cfg));
      ch.setParam("sync", static_cast<float>(sync));
      ch.setParam("mod_ratio", 0.37f);
      ch.setParam("mod_level", 1.0f);
      const ModeRun run = runMode(ch, 48.0, 24000);
      CHECK(allFinite(run.l));
      CHECK(peakOf(run.l) <= 1.5f);
    }
  }
  // Hard sync: the output repeats at the master (Mod) frequency, 0.4 x 440
  // = 176 Hz, so the spectrum is harmonic to 176 Hz, not to 440 Hz.
  ChannelPatch ch = vaChannel("saw");
  ch.setParam("sync", 1.0f);
  ch.setParam("mod_ratio", 0.4f);
  const ModeRun s = runMode(ch, 69.0, 48000);
  const double h176 = inharmonicDb(s.l, 176.0), h440 = inharmonicDb(s.l, 440.0);
  std::printf("    sync inharmonic: to 176 Hz %.1f dB, to 440 Hz %.1f dB\n", h176, h440);
  CHECK(h176 < -30.0);
  CHECK(h440 > -10.0);
  // Unison with spread is stereo.
  ChannelPatch u = vaChannel("saw");
  u.setParam("unison", 7.0f);
  u.setParam("unison_spread", 1.0f);
  u.setParam("drift", 1.0f);
  const ModeRun ur = runMode(u, 60.0, 24000);
  CHECK(ur.stereo);
  CHECK(ur.l != ur.r);
  CHECK(peakOf(ur.l) < 2.0f);
}

// --- FM ----------------------------------------------------------------------------

TEST(fm, single_carrier_is_a_sine) {
  ChannelPatch ch;
  ch.setMode(SynthMode::FM);
  const ModeRun run = runMode(ch, 69.0, 16384);
  CHECK(inharmonicDb(run.l, 440.0) < -60.0);
  CHECK_NEAR(peakOf(run.l), 1.0, 0.02);  // + DC-blocker settling at the start
  // Energy only at the fundamental.
  CHECK(bandEnergy(run.l, 800.0, 20000.0) < bandEnergy(run.l, 400.0, 480.0) * 1e-5);
}

TEST(fm, modulation_and_feedback_add_harmonics) {
  ChannelPatch ch;
  ch.setMode(SynthMode::FM);
  ch.setParam("op2_level", 0.4f);
  const ModeRun m = runMode(ch, 57.0, 16384);
  CHECK(bandEnergy(m.l, 400.0, 20000.0) > bandEnergy(m.l, 200.0, 240.0) * 0.01);
  CHECK(inharmonicDb(m.l, 220.0) < -40.0);  // integer ratio: harmonic spectrum

  ChannelPatch fb;
  fb.setMode(SynthMode::FM);
  fb.setParam("algorithm", 8.0f);  // SerSaw: feedback on OP1
  fb.setParam("feedback", 0.5f);
  const ModeRun f = runMode(fb, 57.0, 16384);
  CHECK(bandEnergy(f.l, 400.0, 20000.0) > bandEnergy(f.l, 200.0, 240.0) * 0.01);
}

TEST(fm, every_algorithm_is_bounded) {
  float worst = 0.0f;
  for (int a = 0; a < 16; ++a) {
    ChannelPatch ch;
    ch.setMode(SynthMode::FM);
    ch.setParam("algorithm", static_cast<float>(a));
    ch.setParam("feedback", 1.0f);
    for (int k = 1; k <= 6; ++k) {
      const std::string pre = "op" + std::to_string(k) + "_";
      ch.setParam((pre + "level").c_str(), 1.0f);
      ch.setParam((pre + "ratio").c_str(), 0.5f * k + 0.5f);
      ch.setParam((pre + "morph").c_str(), 0.9f);
    }
    const ModeRun run = runMode(ch, 60.0, 12000);
    CHECK(allFinite(run.l));
    // Band-limited sharp waves overshoot a little (Gibbs) and the output DC
    // blocker re-centres asymmetric waves.
    worst = std::max(worst, peakOf(run.l));
    CHECK(peakOf(run.l) <= 1.5f);
    CHECK(peakOf(run.l) > 0.05f);
  }
  std::printf("    worst FM peak (all ops at level 1, feedback 1): %.3f\n", worst);
}

TEST(fm, operator_envelope_and_fixed_frequency) {
  // OP1 fixed at 1000 Hz, its level from free envelope 3 (value 0.25).
  ChannelPatch ch;
  ch.setMode(SynthMode::FM);
  ch.setParam("op1_fixed", 1.0f);
  ch.setParam("op1_freq", 1000.0f);
  ch.setParam("op1_env", 3.0f);
  float env[16] = {};
  for (float& e : env) e = 1.0f;
  env[2] = 0.25f;
  const ModeRun run = runMode(ch, 40.0, 16384, nullptr, env);
  CHECK_NEAR(peakOf(run.l), 0.25, 0.01);
  CHECK(bandEnergy(run.l, 990.0, 1010.0) > 0.9 * bandEnergy(run.l, 1.0, 24000.0));
}

// --- Slots ---------------------------------------------------------------------------

TEST(slots, filter_types_shape_the_spectrum) {
  const std::vector<float> in = noise(48000);
  auto filt = [&](const char* type, float cutoff, float reso) {
    ProcSlotPatch sp;
    sp.setType(ProcType::Filter);
    const ParamLayout& l = *procOps(ProcType::Filter).layout;
    float v = 0.0f;
    l.enumFromName(l.find("filter_type"), type, v);
    sp.params[static_cast<size_t>(l.find("filter_type"))] = v;
    sp.params[static_cast<size_t>(l.find("cutoff"))] = cutoff;
    sp.params[static_cast<size_t>(l.find("reso"))] = reso;
    return runSlot(sp, in);
  };
  const double inLow = bandEnergy(in, 100.0, 300.0), inHigh = bandEnergy(in, 8000.0, 16000.0);
  for (const char* lp : {"lp12", "lp24", "ladder24"}) {
    const std::vector<float> y = filt(lp, 500.0f, 0.1f);
    CHECK(bandEnergy(y, 8000.0, 16000.0) < inHigh * 1e-3);
    CHECK(bandEnergy(y, 100.0, 300.0) > inLow * 0.3);
  }
  for (const char* hp : {"hp12", "hp24"}) {
    const std::vector<float> y = filt(hp, 4000.0f, 0.1f);
    CHECK(bandEnergy(y, 100.0, 300.0) < inLow * 1e-3);
    CHECK(bandEnergy(y, 8000.0, 16000.0) > inHigh * 0.3);
  }
  // 24 dB slopes are steeper than 12 dB.
  CHECK(bandEnergy(filt("lp24", 500.0f, 0.1f), 4000.0, 8000.0) <
        bandEnergy(filt("lp12", 500.0f, 0.1f), 4000.0, 8000.0) * 0.1);
  // Every type stays finite and bounded at full resonance.
  for (const char* t : {"lp12", "hp12", "bp12", "notch12", "lp24", "hp24", "bp24", "notch24", "ladder24"}) {
    const std::vector<float> y = filt(t, 1000.0f, 1.0f);
    CHECK(allFinite(y));
    CHECK(peakOf(y) < 20.0f);
  }
}

TEST(slots, comb_formant_ring_shaper) {
  const std::vector<float> in = noise(24000);
  for (ProcType t : {ProcType::Comb, ProcType::Formant, ProcType::Ring, ProcType::Shaper}) {
    ProcSlotPatch sp;
    sp.setType(t);
    const std::vector<float> y = runSlot(sp, in);
    CHECK(allFinite(y));
    CHECK(peakOf(y) < 4.0f);
    CHECK(y != in);
  }
  // Comb at maximum feedback stays bounded.
  ProcSlotPatch c;
  c.setType(ProcType::Comb);
  const ParamLayout& cl = *procOps(ProcType::Comb).layout;
  c.params[static_cast<size_t>(cl.find("feedback"))] = -0.99f;
  c.params[static_cast<size_t>(cl.find("damping"))] = 0.0f;
  const std::vector<float> y = runSlot(c, in);
  CHECK(allFinite(y));
  CHECK(peakOf(y) < 4.0f);
  // Shaper with the identity ramp curve, no drive and no bias is (almost)
  // transparent for a mid-range sine.
  std::vector<float> sine(24000);
  for (size_t i = 0; i < sine.size(); ++i) sine[i] = 0.5f * std::sin(2.0f * 3.14159265f * 1000.0f * i / 48000.0f);
  ProcSlotPatch s;
  s.setType(ProcType::Shaper);
  s.params[0] = 0.0f;  // built-in soft clip
  const std::vector<float> soft = runSlot(s, sine);
  CHECK(peakOf(soft) > 0.4f);
  CHECK(peakOf(soft) < 1.1f);
}

TEST(slots, ring_mod_frequencies) {
  // A 1000 Hz sine ring-modulated by a 300 Hz sine gives 700 and 1300 Hz.
  std::vector<float> sine(32768);
  for (size_t i = 0; i < sine.size(); ++i) sine[i] = 0.5f * std::sin(2.0f * 3.14159265f * 1000.0f * i / 48000.0f);
  ProcSlotPatch r;
  r.setType(ProcType::Ring);
  const ParamLayout& l = *procOps(ProcType::Ring).layout;
  r.params[static_cast<size_t>(l.find("freq_mode"))] = 1.0f;
  r.params[static_cast<size_t>(l.find("freq"))] = 300.0f;
  const std::vector<float> y = runSlot(r, sine);
  const double side = bandEnergy(y, 690.0, 710.0) + bandEnergy(y, 1290.0, 1310.0);
  CHECK(side > 0.9 * bandEnergy(y, 1.0, 24000.0));
}

// --- LFO -----------------------------------------------------------------------------

TEST(lfo, waves_rates_and_random) {
  initDspTables();  // lfoValue() reads the sine table (the engine builds it in prepare())
  LfoPatch l;
  for (int w = 0; w < kLfoWaveCount; ++w) {
    l.wave = static_cast<LfoWave>(w);
    for (int i = 0; i < 1000; ++i) {
      const float v = lfoValue(l, i * 0.0137, 5u, nullptr);
      CHECK(v >= -1.0001f && v <= 1.0001f);
    }
  }
  l.wave = LfoWave::Sine;
  CHECK_NEAR(lfoValue(l, 0.25, 0, nullptr), 1.0, 1e-4);
  l.wave = LfoWave::Triangle;
  CHECK_NEAR(lfoValue(l, 0.0, 0, nullptr), 0.0, 1e-6);
  CHECK_NEAR(lfoValue(l, 0.25, 0, nullptr), 1.0, 1e-6);
  l.wave = LfoWave::SampleHold;
  CHECK(lfoValue(l, 3.1, 9u, nullptr) == lfoValue(l, 3.9, 9u, nullptr));
  CHECK(lfoValue(l, 3.1, 9u, nullptr) != lfoValue(l, 4.1, 9u, nullptr));
  l.sync = true;
  l.syncBeats = 2.0f;
  CHECK_NEAR(lfoRate(l, 120.0), 1.0, 1e-9);
  l.sync = false;
  l.rateHz = 3.5f;
  CHECK_NEAR(lfoRate(l, 120.0), 3.5, 1e-6);
}

TEST(lfo, mono_and_poly_in_the_engine) {
  // LFO 1 (square, 4 Hz) -> channel A level, depth 1: the tremolo gates the
  // sound. Mono: two notes started at different times are gated together.
  Patch p = makeInitPatch();
  p.channels[0].setParam("main_wave", 3);
  p.channels[0].level = 0.5f;
  p.channels[0].amp.velSens = 0.0f;
  p.channels[0].amp.env = envAdsr(1.0f, 10.0f, 1.0f, 10.0f);
  p.lfos[0].wave = LfoWave::Square;
  p.lfos[0].rateHz = 4.0f;
  p.lfos[0].poly = false;
  p.lfos[0].keyRestart = false;
  p.matrix[0] = {ModSource::Lfo1, ModDest::ChALevel, 0.5f, ModSource::None};
  const RenderResult mono = renderWith(p, "0 note C4 100 1\n0.07 note G4 100 1\n");
  // In the "off" half of the square (0.125..0.25 s) the level is 0.5-0.5 = 0.
  float quiet = 0.0f;
  for (size_t i = static_cast<size_t>(0.14 * kSr); i < static_cast<size_t>(0.24 * kSr); ++i)
    quiet = std::max(quiet, std::fabs(mono.left[i]));
  CHECK(quiet < 1e-3f);
  // Poly with key restart: the second note's LFO starts later, so in the
  // same window one of the notes is still on.
  p.lfos[0].poly = true;
  p.lfos[0].keyRestart = true;
  const RenderResult poly = renderWith(p, "0 note C4 100 1\n0.07 note G4 100 1\n");
  float loud = 0.0f;
  for (size_t i = static_cast<size_t>(0.14 * kSr); i < static_cast<size_t>(0.19 * kSr); ++i)
    loud = std::max(loud, std::fabs(poly.left[i]));
  CHECK(loud > 0.05f);
}

// --- Engine / decisions ----------------------------------------------------------------

TEST(decisions, master_headroom_minus_6db) {
  Patch p = makeInitPatch();
  p.channels[0].setParam("main_wave", 3);  // sine
  p.channels[0].level = 1.0f;
  p.channels[0].amp.velSens = 0.0f;
  p.channels[0].amp.env = envAdsr(1.0f, 10.0f, 1.0f, 50.0f);
  const RenderResult r = renderWith(p, "0 note A4 127 0.5\n");
  // Sine 1.0 x center pan 0.707 x headroom 0.5.
  float peak = 0.0f;
  for (size_t i = 4800; i < 19200; ++i) peak = std::max(peak, std::fabs(r.left[i]));
  CHECK_NEAR(peak, 0.7071 * 0.5, 0.01);
  CHECK_NEAR(r.stats.minLimiterGain, 1.0, 0);
}

TEST(decisions, patch_change_fades_and_defers_notes) {
  Patch a = makeInitPatch();
  a.channels[0].setParam("main_wave", 3);
  a.channels[0].amp.env = envAdsr(5.0f, 50.0f, 0.8f, 200.0f);
  Patch b = a;
  b.channels[0].transpose = 12;
  Score sc;
  sc.patchChanges.push_back({0.5, "b"});
  // The note at 0.5 s arrives during the fade and must play with patch b.
  const RenderResult r =
      renderWith(a, "0 note A3 100 2\n0.5 note A3 100 0.8\n", 128, {b}, &sc);
  CHECK_EQ(r.stats.patchSwaps, 2u);  // init -> a, a -> b
  const AudioReport rep = analyzeAudio(r.left, r.right, kSr);
  CHECK_EQ(rep.clicks, 0);
  CHECK_NEAR(measureHz(r.left, 0.1, 0.45), 220.0, 0.5);
  CHECK_NEAR(measureHz(r.left, 0.65, 1.2), 440.0, 0.5);
}

TEST(decisions, always_loop_amp_envelope_releases) {
  Patch p = makeInitPatch();
  p.channels[0].setParam("main_wave", 3);
  EnvelopeDef e = envRandomSteps(4, 0.25f, 3, false);  // loops always
  for (int i = 1; i < e.numPoints; ++i) e.points[i].level = 0.5f + 0.1f * i;
  p.channels[0].amp.env = e;
  const RenderResult r = renderWith(p, "0 note C4 100 1\n");
  CHECK(!r.truncated);
  CHECK_EQ(r.stats.activeVoices, 0);
  // 1 s + 300 ms end fade + limiter settle.
  CHECK(r.stoppedAt < 1.6);
  const AudioReport rep = analyzeAudio(r.left, r.right, kSr);
  CHECK_EQ(rep.clicks, 0);

  // Same for a sustain point on the last point: it fades instead of cutting.
  Patch q = makeInitPatch();
  q.channels[0].setParam("main_wave", 3);
  EnvelopeDef s;
  s.numPoints = 2;
  s.points[1] = EnvPoint{10.0f, 1.0f};
  s.sustainPoint = 1;
  q.channels[0].amp.env = s;
  const RenderResult r2 = renderWith(q, "0 note C4 100 0.5\n");
  CHECK_EQ(r2.stats.activeVoices, 0);
  CHECK_EQ(analyzeAudio(r2.left, r2.right, kSr).clicks, 0);
}

TEST(decisions, envelope_runner_amp_mode) {
  EnvelopeDef e = envRandomSteps(4, 0.25f, 3, false);
  EnvelopeRunner amp, free;
  EnvelopeRunner::Context ctx;
  MasterAdsr adsr;
  adsr.release = 2.0f;
  ctx.adsr = &adsr;
  amp.start(e, ctx, false, true);
  free.start(e, ctx, false, false);
  amp.advance(e, ctx, 30000);
  free.advance(e, ctx, 30000);
  amp.release(e, ctx);
  free.release(e, ctx);
  amp.advance(e, ctx, static_cast<int>(0.59 * 48000));
  CHECK(!amp.done());  // 300 ms x release 2 = 600 ms fade
  amp.advance(e, ctx, static_cast<int>(0.02 * 48000));
  CHECK(amp.done());
  free.advance(e, ctx, 200000);
  CHECK(!free.done());  // free envelopes keep looping
}

TEST(decisions, settings_are_not_in_patches) {
  // Format-1 voice fields are ignored, and the gain is migrated (+6 dB).
  Patch p;
  const PatchIoResult r = patchFromJson(
      R"({"format": 1, "gain_db": -6, "voice": {"bend_range": 12, "porta_mode": 1, "porta_time_ms": 50}})", p);
  REQUIRE(r.ok);
  CHECK(r.warnings.empty());
  CHECK_NEAR(p.gainDb, 0.0, 1e-6);
  const std::string j = patchToJson(p);
  CHECK(j.find("bend_range") == std::string::npos);
  CHECK(j.find("porta") == std::string::npos);
  // Settings round trip.
  Settings s;
  s.perform.bendRange = 7.0f;
  s.perform.portaMode = PortaMode::LegatoOnly;
  s.perform.portaTimeMs = 250.0f;
  s.tempo = 133.0;
  Settings t;
  const SettingsIoResult sr = settingsFromJson(settingsToJson(s), t);
  REQUIRE(sr.ok);
  CHECK_NEAR(t.perform.bendRange, 7.0, 0);
  CHECK(t.perform.portaMode == PortaMode::LegatoOnly);
  CHECK_NEAR(t.perform.portaTimeMs, 250.0, 0);
  CHECK_NEAR(t.tempo, 133.0, 0);
  // Loading a patch does not touch the engine's settings.
  auto eng = std::make_unique<Engine>();
  eng->prepare(kSr, 128);
  applySettings(*eng, s);
  std::vector<float> l(128), rr(128);
  eng->process(l.data(), rr.data(), 128);
  Patch q = makeInitPatch();
  q.channels[0].setParam("main_wave", 3);
  eng->setPatch(q);
  eng->postEvent(Event::make(EventType::PitchBend, 1.0f));
  eng->postEvent(Event::noteOn(57, 1.0f));
  std::vector<float> outL(48000), outR(48000);
  for (int i = 0; i < 48000; i += 128) eng->process(outL.data() + i, outR.data() + i, std::min(128, 48000 - i));
  CHECK_NEAR(measureHz(outL, 0.2, 0.9), 220.0 * std::exp2(7.0 / 12.0), 0.5);
  eng->collectGarbage();
}

// --- Patch JSON v0.2 ---------------------------------------------------------------------

TEST(patch_json, v02_round_trip) {
  Patch p = makeInitPatch();
  p.channels[0].setParam("unison", 5);
  p.channels[0].setParam("main_wave", 1);
  p.channels[0].slots[0].setType(ProcType::Filter);
  p.channels[0].setSlotParam(0, "cutoff", 1234.5f);
  p.channels[0].slots[1].setType(ProcType::Comb);
  p.channels[1].enabled = true;
  p.channels[1].setMode(SynthMode::FM);
  p.channels[1].setParam("algorithm", 13);
  p.channels[1].setParam("op3_ratio", 3.5f);
  p.channels[1].setParam("op2_env", 4);
  p.lfos[2].wave = LfoWave::SmoothRandom;
  p.lfos[2].poly = false;
  p.lfos[2].sync = true;
  p.lfos[2].syncBeats = 0.5f;
  p.waves[0].set("builtin:organ");
  p.matrix[0] = {ModSource::Lfo3, ModDest::ASlot1P1, 0.3f, ModSource::None};
  const std::string a = patchToJson(p);
  Patch q;
  const PatchIoResult r = patchFromJson(a, q);
  REQUIRE(r.ok);
  CHECK(r.warnings.empty());
  CHECK(patchToJson(q) == a);
  CHECK_NEAR(q.channels[0].param("unison"), 5.0, 0);
  CHECK_NEAR(q.channels[1].param("op3_ratio"), 3.5, 1e-6);
  CHECK(std::string(q.waves[0].source.data()) == "builtin:organ");
  CHECK(q.lfos[2].wave == LfoWave::SmoothRandom);

  // Parameter names and enum names when hand-written.
  const PatchIoResult h = patchFromJson(R"({"format": 2, "channels": [
      {"mode": "va", "params": {"main_wave": "triangle", "config": "ring", "nope": 1},
       "slots": [{"type": "filter", "params": {"filter_type": "hp24", "cutoff": 300}}]}]})", q);
  REQUIRE(h.ok);
  CHECK_EQ(h.warnings.size(), 1u);  // "nope"
  CHECK_NEAR(q.channels[0].param("main_wave"), 2.0, 0);
  CHECK_NEAR(q.channels[0].param("config"), 3.0, 0);
  CHECK_NEAR(q.channels[0].slots[0].params[0], 5.0, 0);
}

TEST(engine, v02_block_invariance_and_no_alloc) {
  Patch p = makeInitPatch();
  p.channels[0].setParam("unison", 3);
  p.channels[0].slots[0].setType(ProcType::Filter);
  p.channels[0].slots[1].setType(ProcType::Comb);
  p.channels[1].enabled = true;
  p.channels[1].setMode(SynthMode::FM);
  p.channels[1].setParam("op2_level", 0.3f);
  p.channels[1].setParam("op2_env", 1);
  p.envelopes[0] = envAdsr(5.0f, 200.0f, 0.3f, 100.0f);
  p.channels[2].enabled = true;
  p.channels[2].slots[0].setType(ProcType::Formant);
  p.lfos[0].wave = LfoWave::SmoothRandom;
  p.lfos[0].poly = false;
  p.lfos[1].wave = LfoWave::Triangle;
  p.lfos[1].fadeMs = 200.0f;
  p.matrix[0] = {ModSource::Lfo1, ModDest::ASlot1P1, 0.2f, ModSource::None};
  p.matrix[1] = {ModSource::Lfo2, ModDest::CSlot1P1, 0.5f, ModSource::None};
  const char* sc = "0 note C3,G3 90 0.6\n0.3 tempo 140\n0.4 note E4 100 0.4\n";
  const RenderResult a = renderWith(p, sc, 128);
  const RenderResult b = renderWith(p, sc, 37);
  const size_t n = std::min(a.left.size(), b.left.size());
  bool same = true;
  for (size_t i = 0; i < n; ++i) same = same && a.left[i] == b.left[i] && a.right[i] == b.right[i];
  CHECK(same);
  CHECK(n > 24000);

  auto e = std::make_unique<Engine>();
  e->prepare(kSr, 128);
  p.voice.voices = 3;
  e->setPatch(p);
  std::vector<float> l(128), r(128);
  size_t allocs;
  {
    ogtest::AllocGuard guard;
    for (int k = 0; k < 300; ++k) {
      if (k % 5 == 0) e->postEvent(Event::noteOn(48 + (k / 5) % 24, 0.8f));
      if (k % 5 == 0 && k >= 30) e->postEvent(Event::noteOff(48 + ((k - 30) / 5) % 24));
      e->process(l.data(), r.data(), 128);
    }
    allocs = guard.count();
  }
  CHECK_EQ(allocs, 0u);
  CHECK(e->stats().steals > 0u);
  CHECK_EQ(e->stats().nonFiniteSamples, 0u);
  e->collectGarbage();
}

// v0.96 (SPEC 6.1, 19 #84): SHAPE (was PW) warps the phase of Saw / Triangle /
// Sine / the user wave; the corners are band-limited, the DC removed.
TEST(va, shape_warps_band_limited_and_dc_free) {
  for (const char* w : {"saw", "triangle", "sine"}) {
    for (float s : {0.1f, 0.3f, 0.8f}) {
      ChannelPatch ch = vaChannel(w);
      ch.setParam("main_pw", s);
      const ModeRun run = runMode(ch, 105.0, 16384);  // 3520 Hz
      // The same warp, computed naively (no PolyBLEP / BLAMP).
      std::vector<float> naive(16384);
      const double inc = 440.0 * std::exp2((105.0 - 69.0) / 12.0) / kSr;
      double ph = 0.0;
      for (float& v : naive) {
        const double q = ph < s ? 0.5 * ph / s : 0.5 + 0.5 * (ph - s) / (1.0 - s);
        if (w[1] == 'a') v = static_cast<float>(2.0 * q - 1.0);
        else if (w[0] == 't') v = static_cast<float>(q < 0.5 ? 4.0 * q - 1.0 : 3.0 - 4.0 * q);
        else v = static_cast<float>(std::sin(2.0 * 3.14159265358979 * q));
        ph += inc;
        ph -= std::floor(ph);
      }
      const double shaped = inharmonicDb(run.l, 3520.0), raw = inharmonicDb(naive, 3520.0);
      std::printf("    %s SHAPE %.1f at 3520 Hz inharmonic: %.1f dB, naive %.1f dB\n", w, static_cast<double>(s), shaped, raw);
      CHECK(shaped < raw - 3.0);
      // At a low note: bounded and without DC.
      const ModeRun low = runMode(ch, 45.0, 48000);
      double mean = 0.0;
      for (float v : low.l) mean += v;
      mean /= static_cast<double>(low.l.size());
      CHECK(std::fabs(mean) < 0.02);
      CHECK(peakOf(low.l) < 2.2f && allFinite(low.l));
    }
  }
  // 50 %: the old waves, sample for sample (the same code path).
  ChannelPatch a = vaChannel("sine"), b = vaChannel("sine");
  a.setParam("main_pw", 0.5f);
  const ModeRun ra = runMode(a, 57.0, 4096), rb = runMode(b, 57.0, 4096);
  CHECK(ra.l == rb.l);
}
