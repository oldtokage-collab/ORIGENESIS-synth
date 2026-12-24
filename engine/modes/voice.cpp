// VOICE mode, SPEC 6.10 (v0.79, consonants and lyrics v0.80): formant
// synthesis of a singing / speaking voice, aimed at a robotic, retro
// electronic voice rather than a natural one.
//
// Source (vocal folds): a band-limited Rosenberg glottal pulse with lip
// radiation (WaveLibrary::glottal, 8 shapes from soft to tense, crossfaded by
// TENSE), plus breath noise (BREATH; 1 = whisper, no voicing), small pitch /
// level jitter (JITTER) and a delayed vibrato. Mouth: five 2-pole resonators
// in cascade (Klatt type, unity gain at DC), F1..F3 from the vowel table
// (a -> i -> u -> e -> o, continuous VOWEL 0..4), F4 / F5 fixed, all shifted
// together by SHIFT (body size) and F1..F3 trimmed per patch.
//
// Lyrics (v0.80): when the patch has lyrics, each note sings one syllable
// (the engine moves the cursor, ModeContext::syllable). The syllable is a
// short list of segments built from the phoneme table (voice_phonemes.cpp):
// closure (silence or a weak voice bar), noise burst, frication (band noise
// added after the formants), nasal murmur, flap, semivowel hold or
// aspiration (noise through the formants), then a formant transition into
// the vowel. The syllable's vowel replaces VOWEL.
//
// Level: the cascade's loudness depends on where the harmonics fall against
// the formants (a vowel can differ by 20 dB between notes), so a slow level
// follower holds each voice at a fixed RMS; NORMALIZE blends between that and
// a fixed gain (0 = the vowels' natural level differences). The follower runs
// on the vowel only: during a consonant the gain of the previous vowel is
// kept, and the consonant's own level comes from the phoneme table.
//
// Matrix targets: mode1 = vowel, mode2 = shift, mode3 = breath, mode4 = tense.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/dsp_util.h"
#include "core/wavetable.h"
#include "modes/mode.h"
#include "modes/voice_phonemes.h"

