// MODAL (modal synthesis, struck and bowed objects) mode, SPEC 6.13
// (v0.96.3, SPEC 19 #88).
//
//   EXCITER (mallet / noise burst / bow) --> RESONATOR (8 .. 32 resonances)
//
// RESONATOR: every resonance is one complex number that is rotated by its
// frequency and shrunk by its decay every sample, z <- r e^(jw) z + x; the
// output is the sum of the imaginary parts. |z| can only shrink without
// input, whatever happens to the coefficients (pitch bend, a material that
// jumps, the longest decay), so the bank cannot blow up; the frequency stays
// exact for low notes in single precision; and |z| is the level the screen
// shows. The price is four multiplications a resonance instead of two.
// The coefficients step once per control period (the phase and the level
// carry on, so no click); the output gains ramp per sample.
//
// MATERIAL: the frequency ratios of the resonances (tables below, with
// their sources). STRUCTURE raises them to a power 0.5 .. 2 (1 at 0.5).
// DECAY is the T60 of the lowest resonance, DAMP shortens the higher ones
// (T60 x ratio^(-2 DAMP)), BRIGHT sets their level (ratio^(-2 (1 - BRIGHT))),
// POSITION is where the sound is picked up (sin(pi (k + 1) x), x = 0.02 ..
// 0.5), SPACE spreads the resonances left and right. The levels are scaled
// so that their squares sum to a constant.
//
// EXCITER: MALLET is one raised-cosine pulse of unit area (8 ms soft .. 0.1 ms
// hard), NOISE a decaying burst of low-passed noise, BOW low-passed noise for
// as long as the key is held, fed in with sqrt(1 - r^2) per resonance so that
// the level it settles at does not depend on DECAY. No feedback anywhere.
#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/dsp_util.h"
#include "modes/mode.h"
#include "modes/modal.h"

