// VOCODER mode, SPEC 6.14 (v0.96.4, SPEC 19 #89).
//
// A channel vocoder: the levels of the MODULATOR (microphone, a sample, or
// another channel) in 8 .. 20 bands are imposed on the CARRIER the keys play.
//
//   per voice (this mode):   CARRIER oscillators (the VA oscillator code,
//                            unison 1 .. 4) + NOISE MIX
//   per channel (Stage):     MODULATOR -> gain, gate -> analysis bank ->
//                            band levels (attack / release, FREEZE holds)
//                            sum of the carriers (+ UNVOICED noise) ->
//                            synthesis bank x band levels -> SLOT 1 -> SLOT 2
//
// Both banks are 4th order band-passes (two cascaded state-variable filters,
// peak gain 1) on centres spaced evenly in pitch from RANGE LO to RANGE HI.
// The analysis bands are as wide as their spacing (adjacent bands cross at
// -3 dB); Q narrows or widens the synthesis bands only, so the reading of the
// modulator does not change with it. Adjacent bands are summed with opposite
// signs (the phases of 4th order neighbours are about 130 degrees apart where
// they cross; the sign brings them to 50). FORMANT moves the synthesis
// centres against the analysis centres.
//
// UNVOICED: the share of the modulator's level above 3 kHz says how much of
// it is breath ("s", "sh", "ts"); that much white noise, scaled by the level
// of the carrier sum, is added to the carriers before the synthesis bank. The
// band levels then shape the noise like the consonant. v0.96.6: the share is
// judged against the modulator's own usual share (a slow average, its
// vowels), so a dark voice (the VOICE mode keeps little above 4 kHz) and a
// bright microphone both find their consonants; the noise is low-passed at
// 5.5 kHz (white noise above 4 kHz was the harsh "s" of VOICE, v0.80-v0.85). Nothing of the
// modulator itself reaches the output, and nothing sounds without a key.
#include "modes/vocoder.h"

#include <algorithm>
#include <cmath>

#include "core/cpu_cost.h"
#include "core/dsp_util.h"
#include "modes/mode.h"
#include "modes/va_osc.h"