namespace og {
namespace {

enum P { Vowel, Shift, Breath, Tense, Jitter, VibRate, VibDepth, VibDelay, F1Trim, F2Trim, F3Trim, Normalize, kCount };

const ParamDesc kParams[kCount] = {
    pFloat("vowel", 0.0f, 4.0f, 0.0f, ParamScale::Linear, 4.0f, true),   // 0 a, 1 i, 2 u, 3 e, 4 o
    pFloat("shift", -12.0f, 12.0f, 0.0f, ParamScale::Linear, 12.0f, true),  // formants, semitones
    pFloat("breath", 0.0f, 1.0f, 0.05f, ParamScale::Linear, 1.0f),
    pFloat("tense", 0.0f, 1.0f, 0.5f, ParamScale::Linear, 1.0f),
    pFloat("jitter", 0.0f, 1.0f, 0.1f),
    pFloat("vib_rate", 0.1f, 12.0f, 5.5f, ParamScale::Log),
    pFloat("vib_depth", 0.0f, 100.0f, 0.0f),     // cents
    pFloat("vib_delay", 0.0f, 2000.0f, 300.0f),  // ms
    labelled(pFloat("f1_trim", -50.0f, 50.0f, 0.0f), "OPEN TRIM"),      // percent
    labelled(pFloat("f2_trim", -50.0f, 50.0f, 0.0f), "TONGUE TRIM"),
    labelled(pFloat("f3_trim", -50.0f, 50.0f, 0.0f), "TONE TRIM"),
    pFloat("normalize", 0.0f, 1.0f, 1.0f),       // v0.80: 1 = every vowel at one level
};
const ParamLayout kLayout = {kParams, kCount, {Vowel, Shift, Breath, Tense, -1, -1, -1, -1, -1}};

constexpr int kFormants = 5;
// Japanese vowels a, i, u (unrounded), e, o: F1..F3 in Hz (SPEC 6.10).
const float kVowelTable[5][3] = {
    {800.0f, 1200.0f, 2500.0f},  // a
    {300.0f, 2300.0f, 3000.0f},  // i
    {330.0f, 1400.0f, 2400.0f},  // u
    {500.0f, 1900.0f, 2500.0f},  // e
    {500.0f, 850.0f, 2500.0f},   // o
};
const float kF4 = 3500.0f, kF5 = 4500.0f;
const float kBandwidth[kFormants] = {80.0f, 100.0f, 120.0f, 150.0f, 200.0f};
constexpr float kTargetRms = 0.25f;     // -12 dBFS per voice
constexpr float kWhisperDrop = 0.5f;    // a whisper (breath 1) is 6 dB quieter
constexpr float kNoiseGain = 0.6f;      // breath noise against the voiced source
constexpr float kSourceH1 = 0.32f;      // first-harmonic level of the glottal tables (estimate)
constexpr double kFollowSec = 0.1;      // level follower time constant
constexpr double kFollowFastSec = 0.02; // ... during the first 50 ms
constexpr float kMaxGain = 100.0f;
constexpr float kVibFadeSec = 0.3f;     // vibrato fade-in after the delay
// NORMALIZE 0: one fixed gain for every vowel and note, set so that the
// vowels average the follower's level (og_bench-style measurement, v0.80).
constexpr float kFixedGain = 0.21f;
// Consonants (v0.80).
constexpr double kSmoothSec = 0.002;      // voice level changes between segments
constexpr double kFricAttackSec = 0.005;  // frication noise fade-in
// ... and fade-out (v0.84: 8 ms left the hiss 15-20 ms on top of the vowel
// onset, heard as "su" after s / z / ts / ch).
constexpr double kFricReleaseSec = 0.003;
constexpr double kBurstReleaseSec = 0.0015; // the band part of a burst stops quickly (v0.84: 3 -> 1.5 ms)
constexpr double kBurstBandDecaySec = 0.0015; // v0.84: the band part decays after its rise
// v0.82 (second listening notes): the burst goes mainly through the formants
// (fused with the voice; v0.81's bare band-noise tick sounded like a click),
// with a softened, quieter band part for the place colour.
constexpr double kBurstAttackSec = 0.003;  // v0.84: 3 ms from zero (v0.83: 2.5 ms from 0.25)
// The band part follows the burst's own rise; this only smooths its steps.
constexpr double kBurstEdgeSec = 0.0005;
// (v0.83: the band part of the burst is per consonant, PhonemeDef::burstBand)
constexpr float kBurstFormantDb = -4.0f;   // burst through the formants against noiseDb
constexpr double kFlapOnsetSec = 0.015;    // r: the voice comes back smoothly (not a stop)
constexpr double kNasalReleaseSec = 0.012; // the nasal zero fades out after m / n
constexpr float kFricAmDepth = 0.7f;       // z / j: noise pulsed with the voice
constexpr float kNasalZeroBw = 200.0f;     // bandwidth of the nasal anti-resonance (Hz)
constexpr double kOnsetSec = 0.006;       // the voice comes in after a consonant (v0.81)
constexpr double kAspFadeSec = 0.010;     // breath after VOT fades as the voice comes in
// The transition starts between the vowel and the consonant's locus, not at
// the locus (v0.81: a full glide from the locus sounded like y / r).
constexpr float kLocusPart = 0.5f;
constexpr float kNasalLevel = 0.5f;       // syllabic ん: 6 dB below a vowel
constexpr float kCodaDb = -6.0f;          // final ん after the vowel
constexpr int kMaxSegs = 10;

struct Resonator {
  float a, b, c, da, db, dc, y1, y2;
};

inline float safePower(float p) { return (std::isfinite(p) && p > 1e-12f) ? p : 1e-12f; }
inline double safePowerD(double p) { return (std::isfinite(p) && p > 1e-12) ? p : 1e-12; }
inline float safeGain(float g) { return (std::isfinite(g) && g > 1e-9f) ? g : 1e-9f; }
constexpr float kResonatorLimit = 1e4f;
constexpr double kShiftSmoothSec = 0.004;  // smooth abrupt SHIFT jumps to prevent parametric blow-up

// Anti-resonator (a zero pair, Klatt type, unity gain at DC): the nasal
// "valley" of m / n / ん (v0.82). y = A x + B x[n-1] + C x[n-2].
struct Zero {
  float A, B, C;
};

// Formant shape: F1..F3 in Hz (before trims and SHIFT) and bandwidth factors.
struct Shape {
  float f[3];
  float bw[kFormants];
};

const float kOpenBw[kFormants] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
const float kNasalBw[kFormants] = {1.2f, 3.0f, 3.0f, 2.5f, 2.5f};  // nasal: highs damped
const float kBarBw[kFormants] = {1.5f, 4.0f, 4.0f, 4.0f, 4.0f};    // voice bar: little more than F1

Shape makeShape(const float* f, const float* bw) {
  Shape s{};
  for (int k = 0; k < 3; ++k) s.f[k] = f[k];
  for (int k = 0; k < kFormants; ++k) s.bw[k] = bw[k];
  return s;
}

Shape vowelShape(int v) {
  return v >= 0 && v < 5 ? makeShape(kVowelTable[v], kOpenBw) : makeShape(kNasalNFormants, kNasalBw);
}

Shape lerpShape(const Shape& a, const Shape& b, float t) {
  Shape s{};
  for (int k = 0; k < 3; ++k) s.f[k] = a.f[k] + (b.f[k] - a.f[k]) * t;
  for (int k = 0; k < kFormants; ++k) s.bw[k] = a.bw[k] + (b.bw[k] - a.bw[k]) * t;
  return s;
}

enum SegKind : uint8_t {
  SegGap,       // っ: silence
  SegClosure,   // plosive closure: silence, or a weak voice bar when voiced
  SegBurst,     // noise burst
  SegFric,      // frication noise (voiced: with the voice)
  SegMurmur,    // nasal murmur
  SegFlap,      // r: a short dip of the voice
  SegHold,      // y / w: the semivowel mouth
  SegAspirate,  // h: breath through the vowel's formants
  SegTrans,     // formants move into the vowel
  SegVowel,     // the vowel (level follower on)
  SegCodaN,     // formants move into ん
  SegNasal,     // ん held
  SegVot,       // k t p ts ch: breath through the formants before the voice (v0.81)
};

struct Segment {
  uint8_t kind;
  int32_t len;  // samples; < 0 = until the note ends
};

struct State {
  double phase;
  double inc, dinc;  // phase increment and its per-sample ramp
  int tableA, level;
  float mix;                       // crossfade tableA -> tableA + 1
  float voiced, dVoiced, noise, dNoise;
  Resonator res[kFormants];
  double vibPhase;
  double age;                      // seconds since note-on
  float jitPitch, jitAmp;          // current jitter (semitones, linear gain offset)
  Rng rng = Rng(1u);
  float power;                     // follower: mean square of the raw output
  float gain, dGain;               // output gain and its per-sample ramp
  float follow;                    // follower coefficient
  double ratio = 1.0;              // smoothed SHIFT ratio (v0.99.1.1)
  bool fresh;
  // v0.80: lyrics.
  bool lyric;                      // singing syllables (the patch has lyrics)
  bool pending;                    // a syllable starts at the next control()
  bool pendingLegato;              // ... with shortened consonants
  bool prevCoda;                   // the previous syllable ended in ん
  bool codaDone;                   // this syllable's final ん has started
  bool following;                  // the level follower runs (vowel)
  bool fricOn;                     // the band-noise path runs
  Syllable syl;
  uint32_t serial;
  Segment segs[kMaxSegs];
  int segCount, segIndex;
  int32_t segPos;                  // samples into the current segment
  int lastPeriod;
  Shape cur, vowel, locus, bar, murmur, nasal, transFrom, holdFrom, codaFrom;
  float vScale;                    // consonant level of the voice (smoothed)
  float segScale;                  // level-matched voice scale of the segment
  float transScale0;               // vScale where the transition starts
  float asp, dAsp, aspScale, aspStart;  // aspiration: noise into the formants
  float fric, dFric, fricFull;          // band noise, added after the formants
  float fb0, fa1, fa2, fx1, fx2, fy1, fy2;
  float fx3, fx4, fy3, fy4;        // second band-pass stage (v0.81: 4th order)
  // v0.85: 4th-order Butterworth low-pass after the band (the top of the
  // noise, heard as a piercing "su" / "chi" at the onset).
  bool noiseLp;
  float lpB0[2], lpA1[2], lpA2[2];
  float lpZ[2][4];                 // x1 x2 y1 y2 per stage
  float lpDropDb;                  // level change of the band by the low-pass (dB, <= 0)
  bool burstNoise;                 // the band noise comes from a burst (short release)
  // v0.82
  float burstScale;                // burst noise into the formants (peak)
  float onsetSec;                  // how fast the voice comes in in this transition
  float fricAm;                    // depth of the voice pulsing of the band noise (z / j)
  float zeroHz;                    // nasal anti-resonance of this syllable's consonant
  float zeroW;                     // its weight now (0 = off)
  Zero zero;                       // current anti-resonator (interpolated by zeroW)
  float zx1, zx2;
  float gFrozen, gVowel, pVowel;   // gains of the previous / next vowel
  double vowelAge;
  double sylAge;                   // seconds since current syllable started (for mouth consonant animation)
};

size_t workFloats(double) { return 0; }

void noteOn(ModeVoiceState& ms, const ModeContext& ctx) {
  State& s = ms.as<State>();
  if (ctx.legato) return;  // a new syllable during the note arrives in control()
  s = State{};
  s.rng = Rng(ctx.seed * 2654435761u + 0x1F3Du);
  s.fresh = true;
  if (ctx.hasSyllable) {
    s.lyric = true;
    s.pending = true;
    s.pendingLegato = ctx.syllableLegato;
    s.syl = ctx.syllable;
    s.serial = ctx.syllableSerial;
  }
}

void setResonator(Resonator& r, double f, double bw, double sr) {
  if (!std::isfinite(f) || !std::isfinite(bw) || f >= 0.45 * sr || f <= 0.0) {  // above the usable range: pass through
    r.a = 1.0f;
    r.b = r.c = 0.0f;
    r.da = r.db = r.dc = 0.0f;
    return;
  }
  const double t = 1.0 / sr;
  const double c = -std::exp(-kTwoPi * std::max(bw, 1.0) * t);
  const double b = 2.0 * std::exp(-kPi * std::max(bw, 1.0) * t) * std::cos(kTwoPi * f * t);
  r.a = static_cast<float>(1.0 - b - c);
  r.b = static_cast<float>(b);
  r.c = static_cast<float>(c);
  r.da = r.db = r.dc = 0.0f;
}

void rampResonator(Resonator& r, double f, double bw, double sr, bool fresh, int period) {
  Resonator tgt{};
  setResonator(tgt, f, bw, sr);
  if (fresh || period <= 0) {
    r.a = tgt.a;
    r.b = tgt.b;
    r.c = tgt.c;
    r.da = r.db = r.dc = 0.0f;
  } else {
    const float inv = 1.0f / static_cast<float>(period);
    r.da = (tgt.a - r.a) * inv;
    r.db = (tgt.b - r.b) * inv;
    r.dc = (tgt.c - r.c) * inv;
  }
}

// Squared magnitude of the cascade at frequency f.
double cascadeGain2(const Resonator* r, double f, double sr) {
  const double w = kTwoPi * f / sr;
  const double c1 = std::cos(w), s1 = std::sin(w), c2 = std::cos(2.0 * w), s2 = std::sin(2.0 * w);
  double g = 1.0;
  for (int k = 0; k < kFormants; ++k) {
    // 1 - b e^-jw - c e^-2jw
    const double re = 1.0 - r[k].b * c1 - r[k].c * c2, im = r[k].b * s1 + r[k].c * s2;
    g *= static_cast<double>(r[k].a) * r[k].a / std::max(1e-12, re * re + im * im);
  }
  return g;
}

// Estimated mean square of the raw output: the glottal harmonics (about
// 1 / k) and the breath noise through the cascade.
double estimatePower(const Resonator* r, double f0, float voiced, float noise, double sr) {
  double pv = 0.0;
  if (voiced != 0.0f) {
    for (int k = 1; k <= 64 && k * f0 < 0.45 * sr; ++k) {
      const double a = kSourceH1 / k;
      pv += 0.5 * a * a * cascadeGain2(r, k * f0, sr);
    }
  }
  double pn = 0.0;
  if (noise != 0.0f) {
    int count = 0;
    for (double f = 100.0; f < 0.5 * sr; f += 200.0, ++count) pn += cascadeGain2(r, f, sr);
    pn = count ? pn / count * (1.0 / 3.0) : 0.0;  // white noise -1..1: variance 1/3
  }
  return voiced * voiced * pv + noise * noise * pn;
}

// The same estimate for the lyrics (v0.80), cheap enough for every syllable
// and segment: the harmonic and noise frequencies are stepped by rotation
// instead of cos / sin per frequency. (The v0.79 path keeps estimatePower,
// so patches without lyrics sound bit for bit as before.)
double cascadeAt(const Resonator* r, const Zero* z, double c1, double s1) {
  const double c2 = c1 * c1 - s1 * s1, s2 = 2.0 * s1 * c1;
  double g = 1.0;
  for (int k = 0; k < kFormants; ++k) {
    const double re = 1.0 - r[k].b * c1 - r[k].c * c2, im = r[k].b * s1 + r[k].c * s2;
    g *= static_cast<double>(r[k].a) * r[k].a / std::max(1e-12, re * re + im * im);
  }
  if (z) {  // A + B e^-jw + C e^-2jw
    const double re = z->A + z->B * c1 + z->C * c2, im = -(z->B * s1 + z->C * s2);
    g *= re * re + im * im;
  }
  return g;
}

// Klatt anti-resonator for (f, bw): the inverse of the resonator; identity
// when f is out of range.
Zero makeZero(double f, double bw, double sr) {
  Resonator r{};
  setResonator(r, f, bw, sr);
  if (r.b == 0.0f && r.c == 0.0f) return Zero{1.0f, 0.0f, 0.0f};
  return Zero{1.0f / r.a, -r.b / r.a, -r.c / r.a};
}

double estimatePowerFast(const Resonator* r, const Zero* z, double f0, float voiced, float noise, double sr,
                         const float* ha, const float* hb, float mix) {
  double pv = 0.0;
  if (voiced != 0.0f) {
    const double w = kTwoPi * f0 / sr, cw = std::cos(w), sw = std::sin(w);
    double c = cw, s = sw;
    for (int k = 1; k <= 64 && k * f0 < 0.45 * sr; ++k) {
      const double a = ha[k - 1] + (hb[k - 1] - ha[k - 1]) * mix;  // v0.81: the real source spectrum
      pv += 0.5 * a * a * cascadeAt(r, z, c, s);
      const double cn = c * cw - s * sw;
      s = s * cw + c * sw;
      c = cn;
    }
  }
  double pn = 0.0;
  if (noise != 0.0f) {
    const double w = kTwoPi * 200.0 / sr, cw = std::cos(w), sw = std::sin(w);
    double c = std::cos(kTwoPi * 100.0 / sr), s = std::sin(kTwoPi * 100.0 / sr);
    int count = 0;
    for (double f = 100.0; f < 0.5 * sr; f += 200.0, ++count) {
      pn += cascadeAt(r, z, c, s);
      const double cn = c * cw - s * sw;
      s = s * cw + c * sw;
      c = cn;
    }
    pn = count ? pn / count * (1.0 / 3.0) : 0.0;
  }
  return voiced * voiced * pv + noise * noise * pn;
}

float blendGain(float fixed, float follow, float n) {
  if (n >= 1.0f) return std::isfinite(follow) ? follow : fixed;
  if (n <= 0.0f) return fixed;
  return std::exp(std::log(safeGain(fixed)) * (1.0f - n) + std::log(safeGain(follow)) * n);
}

inline float dbToGain(float db) { return std::pow(10.0f, db * 0.05f); }

// What the level helpers need from the current control period.
struct Level {
  const float* p;
  double ratio, sr, f0;
  float voiced, noise;  // source without the consonant scaling
  float target;         // RMS of a vowel
  const float* harmA;   // harmonic amplitudes of the two glottal tables (v0.81)
  const float* harmB;
  float mix;
};

void setShape(Resonator* r, const Shape& sh, const float* p, double ratio, double sr) {
  const float trim[3] = {p[F1Trim], p[F2Trim], p[F3Trim]};
  for (int k = 0; k < kFormants; ++k) {
    double f = k == 3 ? kF4 : k == 4 ? kF5 : sh.f[k];
    if (k < 3) f *= 1.0 + clampf(trim[k], -50.0f, 50.0f) * 0.01;
    setResonator(r[k], f * ratio, kBandwidth[k] * sh.bw[k] * ratio, sr);
  }
}

void rampShape(Resonator* r, const Shape& sh, const float* p, double ratio, double sr, bool fresh, int period) {
  const float trim[3] = {p[F1Trim], p[F2Trim], p[F3Trim]};
  for (int k = 0; k < kFormants; ++k) {
    double f = k == 3 ? kF4 : k == 4 ? kF5 : sh.f[k];
    if (k < 3) f *= 1.0 + clampf(trim[k], -50.0f, 50.0f) * 0.01;
    rampResonator(r[k], f * ratio, kBandwidth[k] * sh.bw[k] * ratio, sr, fresh, period);
  }
}

// Scale of the voice source that gives `shape` the level `db` against a
// vowel, with the current (held) gain.
float matchVoice(const State& s, const Shape& shape, float db, const Level& lv, const Zero* z = nullptr) {
  Resonator r[kFormants];
  setShape(r, shape, lv.p, lv.ratio, lv.sr);
  const double pw = estimatePowerFast(r, z, lv.f0, lv.voiced, lv.noise, lv.sr, lv.harmA, lv.harmB, lv.mix);
  const double sc = dbToGain(db) * lv.target / (safeGain(s.gain) * std::sqrt(safePowerD(pw)));
  return static_cast<float>(std::clamp(sc, 0.0, 4.0));
}

// Amplitude of white noise into the formants that gives the level `db`.
float matchNoise(const State& s, const Shape& shape, float db, const Level& lv, const Zero* z = nullptr) {
  Resonator r[kFormants];
  setShape(r, shape, lv.p, lv.ratio, lv.sr);
  const double pw = estimatePowerFast(r, z, lv.f0, 0.0f, 1.0f, lv.sr, lv.harmA, lv.harmB, lv.mix);
  const double sc = dbToGain(db) * lv.target / (safeGain(s.gain) * std::sqrt(safePowerD(pw)));
  return static_cast<float>(std::clamp(sc, 0.0, 8.0));
}

// The vowel's gain (with NORMALIZE) and estimated raw power.
void vowelLevel(const State& s, const Level& lv, float& gain, float& power, const Zero* z = nullptr) {
  Resonator r[kFormants];
  setShape(r, s.vowel, lv.p, lv.ratio, lv.sr);
  power = static_cast<float>(estimatePowerFast(r, z, lv.f0, lv.voiced, lv.noise, lv.sr, lv.harmA, lv.harmB, lv.mix));
  power = safePower(power);
  const float vt = lv.target * (s.syl.vowel == kVowelN ? kNasalLevel : 1.0f);
  const float gF = std::min(kMaxGain, vt / std::sqrt(safePower(power)));
  gain = blendGain(kFixedGain * vt / kTargetRms, gF, lv.p[Normalize]);
}

// Band-pass for the burst / frication noise: two identical 2-pole stages
// (constant 0 dB peak each; v0.81, a single stage let too much hiss above the
// band through), and the scale that brings the output to the table's level.
void setFric(State& s, const PhonemeDef& d, const Level& lv) {
  const double fc = std::min(static_cast<double>(d.noiseHz) * lv.ratio, 0.42 * lv.sr);
  const double q = std::max(0.5, fc / std::max(1.0, d.noiseBw * lv.ratio));
  const double w0 = kTwoPi * fc / lv.sr;
  const double alpha = std::sin(w0) / (2.0 * q), a0 = 1.0 + alpha;
  const double b0 = alpha / a0, a1 = -2.0 * std::cos(w0) / a0, a2 = (1.0 - alpha) / a0;
  s.fb0 = static_cast<float>(b0);
  s.fa1 = static_cast<float>(a1);
  s.fa2 = static_cast<float>(a2);
  // v0.85: low-pass (two biquads, Butterworth Q), off when the cutoff would
  // be at or above 0.42 sr (nothing to cut).
  const double lpHz = static_cast<double>(d.noiseLpHz) * lv.ratio;
  const bool wasOn = s.noiseLp;
  s.noiseLp = d.noiseLpHz > 0.0f && lpHz < 0.42 * lv.sr;
  const double tc = s.noiseLp ? std::tan(kPi * lpHz / lv.sr) : 1.0;
  if (s.noiseLp) {
    const double qs[2] = {0.54119610, 1.30656296};
    const double w = kTwoPi * lpHz / lv.sr, cw0 = std::cos(w), sw0 = std::sin(w);
    for (int k = 0; k < 2; ++k) {
      const double al = sw0 / (2.0 * qs[k]), n0 = 1.0 + al;
      s.lpB0[k] = static_cast<float>((1.0 - cw0) / 2.0 / n0);
      s.lpA1[k] = static_cast<float>(-2.0 * cw0 / n0);
      s.lpA2[k] = static_cast<float>((1.0 - al) / n0);
    }
    // A fresh filter when the noise is silent (no stale state from an
    // earlier syllable); a running one keeps its state.
    if (!wasOn || s.fric <= 1e-6f) std::memset(s.lpZ, 0, sizeof(s.lpZ));
  }
  // Output power for white noise -1..1 (variance 1/3): |H|^4 averaged over
  // the spectrum (frequencies stepped by rotation, no cos / sin per step),
  // times the low-pass |H|^2 (the bilinear Butterworth, exact).
  const double dw = kPi / 256.0, cw = std::cos(dw), sw = std::sin(dw);
  double c = std::cos(0.5 * dw), sn = std::sin(0.5 * dw), pw = 0.0, pw0 = 0.0;
  for (int i = 0; i < 256; ++i) {
    const double c2 = c * c - sn * sn, s2 = 2.0 * sn * c;
    const double nre = 1.0 - c2, nim = s2;
    const double dre = 1.0 + a1 * c + a2 * c2, dim = -(a1 * sn + a2 * s2);
    const double h2 = b0 * b0 * (nre * nre + nim * nim) / std::max(1e-12, dre * dre + dim * dim);
    double lp = 1.0;
    if (s.noiseLp) {
      const double t = (sn / (1.0 + c)) / tc;  // tan(w / 2) / tan(wc / 2), w = (i + 0.5) dw
      const double t2 = t * t, t4 = t2 * t2;
      lp = 1.0 / (1.0 + t4 * t4);  // |H_lp|^2 of the 4th-order Butterworth
    }
    pw0 += h2 * h2;
    pw += h2 * h2 * lp;
    const double cn = c * cw - sn * sw;
    sn = sn * cw + c * sw;
    c = cn;
  }
  s.lpDropDb = s.noiseLp ? static_cast<float>(10.0 * std::log10(std::max(pw, 1e-30) / std::max(pw0, 1e-30))) : 0.0f;
  pw = pw / 256.0 / 3.0;
  // Voiced (z / j, v0.82): the noise pulses with the glottal cycle,
  // 1 - depth * |2 phase - 1|; mean square 1 - depth + depth^2 / 3.
  s.fricAm = d.voiced ? kFricAmDepth : 0.0f;
  pw *= 1.0 - s.fricAm + s.fricAm * s.fricAm / 3.0;
  s.fricFull = static_cast<float>(dbToGain(d.noiseDb) * lv.target / std::sqrt(std::max(pw, 1e-12)));
}

// The noise through the formants (burst, VOT) keeps the band level before
// the low-pass (v0.85: noiseDb is the level after it).
float bandDb(const State& s, const PhonemeDef& d) { return d.noiseDb - (d.noiseLpHz > 0.0f ? s.lpDropDb : 0.0f); }

void enterSegment(State& s, const PhonemeDef& d, const Level& lv) {
  const uint8_t kind = s.segs[s.segIndex].kind;
  const uint8_t prev = s.segIndex > 0 ? s.segs[s.segIndex - 1].kind : static_cast<uint8_t>(SegVowel);
  switch (kind) {
    case SegGap: s.segScale = 0.0f; break;
    case SegClosure: s.segScale = d.voiced ? matchVoice(s, s.bar, d.voiceDb, lv) : 0.0f; break;
    case SegBurst:
      if (d.noiseHz > 0.0f) setFric(s, d, lv);
      s.burstNoise = true;
      s.burstScale = matchNoise(s, s.locus, bandDb(s, d) + kBurstFormantDb, lv);  // v0.82
      break;
    case SegFric:
      if (prev != SegBurst && d.noiseHz > 0.0f) setFric(s, d, lv);
      s.burstNoise = false;
      s.segScale = d.voiced ? matchVoice(s, s.locus, d.voiceDb, lv) : 0.0f;
      break;
    case SegVot:
      s.segScale = 0.0f;
      s.aspScale = matchNoise(s, s.transFrom, bandDb(s, d) - 4.0f, lv);
      break;
    case SegMurmur: {
      const Zero z = makeZero(s.zeroHz * lv.ratio, kNasalZeroBw * lv.ratio, lv.sr);
      s.segScale = matchVoice(s, s.murmur, d.voiceDb, lv, &z);
      break;
    }
    case SegFlap:
      s.segScale = matchVoice(s, s.locus, d.voiceDb, lv);
      break;
    case SegHold: s.segScale = matchVoice(s, s.locus, d.voiceDb, lv); break;
    case SegAspirate:
      s.segScale = 0.0f;
      s.aspScale = matchNoise(s, s.locus, d.noiseDb, lv);  // h: the vowel; f (v0.82): rounded lips
      break;
    case SegTrans: {
      s.transScale0 = s.segScale;
      s.gFrozen = s.gain;
      // The breath of h / of the VOT fades out as the voice comes in.
      s.aspStart = (prev == SegAspirate || prev == SegVot) ? s.aspScale : 0.0f;
      // r (v0.82) and a fresh r's soft release (v0.83): the voice comes back smoothly.
      s.onsetSec = static_cast<float>((prev == SegFlap || d.kind == PhonemeKind::Flap) ? kFlapOnsetSec : kOnsetSec);
      break;
    }
    case SegVowel:
      s.segScale = 1.0f;
      s.vowelAge = 0.0;
      if (!s.fresh) s.power = s.pVowel;  // the follower starts from the estimate
      break;
    case SegCodaN:
      s.codaFrom = s.cur;
      s.gFrozen = s.gain;
      s.transScale0 = s.vScale;
      {
        const Zero z = makeZero(kNasalNZero * lv.ratio, kNasalZeroBw * lv.ratio, lv.sr);
        s.segScale = matchVoice(s, s.nasal, kCodaDb, lv, &z);
      }
      break;
    case SegNasal:
      if (prev != SegCodaN) {
        const Zero z = makeZero(kNasalNZero * lv.ratio, kNasalZeroBw * lv.ratio, lv.sr);
        s.segScale = matchVoice(s, s.nasal, kCodaDb, lv, &z);
      }
      break;
    default: break;
  }
}

void startSyllable(State& s, const Level& lv, bool fresh) {
  const Syllable syl = s.syl;
  const PhonemeDef& d = phonemeDef(syl.consonant);
  const bool legato = s.pendingLegato;
  const float sc = legato ? 0.5f : 1.0f, tc = legato ? 0.7f : 1.0f;
  const double sr = lv.sr;
  auto len = [sr](float ms) { return static_cast<int32_t>(ms * 0.001 * sr + 0.5); };
  s.segCount = 0;
  auto push = [&s](uint8_t kind, int32_t n) {
    if (n != 0 && s.segCount < kMaxSegs) s.segs[s.segCount++] = Segment{kind, n};
  };

  s.vowel = vowelShape(syl.vowel);
  s.nasal = vowelShape(kVowelN);
  Shape full = d.locus[0] > 0.0f ? makeShape(d.locus, kOpenBw) : s.vowel;
  if ((syl.consonant == Consonant::K || syl.consonant == Consonant::G) && syl.vowel < 5) {
    // Velars (v0.81): the place follows the vowel. Before i / e high (the
    // palate); before a / u / o just above the vowel's F2, F2 and F3 close.
    const float* v = kVowelTable[syl.vowel];
    if (syl.vowel == 1 || syl.vowel == 3) {
      full.f[1] = 2300.0f;
      full.f[2] = 2900.0f;
    } else {
      full.f[1] = std::min(2100.0f, v[1] + 800.0f);  // v0.83: higher before u / o (gu, go)
      full.f[2] = std::max(full.f[1] + 300.0f, v[2] - 300.0f);
    }
  }
  // Semivowels, r (v0.82) and nasals (v0.83: n / m told apart by the
  // transition) start at their own place; the others halfway (kLocusPart).
  const bool ownPlace = d.kind == PhonemeKind::Semivowel || d.kind == PhonemeKind::Flap || d.kind == PhonemeKind::Nasal;
  s.locus = ownPlace ? full : lerpShape(s.vowel, full, kLocusPart);
  s.zeroHz = d.zeroHz;
  s.murmur = makeShape(d.locus, kNasalBw);
  const float barF[3] = {250.0f, s.locus.f[1], s.locus.f[2]};
  s.bar = makeShape(barF, kBarBw);
  float trans = d.transMs * tc;
  // sh / ch / j are palatal by nature: before a / u / o they glide from the
  // "i" mouth too (v0.82: without it shu, cho sounded like su, to).
  const bool palatalByNature = (syl.consonant == Consonant::Sh || syl.consonant == Consonant::Ch ||
                                syl.consonant == Consonant::J) &&
                               (syl.vowel == 0 || syl.vowel == 2 || syl.vowel == 4);
  if ((syl.flags & kPalatal) || palatalByNature) {
    s.transFrom = vowelShape(1);  // from the "i" mouth: the y glide
    // v0.83: 70 ms for kya / nya ...; shorter for sh / ch / j and ry, where a
    // long glide covered the consonant (sho, ryo heard as yo).
    const float glide = palatalByNature ? 40.0f : (syl.consonant == Consonant::R ? 45.0f : 70.0f);
    trans = std::max(trans, glide * tc);
  } else if (d.kind == PhonemeKind::Nasal) {
    s.transFrom = makeShape(s.locus.f, kNasalBw);  // the nasal release: highs open up
  } else if (d.kind == PhonemeKind::None) {
    s.transFrom = s.cur;
  } else {
    s.transFrom = s.locus;
  }
  s.holdFrom = fresh ? s.locus : s.cur;

  // The previous syllable's final ん, sung before this one (mono legato).
  if (!fresh && s.prevCoda && !s.codaDone) {
    push(SegCodaN, len(30.0f));
    push(SegNasal, len(50.0f * sc));
  }
  if (syl.flags & kGeminate) push(SegGap, len(60.0f * sc));
  // A fresh note is silent anyway: shorten an unvoiced closure. A voiced one
  // keeps its voice bar (v0.82: the cue of g d b z j).
  const float closure = d.closureMs * (fresh ? (d.voiced ? 1.0f : 0.3f) : sc);
  switch (d.kind) {
    case PhonemeKind::Plosive:
      push(SegClosure, len(closure));
      push(SegBurst, len(d.burstMs * tc));
      if (!d.voiced) push(SegVot, len(d.votMs * tc));
      break;
    case PhonemeKind::Affricate:
      push(SegClosure, len(closure));
      push(SegBurst, len(d.burstMs * tc));
      push(SegFric, len(d.fricMs * sc));
      if (!d.voiced) push(SegVot, len(d.votMs * tc));
      break;
    case PhonemeKind::Fricative: push(SegFric, len(d.fricMs * sc)); break;
    case PhonemeKind::Nasal: push(SegMurmur, len(d.fricMs * sc)); break;
    case PhonemeKind::Flap:
      if (fresh) {
        // v0.83: a fresh r has nothing to dip from; it starts with a short
        // weak closure and a very soft release (the word-initial tap).
        push(SegClosure, len(15.0f));
        push(SegBurst, len(4.0f));
      } else {
        push(SegFlap, len(d.closureMs));
      }
      break;
    case PhonemeKind::Semivowel: push(SegHold, len(d.fricMs * sc)); break;
    case PhonemeKind::Aspirate: push(SegAspirate, len(d.fricMs * sc)); break;
    case PhonemeKind::None: break;
  }
  if (d.kind != PhonemeKind::None) {
    push(SegTrans, len(trans));
  } else if (!fresh) {
    push(SegTrans, len(40.0f * tc));  // vowel to vowel
  }
  push(SegVowel, -1);
  s.prevCoda = (syl.flags & kCodaN) != 0;
  s.codaDone = false;
  s.segIndex = 0;
  s.segPos = 0;

  const Zero nz = makeZero(kNasalNZero * lv.ratio, kNasalZeroBw * lv.ratio, lv.sr);
  vowelLevel(s, lv, s.gVowel, s.pVowel, syl.vowel == kVowelN ? &nz : nullptr);
  if (fresh) {  // no earlier vowel: the consonant uses this vowel's gain
    s.gain = s.gVowel;
    s.power = s.pVowel;
  }
  s.aspStart = 0.0f;
  enterSegment(s, d, lv);
}

void control(ModeVoiceState& ms, const ModeContext& ctx) {
  State& s = ms.as<State>();
  const float* p = ctx.params;
  const double sr = ctx.sampleRate;
  const double periodSec = ctx.period / sr;

  // Jitter: a new small random pitch / level offset each period, smoothed.
  const float j = clampf(p[Jitter], 0.0f, 1.0f);
  s.jitPitch += 0.3f * (j * 0.07f * s.rng.bi() - s.jitPitch);
  s.jitAmp += 0.3f * (j * 0.12f * s.rng.bi() - s.jitAmp);
  // Vibrato after its delay, faded in.
  const double fade = std::clamp((s.age - p[VibDelay] * 0.001) / kVibFadeSec, 0.0, 1.0);
  const double vib = std::sin(kTwoPi * s.vibPhase) * p[VibDepth] * 0.01 * fade;
  s.vibPhase += p[VibRate] * periodSec;
  s.vibPhase -= std::floor(s.vibPhase);
  s.age += periodSec;

  const double inc = noteToHz(ctx.pitch + vib + s.jitPitch) / sr;
  if (s.fresh) {
    s.inc = inc;
    s.dinc = 0.0;
  } else {
    s.dinc = (inc - s.inc) / ctx.period;
  }
  s.level = MipWave::levelFor(inc);

  const float tense = clampf(p[Tense], 0.0f, 1.0f) * (kGlottalWaveCount - 1);
  s.tableA = std::clamp(static_cast<int>(tense), 0, kGlottalWaveCount - 2);
  s.mix = tense - static_cast<float>(s.tableA);

  const float breath = clampf(p[Breath], 0.0f, 1.0f);
  const double targetRatio = std::exp2(clampf(p[Shift], -12.0f, 12.0f) / 12.0);
  if (s.fresh) {
    s.ratio = targetRatio;
  } else {
    const double kR = 1.0 - std::exp(-static_cast<double>(ctx.period) / (kShiftSmoothSec * sr));
    s.ratio += kR * (targetRatio - s.ratio);
  }
  const double ratio = s.ratio;
  const float target = kTargetRms * (1.0f - (1.0f - kWhisperDrop) * breath);
  const float norm = clampf(p[Normalize], 0.0f, 1.0f);

  if (!s.lyric) {
    // v0.79 path (no lyrics): VOWEL sets the formants.
    const float voiced = (1.0f - breath) * (1.0f + s.jitAmp);
    const float noise = breath * kNoiseGain;
    if (s.fresh) {
      s.voiced = voiced;
      s.noise = noise;
      s.dVoiced = s.dNoise = 0.0f;
    } else {
      s.dVoiced = (voiced - s.voiced) / ctx.period;
      s.dNoise = (noise - s.noise) / ctx.period;
    }
    const float v = clampf(p[Vowel], 0.0f, 4.0f);
    const int seg = std::clamp(static_cast<int>(v), 0, 3);
    const float t = v - static_cast<float>(seg);
    const float trim[3] = {p[F1Trim], p[F2Trim], p[F3Trim]};
    for (int k = 0; k < kFormants; ++k) {
      double f = k == 3 ? kF4 : k == 4 ? kF5 : kVowelTable[seg][k] + (kVowelTable[seg + 1][k] - kVowelTable[seg][k]) * t;
      if (k < 3) f *= 1.0 + clampf(trim[k], -50.0f, 50.0f) * 0.01;
      rampResonator(s.res[k], f * ratio, kBandwidth[k] * ratio, sr, s.fresh, ctx.period);
    }
    // Level: start from the estimate, then follow the measured output.
    if (s.fresh) s.power = safePower(static_cast<float>(estimatePower(s.res, inc * sr, voiced, noise, sr)));
    const float gF = std::min(kMaxGain, target / std::sqrt(safePower(s.power)));
    const float g = blendGain(kFixedGain * target / kTargetRms, gF, norm);
    if (s.fresh) {
      s.gain = g;
      s.dGain = 0.0f;
    } else {
      s.dGain = (g - s.gain) / ctx.period;
    }
    s.follow = static_cast<float>(1.0 - std::exp(-1.0 / ((s.age < 0.05 ? kFollowFastSec : kFollowSec) * sr)));
    s.fresh = false;
    return;
  }

  // --- Lyrics ---------------------------------------------------------------
  const WaveLibrary& wl = waveLibrary();
  const Level lv{p, ratio, sr, inc * sr, 1.0f - breath, breath * kNoiseGain, target,
                 wl.glottalHarmonics[static_cast<size_t>(s.tableA)].data(),
                 wl.glottalHarmonics[static_cast<size_t>(s.tableA + 1)].data(), s.mix};
  if (ctx.hasSyllable && ctx.syllableSerial != s.serial) {  // the next syllable, legato
    s.syl = ctx.syllable;
    s.serial = ctx.syllableSerial;
    s.pending = true;
    s.pendingLegato = true;
  }
  const bool fresh = s.fresh;
  const PhonemeDef& d = phonemeDef(s.syl.consonant);
  if (s.pending) {
    s.pending = false;
    s.sylAge = 0.0;
    startSyllable(s, lv, fresh);
  } else {
    s.sylAge += periodSec;
    s.segPos += s.lastPeriod;
    while (s.segs[s.segIndex].len >= 0 && s.segPos >= s.segs[s.segIndex].len && s.segIndex + 1 < s.segCount) {
      s.segPos -= s.segs[s.segIndex].len;
      ++s.segIndex;
      enterSegment(s, d, lv);
    }
  }
  // A syllable that ends in ん moves to it when the key is released.
  if (!ctx.held && (s.syl.flags & kCodaN) && !s.codaDone && s.segIndex + 2 <= kMaxSegs) {
    const uint8_t k = s.segs[s.segIndex].kind;
    if (k == SegTrans || k == SegVowel) {
      s.segs[s.segIndex] = Segment{SegCodaN, static_cast<int32_t>(0.04 * sr)};
      s.segs[s.segIndex + 1] = Segment{SegNasal, -1};
      s.segCount = s.segIndex + 2;
      s.segPos = 0;
      s.codaDone = true;
      enterSegment(s, d, lv);
    }
  }

  const Segment& sg = s.segs[s.segIndex];
  const float t = sg.len > 0 ? clampf(static_cast<float>(s.segPos) / sg.len, 0.0f, 1.0f) : 0.0f;
  const float tEnd = sg.len > 0 ? clampf(static_cast<float>(s.segPos + ctx.period) / sg.len, 0.0f, 1.0f) : 0.0f;
  Shape shape = s.cur;
  float vT = s.segScale, aspT = 0.0f, fricT = 0.0f;
  bool burst = false;
  switch (sg.kind) {
    case SegGap: vT = 0.0f; break;
    case SegClosure: shape = d.voiced ? s.bar : s.locus; break;
    case SegBurst:
      // v0.82: mainly noise through the formants (decaying), plus a band
      // part for the place colour (v0.83: its share per consonant). Both
      // rise from zero over 3 ms (v0.84: the old 0.25 start step was still a
      // tiny click on k) and decay within the burst (v0.84: a band part held
      // to the end was heard as "chi" after t / d).
      // The decay starts after the rise, so the peak stays where it was.
      shape = s.locus;
      {
        const float riseLen = static_cast<float>(kBurstAttackSec * sr);
        const float rise = std::min(1.0f, static_cast<float>(s.segPos) / riseLen);
        const float after = std::max(0.0f, static_cast<float>(s.segPos) - riseLen) / static_cast<float>(sg.len);
        const float env = rise * std::exp(-3.0f * after);
        aspT = s.burstScale * env;
        // The band part decays in absolute time (a 5 ms d burst did not
        // decay with the segment length; v0.83 heard as "chi").
        const float afterSec = std::max(0.0f, static_cast<float>(s.segPos) - riseLen) / static_cast<float>(sr);
        fricT = s.fricFull * d.burstBand * rise * std::exp(-afterSec / static_cast<float>(kBurstBandDecaySec));
      }
      burst = true;
      break;
    case SegFric:
      shape = s.locus;
      fricT = s.fricFull;
      break;
    case SegMurmur: shape = s.murmur; break;
    case SegFlap: shape = s.locus; break;
    case SegHold: shape = lerpShape(s.holdFrom, s.locus, t); break;
    case SegAspirate:
      shape = s.locus;
      vT = 0.0f;
      aspT = s.aspScale;
      break;
    case SegVot:
      shape = s.transFrom;
      vT = 0.0f;
      aspT = s.aspScale;
      break;
    case SegTrans: {
      shape = lerpShape(s.transFrom, s.vowel, t);
      // The voice comes in quickly (v0.81: a slow rise over the whole
      // transition sounded like r); the breath before it fades out.
      const float since = static_cast<float>(s.segPos / sr);
      vT = s.transScale0 + (1.0f - s.transScale0) * std::min(1.0f, since / s.onsetSec);
      aspT = s.aspStart * std::max(0.0f, 1.0f - since / static_cast<float>(kAspFadeSec));
      break;
    }
    case SegVowel: shape = s.vowel; vT = 1.0f; break;
    case SegCodaN:
      shape = lerpShape(s.codaFrom, s.nasal, t);
      vT = s.transScale0 + (s.segScale - s.transScale0) * t;
      break;
    case SegNasal: shape = s.nasal; break;
    default: break;
  }
  rampShape(s.res, shape, p, ratio, sr, fresh, ctx.period);
  s.cur = shape;

  // Nasal anti-resonance (v0.82): full in the murmur and ん, fading out over
  // the nasal release, fading in for a final ん.
  float zw = 0.0f, zf = 0.0f;
  switch (sg.kind) {
    case SegMurmur: zw = 1.0f; zf = s.zeroHz; break;
    case SegTrans:
      if (d.kind == PhonemeKind::Nasal) {
        zw = std::max(0.0f, 1.0f - static_cast<float>(s.segPos / (kNasalReleaseSec * sr)));
        zf = s.zeroHz;
      }
      break;
    case SegCodaN: zw = t; zf = kNasalNZero; break;
    case SegNasal: zw = 1.0f; zf = kNasalNZero; break;
    case SegVowel:
      if (s.syl.vowel == kVowelN) {
        zw = 1.0f;
        zf = kNasalNZero;
      }
      break;
    default: break;
  }
  if (zw > 0.0f && zf > 0.0f) {
    const Zero z = makeZero(zf * ratio, kNasalZeroBw * ratio, sr);
    s.zero = Zero{1.0f + (z.A - 1.0f) * zw, z.B * zw, z.C * zw};
  } else {
    s.zero = Zero{1.0f, 0.0f, 0.0f};
  }
  s.zeroW = zw;

  // Voice level between segments, smoothed against clicks.
  const float kV = static_cast<float>(1.0 - std::exp(-ctx.period / (kSmoothSec * sr)));
  s.vScale = fresh ? vT : s.vScale + kV * (vT - s.vScale);
  const float voiced = (1.0f - breath) * (1.0f + s.jitAmp) * s.vScale;
  const float noise = breath * kNoiseGain * s.vScale;
  // Aspiration (the burst: no smoothing, it starts within the period) and
  // band noise.
  const float aspNew = (fresh || burst) ? aspT : s.asp + kV * (aspT - s.asp);
  const double fricSec =
      fricT > s.fric ? (burst ? kBurstEdgeSec : kFricAttackSec) : (s.burstNoise ? kBurstReleaseSec : kFricReleaseSec);
  const float kF = static_cast<float>(1.0 - std::exp(-ctx.period / (fricSec * sr)));
  const float fricNew = s.fric + kF * (fricT - s.fric);
  if (fresh) {
    s.voiced = voiced;
    s.noise = noise;
    s.dVoiced = s.dNoise = 0.0f;
    s.asp = aspNew;
    s.dAsp = 0.0f;
  } else {
    s.dVoiced = (voiced - s.voiced) / ctx.period;
    s.dNoise = (noise - s.noise) / ctx.period;
    s.dAsp = (aspNew - s.asp) / ctx.period;
  }
  s.dFric = (fricNew - s.fric) / ctx.period;
  s.fricOn = s.fric > 1e-6f || fricNew > 1e-6f;
  if (!s.fricOn) s.fric = s.dFric = 0.0f;

  // Gain: the follower on the vowel only; the consonants keep the gain of the
  // vowel before them; the transition moves to the new vowel's estimate.
  float g = s.gain;
  s.following = false;
  if (sg.kind == SegVowel) {
    const float vt = target * (s.syl.vowel == kVowelN ? kNasalLevel : 1.0f);
    const float gF = std::min(kMaxGain, vt / std::sqrt(safePower(s.power)));
    g = blendGain(kFixedGain * vt / kTargetRms, gF, norm);
    s.follow = static_cast<float>(1.0 - std::exp(-1.0 / ((s.vowelAge < 0.05 ? kFollowFastSec : kFollowSec) * sr)));
    s.vowelAge += periodSec;
    s.following = true;
  } else if (sg.kind == SegTrans) {
    g = safeGain(s.gFrozen) * std::pow(safeGain(s.gVowel) / safeGain(s.gFrozen), tEnd);
  }
  if (fresh) {
    s.gain = g;
    s.dGain = 0.0f;
  } else {
    s.dGain = (g - s.gain) / ctx.period;
  }
  s.lastPeriod = ctx.period;
  s.fresh = false;
}

template <bool kFric>
void renderLyric(State& s, const MipWave& a, const MipWave& b, float* l, int n) {
  Resonator r[kFormants];
  for (int k = 0; k < kFormants; ++k) r[k] = s.res[k];
  float power = s.power;
  const bool following = s.following;
  for (int i = 0; i < n; ++i) {
    const float ga = a.read(s.level, s.phase), gb = b.read(s.level, s.phase);
    float x = (ga + (gb - ga) * s.mix) * s.voiced + s.rng.bi() * s.noise + s.rng.bi() * s.asp;
    {  // nasal anti-resonance (identity outside nasals, v0.82)
      const float xz = s.zero.A * x + s.zero.B * s.zx1 + s.zero.C * s.zx2;
      s.zx2 = s.zx1;
      s.zx1 = x;
      x = xz;
    }
    for (int k = 0; k < kFormants; ++k) {
      r[k].a += r[k].da;
      r[k].b += r[k].db;
      r[k].c += r[k].dc;
      float y = r[k].a * x + r[k].b * r[k].y1 + r[k].c * r[k].y2;
      if (!std::isfinite(y) || std::fabs(y) > kResonatorLimit) {
        y = 0.0f;
        r[k].y1 = r[k].y2 = 0.0f;
      } else {
        r[k].y2 = r[k].y1;
        r[k].y1 = y;
      }
      x = y;
    }
    if (following) {
      power += s.follow * (x * x - power);
      if (!std::isfinite(power) || power < 1e-12f) power = 1e-12f;
      else if (power > 1e8f) power = 1e8f;
    }
    float out = x * s.gain;
    if (kFric) {
      const float w = s.rng.bi();
      float y = s.fb0 * (w - s.fx2) - s.fa1 * s.fy1 - s.fa2 * s.fy2;
      if (!std::isfinite(y) || std::fabs(y) > kResonatorLimit) {
        y = 0.0f;
        s.fx1 = s.fx2 = s.fy1 = s.fy2 = 0.0f;
      } else {
        s.fx2 = s.fx1;
        s.fx1 = w;
        s.fy2 = s.fy1;
        s.fy1 = y;
      }
      float z = s.fb0 * (y - s.fx4) - s.fa1 * s.fy3 - s.fa2 * s.fy4;  // second stage
      if (!std::isfinite(z) || std::fabs(z) > kResonatorLimit) {
        z = 0.0f;
        s.fx3 = s.fx4 = s.fy3 = s.fy4 = 0.0f;
      } else {
        s.fx4 = s.fx3;
        s.fx3 = y;
        s.fy4 = s.fy3;
        s.fy3 = z;
      }
      float v = z;
      if (s.noiseLp) {  // v0.85: low-pass, b = b0 * [1 2 1]
        for (int k = 0; k < 2; ++k) {
          float* q = s.lpZ[k];
          float y2 = s.lpB0[k] * (v + 2.0f * q[0] + q[1]) - s.lpA1[k] * q[2] - s.lpA2[k] * q[3];
          if (!std::isfinite(y2) || std::fabs(y2) > kResonatorLimit) {
            y2 = 0.0f;
            q[0] = q[1] = q[2] = q[3] = 0.0f;
          } else {
            q[1] = q[0];
            q[0] = v;
            q[3] = q[2];
            q[2] = y2;
          }
          v = y2;
        }
      }
      // z / j (v0.82): the noise pulses with the glottal cycle.
      const float am = 1.0f - s.fricAm * std::fabs(2.0f * static_cast<float>(s.phase) - 1.0f);
      out += v * s.fric * am;
      s.fric += s.dFric;
    }
    l[i] = std::isfinite(out) ? out : 0.0f;
    s.gain += s.dGain;
    s.phase += s.inc;
    if (s.phase >= 1.0) s.phase -= std::floor(s.phase);
    s.inc += s.dinc;
    s.voiced += s.dVoiced;
    s.noise += s.dNoise;
    s.asp += s.dAsp;
  }
  for (int k = 0; k < kFormants; ++k) s.res[k] = r[k];
  s.power = power;
}

bool render(ModeVoiceState& ms, const PatchResources&, float* l, float*, int n) {
  State& s = ms.as<State>();
  const WaveLibrary& lib = waveLibrary();
  const MipWave& a = lib.glottal[static_cast<size_t>(s.tableA)];
  const MipWave& b = lib.glottal[static_cast<size_t>(s.tableA + 1)];
  if (s.lyric) {
    if (s.fricOn) {
      renderLyric<true>(s, a, b, l, n);
    } else {
      renderLyric<false>(s, a, b, l, n);
    }
    return false;
  }
  Resonator r[kFormants];
  for (int k = 0; k < kFormants; ++k) r[k] = s.res[k];
  float power = s.power;
  for (int i = 0; i < n; ++i) {
    const float ga = a.read(s.level, s.phase), gb = b.read(s.level, s.phase);
    float x = (ga + (gb - ga) * s.mix) * s.voiced + s.rng.bi() * s.noise;
    for (int k = 0; k < kFormants; ++k) {
      r[k].a += r[k].da;
      r[k].b += r[k].db;
      r[k].c += r[k].dc;
      float y = r[k].a * x + r[k].b * r[k].y1 + r[k].c * r[k].y2;
      if (!std::isfinite(y) || std::fabs(y) > kResonatorLimit) {
        y = 0.0f;
        r[k].y1 = r[k].y2 = 0.0f;
      } else {
        r[k].y2 = r[k].y1;
        r[k].y1 = y;
      }
      x = y;
    }
    power += s.follow * (x * x - power);
    if (!std::isfinite(power) || power < 1e-12f) power = 1e-12f;
    else if (power > 1e8f) power = 1e8f;
    const float out = x * s.gain;
    l[i] = std::isfinite(out) ? out : 0.0f;
    s.gain += s.dGain;
    s.phase += s.inc;
    if (s.phase >= 1.0) s.phase -= std::floor(s.phase);
    s.inc += s.dinc;
    s.voiced += s.dVoiced;
    s.noise += s.dNoise;
  }
  for (int k = 0; k < kFormants; ++k) s.res[k] = r[k];
  s.power = power;
  return false;
}

// CPU cost (og_bench --calibrate on the CardputerZero, governor performance (1000 MHz), v0.98.2): source + 5 resonators.
float cpuCost(const float*, const PatchResources*) { return 291.4f; }

bool stereoOut(const float*, const PatchResources*) { return false; }

// v0.90: the modulated vowel (0 a .. 4 o) for the screen.
// The vowel on the screen: VOWEL (with its modulation), or with lyrics the
// syllable's vowel, which replaces it; the syllabic ん has none (-1).
void display(const ModeVoiceState& ms, const float* p, const PatchResources&, ModeDisplay& out) {
  const State& s = ms.as<State>();
  if (!s.lyric) {
    out.value = p[Vowel];
    out.pos = 0.0f;
    out.value2 = static_cast<float>(s.age * 1000.0);
  } else {
    const bool codaN = s.codaDone && s.segIndex >= 0 && s.segIndex < s.segCount &&
                       (s.segs[s.segIndex].kind == SegCodaN || s.segs[s.segIndex].kind == SegNasal);
    out.value = (!codaN && s.syl.vowel < kVowelN) ? static_cast<float>(s.syl.vowel) : -1.0f;
    out.pos = static_cast<float>(static_cast<uint8_t>(s.syl.consonant));
    out.value2 = static_cast<float>(s.sylAge * 1000.0);
  }
}

}  // namespace

extern const ModeOps kVoiceModeOps = {
    "voice", &kLayout, cpuCost, true, workFloats, noteOn, control, render, stereoOut, display,
};

}  // namespace og