namespace og {
namespace {

constexpr int kN = kModalMaxModes;
constexpr float kOut = 0.38f;            // the level of one full strike (the test modal.level: peaks up to 1.5)
constexpr float kTopOfBand = 0.4375f;    // of the sample rate (21 kHz at 48 kHz): no resonance above
constexpr float kFadeFrom = 0.375f;      // (18 kHz): the level fades out from here
constexpr float kT60 = 6.9077553f;       // ln(1000)
constexpr float kMaxT60 = 30.0f;         // seconds
constexpr float kHumLevel = 0.35f;       // the bell's hum (below the pitch)
constexpr float kBowLevel = 0.7f;
constexpr float kCeiling = 2.0f;         // strikes add up to this many full strikes

// v0.99.18: PIANO appended (a stiff string, below); saved by number, so only ever appended.
constexpr int kMaterialCount = kModalMaterialCount;
constexpr int kPiano = 7;
const char* const kMaterialNames[kMaterialCount] = {"string", "bar", "plate", "bell", "glass", "drum", "tube", "piano"};
const char* const kExciterNames[3] = {"mallet", "noise", "bow"};
const char* const kModesNames[4] = {"8", "16", "24", "32"};
enum Exc { kMallet, kNoise, kBow };

enum P { Material, Structure, Exciter, Hardness, BowPressure, Decay, Damp, Bright, Position, Modes, Space, ExcLevel, kCount };

const ParamDesc kParams[kCount] = {
    labelled(pEnum("material", kMaterialNames, kMaterialCount, 3, true), "MATERIAL"),
    labelled(pFloat("structure", 0.0f, 1.0f, 0.5f, ParamScale::Linear, 1.0f, true), "STRUCTURE", ParamUnit::None, 0.01f, 0.1f),
    labelled(pEnum("exciter", kExciterNames, 3, kMallet, true), "EXCITER"),
    labelled(pFloat("hardness", 0.0f, 1.0f, 0.6f, ParamScale::Linear, 1.0f), "HARDNESS", ParamUnit::None, 0.01f, 0.1f),
    labelled(pFloat("bow_pressure", 0.0f, 1.0f, 0.4f, ParamScale::Linear, 1.0f), "BOW PRESSURE", ParamUnit::None, 0.01f, 0.1f),
    labelled(pFloat("decay_ms", 50.0f, 20000.0f, 3000.0f, ParamScale::Log, 4.0f), "DECAY", ParamUnit::Ms),
    labelled(pFloat("damp", 0.0f, 1.0f, 0.3f, ParamScale::Linear, 1.0f, true), "DAMP", ParamUnit::None, 0.01f, 0.1f),
    labelled(pFloat("bright", 0.0f, 1.0f, 0.6f, ParamScale::Linear, 1.0f, true), "BRIGHT", ParamUnit::None, 0.01f, 0.1f),
    labelled(pFloat("position", 0.0f, 1.0f, 0.3f, ParamScale::Linear, 1.0f, true), "POSITION", ParamUnit::None, 0.01f, 0.1f),
    labelled(pEnum("modes", kModesNames, 4, 1), "MODES"),
    labelled(pFloat("space", 0.0f, 1.0f, 0.3f), "SPACE", ParamUnit::None, 0.01f, 0.1f),
    labelled(pFloat("exc_level", 0.0f, 1.0f, 0.8f, ParamScale::Linear, 1.0f), "EXC LEVEL", ParamUnit::None, 0.01f, 0.1f),
};

// mode1 = STRUCTURE, mode2 = BRIGHT, mode3 = DAMP, mode4 = POSITION,
// mode5 = HARDNESS, mode6 = DECAY, mode7 = EXC LEVEL, mode8 = BOW PRESSURE.
const ParamLayout kLayout = {kParams, kCount, {Structure, Bright, Damp, Position, Hardness, Decay, ExcLevel, BowPressure, -1}};

// The frequency ratios of the resonances, ascending, relative to the pitch.
struct Ratios {
  float r[7][kN];
  Ratios() {
    for (int k = 0; k < kN; ++k) {
      // STRING: an ideal string, the harmonic series.
      r[0][k] = static_cast<float>(k + 1);
      // BAR: a bar with free ends (Euler - Bernoulli; Fletcher & Rossing,
      // The Physics of Musical Instruments, 2nd ed., 2.15): f ~ b^2 with
      // b = 4.7300, 7.8532, 10.9956, 14.1372, then (2n + 1) pi / 2
      // (1, 2.756, 5.404, 8.933, 13.344 ...).
      static const double kBeta[4] = {4.7300, 7.8532, 10.9956, 14.1372};
      const double b = k < 4 ? kBeta[k] : (2.0 * (k + 1) + 1.0) * kPi * 0.5;
      r[1][k] = static_cast<float>((b / kBeta[0]) * (b / kBeta[0]));
      // TUBE: the air in a pipe closed at one end, the odd harmonics
      // (Fletcher & Rossing 8.1).
      r[6][k] = static_cast<float>(2 * k + 1);
    }
    // PLATE: a square plate with simply supported edges, f ~ m^2 + n^2
    // (Fletcher & Rossing 3.12); (m^2 + n^2) / 2 for the first 32 distinct
    // values.
    static const float kPlate[kN] = {1.0f,  2.5f,  4.0f,  5.0f,  6.5f,  8.5f,  9.0f,  10.0f, 12.5f, 13.0f, 14.5f,
                                     16.0f, 17.0f, 18.5f, 20.0f, 20.5f, 22.5f, 25.0f, 26.0f, 26.5f, 29.0f, 30.5f,
                                     32.5f, 34.0f, 36.0f, 36.5f, 37.0f, 40.0f, 41.0f, 42.5f, 44.5f, 45.0f};
    // BELL: a tuned church bell relative to its prime, the pitch that is
    // heard: hum 0.5, prime 1, tierce 1.2, quint 1.5, nominal 2, then 2.5,
    // 2.61, 3, 4, 5.33, 6.67, 8 (Fletcher & Rossing 21.2, Rossing & Perrin,
    // "Vibrations of bells", Applied Acoustics 20, 1987). The values above 8
    // are an extrapolation of that spacing, not measurements.
    static const float kBell[kN] = {0.5f,  1.0f,  1.2f,  1.5f,  2.0f,  2.5f,  2.61f, 3.0f,  4.0f,  5.33f, 6.67f,
                                    8.0f,  9.4f,  10.9f, 12.4f, 14.0f, 15.6f, 17.3f, 19.0f, 20.8f, 22.6f, 24.5f,
                                    26.4f, 28.4f, 30.4f, 32.5f, 34.6f, 36.8f, 39.0f, 41.3f, 43.6f, 46.0f};
    // GLASS: the rim of a wine glass, the resonances with 2, 3, 4, 5, 6 nodal
    // diameters: 1, 2.32, 4.25, 6.63, 9.38 (Rossing, "Acoustics of the glass
    // harmonica", JASA 95, 1994); above that ~ m^2 (French, "In vino
    // veritas", Am. J. Phys. 51, 1983), an extrapolation.
    static const float kGlass5[5] = {1.0f, 2.32f, 4.25f, 6.63f, 9.38f};
    // DRUM: an ideal circular membrane, the zeros of the Bessel functions
    // J_m divided by the first (Fletcher & Rossing 3.6: 1, 1.594, 2.136,
    // 2.296, 2.653, 2.918 ...).
    static const float kBessel[kN] = {2.4048f,  3.8317f,  5.1356f,  5.5201f,  6.3802f,  7.0156f,  7.5883f,  8.4172f,
                                      8.6537f,  8.7715f,  9.7610f,  9.9361f,  10.1735f, 11.0647f, 11.0864f, 11.6198f,
                                      11.7915f, 12.2251f, 12.3386f, 13.0152f, 13.3237f, 13.3543f, 13.5893f, 14.3725f,
                                      14.4755f, 14.7960f, 14.8213f, 14.9309f, 15.5898f, 15.7002f, 16.0378f, 16.2235f};
    for (int k = 0; k < kN; ++k) {
      r[2][k] = kPlate[k];
      r[3][k] = kBell[k];
      r[4][k] = k < 5 ? kGlass5[k] : kGlass5[4] * static_cast<float>((k + 2) * (k + 2)) / 36.0f;
      r[5][k] = kBessel[k] / kBessel[0];
    }
  }
};
const Ratios kRatios;

// Left / right of each resonance, -1 .. 1 (the lowest in the middle).
inline float panOf(int k) {
  static const float kStep[4] = {1.0f, 0.55f, 0.8f, 0.35f};
  return k == 0 ? 0.0f : ((k & 1) ? -1.0f : 1.0f) * kStep[(k >> 1) & 3];
}

inline float structurePower(float structure) { return std::exp2(2.0f * std::clamp(structure, 0.0f, 1.0f) - 1.0f); }

// PIANO (v0.99.18): a stiff string, f_k = k sqrt(1 + B k^2) / sqrt(1 + B)
// (Fletcher & Rossing, The Physics of Musical Instruments, 2nd ed., 2.18 and
// 12.3): the low partials stay almost harmonic, the high ones are stretched
// more and more; divided by sqrt(1 + B) so that the first is the key's pitch.
// B follows a concert grand's curve over the key (smallest, 1e-4, about A2;
// x2 every 7.5 semitones above, x2 per 24 semitones below: C1 1.8e-4, C4
// 4e-4, C6 3.7e-3), times (2 STRUCTURE)^2: STRUCTURE 0 = harmonic, 0.5 = the
// curve, 1 = four times it.
inline float pianoB(int note, float structure) {
  const float n = static_cast<float>(note);
  const float oct = n >= 45.0f ? (n - 45.0f) / 7.5f : (45.0f - n) / 24.0f;
  const float s = 2.0f * std::clamp(structure, 0.0f, 1.0f);
  return 1.0e-4f * std::exp2(std::min(oct, 12.0f)) * s * s;
}

// The resonances' ratios of a material (ascending).
void materialRatios(int material, float structure, int note, float* out) {
  if (material == kPiano) {
    const double b = pianoB(note, structure);
    const double n0 = 1.0 / std::sqrt(1.0 + b);
    for (int k = 0; k < kN; ++k) {
      const double kk = k + 1;
      out[k] = static_cast<float>(kk * std::sqrt(1.0 + b * kk * kk) * n0);
    }
    return;
  }
  const float pw = structurePower(structure);
  for (int k = 0; k < kN; ++k) out[k] = std::pow(kRatios.r[material][k], pw);
}

inline float positionX(float position) { return 0.02f + 0.48f * std::clamp(position, 0.0f, 1.0f); }
inline float brightOf(float ratio, float bright) {
  return ratio < 1.0f ? kHumLevel : std::pow(ratio, -2.0f * (1.0f - std::clamp(bright, 0.0f, 1.0f)));
}
inline float dampOf(float ratio, float damp) {
  return ratio < 1.0f ? 1.0f : std::pow(ratio, -2.0f * std::clamp(damp, 0.0f, 1.0f));
}
inline float fadeOf(float w) {  // w: cycles per sample
  return std::clamp((kTopOfBand - w) / (kTopOfBand - kFadeFrom), 0.0f, 1.0f);
}

// sin and cos of x in 0 .. pi (Taylor around 0 after folding at pi / 2;
// the relative error stays below 1e-7 near 0, where the low notes are).
inline void sinCos(double x, double& sn, double& cs) {
  const bool hi = x > kPi * 0.5;
  if (hi) x = kPi - x;
  const double x2 = x * x;
  sn = x * (1.0 + x2 * (-1.0 / 6 + x2 * (1.0 / 120 + x2 * (-1.0 / 5040 + x2 * (1.0 / 362880 + x2 * (-1.0 / 39916800))))));
  cs = 1.0 + x2 * (-0.5 + x2 * (1.0 / 24 + x2 * (-1.0 / 720 + x2 * (1.0 / 40320 + x2 * (-1.0 / 3628800 + x2 / 479001600)))));
  if (hi) cs = -cs;
}

struct State {
  alignas(16) float zr[kN], zi[kN], c[kN], s[kN], in[kN], gL[kN], dgL[kN], gR[kN], dgR[kN];
  float ratio[kN], dampF[kN], brightF[kN];  // kept while their parameters stand
  int cMaterial, cNote;  // cNote: PIANO's ratios depend on the key (v0.99.18)
  float cStructure, cDamp, cBright;
  int active, nProc;
  float level;        // the bank's level in full strikes
  float velocity;
  // Exciter
  int mPos, mLen;
  float mAmp, mPh, mStep;
  float nEnv, nDec, lp, lpC;
  float bow, bowTarget, bowC, rough, roughT, press;
  int roughLeft, roughLen;
  uint32_t rng;
  bool stereo, fresh, silent, bowing, noiseOn;
};
static_assert(sizeof(State) <= kModeStateBytes, "modal state");

inline float rnd(uint32_t& x) {
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  return static_cast<float>(static_cast<int32_t>(x)) * (1.0f / 2147483648.0f);
}

size_t noWork(double) { return 0; }

void noteOn(ModeVoiceState& ms, const ModeContext& ctx) {
  State& s = ms.as<State>();
  if (!ctx.legato) {
    s = State{};
    s.cMaterial = -1;
    s.fresh = true;
    s.rng = ctx.seed | 1u;
  }
  const float* p = ctx.params;
  const float sr = static_cast<float>(ctx.sampleRate);
  s.velocity = ctx.velocity;
  s.silent = false;
  // A strike on a bank that still rings adds to it, up to kCeiling strikes.
  const float room = std::clamp(kCeiling - s.level, 0.0f, 1.0f);
  const float strike = p[ExcLevel] * ctx.velocity * room;
  const int exc = static_cast<int>(p[Exciter]);
  // A harder hit is a little brighter: +-0.1 of HARDNESS over the velocity.
  const float hard = std::clamp(p[Hardness] + 0.2f * (ctx.velocity - 0.5f), 0.0f, 1.0f);
  if (exc == kMallet) {
    s.mLen = std::max(2, static_cast<int>(0.008f * std::exp2(-6.3f * hard) * sr));
    s.mPos = 0;
    s.mAmp = strike / static_cast<float>(s.mLen);
    s.mStep = static_cast<float>(kTwoPi) / static_cast<float>(s.mLen);
  } else if (exc == kNoise) {
    const float tau = 0.03f * std::exp2(-4.0f * hard) * sr;  // 30 ms .. 1.9 ms
    s.nDec = std::exp(-1.0f / tau);
    // Unit-variance noise under exp(-n / tau) leaves a resonance at sqrt(tau / 2).
    s.nEnv = strike * 0.6f * 1.7320508f * std::sqrt(2.0f / tau);
    s.noiseOn = true;
  }
}

void control(ModeVoiceState& ms, const ModeContext& ctx) {
  State& s = ms.as<State>();
  const float* p = ctx.params;
  const double sr = ctx.sampleRate;
  const int material = std::clamp(static_cast<int>(p[Material]), 0, kMaterialCount - 1);
  const float structure = std::clamp(p[Structure], 0.0f, 1.0f);
  const float damp = std::clamp(p[Damp], 0.0f, 1.0f), bright = std::clamp(p[Bright], 0.0f, 1.0f);
  if (material != s.cMaterial || structure != s.cStructure || (material == kPiano && ctx.note != s.cNote)) {
    materialRatios(material, structure, ctx.note, s.ratio);
    s.cMaterial = material;
    s.cStructure = structure;
    s.cNote = ctx.note;
    s.cDamp = s.cBright = -1.0f;
  }
  if (damp != s.cDamp) {
    for (int k = 0; k < kN; ++k) s.dampF[k] = dampOf(s.ratio[k], damp);
    s.cDamp = damp;
  }
  if (bright != s.cBright) {
    for (int k = 0; k < kN; ++k) s.brightF[k] = brightOf(s.ratio[k], bright);
    s.cBright = bright;
  }
  const int exc = static_cast<int>(p[Exciter]);
  const int modes = 8 * (std::clamp(static_cast<int>(p[Modes]), 0, 3) + 1);
  const double w0 = modeNoteToInc(ctx.pitch, sr);  // cycles per sample
  const float x0 = kT60 / (p[Decay] * 0.001f * static_cast<float>(sr));
  const float xMin = kT60 / (kMaxT60 * static_cast<float>(sr));
  // The pickup: sin((k + 1) th) by its recurrence.
  double sn, cs;
  sinCos(kPi * positionX(p[Position]), sn, cs);
  float pa = 0.0f, pb = static_cast<float>(sn);
  const float twoCos = static_cast<float>(2.0 * cs);
  float a[kN];
  float sum = 0.0f;
  int active = 0;
  for (int k = 0; k < modes; ++k) {
    const double w = w0 * static_cast<double>(s.ratio[k]);
    if (w >= kTopOfBand) break;
    active = k + 1;
    const float x = std::clamp(x0 / s.dampF[k], xMin, 0.03f);
    const float r = 1.0f - x + 0.5f * x * x;  // exp(-x)
    double sw, cw;
    sinCos(kTwoPi * w, sw, cw);
    s.c[k] = r * static_cast<float>(cw);
    s.s[k] = r * static_cast<float>(sw);
    s.in[k] = exc == kBow ? std::sqrt(1.0f - r * r) : 1.0f;
    a[k] = s.brightF[k] * fadeOf(static_cast<float>(w)) * pb;
    sum += a[k] * a[k];
    const float pn = twoCos * pb - pa;
    pa = pb;
    pb = pn;
  }
  const float norm = kOut / std::sqrt(std::max(sum, 1e-12f));
  const float space = std::clamp(p[Space], 0.0f, 1.0f);
  s.stereo = space > 0.0f;
  const float inv = 1.0f / static_cast<float>(ctx.period);
  float e = 0.0f;
  for (int k = 0; k < kN; ++k) {
    float tl = 0.0f, tr = 0.0f;
    if (k < active) {
      const float g = a[k] * norm;
      e += g * g * (s.zr[k] * s.zr[k] + s.zi[k] * s.zi[k]);
      if (s.stereo) {
        const float pan = space * panOf(k);
        tl = g * std::sqrt(1.0f - pan);
        tr = g * std::sqrt(1.0f + pan);
      } else {
        tl = tr = g;
      }
    }
    if (s.fresh) {
      s.gL[k] = tl;
      s.gR[k] = tr;
      s.dgL[k] = s.dgR[k] = 0.0f;
    } else {
      s.dgL[k] = (tl - s.gL[k]) * inv;
      s.dgR[k] = (tr - s.gR[k]) * inv;
    }
  }
  // Resonances that left (fewer MODES, a higher pitch) fade over this period,
  // then stop.
  s.nProc = (std::max(active, s.active) + 3) & ~3;
  for (int k = std::max(active, s.active); k < kN; ++k) {
    s.zr[k] = s.zi[k] = 0.0f;
    s.gL[k] = s.gR[k] = s.dgL[k] = s.dgR[k] = 0.0f;
    if (k >= active) s.c[k] = s.s[k] = s.in[k] = 0.0f;
  }
  s.active = active;
  s.level = std::sqrt(e) / kOut;
  s.fresh = false;

  // Exciter.
  const float srF = static_cast<float>(sr);
  const float hard = std::clamp(p[Hardness], 0.0f, 1.0f);
  s.lpC = std::min(1.0f, 1.0f - std::exp(-static_cast<float>(kTwoPi) * 300.0f * std::exp2(6.0f * hard) / srF));
  s.press = std::clamp(p[BowPressure], 0.0f, 1.0f);
  s.bowC = 1.0f - std::exp(-1.0f / (0.02f * srF));
  s.roughLen = std::max(8, static_cast<int>(srF / 70.0f));
  s.bowing = exc == kBow && ctx.held;
  s.bowTarget = s.bowing ? kBowLevel * std::clamp(p[ExcLevel], 0.0f, 1.0f) * s.velocity * (0.6f + 0.8f * s.press) : 0.0f;
  s.noiseOn = s.nEnv >= 1e-6f || s.bow >= 1e-6f || s.bowTarget > 0.0f;
  const bool idle = s.mPos >= s.mLen && !s.noiseOn;
  if (idle && s.level < 1e-5f) {
    if (!s.silent) {
      for (int k = 0; k < kN; ++k) s.zr[k] = s.zi[k] = 0.0f;
      s.lp = s.bow = s.nEnv = 0.0f;
    }
    s.silent = true;
  } else {
    s.silent = false;
  }
}

// The exciter's n samples into x.
inline void excite(State& s, float* x, int n) {
  const bool noise = s.noiseOn;  // decided per control period: the same however the block is split
  for (int i = 0; i < n; ++i) {
    float v = 0.0f;
    if (s.mPos < s.mLen) {
      v = s.mAmp * (1.0f - std::cos(s.mStep * (static_cast<float>(s.mPos) + 0.5f)));
      ++s.mPos;
    }
    if (noise) {
      s.lp += s.lpC * (rnd(s.rng) * 1.7320508f - s.lp);
      v += s.lp * s.nEnv;
      s.nEnv *= s.nDec;
      s.bow += s.bowC * (s.bowTarget - s.bow);
      // The bow's grain: its level jumps about 70 times a second, the more
      // the harder it is pressed.
      if (--s.roughLeft <= 0) {
        s.roughLeft = s.roughLen;
        s.roughT = 1.0f + s.press * rnd(s.rng);
      }
      s.rough += 0.02f * (s.roughT - s.rough);
      v += s.lp * s.bow * s.rough;
    }
    x[i] = v;
  }
}

template <bool STEREO>
void renderT(State& s, float* l, float* r, int n) {
  alignas(16) float x[64];
  alignas(16) float accL[64][4];
  alignas(16) float accR[64][4];
  excite(s, x, n);
  for (int i = 0; i < n; ++i)
    for (int j = 0; j < 4; ++j) accL[i][j] = accR[i][j] = 0.0f;
  for (int k = 0; k < s.nProc; k += 4) {
    alignas(16) float zr[4], zi[4], c[4], sn[4], in[4], gL[4], dL[4], gR[4], dR[4];
    for (int j = 0; j < 4; ++j) {
      zr[j] = s.zr[k + j];
      zi[j] = s.zi[k + j];
      c[j] = s.c[k + j];
      sn[j] = s.s[k + j];
      in[j] = s.in[k + j];
      gL[j] = s.gL[k + j];
      dL[j] = s.dgL[k + j];
      gR[j] = s.gR[k + j];
      dR[j] = s.dgR[k + j];
    }
    for (int i = 0; i < n; ++i) {
      const float xi = x[i];
      for (int j = 0; j < 4; ++j) {
        const float nr = c[j] * zr[j] - sn[j] * zi[j] + in[j] * xi;
        const float ni = sn[j] * zr[j] + c[j] * zi[j];
        zr[j] = nr;
        zi[j] = ni;
        accL[i][j] += ni * gL[j];
        gL[j] += dL[j];
        if (STEREO) accR[i][j] += ni * gR[j];
        gR[j] += dR[j];
      }
    }
    for (int j = 0; j < 4; ++j) {
      s.zr[k + j] = zr[j];
      s.zi[k + j] = zi[j];
      s.gL[k + j] = gL[j];
      s.gR[k + j] = gR[j];
    }
  }
  for (int i = 0; i < n; ++i) {
    l[i] = (accL[i][0] + accL[i][1]) + (accL[i][2] + accL[i][3]);
    if (STEREO) r[i] = (accR[i][0] + accR[i][1]) + (accR[i][2] + accR[i][3]);
  }
}

bool render(ModeVoiceState& ms, const PatchResources&, float* l, float* r, int n) {
  State& s = ms.as<State>();
  const bool stereo = s.stereo && r != nullptr;
  if (s.silent) {
    for (int i = 0; i < n; ++i) l[i] = 0.0f;
    if (stereo)
      for (int i = 0; i < n; ++i) r[i] = 0.0f;
    return stereo;
  }
  for (int done = 0; done < n;) {
    const int m = std::min(n - done, 64);
    if (stereo) renderT<true>(s, l + done, r + done, m);
    else renderT<false>(s, l + done, nullptr, m);
    done += m;
  }
  return stereo;
}

// og_bench: see docs/benchmarks.md (v0.96.3).
float cpuCost(const float* p, const PatchResources*) {
  const float modes = static_cast<float>(8 * (std::clamp(static_cast<int>(p[Modes]), 0, 3) + 1));
  const bool stereo = p[Space] > 0.0f, bow = static_cast<int>(p[Exciter]) == kBow;
  return kModalBaseNs + (stereo ? kModalStereoNs : 0.0f) + (bow ? kModalBowNs : 0.0f) +
         modes * (kModalPerModeNs + (stereo ? kModalStereoModeNs : 0.0f) + (bow ? kModalBowModeNs : 0.0f));
}

bool stereoOut(const float* p, const PatchResources*) { return p[Space] > 0.0f; }

void display(const ModeVoiceState& ms, const float* params, const PatchResources&, ModeDisplay& out) {
  // The level |z| of every resonance (1 = a full strike): 0 .. 15 in
  // grainPos, 16 .. 31 in grainLen.
  const State& s = ms.as<State>();
  out.grains = 16;
  for (int k = 0; k < 16; ++k) {
    out.grainPos[static_cast<size_t>(k)] = std::sqrt(s.zr[k] * s.zr[k] + s.zi[k] * s.zi[k]);
    out.grainLen[static_cast<size_t>(k)] = std::sqrt(s.zr[k + 16] * s.zr[k + 16] + s.zi[k + 16] * s.zi[k + 16]);
  }
  out.value = params[Position];
  out.value2 = s.level;
}

}  // namespace

int modalPicture(const float* p, double pitch, double sampleRate, float* ratio, float* gain) {
  const int material = std::clamp(static_cast<int>(p[Material]), 0, kMaterialCount - 1);
  float rts[kN];
  materialRatios(material, p[Structure], static_cast<int>(std::lround(pitch)), rts);
  const int modes = 8 * (std::clamp(static_cast<int>(p[Modes]), 0, 3) + 1);
  const double w0 = modeNoteToInc(pitch, sampleRate);
  const double th = kPi * positionX(p[Position]);
  int active = 0;
  float sum = 0.0f;
  for (int k = 0; k < modes; ++k) {
    const float rt = rts[k];
    const double w = w0 * static_cast<double>(rt);
    if (w >= kTopOfBand) break;
    active = k + 1;
    ratio[k] = rt;
    gain[k] = brightOf(rt, p[Bright]) * fadeOf(static_cast<float>(w)) * static_cast<float>(std::sin(th * (k + 1)));
    sum += gain[k] * gain[k];
  }
  const float norm = 1.0f / std::sqrt(std::max(sum, 1e-12f));
  for (int k = 0; k < active; ++k) gain[k] *= norm;
  return active;
}

extern const ModeOps kModalModeOps = {
    "modal", &kLayout, cpuCost, true, noWork, noteOn, control, render, stereoOut, display,
};

}  // namespace og