namespace og {
namespace {

using namespace vaosc;

const char* const kSourceNames[vocoder::kSourceCount] = {"mic", "sample", "ch_a", "ch_b", "ch_c"};
const char* const kBandNames[4] = {"8", "12", "16", "20"};
enum CarrierWave { kCSaw, kCPulse, kCNoiseWhite, kCNoisePink, kCUser, kCarrierWaveCount };
const char* const kCarrierWaveNames[kCarrierWaveCount] = {"saw", "pulse", "noise_white", "noise_pink", "user"};
constexpr int kOscWave[kCarrierWaveCount] = {kSaw, kPulse, kNoiseWhite, kNoisePink, kUser};

enum P {
  Source, Sample, InputGain, Gate,
  Bands, RangeLo, RangeHi, Q, AttackMs, ReleaseMs, Formant, Tilt, Unvoiced,
  Wave, UserWave, Shape, Unison, Detune, NoiseMix,
  Freeze,
  GateAuto,  // v0.98.2 (appended: stored by number in patch cards)
  kCount
};

const ParamDesc kParams[kCount] = {
    labelled(pEnum("source", kSourceNames, vocoder::kSourceCount, vocoder::kMic), "SOURCE"),
    labelled(pInt("sample", 1.0f, static_cast<float>(kNumSampleSlots), 1.0f), "SAMPLE"),  // v0.98.8.6: 1..48
    labelled(pFloat("input_gain", -12.0f, 24.0f, 0.0f, ParamScale::Linear, 18.0f), "INPUT GAIN", ParamUnit::Db, 0.5f, 3.0f),
    labelled(pFloat("gate", 0.0f, 1.0f, 0.55f), "GATE", ParamUnit::None, 0.01f),  // v0.98.2: 0.3 -> 0.55
    labelled(pEnum("bands", kBandNames, 4, 2, true), "BANDS"),
    labelled(pFloat("range_lo", 80.0f, 1000.0f, 120.0f, ParamScale::Log), "RANGE LO", ParamUnit::Hz),
    labelled(pFloat("range_hi", 2000.0f, 12000.0f, 8000.0f, ParamScale::Log), "RANGE HI", ParamUnit::Hz),
    labelled(pFloat("q", 0.0f, 1.0f, 0.5f, ParamScale::Linear, 1.0f, true), "Q", ParamUnit::None, 0.01f),
    labelled(pFloat("attack_ms", 1.0f, 50.0f, 5.0f, ParamScale::Log), "ATTACK", ParamUnit::Ms),
    labelled(pFloat("release_ms", 5.0f, 500.0f, 80.0f, ParamScale::Log, 3.0f, true), "RELEASE", ParamUnit::Ms),
    labelled(pFloat("formant", -12.0f, 12.0f, 0.0f, ParamScale::Linear, 12.0f, true), "FORMANT", ParamUnit::Semi, 1.0f, 12.0f),
    labelled(pFloat("tilt", -1.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f, true), "TILT", ParamUnit::None, 0.01f),
    labelled(pFloat("unvoiced", 0.0f, 1.0f, 0.4f, ParamScale::Linear, 1.0f), "UNVOICED", ParamUnit::None, 0.01f),
    labelled(pEnum("wave", kCarrierWaveNames, kCarrierWaveCount, kCSaw, true), "WAVE"),
    labelled(pWaveRef("user_wave"), "USER WAVE"),
    labelled(pFloat("shape", 0.02f, 0.98f, 0.5f), "SHAPE", ParamUnit::Percent, 0.01f),
    labelled(pInt("unison", 1.0f, 4.0f, 1.0f), "UNISON"),
    labelled(pFloat("detune", 0.0f, 50.0f, 12.0f), "DETUNE", ParamUnit::Cent, 1.0f, 5.0f),
    labelled(pFloat("noise_mix", 0.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f), "NOISE MIX", ParamUnit::None, 0.01f),
    // Not stored in patches (SPEC 19 #89): the band levels it holds are not
    // stored either, so a patch always loads with FREEZE off.
    transient(labelled(pBool("freeze", 0.0f), "FREEZE")),
    // v0.98.2: AUTO GATE. The threshold follows the room: the modulator's
    // quietest level (its noise floor) plus a margin set by GATE.
    labelled(pBool("gate_auto", 1.0f), "AUTO GATE"),  // on for a new VOCODER (author, v0.98.2)
};
// mode1 FORMANT, mode2 RELEASE, mode3 UNVOICED, mode4 Q, mode5 TILT, mode6
// INPUT GAIN, mode7 NOISE MIX. All but NOISE MIX belong to the channel-level
// stage: the global sources move them (as the Image Filter, SPEC 19 #17).
const ParamLayout kLayout = {kParams, kCount, {Formant, ReleaseMs, Unvoiced, Q, Tilt, InputGain, NoiseMix, -1, -1}};

// ---------------------------------------------------------------- carrier ---
constexpr int kMaxUnison = 4;
constexpr double kMaxInc = 0.45;

struct Osc {
  double ph;
  float mul;
  float pink0, pink1, pink2;
};

struct State {
  Osc u[kMaxUnison];
  int n;
  double inc, dinc;
  float pw, dpw, nm, dnm, norm;
  float nmPink1, nmPink2;  // v0.99.14: vocal-band pink filter (~250 Hz..8 kHz) for NOISE MIX
  int wave, user, mip;
  bool fresh;
  uint32_t rng;
};

size_t workFloats(double) { return 0; }

void noteOn(ModeVoiceState& ms, const ModeContext& ctx) {
  State& s = ms.as<State>();
  if (ctx.legato) return;
  s = State{};
  s.rng = ctx.seed ? ctx.seed : 1u;
  s.n = std::clamp(static_cast<int>(ctx.params[Unison]), 1, kMaxUnison);
  for (int k = 0; k < s.n; ++k) {
    s.u[k].ph = s.n > 1 ? (rngBi(s.rng) + 1.0) * 0.5 : 0.0;
    s.u[k].mul = 1.0f;
  }
  s.fresh = true;
}

void control(ModeVoiceState& ms, const ModeContext& ctx) {
  State& s = ms.as<State>();
  const float* p = ctx.params;
  s.wave = kOscWave[std::clamp(static_cast<int>(p[Wave]), 0, kCarrierWaveCount - 1)];
  s.user = static_cast<int>(p[UserWave]);
  const double incT = std::min(modeNoteToInc(ctx.pitch, ctx.sampleRate), kMaxInc);
  float maxMul = 1.0f;
  for (int k = 0; k < s.n; ++k) {
    const float pos = s.n > 1 ? 2.0f * k / (s.n - 1) - 1.0f : 0.0f;
    s.u[k].mul = std::exp2(pos * p[Detune] * 0.5f / 1200.0f);
    maxMul = std::max(maxMul, s.u[k].mul);
  }
  s.norm = 1.0f / std::sqrt(static_cast<float>(s.n));
  const float pwT = p[Shape], nmT = p[NoiseMix];
  const double squeeze = pwT == 0.5f ? 1.0 : std::max(0.5 / pwT, 0.5 / (1.0 - pwT));
  s.mip = MipWave::levelFor(incT * maxMul * squeeze);
  if (s.fresh) {
    s.inc = incT;
    s.pw = pwT;
    s.nm = nmT;
    s.dinc = 0.0;
    s.dpw = s.dnm = 0.0f;
    s.fresh = false;
  } else {
    const double inv = 1.0 / ctx.period;
    s.dinc = (incT - s.inc) * inv;
    s.dpw = static_cast<float>((pwT - s.pw) * inv);
    s.dnm = static_cast<float>((nmT - s.nm) * inv);
  }
}

bool render(ModeVoiceState& ms, const PatchResources& res, float* l, float*, int n) {
  State& s = ms.as<State>();
  const MipWave* user = res.wave(s.user);
  for (int i = 0; i < n; ++i) {
    float v = 0.0f;
    for (int k = 0; k < s.n; ++k) {
      Osc& u = s.u[k];
      const double mi = std::min(s.inc * u.mul, kMaxInc);
      u.ph += mi;
      if (u.ph >= 1.0) u.ph -= 1.0;
      v += osc(s.wave, u.ph, mi, s.pw, user, s.mip, s.rng, u);
    }
    v *= s.norm;
    if (s.nm > 0.0f) {
      // v0.99.14: vocal-band pink noise (~250 Hz..8 kHz, no wasted sub-bass)
      // so NOISE MIX fills low/mid formant bands left empty by high carrier
      // notes; skipped when NOISE MIX == 0 so zero-noise patches stay identical.
      const float w = rngBi(s.rng);
      s.nmPink1 = 0.96300f * s.nmPink1 + w * 0.2965164f;
      s.nmPink2 = 0.57000f * s.nmPink2 + w * 1.0526913f;
      v += s.nm * (s.nmPink1 + s.nmPink2 + w * 0.28f) * 0.50f;
    }
    l[i] = v;
    s.inc += s.dinc;
    s.pw += s.dpw;
    s.nm += s.dnm;
  }
  return false;
}

// og_bench, development PC, v0.96.4 (as measured, like WEST and MODAL): one
// carrier voice with its amp, minus the engine's share.
// v0.98.2 (SPEC 19 #109): measured on the device (og_bench --calibrate on the CardputerZero, governor performance (1000 MHz), v0.98.2).
constexpr float kCarrierBaseNs = 86.8f;  // a carrier voice (1 -> 8 voices, 16 bands), less the voice's base
constexpr float kCarrierOscNs = 45.8f;   // per UNISON oscillator
// The stage: the modulator and carrier followers, then per band.
constexpr float kStageBaseNs = 182.5f;   // 8 bands vs 20 bands, 1 voice
constexpr float kStageBandNs = 125.4f;
// AUTO GATE (v0.98.2): GATE 0..1 is the margin 0..30 dB above the noise
// floor; the threshold stays within the manual range (-70..-20 dBFS).
constexpr float kAutoMarginDb = 30.0f;
constexpr float kAutoMinDb = -70.0f, kAutoMaxDb = -20.0f;

float cpuCost(const float* p, const PatchResources*) {
  const int uni = std::clamp(static_cast<int>(p[Unison]), 1, kMaxUnison);
  const int w = std::clamp(static_cast<int>(p[Wave]), 0, kCarrierWaveCount - 1);
  const bool shaped = (w == kCSaw || w == kCUser) && p[Shape] != 0.5f;
  return kCarrierBaseNs + static_cast<float>(uni) * (kCarrierOscNs + (shaped ? cost::kShapeNs : 0.0f));
}

bool stereoOut(const float*, const PatchResources*) { return false; }

// ------------------------------------------------------------------ stage ---
constexpr float kMakeup = 6.0f;       // band level x carrier band -> about the level of the carrier
constexpr float kTiltDbPerOct = 4.5f; // v0.99.14: wider tilt range (was 3.0 dB/oct)
constexpr float kUnvGain = 1.5f;      // noise against the carrier level at UNVOICED 1
constexpr float kUnvDuck = 0.65f;     // v0.99.14: duck pitched carrier up to -9.1 dB on unvoiced consonants
constexpr float kUnvSplitHz = 3000.0f;
constexpr double kUnvLowPassHz = 5500.0;  // v0.96.6: the noise stops short of the harsh top
constexpr double kPreShelfHz = 1200.0;    // v0.99.14: +6 dB 1st-order high-shelf pre-emphasis on modulator
constexpr double kPreShelfDb = 6.0;

inline void svfCoef(double hz, double q, double sr, float& a1, float& a2, float& a3, float& k) {
  const double g = std::tan(kPi * std::min(hz, 0.45 * sr) / sr);
  const double kk = 1.0 / q;
  const double x1 = 1.0 / (1.0 + g * (g + kk));
  a1 = static_cast<float>(x1);
  a2 = static_cast<float>(g * x1);
  a3 = static_cast<float>(g * g * x1);
  k = static_cast<float>(kk);
}

// One band-pass (peak gain 1) on state st[0..1].
inline float bandPass(float x, float* st, float a1, float a2, float a3, float k) {
  const float v3 = x - st[1];
  const float v1 = a1 * st[0] + a2 * v3;
  const float v2 = st[1] + a2 * st[0] + a3 * v3;
  st[0] = 2.0f * v1 - st[0];
  st[1] = 2.0f * v2 - st[1];
  return k * v1;
}

}  // namespace

extern const ModeOps kVocoderModeOps = {
    "vocoder", &kLayout, cpuCost, true, workFloats, noteOn, control, render, stereoOut, nullptr,
};

namespace vocoder {

int sourceParam() { return Source; }
int sampleParam() { return Sample; }
int freezeParam() { return Freeze; }
int gateParam() { return Gate; }
int gateAutoParam() { return GateAuto; }

int bandCount(float bandsParam) { return 8 + 4 * std::clamp(static_cast<int>(bandsParam), 0, 3); }

float bandHz(int k, int bands, float lo, float hi) {
  return lo * std::pow(hi / lo, static_cast<float>(k) / static_cast<float>(bands - 1));
}

float stageCost(const float* p) { return kStageBaseNs + kStageBandNs * static_cast<float>(bandCount(p[Bands])); }

// AUTO GATE (v0.98.2): the noise floor of the modulator, by minimum
// statistics. The level is the mean square over about 20 ms; the floor is
// its lowest value over the last kAutoWindows x 0.1 s (3 s), so it sits in
// the pauses between words, a louder room lifts it within 3 s and a quieter
// one lowers it at once. Digital silence (no input yet) is not counted; until
// the first 0.1 s has been heard the floor stays at kAutoStartDb. Once per
// process() chunk.
void autoFloor(Stage& s, float meanSq, int n) {
  if (meanSq <= 0.0f) return;
  const float dt = static_cast<float>(n) / s.sampleRate;
  if (s.autoMs <= 0.0f) s.autoMs = meanSq;  // the first input: no slope up from silence
  s.autoMs += (meanSq - s.autoMs) * (1.0f - std::exp(-dt / 0.020f));
  const float lvl = 10.0f * std::log10(s.autoMs + 1e-14f);
  s.autoSubMin = std::min(s.autoSubMin, lvl);
  s.autoSubT += dt;
  if (s.autoSubT < 0.1f) return;
  s.autoMin[static_cast<size_t>(s.autoIdx)] = s.autoSubMin;
  s.autoIdx = (s.autoIdx + 1) % kAutoWindows;
  s.autoFill = std::min(s.autoFill + 1, kAutoWindows);
  s.autoSubMin = 1e9f;
  s.autoSubT = 0.0f;
  float f = 1e9f;
  for (int i = 0; i < s.autoFill; ++i) f = std::min(f, s.autoMin[static_cast<size_t>(i)]);
  s.floorDb = f;
}

void reset(Stage& s, double sampleRate) {
  s = Stage{};
  s.coefFast = static_cast<float>(1.0 - std::exp(-1.0 / (0.001 * sampleRate)));
  s.coefSlow = static_cast<float>(1.0 - std::exp(-1.0 / (0.050 * sampleRate)));
  s.coefGate = static_cast<float>(1.0 - std::exp(-1.0 / (0.003 * sampleRate)));
  s.sampleRate = static_cast<float>(sampleRate);
  // The UNVOICED noise's low pass (v0.96.6): 2nd order Butterworth at 5.5 kHz.
  const double w0 = 2.0 * kPi * std::min(kUnvLowPassHz, 0.45 * sampleRate) / sampleRate;
  const double alpha = std::sin(w0) / (2.0 * 0.70710678), cw = std::cos(w0), a0 = 1.0 + alpha;
  s.nzB0 = static_cast<float>((1.0 - cw) * 0.5 / a0);
  s.nzB1 = static_cast<float>((1.0 - cw) / a0);
  s.nzA1 = static_cast<float>(-2.0 * cw / a0);
  s.nzA2 = static_cast<float>((1.0 - alpha) / a0);
  // v0.99.14: symmetric 1st-order high-shelf pre-emphasis (+6 dB total lift, 0 dB at 1.2 kHz).
  const double sg = std::pow(10.0, kPreShelfDb / 40.0);  // sqrt(G)
  const double pk = std::tan(kPi * std::min(kPreShelfHz, 0.45 * sampleRate) / sampleRate);
  const double pa0 = 1.0 + sg * pk;
  s.preB0 = static_cast<float>((sg + pk) / pa0);
  s.preB1 = static_cast<float>((pk - sg) / pa0);
  s.preA1 = static_cast<float>((sg * pk - 1.0) / pa0);
}

void control(Stage& s, const float* p, double sr, int period) {
  const int nb = bandCount(p[Bands]);
  const float lo = p[RangeLo], hi = std::max(p[RangeHi], lo * 1.5f);
  // FORMANT and Q glide to their values in about 20 ms: a jump (a controller step, a soft
  // key) would change the band-pass gains at once and click.
  if (s.fresh) {
    s.formantTo = p[Formant];
    s.qTo = p[Q];
  } else {
    const float c = 1.0f - std::exp(-static_cast<float>(period) / (0.02f * static_cast<float>(sr)));
    s.formantTo += (p[Formant] - s.formantTo) * c;
    s.qTo += (p[Q] - s.qTo) * c;
    if (std::fabs(p[Formant] - s.formantTo) < 1e-3f) s.formantTo = p[Formant];
    if (std::fabs(p[Q] - s.qTo) < 1e-4f) s.qTo = p[Q];
  }
  const float fm = s.formantTo, q = s.qTo;
  const bool geom = nb != s.bands || lo != s.lo || hi != s.hi;
  // The Q of each of the two cascaded filters at which neighbours cross at
  // -3 dB: (1 + Q^2 x^2)^-2 = 1/2 at half the spacing.
  const double spacing = std::log2(static_cast<double>(hi) / lo) / (nb - 1);  // octaves
  const double x = std::exp2(spacing * 0.5) - std::exp2(-spacing * 0.5);
  const double qNat = 0.6436 / x;
  // Q: half as sharp at 0, four times as sharp at 1.
  const double qMul = std::exp2((q < 0.5f ? 2.0 : 4.0) * (static_cast<double>(q) - 0.5));
  // v0.99.14: link the analysis bank gently (sqrt(qMul), up to 2x at Q=1) when Q > 0.5
  // so formant peaks separate more cleanly without notching voice harmonics between bands.
  const double qaMul = qMul > 1.0 ? std::sqrt(qMul) : 1.0;
  if (geom || q != s.q) {
    const double qa = std::max(0.5, qNat * qaMul);
    for (int k = 0; k < nb; ++k) svfCoef(bandHz(k, nb, lo, hi), qa, sr, s.aA1[k], s.aA2[k], s.aA3[k], s.aK[k]);
  }
  const double shift = std::exp2(static_cast<double>(fm) / 12.0);
  if (geom || fm != s.formant || q != s.q) {
    const double qs = std::max(0.5, qNat * qMul);
    for (int k = 0; k < nb; ++k) {
      svfCoef(std::max(20.0, bandHz(k, nb, lo, hi) * shift), qs, sr, s.sA1[k], s.sA2[k], s.sA3[k], s.sK[k]);
    }
  }
  // Followers: never faster than the band's own period (the rectified band
  // would ripple the gain).
  const float atkS = p[AttackMs] * 0.001f, relS = p[ReleaseMs] * 0.001f;
  float high = 0.0f, total = 0.0f;
  // Narrow bands pass less of the carrier and analysis energy: compensated with
  // the root of both widths (measured, the test vocoder.level_over_bands_and_q).
  const double qEff = std::max(0.5 / qNat, qMul);
  const float comp = static_cast<float>(
      (qEff >= 1.0 ? std::sqrt(qEff * qaMul) : std::pow(qEff, -0.9)) * std::pow(nb / 16.0, 0.6));
  const float tilt = p[Tilt];
  for (int k = 0; k < nb; ++k) {
    const float hz = bandHz(k, nb, lo, hi);
    s.atk[k] = static_cast<float>(1.0 - std::exp(-1.0 / (std::max(atkS, 0.5f / hz) * sr)));
    s.rel[k] = static_cast<float>(1.0 - std::exp(-1.0 / (std::max(relS, 1.0f / hz) * sr)));
    total += s.env[k];
    if (hz >= kUnvSplitHz) high += s.env[k];
    // Synthesis bands at or above 0.4375 x the sample rate are silent; they
    // fade from 0.375 x.
    const double shz = hz * shift;
    const float fade = static_cast<float>(std::clamp((0.4375 * sr - shz) / (0.0625 * sr), 0.0, 1.0));
    const float oct = static_cast<float>(spacing) * (static_cast<float>(k) - 0.5f * static_cast<float>(nb - 1));
    const float target = kMakeup * comp * fade * (k & 1 ? -1.0f : 1.0f) * std::pow(10.0f, tilt * kTiltDbPerOct * oct / 20.0f);
    if (s.fresh || k >= s.bands) {
      s.gain[k] = target;
      s.dgain[k] = 0.0f;
    } else {
      s.dgain[k] = (target - s.gain[k]) / static_cast<float>(period);
    }
  }
  const float gainT = std::pow(10.0f, p[InputGain] / 20.0f);
  if (s.fresh) {
    s.inGain = gainT;
    s.dInGain = 0.0f;
  } else {
    s.dInGain = (gainT - s.inGain) / static_cast<float>(period);
  }
  // GATE: 0 = open, else -70 .. -20 dBFS after INPUT GAIN. With AUTO GATE
  // (v0.98.2) GATE is the margin above the noise floor instead (0..1 ->
  // 0..kAutoMarginDb), process() sets the threshold.
  s.gateAuto = p[GateAuto] >= 0.5f && p[Gate] > 0.0f;
  s.autoMarginDb = kAutoMarginDb * p[Gate];
  if (!s.gateAuto) s.gateThr = p[Gate] <= 0.0f ? 0.0f : std::pow(10.0f, (-70.0f + 50.0f * p[Gate]) / 20.0f);
  s.freeze = p[Freeze] >= 0.5f;
  // UNVOICED (v0.96.6): breath when the share above 3 kHz rises well above
  // the modulator's usual share `base` (its vowels): none up to 2.5 x base +
  // 0.02, all of it 0.06 + 2 x base further. The usual share follows over
  // about 1.5 s while the modulator sounds, a step at most to 2 x itself +
  // 0.01 (a consonant hardly moves it). For the VOICE mode the base is about
  // 0.01: breath from a share of 0.05 ("shi" and "su" reach 0.23, "je" 0.10,
  // the vowels at most 0.03); for a bright voice with a base of 0.1, from 0.27.
  const float ratio = total > 1e-6f ? high / total : 0.0f;
  if (total > 1e-3f && s.gateOpen && !s.freeze) {
    const float c = 1.0f - std::exp(-static_cast<float>(period) / (1.5f * static_cast<float>(sr)));
    s.unvBase += (std::min(ratio, 2.0f * s.unvBase + 0.01f) - s.unvBase) * c;
  }
  const float from = 2.5f * s.unvBase + 0.02f, span = 0.06f + 2.0f * s.unvBase;
  s.unvAmount = p[Unvoiced];
  // v0.99.14: normalized 0..1 fraction so process() can both duck the pitched
  // carrier and add scaled unvoiced noise.
  s.unvTarget = std::clamp((ratio - from) / span, 0.0f, 1.0f) * s.unvAmount;
  s.bands = nb;
  s.lo = lo;
  s.hi = hi;
  s.formant = fm;
  s.q = q;
  s.fresh = false;
}

void process(Stage& s, float* car, const float* mod, int n) {
  float m[kMaxChunk], out[kMaxChunk];
  n = std::min(n, kMaxChunk);
  // The modulator: INPUT GAIN and GATE (the gate closes 6 dB below where it opens).
  if (s.gateAuto) s.gateThr = std::pow(10.0f, std::clamp(s.floorDb + s.autoMarginDb, kAutoMinDb, kAutoMaxDb) / 20.0f);
  float sq = 0.0f;
  for (int i = 0; i < n; ++i) {
    const float x = mod[i] * s.inGain;
    s.inGain += s.dInGain;
    sq += x * x;
    const float a = std::fabs(x);
    s.gateLevel += (a - s.gateLevel) * (a > s.gateLevel ? s.coefFast : s.coefSlow);
    if (s.gateThr <= 0.0f) {
      s.gateOpen = true;
    } else if (s.gateOpen) {
      if (s.gateLevel < s.gateThr * 0.5f) s.gateOpen = false;
    } else if (s.gateLevel > s.gateThr) {
      s.gateOpen = true;
    }
    s.gateGain += ((s.gateOpen ? 1.0f : 0.0f) - s.gateGain) * s.coefGate;
    const float mg = x * s.gateGain;
    // v0.99.14: high-shelf pre-emphasis before the analysis bank (after GATE/autoFloor).
    const float mp = s.preB0 * mg + s.preB1 * s.preX1 - s.preA1 * s.preY1;
    s.preX1 = mg;
    s.preY1 = mp;
    m[i] = mp;
  }
  if (n > 0) autoFloor(s, sq / static_cast<float>(n), n);
  // The carrier sum: soft polyphony leveling, pitched carrier ducking during
  // unvoiced consonants, and the UNVOICED noise riding on it.
  for (int i = 0; i < n; ++i) {
    const float c = car[i];
    const float a = std::fabs(c);
    s.carLevel += (a - s.carLevel) * (a > s.carLevel ? s.coefFast : s.coefSlow);
    const float carNorm = std::min(1.35f, 1.0f / (0.38f + 0.72f * s.carLevel));
    const float cn = c * carNorm;
    s.unv += (s.unvTarget - s.unv) * s.coefGate;
    const float duck = 1.0f - kUnvDuck * s.unv;
    // White noise through the 5.5 kHz low pass (transposed direct form II).
    const float w = rngBi(s.rng);
    const float nz = s.nzB0 * w + s.nzZ1;
    s.nzZ1 = s.nzB1 * w - s.nzA1 * nz + s.nzZ2;
    s.nzZ2 = s.nzB0 * w - s.nzA2 * nz;
    car[i] = cn * duck + nz * (s.carLevel * carNorm) * (s.unv * kUnvGain);
    out[i] = 0.0f;
  }
  const bool freeze = s.freeze;
  for (int k = 0; k < s.bands; ++k) {
    float* as = &s.aState[static_cast<size_t>(k) * 4];
    float* ss = &s.sState[static_cast<size_t>(k) * 4];
    const float a1 = s.aA1[k], a2 = s.aA2[k], a3 = s.aA3[k], ak = s.aK[k];
    const float b1 = s.sA1[k], b2 = s.sA2[k], b3 = s.sA3[k], bk = s.sK[k];
    const float atk = s.atk[k], rel = s.rel[k], dg = s.dgain[k];
    float env = s.env[k], g = s.gain[k], pk = 0.0f;
    for (int i = 0; i < n; ++i) {
      if (!freeze) {
        const float y = bandPass(bandPass(m[i], as, a1, a2, a3, ak), as + 2, a1, a2, a3, ak);
        const float r = std::fabs(y);
        env += (r - env) * (r > env ? atk : rel);
      }
      const float v = bandPass(bandPass(car[i], ss, b1, b2, b3, bk), ss + 2, b1, b2, b3, bk) * env * g;
      g += dg;
      out[i] += v;
      pk = std::max(pk, std::fabs(v));
    }
    s.env[k] = env;
    s.gain[k] = g;
    if (s.metering) s.outPeak[k] = std::max(pk, s.outPeak[k] * 0.97f);
  }
  for (int i = 0; i < n; ++i) car[i] = out[i];
}

}  // namespace vocoder
}  // namespace og
