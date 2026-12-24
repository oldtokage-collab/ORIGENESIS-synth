// Image Filter slot, SPEC 6.9 (method A): the image is a time-varying
// multi-band filter. y = band (top = high), x = time, brightness = gain of
// the band, colour (RGB) = left / right. A bank of 16..64 band-pass filters
// (TPT state-variable, unity peak) spaced logarithmically, summed and
// normalized. Processed per channel on the summed voices (the voice skips
// it; the engine runs it on the channel bus). Time axis: reset at the first
// note-on (no voice was sounding), free running, or tempo-synced loop.
//
// Modulation (SPEC 19 decision 17): only global sources (Mono LFOs, MIDI
// controls, IMU, camera, mic) reach it, since it runs once per channel; the
// engine evaluates them on the channel-level control grid. Targets: mix,
// gamma, position (offset of the time axis, for scrubbing).
//
// v0.99.7 SOURCE CURVE: the band gains come from a hand-drawn frequency curve
// (proc/curve_shape.h, the slot's SlotCurve) instead of the picture: no
// picture, no time axis, mono. POSITION is read as SHIFT (the line moved
// +-4 octaves) and DEPTH scales it (0: flat, 2: twice). The engine also lets
// the free envelopes reach SHIFT and DEPTH through one envelope run per
// channel (Engine::chanEnv_).
#include <algorithm>
#include <cmath>

#include "core/dsp_util.h"
#include "core/patch.h"
#include "proc/proc.h"

