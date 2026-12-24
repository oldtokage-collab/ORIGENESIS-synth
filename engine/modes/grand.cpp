// GRAND (see grand.h). The prototype this was made from, and the program that computes the
// tables, are in tools/grand_proto; with every parameter at its default the two sound the same.
//
// The voice works in blocks of 32 samples from the note's start and hands them out in whatever
// pieces render() is asked for, so the sound does not depend on the block size.
#include "modes/grand.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "core/dsp_util.h"
#include "modes/mode.h"

namespace og {
namespace {

using grand::kFirstKey;
using grand::kLastKey;

typedef float v4 __attribute__((vector_size(16), may_alias));
typedef float u4 __attribute__((vector_size(16), may_alias, aligned(4)));
typedef int32_t i4 __attribute__((vector_size(16), may_alias));
typedef int16_t s4 __attribute__((vector_size(8), may_alias, aligned(2)));

inline v4 set4(float x) { return v4{x, x, x, x}; }
inline v4 wide(const int16_t* p) { return __builtin_convertvector(*reinterpret_cast<const s4*>(p), v4); }
inline v4& at4(float* p) { return *reinterpret_cast<v4*>(p); }
inline const v4& at4(const float* p) { return *reinterpret_cast<const v4*>(p); }
inline v4 load4(const float* p) { return *reinterpret_cast<const u4*>(p); }
inline float sum4(v4 x) { return x[0] + x[1] + x[2] + x[3]; }
inline float max4(v4 x) { return std::max(std::max(x[0], x[1]), std::max(x[2], x[3])); }

// ---- the tables -------------------------------------------------------------
constexpr int kGroups = 32;  // four resonances each
constexpr int kPhantoms = 16;
constexpr int kPlate = 16;
constexpr int16_t kMonoMark = INT16_MIN;  // the right level of a resonance that goes through the board
enum GroupKind : uint8_t { kMono, kSides, kAll };

struct Pulse {
  int32_t at;
  int32_t len;
  float scale;
};
// A key of the model. From `at`: 4 * groups frequencies (kKeyF) and, from 5 * at, five rows of as many numbers
// (kKeyQ): root of the decay, the kick (re, im), level (mono or left), level (right).
struct ModelKey {
  int32_t at, altAt;
  uint8_t groups, pairGroups, phantomGroup, phantoms;
  int32_t second;  // from a partial's first resonance to its second one
  float outUnit, f0, sig, in, gm, gs, inAlt, damp, knockAmp, knockDecay, knockCo;
  uint8_t kind[kGroups], pa[kPhantoms], pb[kPhantoms], pj[kPhantoms];
  float pre[kPhantoms], pim[kPhantoms], lf[4], ls[4];
};
// A key of the treble: frequencies (kTopF) and three rows (kTopQ): root of the decay, level, log2 of the ratio.
struct TopKey {
  int32_t at;
  uint8_t ga, gb;  // groups of the short and of the long resonances
  float sig, amp, levA, levB;
  float shorter;   // the long ones die this many times faster after the first 0.1 s
};
struct Mix {
  float model, top;
  int32_t delay;  // samples: the treble after the model
};
struct BoardMode {
  float hz, sig, left, right;
};

#include "modes/grand_tables.inc"

constexpr int kForceKeyCount = static_cast<int>(sizeof kForceKeys / sizeof *kForceKeys);
constexpr int kForceSpeedCount = static_cast<int>(sizeof kForceSpeeds / sizeof *kForceSpeeds);
constexpr int kModelCount = static_cast<int>(sizeof kModelKeys / sizeof *kModelKeys);
constexpr int kTopFirst = 61;
constexpr float kRatioStep = 1.0f / 5000.0f;
static_assert(sizeof kMix / sizeof *kMix == kLastKey - kFirstKey + 1, "a level per key");
static_assert(sizeof kBoard / sizeof *kBoard == grand::kBoardModes, "the board");
static_assert(kTopFirst + sizeof kTopKeys / sizeof *kTopKeys == kLastKey + 1, "the treble");

// ---- parameters ---------------------------------------------------------------
using namespace grand;
const ParamDesc kParams[kParamCount] = {
    labelled(pFloat("bright", 0.0f, 1.0f, 0.5f, ParamScale::Linear, 1.0f), "BRIGHT", ParamUnit::None, 0.01f, 0.1f),
    labelled(pFloat("hammer", 0.0f, 1.0f, 0.5f, ParamScale::Linear, 1.0f), "HAMMER", ParamUnit::None, 0.01f, 0.1f),
    labelled(pFloat("decay", 0.0f, 1.0f, 0.5f, ParamScale::Linear, 1.0f), "DECAY", ParamUnit::None, 0.01f, 0.1f),
    labelled(pFloat("body", 0.0f, 1.0f, 0.5f, ParamScale::Linear, 1.0f), "BODY", ParamUnit::None, 0.01f, 0.1f),
    labelled(pFloat("motion", 0.0f, 1.0f, 0.5f, ParamScale::Linear, 1.0f), "MOTION", ParamUnit::None, 0.01f, 0.1f),
    labelled(pFloat("noise", 0.0f, 1.0f, 0.5f, ParamScale::Linear, 1.0f), "NOISE", ParamUnit::None, 0.01f, 0.1f),
    labelled(pFloat("width", 0.0f, 1.0f, 0.5f, ParamScale::Linear, 1.0f), "WIDTH", ParamUnit::None, 0.01f, 0.1f),
};
const ParamLayout kLayout = {kParams, kParamCount, {kBright, kHammer, kDecay, kBody, kMotion, kNoise, kWidth, -1, -1}};

// Every knob is exactly neutral at 0.5 (the default: the sound as it was chosen).
inline float shelfOf(float bright) { return bright == 0.5f ? 1.0f : dbToGain(18.0f * (bright - 0.5f)); }         // -9 .. +9 dB
inline float decayOf(float d) { return d == 0.5f ? 1.0f : std::exp2(-3.0f * (d - 0.5f)); }                         // x 2.83 .. x 0.35
inline float hardOf(float h) { return h == 0.5f ? 1.0f : std::exp2(4.0f * (h - 0.5f)); }                           // the strike as if 1/4 .. 4 times as fast
inline float noiseOf(float n) { return n == 0.5f ? 1.0f : 2.0f * n * std::sqrt(2.0f * n); }                         // 0 .. x 2.83
// The two resonances of a partial are drawn together from this frequency up (Hz).
constexpr float kCalmFrom = 700.0f;
inline float calmOf(float m) { return m == 0.5f ? kCalmFrom : kCalmFrom * std::exp2((m < 0.5f ? 6.0f : 9.1f) * (m - 0.5f)); }

// ---- arithmetic -----------------------------------------------------------------
// 2^x of four, -60 < x < 60 (relative error below 3e-6).
inline v4 exp2of4(v4 x) {
  const v4 b = x + set4(127.0f);  // positive: the conversion to int rounds down
  const i4 n = __builtin_convertvector(b, i4);
  const v4 f = b - __builtin_convertvector(n, v4);
  const v4 p = set4(1.0f) + f * (set4(0.69314718f) + f * (set4(0.24022651f) + f * (set4(0.05550411f) + f * (set4(0.00961813f) + f * (set4(0.00133336f) + f * set4(0.00015469f))))));
  const i4 e = n << 23;
  return p * reinterpret_cast<const v4&>(e);
}
// A resonance moved above the band stops here: past half a turn a sample it would grow.
constexpr float kTopTurn = 2.8f;
// e^-y (cos x + i sin x) of four, 0 <= x <= 2.8, 0 <= y < 0.1.
inline void pole4(v4 x, v4 y, float* re, float* im) {
  const v4 h = x * set4(0.5f), u = h * h;
  const v4 s = h * (set4(1.0f) + u * (set4(-1.6666667e-1f) + u * (set4(8.3333333e-3f) + u * (set4(-1.9841270e-4f) + u * set4(2.7557319e-6f)))));
  const v4 c = set4(1.0f) + u * (set4(-0.5f) + u * (set4(4.1666667e-2f) + u * (set4(-1.3888889e-3f) + u * (set4(2.4801587e-5f) - u * set4(2.7557319e-7f)))));
  const v4 d = set4(1.0f) - y * (set4(1.0f) - y * (set4(0.5f) - y * (set4(1.6666667e-1f) - y * set4(4.1666667e-2f))));
  at4(re) = d - (d + d) * s * s;
  at4(im) = (d + d) * s * c;
}

// ---- the voice --------------------------------------------------------------------
constexpr int kBlk = 32;
constexpr int kTailBlocks = 4;  // a key struck again in mono: what sounded fades over this many blocks

// The arrays of a voice, in ModeVoiceState::work.
struct Arrays {
  alignas(16) float zr[kGroups * 4], zi[kGroups * 4], pr[kGroups * 4], pi[kGroups * 4];
  alignas(16) float ir[kGroups * 4], ii[kGroups * 4];
  alignas(16) float g1[kGroups * 4], g2[kGroups * 4], g3[kGroups * 4];  // to the board, left, right
  alignas(16) float m[kBlk], l[kBlk], r[kBlk];                          // the block being handed out
  alignas(16) float tm[kTailBlocks * kBlk], tl[kTailBlocks * kBlk], tr[kTailBlocks * kBlk];
};
constexpr size_t kWorkFloats = sizeof(Arrays) / sizeof(float) + 4;  // + 4: the start rounded up to 16 bytes
static_assert(kWorkFloats <= 2048, "no more memory than the other modes take");

struct GrandVoice {
  // Set at the strike.
  float dt, r48, sc;    // 1 / rate, 48000 / rate, rate / 48000
  float fastest;        // Hz: a resonance above it is silent
  float calmTop;        // Hz: from here up the long resonances of the treble are drawn onto the others (MOTION)
  int32_t key;
  bool pending, again;  // a strike for the next control(); on top of what sounds (mono)
  // Followed while it sounds.
  float tune;           // factor on every frequency: 1 on a key of the piano
  float slow;           // factor on the losses (DECAY)
  int32_t age, minAge;  // samples since the strike; no damper before minAge (the strike itself)

