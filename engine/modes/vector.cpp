// VECTOR (vector synthesis) mode, SPEC 6.11 (v0.96.1, SPEC 19 #85).
//
// Four sources at the corners of a square (A top left, B top right, C bottom
// left, D bottom right), each one VA wave (the shared oscillator code,
// modes/va_osc.h: the same band-limiting and SHAPE) with its own tune, fine
// and level. X / Y (-1..1) mix them: bilinear weights, or their square roots
// (POWER, equal power). The VECTOR PATH moves X / Y per voice from note-on
// through 2..8 points (straight lines, times in ms or beats, optional loop
// back to the first point). The position is path + X / Y (already modulated:
// mode1 = X, mode2 = Y), clamped to the square. A corner whose weight is 0 is
// not computed; its phase still advances, so it comes back without a jump.
#include <algorithm>
#include <cmath>

#include "core/dsp_util.h"
#include "modes/mode.h"
#include "modes/va_osc.h"

namespace og {
namespace {

using namespace vaosc;

constexpr int kCorners = 4;
constexpr int kMaxPoints = 8;
constexpr double kMaxInc = 0.45;
const char* const kLawNames[2] = {"linear", "power"};

// Parameters: 6 per corner, the mix, the path, then 4 per path point.
enum CP { CWave, CUser, CShape, CTune, CFine, CLevel, kCornerParams };
enum PP { PX, PY, PTime, PBeats, kPointParams };
enum P {
  X = kCorners * kCornerParams, Y, Law, Spread, Path, Points, Loop, Rate, Sync,
  Point0,
  kCount = Point0 + kMaxPoints * kPointParams
};

#define OG_VEC_CORNER(c, wave)                                                                               \
  labelled(pEnum(#c "_wave", kWaveNames, kWaveCount, wave, true), "WAVE"),                                   \
      labelled(pWaveRef(#c "_user"), "USER WAVE"),                                                           \
      labelled(pFloat(#c "_shape", 0.02f, 0.98f, 0.5f), "SHAPE", ParamUnit::Percent, 0.01f),                 \
      labelled(pInt(#c "_tune", -24.0f, 24.0f, 0.0f), "TUNE", ParamUnit::Semi),                              \
      labelled(pFloat(#c "_fine", -100.0f, 100.0f, 0.0f), "FINE", ParamUnit::Cent, 1.0f, 10.0f),             \
      labelled(pFloat(#c "_level", 0.0f, 1.0f, 1.0f), "LEVEL", ParamUnit::Percent, 0.01f)
#define OG_VEC_POINT(n, x, y)                                                                                \
  labelled(pFloat("p" #n "_x", -1.0f, 1.0f, x), "PT X", ParamUnit::None, 0.05f, 0.25f),                      \
      labelled(pFloat("p" #n "_y", -1.0f, 1.0f, y), "PT Y", ParamUnit::None, 0.05f, 0.25f),                  \
      labelled(pFloat("p" #n "_time_ms", 10.0f, 10000.0f, 1000.0f, ParamScale::Log), "PT TIME", ParamUnit::Ms), \
      labelled(pFloat("p" #n "_beats", 0.25f, 16.0f, 1.0f), "PT BEATS")

const ParamDesc kParams[kCount] = {
    OG_VEC_CORNER(a, kSaw),
    OG_VEC_CORNER(b, kPulse),
    OG_VEC_CORNER(c, kTri),
    OG_VEC_CORNER(d, kSine),
    labelled(pFloat("x", -1.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f, true), "X", ParamUnit::None, 0.05f, 0.25f),
    labelled(pFloat("y", -1.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f, true), "Y", ParamUnit::None, 0.05f, 0.25f),
    labelled(pEnum("mix_law", kLawNames, 2, 1), "MIX LAW"),
    labelled(pFloat("spread", 0.0f, 100.0f, 0.0f, ParamScale::Linear, 100.0f, true), "SPREAD", ParamUnit::Cent, 1.0f, 10.0f),
    labelled(pBool("path", 0.0f), "PATH"),
    labelled(pInt("path_points", 2.0f, static_cast<float>(kMaxPoints), 4.0f), "POINTS"),
    labelled(pBool("path_loop", 1.0f), "LOOP"),
    labelled(pFloat("path_rate", 0.25f, 4.0f, 1.0f, ParamScale::Log, 2.0f), "RATE", ParamUnit::Ratio, 0.01f, 0.5f),
    labelled(pBool("path_sync", 0.0f), "PATH SYNC"),
    // The default path: a square, one second a side.
    OG_VEC_POINT(1, -0.7f, 0.7f),
    OG_VEC_POINT(2, 0.7f, 0.7f),
    OG_VEC_POINT(3, 0.7f, -0.7f),
    OG_VEC_POINT(4, -0.7f, -0.7f),
    OG_VEC_POINT(5, 0.0f, 0.0f),
    OG_VEC_POINT(6, 0.0f, 0.0f),
    OG_VEC_POINT(7, 0.0f, 0.0f),
    OG_VEC_POINT(8, 0.0f, 0.0f),
};

// mode1 = X, mode2 = Y, mode3 = PATH RATE, mode4 = SPREAD.
const ParamLayout kLayout = {kParams, kCount, {X, Y, Rate, Spread, -1, -1, -1, -1, -1}};

struct Corner {
  double ph, inc, dinc;
  float w, dw;          // weight x level
  float shape, dshape;
  float pink0, pink1, pink2;
  int wave, mip;
  const MipWave* user;  // set in render (resources)
  int userRef;
};

struct State {
  Corner c[kCorners];
  uint32_t rng;
  double pathPos;  // ms (or beats with PATH SYNC) since the path's start
  float x, y;      // the position now (path + X / Y, clamped), for the screen
  bool fresh;
};

inline double squeeze(float s) { return s == 0.5f ? 1.0 : std::max(0.5 / s, 0.5 / (1.0 - s)); }

// The path's position at `pos` (ms or beats).
void pathAt(const float* p, double pos, bool loop, float& x, float& y) {
  const int n = std::clamp(static_cast<int>(p[Points]), 2, kMaxPoints);
  const bool sync = p[Sync] >= 0.5f;
  const int segs = loop ? n : n - 1;
  auto dur = [&](int i) {
    return static_cast<double>(sync ? p[Point0 + i * kPointParams + PBeats] : p[Point0 + i * kPointParams + PTime]);
  };
  double total = 0.0;
  for (int i = 0; i < segs; ++i) total += dur(i);
  if (total <= 0.0) {
    x = p[Point0 + PX];
    y = p[Point0 + PY];
    return;
  }
  if (loop) pos = std::fmod(pos, total);
  int i = 0;
  for (; i < segs; ++i) {
    const double d = dur(i);
    if (pos < d) break;
    pos -= d;
  }
  if (i >= segs) {  // past the end (no loop): the last point
    x = p[Point0 + (n - 1) * kPointParams + PX];
    y = p[Point0 + (n - 1) * kPointParams + PY];
    return;
  }
  const int j = (i + 1) % n;
  const float t = static_cast<float>(pos / dur(i));
  const float x0 = p[Point0 + i * kPointParams + PX], y0 = p[Point0 + i * kPointParams + PY];
  x = x0 + (p[Point0 + j * kPointParams + PX] - x0) * t;
  y = y0 + (p[Point0 + j * kPointParams + PY] - y0) * t;
}

size_t noWork(double) { return 0; }

void noteOn(ModeVoiceState& ms, const ModeContext& ctx) {
  State& s = ms.as<State>();
  if (ctx.legato) return;  // the voice goes on: the path too
  s = State{};
  s.rng = ctx.seed ? ctx.seed : 1u;
  s.fresh = true;
}

void control(ModeVoiceState& ms, const ModeContext& ctx) {
  State& s = ms.as<State>();
  const float* p = ctx.params;
  const double sr = ctx.sampleRate;
  // The position: the path (per voice, from note-on) + X / Y.
  float px = 0.0f, py = 0.0f;
  if (p[Path] >= 0.5f) {
    pathAt(p, s.pathPos, p[Loop] >= 0.5f, px, py);
    const double ms1 = ctx.period / sr * 1000.0 * static_cast<double>(p[Rate]);
    s.pathPos += p[Sync] >= 0.5f ? ms1 * ctx.tempo / 60000.0 : ms1;
  }
  s.x = std::clamp(px + p[X], -1.0f, 1.0f);
  s.y = std::clamp(py + p[Y], -1.0f, 1.0f);
  const float u = (s.x + 1.0f) * 0.5f, v = (s.y + 1.0f) * 0.5f;
  float w[kCorners] = {(1.0f - u) * v, u * v, (1.0f - u) * (1.0f - v), u * (1.0f - v)};  // A B C D
  const bool power = p[Law] >= 0.5f;
  static const float kSpread[kCorners] = {-1.0f, -1.0f / 3.0f, 1.0f / 3.0f, 1.0f};
  const double inv = 1.0 / ctx.period;
  for (int k = 0; k < kCorners; ++k) {
    Corner& c = s.c[k];
    const float* cp = p + k * kCornerParams;
    c.wave = static_cast<int>(cp[CWave]);
    c.userRef = static_cast<int>(cp[CUser]);
    const float wt = (power ? std::sqrt(w[k]) : w[k]) * cp[CLevel];
    const double semis = ctx.pitch + cp[CTune] + (cp[CFine] + p[Spread] * kSpread[k]) / 100.0;
    const double incT = std::min(modeNoteToInc(semis, sr), kMaxInc);
    c.mip = MipWave::levelFor(incT * squeeze(cp[CShape]));
    if (s.fresh) {
      c.inc = incT;
      c.w = wt;
      c.shape = cp[CShape];
      c.dinc = 0.0;
      c.dw = c.dshape = 0.0f;
    } else {
      c.dinc = (incT - c.inc) * inv;
      c.dw = static_cast<float>((wt - c.w) * inv);
      c.dshape = static_cast<float>((cp[CShape] - c.shape) * inv);
    }
  }
  s.fresh = false;
}

bool render(ModeVoiceState& ms, const PatchResources& res, float* l, float*, int n) {
  State& s = ms.as<State>();
  for (int i = 0; i < n; ++i) l[i] = 0.0f;
  for (int k = 0; k < kCorners; ++k) {
    Corner& c = s.c[k];
    const float wEnd = c.w + c.dw * static_cast<float>(n);
    if (c.w <= 0.0f && wEnd <= 0.0f) {
      // Silent: only the phase goes on (no jump when the weight comes back).
      const double incEnd = c.inc + c.dinc * n;
      c.ph += (c.inc + incEnd) * 0.5 * n;
      c.ph -= std::floor(c.ph);
      c.inc = incEnd;
      c.w = wEnd;
      c.shape += c.dshape * static_cast<float>(n);
      continue;
    }
    c.user = c.wave == kUser ? res.wave(c.userRef) : nullptr;
    for (int i = 0; i < n; ++i) {
      c.ph += c.inc;
      if (c.ph >= 1.0) c.ph -= 1.0;
      l[i] += c.w * osc(c.wave, c.ph, c.inc, c.shape, c.user, c.mip, s.rng, c);
      c.inc += c.dinc;
      c.w += c.dw;
      c.shape += c.dshape;
    }
  }
  return false;
}

// og_bench (development PC, v0.96.1): see docs/benchmarks.md.
float cpuCost(const float* p, const PatchResources*) {
  int active = 0;
  for (int k = 0; k < kCorners; ++k) active += p[k * kCornerParams + CLevel] > 0.0f ? 1 : 0;
  // v0.96.1, development PC: 4 corners 51.5 ns, 1 corner 30.0 ns, SHAPE on a
  // corner +7 ns; in reference-PC units (x 16.4 / 24.2, as VA saw). X / Y move
  // while playing, so every corner with a level counts.
  float shape = 0.0f;
  for (int k = 0; k < kCorners; ++k) {
    const int w = static_cast<int>(p[k * kCornerParams + CWave]);
    if (p[k * kCornerParams + CLevel] > 0.0f && (w == kSaw || w == kTri || w == kSine || w == kUser) &&
        p[k * kCornerParams + CShape] != 0.5f)
      shape += 73.5f;
  }
  // v0.98.2 (og_bench --calibrate on the CardputerZero, governor performance (1000 MHz), v0.98.2): 77.9 + 77.9 per corner, SHAPE +73.5 per corner.
  return 77.9f + static_cast<float>(active) * 77.9f + shape;
}

bool stereoOut(const float*, const PatchResources*) { return false; }

void display(const ModeVoiceState& ms, const float*, const PatchResources&, ModeDisplay& out) {
  const State& s = ms.as<State>();
  out.value = s.x;
  out.value2 = s.y;
}

}  // namespace

extern const ModeOps kVectorModeOps = {
    "vector", &kLayout, cpuCost, true, noWork, noteOn, control, render, stereoOut, display,
};

}  // namespace og