namespace og {
namespace {

constexpr int kMaxBands = 64;
const char* const kTimeNames[3] = {"reset", "free", "sync"};
const char* const kStereoNames[2] = {"mono", "rgb"};
const char* const kSourceNames[2] = {"image", "curve"};  // v0.99.7, append-only
enum TimeMode { Reset, Free, Sync };
enum SourceKind { SrcImage, SrcCurve };
enum P { Image, Bands, LowHz, HighHz, TimeModeP, Duration, Beats, Loop, Q, Gamma, Mix, Stereo, Position, Source, Depth,
         kCount };

const ParamDesc kParams[kCount] = {
    pInt("image", 1.0f, 4.0f, 1.0f),
    pInt("bands", 16.0f, 64.0f, 48.0f),
    pFloat("low_hz", 20.0f, 2000.0f, 80.0f, ParamScale::Log),
    pFloat("high_hz", 500.0f, 20000.0f, 12000.0f, ParamScale::Log),
    pEnum("time_mode", kTimeNames, 3, Reset),
    pFloat("duration", 0.1f, 60.0f, 4.0f, ParamScale::Log),
    pFloat("beats", 0.25f, 64.0f, 8.0f),
    pBool("loop", 1.0f),
    pFloat("q", 0.0f, 1.0f, 0.5f),
    pFloat("gamma", 0.5f, 4.0f, 1.0f, ParamScale::Log, 1.0f),
    pFloat("mix", 0.0f, 1.0f, 1.0f, ParamScale::Linear, 1.0f),
    pEnum("stereo", kStereoNames, 2, 1),
    pFloat("position", -1.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f),  // v0.5 (SHIFT with SOURCE CURVE)
    pEnum("source", kSourceNames, 2, SrcImage),                       // v0.99.7
    pFloat("depth", 0.0f, 2.0f, 1.0f, ParamScale::Linear, 1.0f),      // v0.99.7
};
const ParamLayout kLayout = {kParams, kCount, {Mix, Gamma, Position, Depth, -1, -1, -1, -1, -1}};
static_assert(Position == kImgFltPositionParam && Source == kImgFltSourceParam && Depth == kImgFltDepthParam,
              "core/patch.h names these parameter numbers");

// Work memory layout (floats, kMaxBands each). XB: the band centre on the
// curve's axis (curveHzToX).
enum Arr { A1, A2, A3, K, GL, GR, DGL, DGR, S1L, S2L, S1R, S2R, XB, kArrays };

struct State {
  double pos;          // progress through the image (unwrapped)
  int64_t lastReset;
  // Cached bank design.
  int bands;
  float low, high, q;
  float norm;
  float mix, dmix;
  bool stereo;
  bool active;         // an image is loaded (SOURCE CURVE: always)
  bool fresh;
  // v0.99.7 SOURCE CURVE: what the band targets were last computed from.
  bool curveValid;
  float cShift, cDepth;
  SlotCurve curve;
};

size_t workFloats(double) { return static_cast<size_t>(kArrays) * kMaxBands; }

inline float* arr(ProcState& ps, int a) { return ps.work + static_cast<size_t>(a) * kMaxBands; }

void reset(ProcState& ps, const ProcContext&) {
  State& s = ps.as<State>();
  s = State{};
  s.lastReset = -1;
  if (ps.work) std::fill(ps.work, ps.work + ps.workSize, 0.0f);
  s.fresh = true;
}

void design(ProcState& ps, State& s, const float* p, double sr) {
  s.bands = std::clamp(static_cast<int>(p[Bands]), 16, kMaxBands);
  s.low = p[LowHz];
  s.high = std::max(p[HighHz], p[LowHz] * 2.0f);
  s.q = p[Q];
  const double spacing = std::log2(static_cast<double>(s.high) / s.low) / (s.bands - 1);  // octaves
  const double bw = spacing * (2.0 - 1.5 * s.q);  // q 0: twice the spacing, q 1: half
  const double qf = 1.0 / (std::exp2(bw * 0.5) - std::exp2(-bw * 0.5));
  float* a1 = arr(ps, A1);
  float* a2 = arr(ps, A2);
  float* a3 = arr(ps, A3);
  float* k = arr(ps, K);
  float* xb = arr(ps, XB);
  s.curveValid = false;  // the band centres moved
  double fc[kMaxBands];
  for (int b = 0; b < s.bands; ++b) {
    fc[b] = std::min(static_cast<double>(s.low) * std::exp2(spacing * b), sr * 0.45);
    const double g = std::tan(kPi * fc[b] / sr);
    k[b] = static_cast<float>(1.0 / qf);
    a1[b] = static_cast<float>(1.0 / (1.0 + g * (g + k[b])));
    a2[b] = static_cast<float>(g * a1[b]);
    a3[b] = static_cast<float>(g * a2[b]);
    xb[b] = static_cast<float>(curveHzToX(fc[b]));
  }
  // Normalize so that all gains at 1 give about unity power: mean over test
  // frequencies of the summed power responses.
  double acc = 0.0;
  const int tests = 96;
  for (int t = 0; t < tests; ++t) {
    const double f = s.low * std::exp2((std::log2(static_cast<double>(s.high) / s.low)) * (t + 0.5) / tests);
    double sum = 0.0;
    for (int b = 0; b < s.bands; ++b) {
      const double x = f / fc[b];
      const double num = x / qf;
      const double den = (1.0 - x * x) * (1.0 - x * x) + num * num;
      sum += num * num / den;  // |H|^2 of a unity-peak band-pass
    }
    acc += sum;
  }
  s.norm = static_cast<float>(1.0 / std::sqrt(acc / tests));
}

// SOURCE CURVE: the band targets from the line, recomputed only when the
// line, SHIFT, DEPTH or the bank changed. Mono (left = right), no time axis.
void controlCurve(ProcState& ps, State& s, const ProcContext& ctx) {
  const float* p = ctx.params;
  const SlotCurve& c = ctx.curve ? *ctx.curve : kFlatCurve;
  float* gl = arr(ps, GL);
  float* gr = arr(ps, GR);
  float* dgl = arr(ps, DGL);
  float* dgr = arr(ps, DGR);
  const float shift = p[Position];
  const float depth = p[Depth];
  const bool same = s.curveValid && shift == s.cShift && depth == s.cDepth && c == s.curve;
  if (same && !s.fresh) {
    // Steady: the ramps of the last period have reached their targets.
    for (int b = 0; b < s.bands; ++b) {
      dgl[b] = dgr[b] = 0.0f;
      gr[b] = gl[b];
    }
  } else {
    const float* xb = arr(ps, XB);
    const float inv = 1.0f / static_cast<float>(ctx.period);
    const float dx = static_cast<float>(curveShiftX(shift));
    for (int b = 0; b < s.bands; ++b) {
      const float db = std::clamp(depth * curveDb(c, static_cast<double>(xb[b] - dx)), kCurveMinDb, kCurveMaxDb);
      const float g = std::exp2(db * (3.3219281f / 20.0f));  // 10^(db / 20)
      if (s.fresh) {
        gl[b] = gr[b] = g;
        dgl[b] = dgr[b] = 0.0f;
      } else {
        dgl[b] = dgr[b] = (g - gl[b]) * inv;
      }
    }
    s.curveValid = true;
    s.cShift = shift;
    s.cDepth = depth;
    s.curve = c;
  }
  s.active = true;
  s.stereo = false;
  const float mixT = p[Mix];
  if (s.fresh) {
    s.mix = mixT;
    s.dmix = 0.0f;
  } else {
    s.dmix = (mixT - s.mix) * (1.0f / static_cast<float>(ctx.period));
  }
  s.fresh = false;
}

void control(ProcState& ps, const ProcContext& ctx) {
  State& s = ps.as<State>();
  const float* p = ctx.params;
  if (!ps.work) return;
  if (s.fresh || static_cast<int>(p[Bands]) != s.bands || p[LowHz] != s.low ||
      std::max(p[HighHz], p[LowHz] * 2.0f) != s.high || p[Q] != s.q) {
    design(ps, s, p, ctx.sampleRate);
  }
  if (static_cast<int>(p[Source]) == SrcCurve) {
    controlCurve(ps, s, ctx);
    return;
  }
  s.curveValid = false;
  const ImageGrid* grid = ctx.res ? ctx.res->image(static_cast<int>(p[Image])) : nullptr;
  s.active = grid != nullptr;
  s.stereo = grid && grid->color() && p[Stereo] >= 0.5f;

  // Time axis.
  const int mode = static_cast<int>(p[TimeModeP]);
  const double durSec = mode == Sync ? p[Beats] * 60.0 / ctx.tempo : p[Duration];
  const double dur = std::max(1.0, durSec * ctx.sampleRate);
  if (mode == Reset && ctx.resetTime >= 0 && ctx.resetTime != s.lastReset) {
    s.lastReset = ctx.resetTime;
    s.pos = static_cast<double>(ctx.time - ctx.resetTime) / dur;
  } else if (!s.fresh) {
    s.pos += ctx.period / dur;
  }
  double u = s.pos + ctx.period / dur + p[Position];  // value at the end of the period
  if (mode != Reset || p[Loop] >= 0.5f) {
    u -= std::floor(u);
  } else {
    u = std::clamp(u, 0.0, 1.0);
  }

  float* gl = arr(ps, GL);
  float* gr = arr(ps, GR);
  float* dgl = arr(ps, DGL);
  float* dgr = arr(ps, DGR);
  const float inv = 1.0f / static_cast<float>(ctx.period);
  float col = 0.0f;
  int c0 = 0, c1 = 0;
  if (grid) {
    col = static_cast<float>(u) * static_cast<float>(grid->cols() - 1);
    c0 = std::clamp(static_cast<int>(col), 0, grid->cols() - 1);
    c1 = std::min(c0 + 1, grid->cols() - 1);
  }
  const float cf = col - static_cast<float>(c0);
  for (int b = 0; b < s.bands; ++b) {
    float tl = 1.0f, tr = 1.0f;
    if (grid) {
      const int r = s.bands - 1 - b;  // bottom row = lowest band
      auto value = [&](int plane) {
        const float v0 = grid->rowValue(plane, s.bands, r, c0);
        const float v1 = grid->rowValue(plane, s.bands, r, c1);
        return std::pow(v0 + (v1 - v0) * cf, p[Gamma]);
      };
      if (s.stereo) {
        tl = value(ImageGrid::Red);
        tr = value(ImageGrid::Green);
      } else {
        tl = tr = value(ImageGrid::Luma);
      }
    }
    if (s.fresh) {
      gl[b] = tl;
      gr[b] = tr;
      dgl[b] = dgr[b] = 0.0f;
    } else {
      dgl[b] = (tl - gl[b]) * inv;
      dgr[b] = (tr - gr[b]) * inv;
    }
  }
  const float mixT = s.active ? p[Mix] : 0.0f;
  if (s.fresh) {
    s.mix = mixT;
    s.dmix = 0.0f;
  } else {
    s.dmix = (mixT - s.mix) * inv;
  }
  s.fresh = false;
}

void process(ProcState& ps, const PatchResources&, float* l, float* r, int n) {
  State& s = ps.as<State>();
  if (!ps.work || (s.mix == 0.0f && s.dmix == 0.0f)) return;
  const float* a1 = arr(ps, A1);
  const float* a2 = arr(ps, A2);
  const float* a3 = arr(ps, A3);
  const float* k = arr(ps, K);
  alignas(16) float acc[2][32][4];  // [channel][sample][lane], n <= 32
  const int chans = r ? 2 : 1;
  for (int c = 0; c < chans; ++c) {
    const float* x = c == 0 ? l : r;
    float* g = arr(ps, c == 0 ? GL : GR);
    const float* dg = arr(ps, c == 0 ? DGL : DGR);
    float* s1 = arr(ps, c == 0 ? S1L : S1R);
    float* s2 = arr(ps, c == 0 ? S2L : S2R);
    for (int i = 0; i < n; ++i) {
      for (int j = 0; j < 4; ++j) acc[c][i][j] = 0.0f;
    }
    // Four bands at a time as independent lanes: the recursive filters
    // overlap instead of waiting for each other (and vectorize).
    for (int b = 0; b < s.bands; b += 4) {
      alignas(16) float ic1[4], ic2[4], gb[4], A1v[4], A2v[4], A3v[4], Kv[4], dgb[4];
      for (int j = 0; j < 4; ++j) {
        const bool on = b + j < s.bands;
        ic1[j] = on ? s1[b + j] : 0.0f;
        ic2[j] = on ? s2[b + j] : 0.0f;
        gb[j] = on ? g[b + j] : 0.0f;
        dgb[j] = on ? dg[b + j] : 0.0f;
        A1v[j] = on ? a1[b + j] : 0.0f;
        A2v[j] = on ? a2[b + j] : 0.0f;
        A3v[j] = on ? a3[b + j] : 0.0f;
        Kv[j] = on ? k[b + j] : 0.0f;
      }
      for (int i = 0; i < n; ++i) {
        const float xi = x[i];
        for (int j = 0; j < 4; ++j) {
          const float v3 = xi - ic2[j];
          const float v1 = A1v[j] * ic1[j] + A2v[j] * v3;
          const float v2 = ic2[j] + A2v[j] * ic1[j] + A3v[j] * v3;
          ic1[j] = 2.0f * v1 - ic1[j];
          ic2[j] = 2.0f * v2 - ic2[j];
          acc[c][i][j] += Kv[j] * v1 * gb[j];
          gb[j] += dgb[j];
        }
      }
      for (int j = 0; j < 4 && b + j < s.bands; ++j) {
        s1[b + j] = ic1[j];
        s2[b + j] = ic2[j];
        g[b + j] = gb[j];
      }
    }
  }
  float mix = s.mix;
  for (int i = 0; i < n; ++i) {
    const float wl = ((acc[0][i][0] + acc[0][i][1]) + (acc[0][i][2] + acc[0][i][3])) * s.norm;
    l[i] += mix * (wl - l[i]);
    if (r) {
      const float wr = ((acc[1][i][0] + acc[1][i][1]) + (acc[1][i][2] + acc[1][i][3])) * s.norm;
      r[i] += mix * (wr - r[i]);
    }
    mix += s.dmix;
  }
  s.mix = mix;
}

// CPU cost (og_bench --calibrate on the CardputerZero, governor performance (1000 MHz), v0.98.2), once per channel:
// per band (stereo).
float cpuCost(const float* p) {
  return 250.1f + 52.2f * static_cast<float>(std::clamp(static_cast<int>(p[Bands]), 16, kMaxBands));
}

// The screen (v0.91): where the filter reads the picture, as control() last
// computed it (the start of the next period).
float position(const ProcState& ps, const float* p) {
  const State& s = ps.as<State>();
  if (s.fresh || !s.active || static_cast<int>(p[Source]) == SrcCurve) return -1.0f;
  double u = s.pos + p[Position];
  if (static_cast<int>(p[TimeModeP]) != Reset || p[Loop] >= 0.5f)
    u -= std::floor(u);
  else
    u = std::clamp(u, 0.0, 1.0);
  return static_cast<float>(u);
}

}  // namespace

extern const ProcOps kImageFilterProcOps = {"imagefilter", &kLayout, workFloats, reset, control, process, cpuCost,
                                            nullptr, nullptr, position};

}  // namespace og