  // The model.
  bool on, damped, hit;
  uint8_t nMono, nSides, nAll;
  uint8_t mono[kGroups], sides[kGroups], all[kGroups];
  uint32_t alt[2];      // bits: the resonances that take the other form of their pair (MOTION)
  float floorA;
  int32_t fpos;         // the force: up to four pulses at once
  const int16_t* fd[4];
  float fg[4], fr[4], fl[4];
  float knock, hiss, k1, k2, knockEnv, knockDecay, knockCo, knockUp, pushC, pushS, turnC, turnS;
  int32_t pushLen, knockLen;
  uint32_t rng;
  float gain;

  // The treble.
  bool topOn, topStruck, topReleased, topShort;
  uint8_t la[8], lb[2], ln[4];
  uint8_t na, nb, nn, topAt;
  int32_t topAge, relPos, strikeLen, riseLen;
  int32_t lenA, lenB;
  float ampA, ampB, stepA, stepB;
  float nEnv, nDec, lp, lpC, topFloor, relA, envA, envN;
  uint32_t nrng;

  // The output.
  int32_t pos;               // samples of the block handed out
  int32_t tailPos, tailLen;
  float shelf, shelfTo, shelfC, lowM, lowL, lowR;  // BRIGHT: gain above the corner, where it goes, the low passes
  float loud;                // mean square, falling slowly
};
static_assert(sizeof(GrandVoice) <= kModeStateBytes, "state");

inline Arrays& arraysOf(const ModeVoiceState& st) {
  const uintptr_t p = (reinterpret_cast<uintptr_t>(st.work) + 15u) & ~static_cast<uintptr_t>(15u);
  return *reinterpret_cast<Arrays*>(p);
}
inline const ModelKey& modelOf(const GrandVoice& v) { return kModelKeys[v.key - kFirstKey]; }
inline const TopKey& topOf(const GrandVoice& v) { return kTopKeys[v.key - kTopFirst]; }
inline int stringsOf(int n) { return n < 30 ? 1 : n < 43 ? 2 : 3; }
inline bool altOf(const GrandVoice& v, int i) { return i < 64 && (v.alt[i >> 5] >> (i & 31) & 1u); }
// The frequency of a resonance of the model as this strike has it.
inline float hzOf(const GrandVoice& v, const ModelKey& k, int i) {
  return kKeyF[k.at + i] + (altOf(v, i) ? static_cast<float>(kKeyAlt[k.altAt + i]) * (1.0f / 4096.0f) : 0.0f);
}
inline v4 hz4(const GrandVoice& v, const ModelKey& k, int i) {
  if (i >= 64 || !(v.alt[i >> 5] >> (i & 31) & 15u)) return load4(kKeyF + k.at + i);
  return v4{hzOf(v, k, i), hzOf(v, k, i + 1), hzOf(v, k, i + 2), hzOf(v, k, i + 3)};
}
// Away from the pitch or the rate of the tables a resonance may leave the band: it stays below half a
// turn a sample and dies fast.
inline void moved4(v4 x, v4 y, float edge, float* re, float* im) {
  for (int j = 0; j < 4; ++j)
    if (x[j] > edge) x[j] = std::min(x[j], kTopTurn), y[j] += 0.02f;
  pole4(x, y, re, im);
}
inline bool plain(const GrandVoice& v) { return v.tune == 1.0f && v.slow == 1.0f && v.r48 <= 1.0f; }

void setPoles(const GrandVoice& v, Arrays& a) {
  const ModelKey& k = modelOf(v);
  const float extra = v.damped ? k.damp : 0.0f;
  const v4 tw = set4(6.2831853f * v.dt), sq = set4(k.sig), d = set4(v.dt), e = set4(extra), eb = set4(extra * (1.0f / 1500.0f));
  const v4 turn = tw * set4(v.tune), slow = set4(v.slow);
  const float edge = 6.2831853f * v.dt * v.fastest;
  const int16_t* s = kKeyQ + 5 * k.at;
  const bool still = plain(v);
  for (int i = 0; i < 4 * k.groups; i += 4) {
    const v4 hz = hz4(v, k, i), q = wide(s + i) * sq;
    if (still) pole4(hz * tw, (q * q + e + eb * hz) * d, a.pr + i, a.pi + i);
    else moved4(hz * turn, (q * q * slow + e + eb * hz) * d, edge, a.pr + i, a.pi + i);
  }
}
void setTopPoles(const GrandVoice& v, Arrays& a) {
  const TopKey& k = topOf(v);
  const int A = 4 * k.ga, R = A + 4 * k.gb;
  const float* f = kTopF + k.at;
  const int16_t* s = kTopQ + 3 * k.at;
  const v4 tw = set4(6.2831853f * v.dt * v.tune), sq = set4(k.sig), d = set4(v.dt);
  const float edge = 6.2831853f * v.dt * v.fastest;
  const bool still = plain(v);
  for (int i = 0; i < R; i += 4) {
    const int o = 4 * v.topAt + i;
    v4 hz = load4(f + i);
    if (i >= A)
      for (int j = 0; j < 4; ++j)
        if (hz[j] >= v.calmTop) hz[j] *= 0.99884543f;  // the long ones are 2 cents up
    const v4 q = wide(s + i) * sq;
    v4 y = q * q * d;
    if (v.topShort && i >= A) y *= set4(k.shorter);
    if (still) pole4(hz * tw, y, a.pr + o, a.pi + o);
    else moved4(hz * tw, y * set4(v.slow), edge, a.pr + o, a.pi + o);
  }
}

// ---- the strike ---------------------------------------------------------------------
constexpr float kStretch = 0.18f;  // a felt spring is left later when it is hit softer: time goes with speed^-stretch

// `speed`: of the hammer (m/s), what the strike's shape is read for; `loud`: the speed its size is for.
void startForce(GrandVoice& v, int note, float speed, float loud) {
  constexpr int K = kForceKeyCount, V = kForceSpeedCount;
  int hi = 0;
  while (hi < K - 1 && kForceKeys[hi] < note) ++hi;
  int lo = kForceKeys[hi] == note || hi == 0 ? hi : hi - 1;
  if (stringsOf(kForceKeys[lo]) != stringsOf(note)) lo = hi;
  if (stringsOf(kForceKeys[hi]) != stringsOf(note)) hi = lo;
  const float wk = lo == hi ? 0.0f : static_cast<float>(note - kForceKeys[lo]) / static_cast<float>(kForceKeys[hi] - kForceKeys[lo]);
  int vh = 0;
  while (vh < V - 1 && kForceSpeeds[vh] < speed) ++vh;
  const int vl = vh == 0 || speed >= kForceSpeeds[vh] ? vh : vh - 1;
  const float ls = std::log(speed);
  const float lv[2] = {std::log(kForceSpeeds[vl]), std::log(kForceSpeeds[vh])};
  const float wv = vl == vh ? 0.0f : (ls - lv[0]) / (lv[1] - lv[0]);
  const float rv[2] = {std::exp(kStretch * (ls - lv[0])), std::exp(kStretch * (ls - lv[1]))};
  const float rk[2] = {std::exp2(static_cast<float>(note - kForceKeys[lo]) * (1.0f / 12.0f)), std::exp2(static_cast<float>(note - kForceKeys[hi]) * (1.0f / 12.0f))};
  static const int16_t kNone[8] = {};
  for (int q = 0; q < 4; ++q) {
    const int a = q >> 1, b = q & 1;
    const float w = (a ? wk : 1.0f - wk) * (b ? wv : 1.0f - wv);
    const Pulse& p = kPulses[(a ? hi : lo) * V + (b ? vh : vl)];
    v.fr[q] = rk[a] * rv[b];
    v.fg[q] = w * p.scale * loud * v.fr[q];
    v.fr[q] *= v.r48;
    v.fd[q] = w > 0.0f ? kForce + p.at : kNone + 1;
    v.fl[q] = w > 0.0f ? static_cast<float>(p.len) : 0.0f;
  }
  v.fpos = 0;
  v.hit = true;
}
// The next 32 samples of the force; hit = false when it is over.
void force(GrandVoice& v, float* F) {
  const v4 r = load4(v.fr), g = load4(v.fg), end = load4(v.fl);
  v4 x = set4(static_cast<float>(v.fpos)) * r;
  for (int i = 0; i < kBlk; ++i) {
    v4 y0, y1, y2, y3, u;
    for (int q = 0; q < 4; ++q) {
      const float p = std::min(x[q], end[q]);  // the pulses are followed by zeros
      const int k = static_cast<int>(p);
      const int16_t* d = v.fd[q] + k;
      u[q] = p - static_cast<float>(k);
      y0[q] = k ? d[-1] : 0, y1[q] = d[0], y2[q] = d[1], y3[q] = d[2];
    }
    const v4 y = y1 + set4(0.5f) * u * (y2 - y0 + u * (set4(2.0f) * y0 - set4(5.0f) * y1 + set4(4.0f) * y2 - y3 + u * (set4(3.0f) * (y1 - y2) + y3 - y0)));
    F[i] = sum4(g * y);
    x += r;
  }
  v.fpos += kBlk;
  v.hit = false;
  for (int q = 0; q < 4; ++q) v.hit |= static_cast<float>(v.fpos) * v.fr[q] < v.fl[q];
}

void startModel(GrandVoice& v, Arrays& a, const float* p, float vel) {
  const ModelKey& k = modelOf(v);
  const int R = k.groups * 4;
  std::memset(a.zr, 0, sizeof(float) * static_cast<size_t>(R));
  std::memset(a.zi, 0, sizeof(float) * static_cast<size_t>(R));
  // MOTION: the partials between the chosen frequency and the knob's take the other form of their pair.
  const float calm = calmOf(p[kMotion]);
  const int16_t *alt = kKeyAlt + k.altAt, *altRe = alt + 4 * k.pairGroups, *altIm = altRe + 4 * k.pairGroups, *partial = altIm + 4 * k.pairGroups;
  if (calm != kCalmFrom)
    for (int i = 0; i < 4 * k.pairGroups; ++i) {
      const float hz = static_cast<float>(partial[i]) * k.f0;
      if ((hz >= calm) != (hz >= kCalmFrom)) v.alt[i >> 5] |= 1u << (i & 31);
    }
  setPoles(v, a);
  const int16_t* s = kKeyQ + 5 * k.at;
  const v4 in = set4(k.in * k.f0 * v.r48), gm = set4(k.gm), gs = set4(k.gs);
  for (int g = 0; g < k.groups; ++g) {
    const int i = 4 * g;
    const v4 kick = in / load4(kKeyF + k.at + i);
    at4(a.ir + i) = wide(s + R + i) * kick;
    at4(a.ii + i) = wide(s + 2 * R + i) * kick;
    for (int j = 0; j < 4; ++j)
      if (altOf(v, i + j)) {
        const float x = k.inAlt * k.f0 * v.r48 / hzOf(v, k, i + j);
        a.ir[i + j] = static_cast<float>(altRe[i + j]) * x;
        a.ii[i + j] = static_cast<float>(altIm[i + j]) * x;
      }
    const int16_t *x = s + 3 * R + i, *y = s + 4 * R + i;
    if (k.kind[g] == kMono) {
      at4(a.g1 + i) = wide(x) * gm;
    } else if (k.kind[g] == kSides) {
      at4(a.g2 + i) = wide(x) * gs;
      at4(a.g3 + i) = wide(y) * gs;
    } else {
      for (int j = 0; j < 4; ++j) {
        const bool m = y[j] == kMonoMark;
        a.g1[i + j] = m ? static_cast<float>(x[j]) * k.gm : 0.0f;
        a.g2[i + j] = m ? 0.0f : static_cast<float>(x[j]) * k.gs;
        a.g3[i + j] = m ? 0.0f : static_cast<float>(y[j]) * k.gs;
      }
    }
    if (k.phantoms && g >= k.phantomGroup) continue;  // when the hammer has left
    if (k.kind[g] == kMono) v.mono[v.nMono++] = static_cast<uint8_t>(g);
    else if (k.kind[g] == kSides) v.sides[v.nSides++] = static_cast<uint8_t>(g);
    else v.all[v.nAll++] = static_cast<uint8_t>(g);
  }
  if (v.tune > 1.0f || v.r48 > 1.0f)
    for (int i = 0; i < R; ++i)
      if (kKeyF[k.at + i] * v.tune > v.fastest) a.g1[i] = a.g2[i] = a.g3[i] = 0.0f;
  const float speed = 5.0f * std::pow(vel * (1.0f / 127.0f), 1.5f);
  startForce(v, v.key, speed * hardOf(p[kHammer]), speed);
  v.knock = k.knockAmp * speed * noiseOf(p[kNoise]);
  v.knockCo = k.knockCo, v.knockDecay = k.knockDecay;
  if (v.r48 != 1.0f) {
    v.knockCo = 1.0f - std::pow(1.0f - k.knockCo, v.r48);
    v.knockDecay = std::pow(k.knockDecay, v.r48);
  }
  v.pushLen = static_cast<int32_t>(std::lround(144.0f * v.sc));
  v.knockLen = static_cast<int32_t>(std::lround(12000.0f * v.sc));
  v.knockUp = v.r48 * (1.0f / 48.0f);
  v.turnC = std::cos(3.14159265f / static_cast<float>(v.pushLen)), v.turnS = std::sin(3.14159265f / static_cast<float>(v.pushLen));
  v.hiss = 6.0f * std::sqrt(v.sc);  // as loud per Hz at every rate
  v.knockEnv = 1.0f;
  v.k1 = v.k2 = 0.0f;
  v.pushC = 1.0f, v.pushS = 0.0f;
  v.on = true;
}

inline float panOfRes(int k) {
  constexpr float kStep[4] = {1.0f, 0.55f, 0.8f, 0.35f};
  return k == 0 ? 0.0f : ((k & 1) ? -1.0f : 1.0f) * kStep[(k >> 1) & 3];
}
void startTop(GrandVoice& v, Arrays& a, const float* p, float vel, uint32_t seed, int at, const Mix& mx) {
  const TopKey& k = topOf(v);
  const int A = 4 * k.ga, R = A + 4 * k.gb;
  const float* f = kTopF + k.at;
  const int16_t* s = kTopQ + 3 * k.at;
  const float u = vel * (1.0f / 127.0f);
  v.topAt = static_cast<uint8_t>(at);
  std::memset(a.zr + 4 * at, 0, sizeof(float) * static_cast<size_t>(R + kPlate));
  std::memset(a.zi + 4 * at, 0, sizeof(float) * static_cast<size_t>(R + kPlate));
  v.calmTop = p[kMotion] < 0.5f ? 16000.0f * std::exp2(12.0f * (p[kMotion] - 0.5f)) : 1e9f;
  setTopPoles(v, a);
  // The brightness follows the strength; the levels are scaled so that their squares sum to a constant.
  const v4 slope[2] = {set4(-2.0f * (1.0f - (0.375f + 0.5f * u)) * kRatioStep), set4(-2.0f * (1.0f - (0.25f + 0.25f * u)) * kRatioStep)};
  for (int bank = 0; bank < 2; ++bank) {
    const int from = bank ? A : 0, to = bank ? R : A;
    v4 sum = {};
    for (int i = from; i < to; i += 4) {
      const v4 x = wide(s + R + i) * set4(k.amp) * exp2of4(wide(s + 2 * R + i) * slope[bank]);
      at4(a.g2 + 4 * at + i) = x;
      sum += x * x;
    }
    const float norm = mx.top * (bank ? k.levB : k.levA) / std::sqrt(std::max(1e-12f, sum4(sum)));
    for (int i = from; i < to; ++i) {
      const int o = 4 * at + i;
      const float x = a.g2[o] * norm, pan = bank ? 0.0f : 0.5f * panOfRes(i);
      a.g2[o] = x * std::sqrt(1.0f - pan);
      a.g3[o] = x * std::sqrt(1.0f + pan);
      if ((v.tune > 1.0f || v.r48 > 1.0f) && f[i] * v.tune > v.fastest) a.g2[o] = a.g3[o] = 0.0f;
      a.ir[o] = 1.0f, a.ii[o] = 0.0f;
    }
    for (int i = from; i < to; i += 4) (bank ? v.lb[v.nb++] : v.la[v.na++]) = static_cast<uint8_t>(at + i / 4);
  }
  for (int i = 0; i < kPlate; i += 4) {
    const int o = 4 * at + R + i;
    pole4(at4(kPlateF + i) * set4(6.2831853f * v.dt), at4(kPlateS + i) * set4(v.dt), a.pr + o, a.pi + o);
    at4(a.g2 + o) = at4(kPlateL + i) * set4(mx.top);
    at4(a.g3 + o) = at4(kPlateR + i) * set4(mx.top);
    at4(a.ir + o) = set4(1.0f), at4(a.ii + o) = set4(0.0f);
    v.ln[v.nn++] = static_cast<uint8_t>(at + R / 4 + i / 4);
  }
  // Two mallets (one raised cosine each) and a burst of noise.
  const float more = 0.2f * (u - 0.5f), sr = 48000.0f * v.sc, hammer = 0.5f * (p[kHammer] - 0.5f);
  auto mallet = [&](float hard, int32_t& len, float& amp, float& step) {
    len = std::max(2, static_cast<int>(0.008f * std::exp2(-6.3f * clampf(hard + more + hammer, 0.0f, 1.0f)) * sr));
    amp = u / static_cast<float>(len);
    step = 6.2831853f / static_cast<float>(len);
  };
  mallet(0.75f, v.lenA, v.ampA, v.stepA);
  mallet(0.625f, v.lenB, v.ampB, v.stepB);
  const float tau = 0.03f * std::exp2(-4.0f * (0.5f + more)) * sr;
  v.nDec = std::exp(-1.0f / tau);
  v.nEnv = u * 0.6f * 1.7320508f * std::sqrt(2.0f / tau) * noiseOf(p[kNoise]);
  v.lpC = 1.0f - std::exp(-6.2831853f * 2400.0f / sr);
  v.nrng = seed | 1u;
  v.riseLen = static_cast<int32_t>(std::lround(64.0f * v.sc));
  v.strikeLen = std::max({v.riseLen, v.lenA, v.lenB});
  v.topAge = -static_cast<int32_t>(std::lround(static_cast<float>(mx.delay) * v.sc));
  v.topOn = true;
}

float tuneOf(double semitones) {
  return std::fabs(semitones) < 1e-6 ? 1.0f : static_cast<float>(std::exp2(std::clamp(semitones, -60.0, 60.0) / 12.0));
}

void block(GrandVoice& v, Arrays& a);

void strike(GrandVoice& v, Arrays& a, const ModeContext& ctx) {
  // In mono the note before goes on for a moment under the new one, falling to nothing.
  if (v.again && v.age > 0) {
    int n = 0;
    auto keep = [&](int from) {
      for (; from < kBlk && n < kTailBlocks * kBlk; ++from, ++n) {
        const float w = 0.5f + 0.5f * std::cos(3.14159265f * static_cast<float>(n + 1) / static_cast<float>(kTailBlocks * kBlk));
        a.tm[n] = w * a.m[from], a.tl[n] = w * a.l[from], a.tr[n] = w * a.r[from];
      }
    };
    keep(v.pos);
    while (n < kTailBlocks * kBlk) {
      block(v, a);  // reads the tail ahead of where keep() writes
      keep(0);
    }
    v.tailPos = 0, v.tailLen = n;
  }
  const float* p = ctx.params;
  const float sr = static_cast<float>(ctx.sampleRate);
  v.dt = 1.0f / sr, v.r48 = 48000.0f / sr, v.sc = sr / 48000.0f;
  v.fastest = std::min(20000.0f, 0.45f * sr);
  v.key = std::clamp(static_cast<int>(std::lround(ctx.keyPitch)), kFirstKey, kLastKey);
  v.tune = tuneOf(ctx.pitch - v.key);
  v.slow = decayOf(p[kDecay]);
  v.pending = v.again = false;
  v.age = 0;
  v.on = v.damped = v.hit = v.topOn = v.topStruck = v.topReleased = v.topShort = false;
  v.nMono = v.nSides = v.nAll = v.na = v.nb = v.nn = 0;
  v.alt[0] = v.alt[1] = 0;
  v.floorA = v.topFloor = v.lp = v.relA = v.envA = v.envN = 0.0f;
  v.relPos = 0;
  v.pos = kBlk;
  const float vel = clampf(ctx.velocity * 127.0f, 1.0f, 127.0f);
  const Mix& mx = kMix[v.key - kFirstKey];
  v.minAge = static_cast<int32_t>(std::lround(static_cast<float>(mx.delay + 64) * v.sc));
  v.rng = static_cast<uint32_t>(v.key * 131 + static_cast<int>(std::lround(vel))) * 2654435761u | 1u;
  v.gain = 1.0f;
  int at = 0;
  if (mx.model > 0.0f && v.key - kFirstKey < kModelCount) {
    startModel(v, a, p, vel);
    v.gain = mx.model * std::pow(vel * (1.0f / 110.0f), -0.57f);
    at = modelOf(v).groups;
  }
  if (mx.top > 0.0f && v.key >= kTopFirst) startTop(v, a, p, vel, ctx.seed, at, mx);
  const float f0 = 440.0f * std::exp2(static_cast<float>(v.key - 69) * (1.0f / 12.0f));
  v.shelfC = 1.0f - std::exp(-6.2831853f * clampf(3.0f * f0, 1500.0f, 8000.0f) * v.dt);
  v.shelf = v.shelfTo = shelfOf(p[kBright]);
  v.lowM = v.lowL = v.lowR = 0.0f;
  v.loud = 0.0f;
}

// ---- 32 samples -----------------------------------------------------------------------
struct Sums {
  v4 m[kBlk], l[kBlk], r[kBlk];
};
template <int K, bool X, int Kind>
void run(Arrays& a, const uint8_t* list, const float* F, Sums& o) {
  v4 x[K], y[K], c[K], s[K], gm[K], gl[K], gr[K], xr[K], xi[K];
  for (int k = 0; k < K; ++k) {
    const int i = 4 * list[k];
    x[k] = at4(a.zr + i), y[k] = at4(a.zi + i);
    c[k] = at4(a.pr + i), s[k] = at4(a.pi + i);
    if (Kind != kSides) gm[k] = at4(a.g1 + i);
    if (Kind != kMono) gl[k] = at4(a.g2 + i), gr[k] = at4(a.g3 + i);
    if (X) xr[k] = at4(a.ir + i), xi[k] = at4(a.ii + i);
  }
  for (int i = 0; i < kBlk; ++i) {
    v4 sm = {}, sl = {}, sr = {};
    if (Kind != kSides) sm = o.m[i];
    if (Kind != kMono) sl = o.l[i], sr = o.r[i];
    const v4 f = X ? set4(F[i]) : v4{};
    for (int k = 0; k < K; ++k) {
      v4 na = c[k] * x[k] - s[k] * y[k];
      v4 nb = c[k] * y[k] + s[k] * x[k];
      if (X) na += f * xr[k], nb += f * xi[k];
      x[k] = na, y[k] = nb;
      if (Kind != kSides) sm += nb * gm[k];
      if (Kind != kMono) sl += nb * gl[k], sr += nb * gr[k];
    }
    if (Kind != kSides) o.m[i] = sm;
    if (Kind != kMono) o.l[i] = sl, o.r[i] = sr;
  }
  for (int k = 0; k < K; ++k) at4(a.zr + 4 * list[k]) = x[k], at4(a.zi + 4 * list[k]) = y[k];
}
template <bool X, int Kind>
void bank(Arrays& a, const uint8_t* list, int n, const float* F, Sums& o) {
  int g = 0;
  for (; g + 4 <= n; g += 4) run<4, X, Kind>(a, list + g, F, o);
  if (n - g == 3) run<3, X, Kind>(a, list + g, F, o);
  if (n - g == 2) run<2, X, Kind>(a, list + g, F, o);
  if (n - g == 1) run<1, X, Kind>(a, list + g, F, o);
}

constexpr float kFloor = 1e-6f;  // a group stops 60 dB below the loudest one at the strike
template <class Level>
void prune(uint8_t* list, uint8_t& n, float floor, Level&& level) {
  uint8_t o = 0;
  for (int i = 0; i < n; ++i)
    if (level(list[i]) > floor) list[o++] = list[i];
  n = o;
}
// Loudest |z| x gain (to the bridge) of a group, squared.
float levelOf(const ModelKey& k, const Arrays& a, int g) {
  const v4 x = at4(a.zr + 4 * g), y = at4(a.zi + 4 * g), e = x * x + y * y;
  if (k.phantoms && g >= k.phantomGroup) return max4(e);
  const v4 o = load4(kKeyF + k.at + 4 * g) * set4(k.outUnit / k.f0);
  return max4(e * o * o);
}
float topLevelOf(const Arrays& a, int g) {
  const v4 x = at4(a.zr + 4 * g), y = at4(a.zi + 4 * g), l = at4(a.g2 + 4 * g), r = at4(a.g3 + 4 * g);
  return max4((x * x + y * y) * (l * l + r * r));
}

// The hammer has left: the partials of the stretch (longitudinal) from the string's state.
void phantoms(GrandVoice& v, Arrays& a) {
  const ModelKey& k = modelOf(v);
  if (!k.phantoms) return;
  float sr[5] = {}, si[5] = {};
  const int base = 4 * k.phantomGroup;
  const int16_t* s = kKeyQ + 5 * k.at;
  alignas(16) float hz[kPhantoms], sg[kPhantoms];
  auto sig = [&](int q) { return static_cast<float>(s[q]) * k.sig * (static_cast<float>(s[q]) * k.sig); };
  auto whole = [&](int q, float& x, float& y) {
    x = a.zr[q], y = a.zi[q];
    if (q < k.second) x += a.zr[q + k.second], y += a.zi[q + k.second];
  };
  for (int i = 0; i < k.phantoms; ++i) {
    const int z = base + i, j = k.pj[i];
    if (k.pa[i] == 255) {
      a.zr[z] = -sr[j], a.zi[z] = -si[j];
      hz[i] = k.lf[j - 1], sg[i] = k.ls[j - 1];
    } else {
      float ax, ay, bx, by;
      whole(k.pa[i], ax, ay);
      whole(k.pb[i], bx, by);
      const float px = ax * bx - ay * by, py = ax * by + ay * bx;
      a.zr[z] = k.pre[i] * px - k.pim[i] * py, a.zi[z] = k.pre[i] * py + k.pim[i] * px;
      sr[j] += a.zr[z], si[j] += a.zi[z];
      hz[i] = kKeyF[k.at + k.pa[i]] + kKeyF[k.at + k.pb[i]], sg[i] = sig(k.pa[i]) + sig(k.pb[i]);
    }
    a.g1[z] = 1.0f;
  }
  const float edge = 6.2831853f * v.dt * v.fastest;
  for (int i = 0; i < k.phantoms; i += 4) {
    const v4 x = at4(hz + i) * set4(6.2831853f * v.dt * v.tune), y = at4(sg + i) * set4(v.dt * v.slow);
    if (plain(v)) pole4(x, y, a.pr + base + i, a.pi + base + i);
    else moved4(x, y, edge, a.pr + base + i, a.pi + base + i);
    v.mono[v.nMono++] = static_cast<uint8_t>(k.phantomGroup + i / 4);
  }
}

void renderModel(GrandVoice& v, Arrays& a) {
  const ModelKey& k = modelOf(v);
  Sums o;
  std::memset(&o, 0, sizeof o);
  if (v.hit) {
    float F[kBlk];
    force(v, F);
    bank<true, kMono>(a, v.mono, v.nMono, F, o);
    bank<true, kSides>(a, v.sides, v.nSides, F, o);
    bank<true, kAll>(a, v.all, v.nAll, F, o);
    if (!v.hit) {
      float top = 0.0f;
      const int end = k.phantoms ? k.phantomGroup : k.groups;
      for (int g = 0; g < end; ++g) top = std::max(top, levelOf(k, a, g));
      v.floorA = top * kFloor;
      phantoms(v, a);
    }
  } else {
    bank<false, kMono>(a, v.mono, v.nMono, nullptr, o);
    bank<false, kSides>(a, v.sides, v.nSides, nullptr, o);
    bank<false, kAll>(a, v.all, v.nAll, nullptr, o);
    if (((v.age / kBlk) & 3) == 0) {
      auto level = [&](int g) { return levelOf(k, a, g); };
      prune(v.mono, v.nMono, v.floorA, level);
      prune(v.sides, v.nSides, v.floorA, level);
      prune(v.all, v.nAll, v.floorA, level);
      if (v.nMono + v.nSides + v.nAll == 0) v.on = false;
    }
  }
  const bool noise = v.age < v.knockLen;
  for (int i = 0; i < kBlk; ++i) {
    float x = sum4(o.m[i]);
    if (noise) {
      v.rng ^= v.rng << 13, v.rng ^= v.rng >> 17, v.rng ^= v.rng << 5;
      v.k1 += v.knockCo * ((static_cast<float>(v.rng) * (2.0f / 4294967296.0f) - 1.0f) * v.hiss - v.k1);
      v.k2 += v.knockCo * (v.k1 - v.k2);
      const int t = v.age + i;
      float y = v.k2 * v.knockEnv * std::min(1.0f, static_cast<float>(t) * v.knockUp);
      if (t < v.pushLen) {  // a push of 3 ms: half a sine
        y += 0.8f * v.pushS;
        const float c = v.pushC * v.turnC - v.pushS * v.turnS;
        v.pushS = v.pushS * v.turnC + v.pushC * v.turnS;
        v.pushC = c;
      }
      v.knockEnv *= v.knockDecay;
      x += v.knock * y;
    }
    a.m[i] += v.gain * x;
    a.l[i] += v.gain * sum4(o.l[i]);
    a.r[i] += v.gain * sum4(o.r[i]);
  }
}

inline float attackOf(float t) { return t <= 0.0f ? 0.0f : t < 32.0f ? t * (1.0f / 48.0f) : t < 64.0f ? 2.0f / 3.0f + (t - 32.0f) * (1.0f / 96.0f) : 1.0f; }
inline float fallOf(float pos, float len) {
  const float x = pos / len;
  return x >= 1.0f ? 0.0f : 1.0f - (1.0f - std::exp(-3.0f * x)) * (1.0f / 0.95021293f);
}

// The long resonances from here on: every pole shrunk by the decay they get on top. No jump, only a steeper fall.
void shorten(GrandVoice& v, Arrays& a) {
  const TopKey& k = topOf(v);
  const int A = 4 * k.ga, R = A + 4 * k.gb;
  const int16_t* s = kTopQ + 3 * k.at;
  for (int i = A; i < R; ++i) {
    const float q = static_cast<float>(s[i]) * k.sig, m = std::exp(-q * q * v.slow * (k.shorter - 1.0f) * v.dt);
    a.pr[4 * v.topAt + i] *= m, a.pi[4 * v.topAt + i] *= m;
  }
  v.topShort = true;
}

void renderTop(GrandVoice& v, Arrays& a) {
  Sums o, p;
  std::memset(&o, 0, sizeof o);
  std::memset(&p, 0, sizeof p);
  auto level = [&](int g) { return topLevelOf(a, g); };
  if (!v.topStruck) {
    float A[kBlk], B[kBlk], N[kBlk];
    for (int i = 0; i < kBlk; ++i) {
      const int t = v.topAge + i;
      A[i] = t >= 0 && t < v.lenA ? v.ampA * (1.0f - std::cos(v.stepA * (static_cast<float>(t) + 0.5f))) : 0.0f;
      B[i] = t >= 0 && t < v.lenB ? v.ampB * (1.0f - std::cos(v.stepB * (static_cast<float>(t) + 0.5f))) : 0.0f;
      N[i] = 0.0f;
      if (t >= 0) {
        v.nrng ^= v.nrng << 13, v.nrng ^= v.nrng >> 17, v.nrng ^= v.nrng << 5;
        v.lp += v.lpC * (static_cast<float>(static_cast<int32_t>(v.nrng)) * (1.7320508f / 2147483648.0f) - v.lp);
        N[i] = v.lp * v.nEnv;
        v.nEnv *= v.nDec;
      }
    }
    if (v.topAge < v.strikeLen) {
      bank<true, kSides>(a, v.la, v.na, A, o);
      bank<true, kSides>(a, v.lb, v.nb, B, o);
      if (v.topAge + kBlk >= v.strikeLen) {
        float top = 0.0f;
        for (int i = 0; i < v.na; ++i) top = std::max(top, level(v.la[i]));
        for (int i = 0; i < v.nb; ++i) top = std::max(top, level(v.lb[i]));
        v.topFloor = top * kFloor;
      }
    } else {
      bank<false, kSides>(a, v.la, v.na, nullptr, o);
      bank<false, kSides>(a, v.lb, v.nb, nullptr, o);
    }
    bank<true, kSides>(a, v.ln, v.nn, N, p);
    if (v.nEnv < 1e-6f && v.topAge + kBlk >= v.strikeLen) v.topStruck = true;
  } else {
    bank<false, kSides>(a, v.la, v.na, nullptr, o);
    bank<false, kSides>(a, v.lb, v.nb, nullptr, o);
    bank<false, kSides>(a, v.ln, v.nn, nullptr, p);
  }
  if (v.topAge >= v.strikeLen && ((v.topAge >> 5) & 3) == 0) {
    prune(v.la, v.na, v.topFloor, level);
    prune(v.lb, v.nb, v.topFloor, level);
    if (v.topStruck) prune(v.ln, v.nn, v.topFloor, level);
  }
  float ea = v.envA, en = v.envN, da = 0.0f, dn = 0.0f;
  if (v.topReleased) {
    v.relPos += kBlk;
    const float pos = static_cast<float>(v.relPos);
    da = (v.relA * fallOf(pos, 14400.0f * v.sc) - ea) * (1.0f / kBlk);
    dn = (v.relA * fallOf(pos, 9600.0f * v.sc) - en) * (1.0f / kBlk);
  }
  const bool rise = !v.topReleased && v.topAge < v.riseLen;
  for (int i = 0; i < kBlk; ++i) {
    if (rise) ea = en = attackOf(static_cast<float>(v.topAge + i) * v.r48);
    a.l[i] += ea * sum4(o.l[i]) + en * sum4(p.l[i]);
    a.r[i] += ea * sum4(o.r[i]) + en * sum4(p.r[i]);
    ea += da, en += dn;
  }
  const int tailFrom = static_cast<int>(4800.0f * v.sc);
  if (!v.topShort && v.topAge + kBlk >= tailFrom && topOf(v).shorter > 1.0f) shorten(v, a);
  v.topAge += kBlk;
  if (rise) ea = en = attackOf(static_cast<float>(v.topAge) * v.r48);
  v.envA = ea, v.envN = en;
  if ((v.topReleased && static_cast<float>(v.relPos) >= 14400.0f * v.sc) || v.na + v.nb + v.nn == 0) v.topOn = false;
}

// BRIGHT: a first-order shelf, exactly nothing at the default.
void shelve(GrandVoice& v, Arrays& a) {
  if (v.shelf == 1.0f && v.shelfTo == 1.0f) return;
  const float next = std::fabs(v.shelfTo - v.shelf) < 1e-3f ? v.shelfTo : v.shelf + 0.2f * (v.shelfTo - v.shelf);
  const float step = (next - v.shelf) * (1.0f / kBlk);
  auto one = [&](float* x, float& low) {
    float g = v.shelf - 1.0f;
    for (int i = 0; i < kBlk; ++i) {
      g += step;
      low += v.shelfC * (x[i] - low);
      x[i] += g * (x[i] - low);
    }
  };
  one(a.m, v.lowM), one(a.l, v.lowL), one(a.r, v.lowR);
  v.shelf = next;
}

constexpr float kShownDb = 60.0f;     // display(): 0 dB of the picture is this far below a mean square of 1
constexpr float kSendAlone = 100.0f;  // how loud the board makes a voice's send, per side (`grand_full loud` measures it)

// The next 32 samples into a.m / a.l / a.r.
void block(GrandVoice& v, Arrays& a) {
  std::memset(a.m, 0, sizeof a.m), std::memset(a.l, 0, sizeof a.l), std::memset(a.r, 0, sizeof a.r);
  if (v.on) renderModel(v, a);
  if (v.topOn) renderTop(v, a);
  if (v.age < (1 << 30)) v.age += kBlk;
  shelve(v, a);
  if (v.tailPos < v.tailLen) {
    for (int i = 0; i < kBlk; ++i) a.m[i] += a.tm[v.tailPos + i], a.l[i] += a.tl[v.tailPos + i], a.r[i] += a.tr[v.tailPos + i];
    v.tailPos += kBlk;
  }
  float e = 0.0f;
  for (int i = 0; i < kBlk; ++i) e += 2.0f * kSendAlone * kSendAlone * a.m[i] * a.m[i] + a.l[i] * a.l[i] + a.r[i] * a.r[i];
  v.loud = std::max(e * (1.0f / kBlk), v.loud * 0.987f);
}

// ---- the mode ---------------------------------------------------------------------------
// With kVoiceBaseNs and the model's margin: the 870 ns a voice takes in og_zero on the CardputerZero at
// 1000 MHz, in a chord just struck in the middle, where it has the most partials (C#4 .. A4). A pedalled
// piece takes about 560 (og_bench, one steady chord: 436).
float cpuCost(const float*, const PatchResources*) { return 731.0f; }
bool stereoOut(const float*, const PatchResources*) { return true; }
size_t workFloats(double) { return kWorkFloats; }

void noteOn(ModeVoiceState& st, const ModeContext& ctx) {
  GrandVoice& v = st.as<GrandVoice>();
  if (!ctx.legato) std::memset(&v, 0, sizeof v), v.pos = kBlk;
  v.pending = true;  // struck in control(), which has the modulated parameters
  v.again = ctx.legato;
}

void control(ModeVoiceState& st, const ModeContext& ctx) {
  GrandVoice& v = st.as<GrandVoice>();
  Arrays& a = arraysOf(st);
  if (v.pending) {
    strike(v, a, ctx);
  } else {
    const float tune = tuneOf(ctx.pitch - v.key), slow = decayOf(ctx.params[kDecay]);
    const bool damp = !ctx.held && !v.damped && v.age >= v.minAge, moved = tune != v.tune || slow != v.slow;
    v.tune = tune, v.slow = slow;
    if (damp) {
      v.damped = true;
      if (!v.topReleased) v.topReleased = true, v.relA = v.envA;
    }
    if (v.on && (moved || damp)) setPoles(v, a);
    if (v.topOn && moved) setTopPoles(v, a);
    v.shelfTo = shelfOf(ctx.params[kBright]);
  }
}

void renderSend(ModeVoiceState& st, const PatchResources&, float* l, float* r, float* send, int n) {
  GrandVoice& v = st.as<GrandVoice>();
  Arrays& a = arraysOf(st);
  for (int i = 0; i < n;) {
    if (v.pos >= kBlk) block(v, a), v.pos = 0;
    const int c = std::min(n - i, kBlk - v.pos);
    std::memcpy(l + i, a.l + v.pos, sizeof(float) * static_cast<size_t>(c));
    std::memcpy(r + i, a.r + v.pos, sizeof(float) * static_cast<size_t>(c));
    std::memcpy(send + i, a.m + v.pos, sizeof(float) * static_cast<size_t>(c));
    i += c, v.pos += c;
  }
}

// Without a board (a single note rendered for a picture or a sample): the send as it is.
bool render(ModeVoiceState& st, const PatchResources& res, float* l, float* r, int n) {
  float m[kBlk];
  for (int i = 0; i < n; i += kBlk) {
    const int c = std::min(kBlk, n - i);
    renderSend(st, res, l + i, r + i, m, c);
    for (int j = 0; j < c; ++j) l[i + j] += kSendAlone * m[j], r[i + j] += kSendAlone * m[j];
  }
  return true;
}

bool finished(const ModeVoiceState& st) {
  const GrandVoice& v = st.as<GrandVoice>();
  return !v.pending && !v.on && !v.topOn && v.pos >= kBlk && v.tailPos >= v.tailLen;
}
float loudness(const ModeVoiceState& st) { return st.as<GrandVoice>().loud; }

// For the picture: how loud (54 dB below the loudest strike of the middle = 0) and how long ago.
void display(const ModeVoiceState& st, const float* params, const PatchResources&, ModeDisplay& out) {
  const GrandVoice& v = st.as<GrandVoice>();
  out.value = params[kBright];
  out.level = v.loud > 1e-12f ? std::clamp((10.0f * std::log10(v.loud) + kShownDb) * (1.0f / 54.0f), 0.0f, 1.0f) : 0.0f;
  out.age = static_cast<float>(v.age) * v.dt;
}

}  // namespace

// ---- the soundboard ------------------------------------------------------------------------
namespace grand {

EnvelopeDef pianoAmpEnv() {
  EnvelopeDef e;
  e.numPoints = 4;
  e.points[0] = EnvPoint{0.0f, 1.0f};
  e.points[1] = EnvPoint{1.0f, 1.0f};
  e.points[2] = EnvPoint{30000.0f, 1.0f};
  e.points[3] = EnvPoint{1.0f, 0.0f};
  e.sustainPoint = 1;
  return e;
}

bool isPianoAmpEnv(const EnvelopeDef& e) {
  const EnvelopeDef p = pianoAmpEnv();
  if (e.numPoints != p.numPoints || e.sustainPoint != p.sustainPoint || e.loopMode != p.loopMode || e.unit != p.unit || e.bipolar)
    return false;
  for (int i = 0; i < p.numPoints; ++i)
    if (e.points[static_cast<size_t>(i)].time != p.points[static_cast<size_t>(i)].time ||
        e.points[static_cast<size_t>(i)].level != p.points[static_cast<size_t>(i)].level)
      return false;
  return true;
}

namespace {

// The weights for BODY: the low resonances up or down by up to 9 dB, nothing at 0.5.
void weights(float body, float fastest, float* l, float* r) {
  for (int i = 0; i < kBoardModes; ++i) {
    const float q = kBoard[i].hz * (1.0f / 220.0f), q2 = q * q;
    const float g = kBoard[i].hz > fastest ? 0.0f : body == 0.5f ? 1.0f : std::exp2(2.98974f * (body - 0.5f) / (1.0f + q2 * q2));
    l[i] = kBoard[i].left * g, r[i] = kBoard[i].right * g;
  }
}
template <int K, bool Moving>
void boardRun(Stage& s, int g, const float* in, v4* l, v4* r, int n) {
  v4 a[K], b[K], c[K], d[K], x[K], y[K], dx[K], dy[K];
  for (int k = 0; k < K; ++k) {
    const int o = 4 * (g + k);
    a[k] = at4(s.zr + o), b[k] = at4(s.zi + o), c[k] = at4(s.pr + o), d[k] = at4(s.pi + o);
    x[k] = at4(s.wl + o), y[k] = at4(s.wr + o);
    if (Moving) dx[k] = at4(s.dl + o), dy[k] = at4(s.dr + o);
  }
  for (int i = 0; i < n; ++i) {
    const v4 f = set4(in[i]);
    v4 sl = l[i], sr = r[i];
    for (int k = 0; k < K; ++k) {
      const v4 na = c[k] * a[k] - d[k] * b[k] + f;
      b[k] = c[k] * b[k] + d[k] * a[k];
      a[k] = na;
      if (Moving) x[k] += dx[k], y[k] += dy[k];
      sl += na * x[k];
      sr += na * y[k];
    }
    l[i] = sl, r[i] = sr;
  }
  for (int k = 0; k < K; ++k) {
    const int o = 4 * (g + k);
    at4(s.zr + o) = a[k], at4(s.zi + o) = b[k];
    if (Moving) at4(s.wl + o) = x[k], at4(s.wr + o) = y[k];
  }
}

}  // namespace

void reset(Stage& s, double sampleRate) {
  s = Stage{};
  std::memset(s.zr, 0, sizeof s.zr), std::memset(s.zi, 0, sizeof s.zi);
  std::memset(s.dl, 0, sizeof s.dl), std::memset(s.dr, 0, sizeof s.dr);
  s.inScale = static_cast<float>(48000.0 / sampleRate);
  s.fastest = static_cast<float>(0.45 * sampleRate);
  for (int i = 0; i < kBoardModes; ++i) {
    const double d = std::exp(-static_cast<double>(kBoard[i].sig) / sampleRate), w = kTwoPi * static_cast<double>(std::min(kBoard[i].hz, s.fastest)) / sampleRate;
    s.pr[i] = static_cast<float>(d * std::cos(w)), s.pi[i] = static_cast<float>(d * std::sin(w));
  }
  weights(0.5f, s.fastest, s.wl, s.wr);
}

void silence(Stage& s) {
  std::memset(s.zr, 0, sizeof s.zr), std::memset(s.zi, 0, sizeof s.zi);
  s.ringing = false;
}

void control(Stage& s, const float* params, int period) {
  const float body = clampf(params[kBody], 0.0f, 1.0f), side = clampf(params[kWidth], 0.0f, 1.0f);
  const float sideTo = side <= 0.5f ? 2.0f * side : 1.0f + 1.4f * (side - 0.5f);
  const float step = 1.0f / static_cast<float>(std::max(1, period));
  if (s.moving) weights(s.body, s.fastest, s.wl, s.wr), s.moving = false;  // exactly there
  s.side = s.sideTo;
  if (s.fresh) {
    s.fresh = false;
    if (body != 0.5f) weights(body, s.fastest, s.wl, s.wr);
    s.body = body, s.side = s.sideTo = sideTo;
  }
  // Both follow the knob over some milliseconds.
  auto toward = [](float from, float to) { return std::fabs(to - from) < 2e-3f ? to : from + 0.2f * (to - from); };
  if (body != s.body) {
    s.body = toward(s.body, body);
    alignas(16) float l[kBoardModes], r[kBoardModes];
    weights(s.body, s.fastest, l, r);
    for (int i = 0; i < kBoardModes; ++i) s.dl[i] = (l[i] - s.wl[i]) * step, s.dr[i] = (r[i] - s.wr[i]) * step;
    s.moving = true;
  }
  s.sideTo = toward(s.side, sideTo);
  s.dSide = (s.sideTo - s.side) * step;
  if (s.ringing) {
    float top = 0.0f;
    for (int i = 0; i < kBoardModes; ++i) top = std::max(top, (s.zr[i] * s.zr[i] + s.zi[i] * s.zi[i]) * (kBoard[i].left * kBoard[i].left + kBoard[i].right * kBoard[i].right));
    if (top < 1e-16f) {  // -160 dB: silence costs nothing
      silence(s);
    }
  }
}

void board(Stage& s, const float* send, float* l, float* r, int n) {
  if (!s.ringing) {
    int i = 0;
    while (i < n && send[i] == 0.0f) ++i;
    if (i == n) {
      if (s.moving)
        for (int k = 0; k < kBoardModes; ++k) s.wl[k] += s.dl[k] * static_cast<float>(n), s.wr[k] += s.dr[k] * static_cast<float>(n);
      return;
    }
    s.ringing = true;
  }
  constexpr int G = kBoardModes / 4;
  while (n > 0) {
    const int c = std::min(n, 32);
    float in[32];
    v4 sl[32], sr[32];
    for (int i = 0; i < c; ++i) in[i] = send[i] * s.inScale, sl[i] = sr[i] = v4{};
    int g = 0;
    for (; g + 4 <= G; g += 4) s.moving ? boardRun<4, true>(s, g, in, sl, sr, c) : boardRun<4, false>(s, g, in, sl, sr, c);
    for (; g < G; ++g) s.moving ? boardRun<1, true>(s, g, in, sl, sr, c) : boardRun<1, false>(s, g, in, sl, sr, c);
    for (int i = 0; i < c; ++i) l[i] += sum4(sl[i]), r[i] += sum4(sr[i]);
    send += c, l += c, r += c, n -= c;
  }
}

void width(Stage& s, float* l, float* r, int n) {
  if (s.side == 1.0f && s.dSide == 0.0f) return;
  for (int i = 0; i < n; ++i) {
    s.side += s.dSide;
    const float m = 0.5f * (l[i] + r[i]), d = 0.5f * (l[i] - r[i]) * s.side;
    l[i] = m + d, r[i] = m - d;
  }
}

}  // namespace grand

extern const ModeOps kGrandModeOps = {
    "grand", &kLayout, cpuCost, true, workFloats, noteOn, control, render, stereoOut, display, finished, renderSend, loudness,
};

}  // namespace og
