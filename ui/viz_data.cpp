#include "viz_data.h"

#include <algorithm>
#include <cmath>

#include "core/dsp_util.h"
#include "core/scales.h"
#include "modes/imagesynth.h"
#include "core/fft.h"
#include "core/params.h"
#include "env_graph.h"
#include "mod/envelope.h"
#include "mod/lfo.h"
#include "modes/mode.h"
#include "modes/west.h"
#include "proc/proc.h"

namespace og::ui {

namespace {

float modeParam(const og::ChannelPatch& cp, const char* key) {
  const og::ParamLayout& lay = *og::modeOps(cp.mode).layout;
  const int idx = lay.find(key);
  return idx >= 0 ? cp.params[static_cast<size_t>(idx)] : 0.0f;
}

}  // namespace

float grandRimY(float x) {
  x = std::clamp(x, 0.0f, 1.0f);
  if (x < 0.1f) {  // the corner of the tail; the bass side below it is straight
    const float u = 1.0f - x * 10.0f;
    return 0.16f * (1.0f - std::sqrt(std::max(0.0f, 1.0f - u * u)));
  }
  const float t = std::clamp((x - 0.26f) * (1.0f / 0.66f), 0.0f, 1.0f);
  return 0.62f * t * t * (3.0f - 2.0f * t);  // the bent side
}

const GrandPlan& grandPlan() {
  static const GrandPlan plan = [] {
    GrandPlan g;
    int white = 0;
    for (int k = 0; k < GrandPlan::kKeys; ++k) {
      const int pc = (k + 21) % 12;
      const bool black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
      g.black[static_cast<size_t>(k)] = black;
      const float x = (black ? static_cast<float>(white) : static_cast<float>(white++) + 0.5f) * (1.0f / 52.0f);
      g.x[static_cast<size_t>(k)] = x;
      g.end[static_cast<size_t>(k)] = grandRimY(x) + 0.07f + 0.10f * x * x;
    }
    g.rim.emplace_back(0.0f, 1.0f);
    for (int i = 0; i <= 10; ++i) g.rim.emplace_back(0.01f * static_cast<float>(i), grandRimY(0.01f * static_cast<float>(i)));
    for (int i = 1; i <= 24; ++i) {
      const float x = 0.1f + 0.9f * static_cast<float>(i) / 24.0f;
      g.rim.emplace_back(x, grandRimY(x));
    }
    g.rim.emplace_back(1.0f, 1.0f);
    return g;
  }();
  return plan;
}

void sampleVaWave(int wave, float shape, const og::MipWave* user, int periods, int count, float* out,
                  uint32_t rngSeed, bool sawRising) {
  if (!out || count <= 0) return;
  uint32_t rng = rngSeed;
  float pink = 0.0f;
  const double denom = count > 1 ? static_cast<double>(count - 1) : 1.0;
  for (int i = 0; i < count; ++i) {
    const double ph = (count > 1)
                          ? (sawRising && periods == 1 ? static_cast<double>(i) / (denom + 0.001)
                                                       : static_cast<double>(i) * static_cast<double>(periods) / denom)
                          : 0.0;
    double p = ph - std::floor(ph);
    if (wave != 1 && wave != 4 && wave != 5 && shape != 0.5f) {
      const double sh = std::clamp(static_cast<double>(shape), 0.001, 0.999);
      p = p < sh ? 0.5 * p / sh : 0.5 + 0.5 * (p - sh) / (1.0 - sh);
    }
    float v = 0.0f;
    switch (wave) {
      case 6:
        v = user ? user->read(0, p) : std::sin(static_cast<float>(p) * 6.2831853f);
        break;
      case 0:
        v = sawRising ? (2.0f * static_cast<float>(p) - 1.0f) : (1.0f - 2.0f * static_cast<float>(p));
        break;
      case 1:
        v = p < shape ? 1.0f : -1.0f;
        break;
      case 2:
        v = 1.0f - 4.0f * std::fabs(static_cast<float>(p) - 0.5f);
        break;
      case 4:
      case 5:
        rng = rng * 1664525u + 1013904223u;
        pink = wave == 5 ? pink * 0.8f + (static_cast<float>(rng >> 8) / 8388608.0f - 1.0f) * 0.4f
                         : static_cast<float>(rng >> 8) / 8388608.0f - 1.0f;
        v = std::clamp(pink, -1.0f, 1.0f);
        break;
      default:
        v = std::sin(static_cast<float>(p) * 6.2831853f);
        break;
    }
    out[i] = v;
  }
}

float westPrimaryAt(float ph, float shape) {
  const float sine = std::sin(2.0f * static_cast<float>(og::kPi) * ph);
  if (shape <= 0.0f) return sine;
  float t = ph + 0.25f;
  t -= std::floor(t);
  const float tri = t < 0.5f ? 4.0f * t - 1.0f : 3.0f - 4.0f * t;
  if (shape < 0.5f) return sine + (tri - sine) * shape * 2.0f;
  float w = ph + 0.5f;
  w -= std::floor(w);
  return tri + (2.0f * w - 1.0f - tri) * (shape * 2.0f - 1.0f);
}

float westModAt(int wave, float ph) {
  ph -= std::floor(ph);
  switch (wave) {
    case 1: {
      float t = ph + 0.25f;
      t -= std::floor(t);
      return t < 0.5f ? 4.0f * t - 1.0f : 3.0f - 4.0f * t;
    }
    case 2: {
      float t = ph + 0.5f;
      t -= std::floor(t);
      return 2.0f * t - 1.0f;
    }
    case 3:
      return ph < 0.5f ? 1.0f : -1.0f;
    default:
      return std::sin(2.0f * static_cast<float>(og::kPi) * ph);
  }
}

void sampleWestCurves(const og::ChannelPatch& cp, int curvePts, int wavePts, int modPts, int gatePts,
                      WestVizData& out) {
  const float fold = modeParam(cp, "fold");
  const float sym = modeParam(cp, "symmetry");
  const float shape = modeParam(cp, "shape");
  const int stages = static_cast<int>(std::lround(modeParam(cp, "stages")));
  const int modWave = static_cast<int>(std::lround(modeParam(cp, "mod_wave")));
  const float open = modeParam(cp, "open");
  const float strike = modeParam(cp, "strike");
  const float decay = std::max(1.0f, modeParam(cp, "decay_ms"));

  out.curve.resize(static_cast<size_t>(std::max(2, curvePts)));
  for (size_t i = 0; i < out.curve.size(); ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(out.curve.size() - 1);
    out.curve[i] = std::clamp(og::westFold(t * 2.0f - 1.0f, fold, sym, stages), -1.0f, 1.0f);
  }

  const size_t wn = static_cast<size_t>(std::max(2, wavePts));
  out.raw.resize(wn);
  out.folded.resize(wn);
  for (size_t i = 0; i < wn; ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(wn - 1);
    const float in = westPrimaryAt(t, shape);
    out.raw[i] = std::clamp(in, -1.0f, 1.0f);
    out.folded[i] = std::clamp(og::westFold(in, fold, sym, stages), -1.0f, 1.0f);
  }

  const size_t mn = static_cast<size_t>(std::max(2, modPts));
  out.mod.resize(mn);
  for (size_t i = 0; i < mn; ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(mn - 1);
    out.mod[i] = std::clamp(westModAt(modWave, t * 2.0f), -1.0f, 1.0f);
  }

  const size_t gn = static_cast<size_t>(std::max(2, gatePts));
  out.gate.resize(gn);
  const float top = std::min(1.0f, open + strike);
  const float target = std::min(open, top);
  const float span = decay * 0.0015f;
  float v = top;
  for (size_t i = 0; i < gn; ++i) {
    if (i > 0) v = og::westGateFall(v, target, span / static_cast<float>(gn - 1), decay, 8);
    out.gate[i] = std::clamp(v, 0.0f, 1.0f);
  }
}

void computeSampleOverview(const og::SampleData* data, int bins, std::vector<std::pair<float, float>>& out) {
  out.assign(static_cast<size_t>(std::max(0, bins)), {0.0f, 0.0f});
  if (!data || data->frames() <= 0 || bins <= 0) return;
  const int16_t* s = data->data(0, 0);
  const float sc = data->scale(0);
  const int64_t n = data->frames();
  for (int x = 0; x < bins; ++x) {
    const int64_t a = n * x / bins;
    const int64_t b = std::max(a + 1, n * (x + 1) / bins);
    float lo = 0.0f, hi = 0.0f;
    const int64_t step = std::max<int64_t>(1, (b - a) / 256);
    for (int64_t i = a; i < b && i < n; i += step) {
      const float v = static_cast<float>(s[i]) * sc;
      if (v < lo) lo = v;
      if (v > hi) hi = v;
    }
    out[static_cast<size_t>(x)] = {lo, hi};
  }
}

void sampleOverviewPeakNormalized(const og::SampleData* data, int bins, std::vector<float>& out) {
  std::vector<std::pair<float, float>> raw;
  computeSampleOverview(data, bins, raw);
  out.resize(raw.size());
  float peak = 1e-6f;
  for (const auto& p : raw) peak = std::max(peak, std::max(-p.first, p.second));
  for (size_t i = 0; i < raw.size(); ++i) {
    out[i] = std::clamp(std::max(-raw[i].first, raw[i].second) / peak, 0.0f, 1.0f);
  }
}

void sampleSlotResponseDb(const og::ProcSlotPatch& sp, double sampleRate, double pitchMidi, int count, float* outDb) {
  if (!outDb || count <= 0) return;
  const og::ProcOps& po = og::procOps(sp.type);
  if (!po.responseDb) {
    std::fill(outDb, outDb + count, 0.0f);
    return;
  }
  const double sr = sampleRate > 0.0 ? sampleRate : 48000.0;
  const double denom = count > 1 ? static_cast<double>(count - 1) : 1.0;
  for (int i = 0; i < count; ++i) {
    const double hz = 100.0 * std::pow(100.0, static_cast<double>(i) / denom);
    outDb[i] = std::clamp(po.responseDb(sp.params.data(), hz, sr, pitchMidi), -36.0f, 24.0f);
  }
}

void sampleSlotRing(const og::ProcSlotPatch& sp, const og::PatchResources& res, int count, float* out) {
  if (!out || count <= 0) return;
  const og::ProcOps& po = og::procOps(sp.type);
  if (!po.shape) {
    std::fill(out, out + count, 0.0f);
    return;
  }
  for (int i = 0; i < count; ++i) {
    const float ph = 2.0f * static_cast<float>(i) / static_cast<float>(count);
    out[i] = std::clamp(po.shape(sp.params.data(), res, ph - std::floor(ph)), -1.0f, 1.0f);
  }
}

void sampleSlotShaper(const og::ProcSlotPatch& sp, const og::PatchResources& res, int curvePts, int wavePts,
                      ShaperVizData& out) {
  const og::ProcOps& po = og::procOps(sp.type);
  const size_t cn = static_cast<size_t>(std::max(2, curvePts));
  const size_t wn = static_cast<size_t>(std::max(2, wavePts));
  out.curve.assign(cn, 0.0f);
  out.inWave.assign(wn, 0.0f);
  out.outWave.assign(wn, 0.0f);
  if (!po.shape) return;
  for (size_t i = 0; i < cn; ++i) {
    const float in = -1.0f + 2.0f * static_cast<float>(i) / static_cast<float>(cn - 1);
    out.curve[i] = std::clamp(po.shape(sp.params.data(), res, in), -1.0f, 1.0f);
  }
  for (size_t i = 0; i < wn; ++i) {
    const float s = std::sin(6.2831853f * static_cast<float>(i) / static_cast<float>(wn));
    out.inWave[i] = s;
    out.outWave[i] = std::clamp(po.shape(sp.params.data(), res, s), -1.0f, 1.0f);
  }
}

void sampleEnvelopeCurve(const og::EnvelopeDef& env, const og::MasterAdsr& adsr, double tempo, int maxSteps,
                         EnvVizData& out) {
  const int n = std::max(1, env.numPoints);
  float t[og::config::kMaxEnvPoints], lv[og::config::kMaxEnvPoints];
  envelopeLayout(env, adsr, tempo, t, lv);
  const float total = t[n - 1];
  const float span = std::max(total, 1.0f);
  const float lo = env.bipolar ? -1.0f : 0.0f;

  out.bipolar = env.bipolar;
  out.totalMs = total;
  out.numPoints = n;
  out.sustainX = (env.sustainPoint >= 0 && env.sustainPoint < n) ? (t[env.sustainPoint] / span) : -1.0f;
  if (env.loopMode != og::LoopMode::Off && env.loopEnd > env.loopStart && env.loopEnd < n) {
    out.loopStartX = t[env.loopStart] / span;
    out.loopEndX = t[env.loopEnd] / span;
  } else {
    out.loopStartX = -1.0f;
    out.loopEndX = -1.0f;
  }

  out.points.clear();
  out.points.reserve(static_cast<size_t>(n));
  for (int i = 0; i < n; ++i) {
    out.points.push_back({std::clamp(t[i] / span, 0.0f, 1.0f), std::clamp(lv[i], lo, 1.0f)});
  }

  out.curveX.clear();
  out.curveY.clear();
  out.curveX.push_back(0.0f);
  out.curveY.push_back(std::clamp(lv[0], lo, 1.0f));
  const int budget = std::max(16, maxSteps);
  for (int i = 1; i < n; ++i) {
    const og::EnvPoint& pt = env.points[static_cast<size_t>(i)];
    const float x0 = t[i - 1] / span, x1 = t[i] / span;
    const float a = lv[i - 1], b = lv[i];
    const int segSteps = (pt.curve == og::CurveType::Step)
                             ? 2
                             : std::max(2, static_cast<int>(std::ceil((x1 - x0) * static_cast<float>(budget))));
    for (int k = 1; k <= segSteps; ++k) {
      const float u = static_cast<float>(k) / static_cast<float>(segSteps);
      if (pt.curve == og::CurveType::Step && k == 1) {
        out.curveX.push_back(std::clamp(x1, 0.0f, 1.0f));
        out.curveY.push_back(std::clamp(a, lo, 1.0f));
        continue;
      }
      float shape = u;
      if (pt.curve == og::CurveType::Step)
        shape = 1.0f;
      else if (pt.curve == og::CurveType::Quadratic)
        shape = 1.0f - (1.0f - u) * (1.0f - u);
      else
        shape = og::envCurve(u, pt.slope);
      out.curveX.push_back(std::clamp(x0 + (x1 - x0) * u, 0.0f, 1.0f));
      out.curveY.push_back(std::clamp(a + (b - a) * shape, lo, 1.0f));
    }
  }
}

void sampleLfoCurve(const og::LfoPatch& lfo, const og::PatchResources* res, int count, float* out) {
  if (!out || count <= 0) return;
  const og::MipWave* user = res ? res->wave(lfo.userWave) : nullptr;
  for (int i = 0; i < count; ++i) {
    out[i] = std::clamp(og::lfoValue(lfo, static_cast<double>(i) / static_cast<double>(count), 1u, user), -1.0f, 1.0f);
  }
}

void sampleImageGridRgb(const og::ImageGrid& grid, int maxW, int maxH, int& outW, int& outH,
                        std::vector<uint8_t>& outRgb) {
  outW = 0;
  outH = 0;
  outRgb.clear();
  if (grid.empty() || maxW <= 0 || maxH <= 0) return;
  const int cols = grid.cols();
  const int rows = og::ImageGrid::kRows;
  outW = std::min(cols, maxW);
  outH = std::min(rows, maxH);
  outRgb.resize(static_cast<size_t>(outW) * static_cast<size_t>(outH) * 3);
  const bool colMode = grid.color();
  for (int y = 0; y < outH; ++y) {
    const int row = y * rows / outH;
    for (int x = 0; x < outW; ++x) {
      const int col = x * cols / outW;
      float rr, gg, bb;
      if (colMode) {
        rr = grid.at(og::ImageGrid::Red, row, col);
        gg = grid.at(og::ImageGrid::Green, row, col);
        bb = grid.at(og::ImageGrid::Blue, row, col);
      } else {
        rr = gg = bb = grid.at(og::ImageGrid::Luma, row, col);
      }
      auto u8 = [](float v) -> uint8_t {
        return static_cast<uint8_t>(std::clamp(static_cast<int>(v * 255.0f + 0.5f), 0, 255));
      };
      const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(outW) + static_cast<size_t>(x)) * 3;
      outRgb[idx + 0] = u8(rr);
      outRgb[idx + 1] = u8(gg);
      outRgb[idx + 2] = u8(bb);
    }
  }
}

namespace {

struct Pt2 {
  float x, y;
};

Pt2 cubicBezier(Pt2 p0, Pt2 p1, Pt2 p2, Pt2 p3, float t) {
  const float u = 1.0f - t;
  const float uu = u * u, tt = t * t;
  const float a = uu * u, b = 3.0f * uu * t, c = 3.0f * u * tt, d = tt * t;
  return {a * p0.x + b * p1.x + c * p2.x + d * p3.x, a * p0.y + b * p1.y + c * p2.y + d * p3.y};
}

void appendCubic(std::vector<std::pair<float, float>>& dst, Pt2 p0, Pt2 p1, Pt2 p2, Pt2 p3, int steps, bool includeStart) {
  const int start = includeStart ? 0 : 1;
  for (int i = start; i <= steps; ++i) {
    const Pt2 pt = cubicBezier(p0, p1, p2, p3, static_cast<float>(i) / static_cast<float>(steps));
    dst.emplace_back(pt.x, pt.y);
  }
}

// 6 hand-sculpted articulatory keyframe templates: a, i, u, e, o, and syllabic n.
constexpr VoiceMouthPose kVoiceTemplates[6] = {
    {0.94f, 0.26f, 0.06f, 0.00f, 0.00f},  // 0: a (wide open jaw, flat low tongue, neutral lips)
    {0.18f, 0.94f, 0.94f, 0.00f, 0.00f},  // 1: i (narrow slit, high front tongue behind upper teeth)
    {0.20f, 0.36f, 0.86f, 0.85f, 0.00f},  // 2: u (gently pursed lips, high central-back tongue)
    {0.48f, 0.72f, 0.58f, 0.00f, 0.00f},  // 3: e (medium open, front-mid tongue arch)
    {0.54f, 0.08f, 0.46f, 0.90f, 0.00f},  // 4: o (gently rounded lips, far-back tongue)
    {0.00f, 0.52f, 0.48f, 0.00f, 1.00f},  // 5: n (firmly closed lips, dropped velum, nasal resonance)
};

VoiceMouthPose lerpPose(const VoiceMouthPose& a, const VoiceMouthPose& b, float t) {
  VoiceMouthPose p;
  p.open = a.open + (b.open - a.open) * t;
  p.tongueFront = a.tongueFront + (b.tongueFront - a.tongueFront) * t;
  p.tongueHigh = a.tongueHigh + (b.tongueHigh - a.tongueHigh) * t;
  p.lipRound = a.lipRound + (b.lipRound - a.lipRound) * t;
  p.nasal = a.nasal + (b.nasal - a.nasal) * t;
  return p;
}

}  // namespace

void voiceMouthTargetPose(float vowel, float f1Trim, float f2Trim, bool nasalN,
                          VoiceMouthPose& outPose, float& outDotX, float& outDotY,
                          float* outEffF1, float* outEffF2) {
  static constexpr float kF1[5] = {800.0f, 300.0f, 330.0f, 500.0f, 500.0f};  // a, i, u, e, o
  static constexpr float kF2[5] = {1200.0f, 2300.0f, 1400.0f, 1900.0f, 850.0f};

  const float v = std::clamp(std::isfinite(vowel) ? vowel : 0.0f, 0.0f, 4.0f);
  const float t1 = std::clamp(std::isfinite(f1Trim) ? f1Trim : 0.0f, -50.0f, 50.0f);
  const float t2 = std::clamp(std::isfinite(f2Trim) ? f2Trim : 0.0f, -50.0f, 50.0f);

  const int seg = std::min(static_cast<int>(v), 3);
  const float frac = v - static_cast<float>(seg);
  const float baseF1 = kF1[seg] + (kF1[seg + 1] - kF1[seg]) * frac;
  const float baseF2 = kF2[seg] + (kF2[seg + 1] - kF2[seg]) * frac;

  const float effF1 = std::clamp(baseF1 * (1.0f + t1 * 0.01f), 160.0f, 1250.0f);
  const float effF2 = std::clamp(baseF2 * (1.0f + t2 * 0.01f), 450.0f, 3200.0f);
  outDotX = std::clamp((2500.0f - effF2) / 1750.0f, 0.03f, 0.97f);
  outDotY = std::clamp((effF1 - 250.0f) / 600.0f, 0.04f, 0.96f);
  if (outEffF1) *outEffF1 = effF1;
  if (outEffF2) *outEffF2 = effF2;

  if (nasalN) {
    outPose = kVoiceTemplates[5];
    return;
  }

  // Smoothly interpolate between the 5 hand-crafted oral vowel keyframe templates.
  const VoiceMouthPose& a = kVoiceTemplates[seg];
  const VoiceMouthPose& b = kVoiceTemplates[seg + 1];
  const float s = frac * frac * (3.0f - 2.0f * frac);  // smoothstep for organic vowel morphing
  VoiceMouthPose p = lerpPose(a, b, s);

  // Reflect OPEN TRIM (f1_trim) and TONGUE TRIM (f2_trim) into the articulatory pose.
  const float openShift = (t1 / 50.0f) * 0.45f;
  const float frontShift = (t2 / 50.0f) * 0.45f;
  p.open = std::clamp(p.open + openShift, 0.04f, 1.0f);
  p.tongueHigh = std::clamp(p.tongueHigh - openShift * 0.70f, 0.04f, 0.98f);
  p.tongueFront = std::clamp(p.tongueFront + frontShift, 0.0f, 1.0f);
  outPose = p;
}

void applyVoiceMouthDynamics(const VoiceMouthPose& baseVowel, float level, int consonant, float ageMs,
                             VoiceMouthPose& outPose) {
  const float lvl = std::clamp(std::isfinite(level) ? level : 0.0f, 0.0f, 1.0f);
  const float age = std::max(0.0f, std::isfinite(ageMs) ? ageMs : 1000.0f);

  // Start from the base vowel pose, then blend initial consonant articulation if present.
  VoiceMouthPose active = baseVowel;
  if (consonant > 0 && consonant < og::kConsonantCount) {
    VoiceMouthPose cPose = baseVowel;
    float holdMs = 55.0f;
    float fadeMs = 45.0f;
    switch (static_cast<og::Consonant>(consonant)) {
      case og::Consonant::K:
      case og::Consonant::G:
        // Velar: back of tongue raised high toward soft palate.
        cPose = {0.26f, 0.08f, 0.96f, baseVowel.lipRound * 0.35f, 0.0f};
        holdMs = 55.0f;
        fadeMs = 45.0f;
        break;
      case og::Consonant::S:
      case og::Consonant::Z:
      case og::Consonant::T:
      case og::Consonant::Ts:
      case og::Consonant::D:
        // Alveolar: teeth nearly closed, tongue tip/blade up against upper gum ridge.
        cPose = {0.11f, 0.96f, 0.94f, 0.0f, 0.0f};
        holdMs = 60.0f;
        fadeMs = 45.0f;
        break;
      case og::Consonant::Sh:
      case og::Consonant::J:
      case og::Consonant::Ch:
        // Postalveolar: narrow jaw, high front-blade tongue, slight lip rounding.
        cPose = {0.14f, 0.88f, 0.94f, 0.30f, 0.0f};
        holdMs = 65.0f;
        fadeMs = 45.0f;
        break;
      case og::Consonant::N:
        // Alveolar nasal: tongue tip on upper gum, jaw narrow, velum lowered (nasal).
        cPose = {0.13f, 0.95f, 0.94f, 0.0f, 0.65f};
        holdMs = 60.0f;
        fadeMs = 40.0f;
        break;
      case og::Consonant::H:
        // Glottal aspirate: mouth stays open with breath in the upcoming vowel posture.
        cPose = {std::max(baseVowel.open, 0.48f), baseVowel.tongueFront, baseVowel.tongueHigh * 0.82f,
                 baseVowel.lipRound * 0.65f, 0.0f};
        holdMs = 45.0f;
        fadeMs = 35.0f;
        break;
      case og::Consonant::F:
        // Bilabial breath: narrow softly-rounded lips.
        cPose = {0.12f, 0.35f, 0.46f, 0.70f, 0.0f};
        holdMs = 50.0f;
        fadeMs = 40.0f;
        break;
      case og::Consonant::B:
      case og::Consonant::P:
        // Bilabial stops: lips pressed shut (oral, no nasal glow).
        cPose = {0.00f, baseVowel.tongueFront * 0.6f + 0.2f, baseVowel.tongueHigh * 0.6f + 0.15f, 0.10f, 0.0f};
        holdMs = 55.0f;
        fadeMs = 40.0f;
        break;
      case og::Consonant::M:
        // Bilabial nasal: lips closed + nasal cavity resonance.
        cPose = {0.00f, 0.45f, 0.38f, 0.08f, 0.75f};
        holdMs = 60.0f;
        fadeMs = 40.0f;
        break;
      case og::Consonant::Y:
        // Palatal glide from high front 'i'.
        cPose = {0.18f, 0.95f, 0.92f, 0.0f, 0.0f};
        holdMs = 30.0f;
        fadeMs = 60.0f;
        break;
      case og::Consonant::R:
        // Alveolar flap: brisk flick of tongue tip up to the gum ridge.
        cPose = {0.30f, 0.92f, 0.90f, 0.0f, 0.0f};
        holdMs = 30.0f;
        fadeMs = 35.0f;
        break;
      case og::Consonant::W:
        // Labial-velar glide from softly rounded 'u'.
        cPose = {0.18f, 0.25f, 0.76f, 0.80f, 0.0f};
        holdMs = 30.0f;
        fadeMs = 60.0f;
        break;
      default:
        holdMs = 0.0f;
        fadeMs = 0.0f;
        break;
    }
    if (holdMs + fadeMs > 0.0f && age < holdMs + fadeMs) {
      float w = 1.0f;
      if (age > holdMs && fadeMs > 0.0f) {
        const float u = std::clamp((age - holdMs) / fadeMs, 0.0f, 1.0f);
        w = 1.0f - u * u * (3.0f - 2.0f * u);
      }
      active = lerpPose(baseVowel, cPose, w);
    }
  } else if (age < 35.0f && baseVowel.nasal < 0.5f) {
    // Subtle onset breath for pure vowel re-triggers so repeated identical vowels visibly articulate.
    const float u = std::clamp(age / 35.0f, 0.0f, 1.0f);
    active.open *= (0.72f + 0.28f * u);
  }

  // Modulate mouth aperture & articulation by live voice amplitude/envelope (0 = lightly closed rest).
  const float act = lvl > 1e-4f ? std::pow(lvl, 0.65f) : 0.0f;
  VoiceMouthPose rest;
  rest.open = 0.035f;
  rest.tongueFront = 0.45f + (baseVowel.tongueFront - 0.45f) * 0.25f;
  rest.tongueHigh = 0.28f + (baseVowel.tongueHigh - 0.28f) * 0.20f;
  rest.lipRound = baseVowel.lipRound * 0.15f;
  rest.nasal = 0.0f;
  outPose = lerpPose(rest, active, act);
}

bool stepVoiceMouthPose(VoiceMouthPose& cur, const VoiceMouthPose& target, float dtMs, float tauMs) {
  const float dt = std::clamp(dtMs, 0.0f, 250.0f);
  const float tau = std::max(10.0f, tauMs);
  const float alpha = dt > 0.0f ? (1.0f - std::exp(-dt / tau)) : 0.0f;
  auto approach = [alpha](float& c, float t) -> float {
    const float diff = t - c;
    if (std::fabs(diff) < 0.002f) {
      c = t;
      return 0.0f;
    }
    c += diff * alpha;
    return std::fabs(t - c);
  };
  float rem = 0.0f;
  rem = std::max(rem, approach(cur.open, target.open));
  rem = std::max(rem, approach(cur.tongueFront, target.tongueFront));
  rem = std::max(rem, approach(cur.tongueHigh, target.tongueHigh));
  rem = std::max(rem, approach(cur.lipRound, target.lipRound));
  rem = std::max(rem, approach(cur.nasal, target.nasal));
  return rem > 0.002f;
}

void buildVoiceMouthFromPose(const VoiceMouthPose& pose, float dotX, float dotY, VoiceMouthViz& out,
                             float effF1, float effF2) {
  out.effF1 = effF1;
  out.effF2 = effF2;
  out.dotX = std::clamp(dotX, 0.03f, 0.97f);
  out.dotY = std::clamp(dotY, 0.04f, 0.96f);
  out.pose = pose;
  out.jawOpen = pose.open;
  out.tongueFront = pose.tongueFront;
  out.tongueHigh = pose.tongueHigh;
  out.lipRound = pose.lipRound;
  out.nasal = pose.nasal >= 0.45f;

  const float open = std::clamp(pose.open, 0.0f, 1.0f);
  const float tFront = std::clamp(pose.tongueFront, 0.0f, 1.0f);
  const float tHigh = std::clamp(pose.tongueHigh, 0.0f, 1.0f);
  const float round = std::clamp(pose.lipRound, 0.0f, 1.0f);
  const float nas = std::clamp(pose.nasal, 0.0f, 1.0f);

  // Subtle, natural lip protrusion / rounding (~half of earlier exaggeration) directly in the lip curves.
  const float pout = round * 0.042f;
  const float ulX = 0.202f - pout + nas * 0.004f;
  const float ulY = 0.432f - open * 0.042f + nas * 0.024f;
  const float llX = 0.206f - pout + open * 0.018f;
  const float llY = ulY + 0.012f + open * 0.285f;

  out.lipX = ulX;
  out.upperLipY = ulY;
  out.lowerLipY = llY;

  // Small upper teeth landmark strictly behind the upper lip inside the mouth.
  out.toothX = 0.272f;
  out.toothY0 = ulY - 0.008f;
  out.toothY1 = std::min(0.540f, ulY + 0.068f);

  // 1) Upper face silhouette: fixed forehead -> brow -> rounded nose -> nostril -> dynamic upper lip.
  out.nose.clear();
  out.nose.reserve(34);
  appendCubic(out.nose, {0.365f, 0.035f}, {0.305f, 0.095f}, {0.245f, 0.155f}, {0.118f, 0.260f}, 10, true);
  appendCubic(out.nose, {0.118f, 0.260f}, {0.082f, 0.298f}, {0.145f, 0.340f}, {0.222f, 0.338f}, 8, false);
  // Philtrum -> gently rounded upper lip crest -> inner edge.
  appendCubic(out.nose, {0.222f, 0.338f}, {0.220f - pout * 0.30f, 0.382f - open * 0.012f},
              {ulX - 0.015f - pout * 0.15f, ulY - 0.012f}, {ulX, ulY}, 8, false);
  appendCubic(out.nose, {ulX, ulY}, {ulX + 0.018f, ulY + 0.014f}, {ulX + 0.040f, ulY + 0.018f},
              {ulX + 0.058f + pout * 0.18f, ulY + 0.016f}, 4, false);

  // 2) Lower face silhouette: inner lower lip -> rounded lower lip -> chin cleft -> rounded chin -> jaw -> neck.
  const float dipX = 0.232f + open * 0.022f - pout * 0.18f;
  const float dipY = std::min(0.835f, llY + 0.056f);
  const float chX = 0.198f + open * 0.024f;
  const float chY = std::min(0.895f, llY + 0.125f);
  const float jwX = 0.370f;
  const float jwY = std::min(0.955f, chY + 0.056f);

  out.jaw.clear();
  out.jaw.reserve(30);
  const Pt2 llIn{llX + 0.058f + pout * 0.18f, std::max(ulY + 0.008f, llY - 0.016f)};
  appendCubic(out.jaw, llIn, {llX + 0.036f, llY - 0.018f}, {llX + 0.016f, llY - 0.010f}, {llX, llY}, 4, true);
  appendCubic(out.jaw, {llX, llY}, {llX - 0.016f - pout * 0.15f, llY + 0.016f},
              {dipX - 0.018f, dipY - 0.012f}, {dipX, dipY}, 8, false);
  appendCubic(out.jaw, {dipX, dipY}, {chX - 0.020f, chY - 0.024f}, {chX - 0.016f, chY + 0.030f},
              {chX + 0.058f, chY + 0.042f}, 8, false);
  appendCubic(out.jaw, {chX + 0.058f, chY + 0.042f}, {jwX - 0.030f, jwY}, {0.460f, jwY + 0.012f},
              {0.505f, 0.985f}, 8, false);

  // 3) Internal nasal cavity passage directly behind the nose (visible in both full and close-up crops).
  out.nasalP.clear();
  out.nasalP.reserve(13);
  appendCubic(out.nasalP, {0.225f, 0.308f}, {0.380f, 0.220f}, {0.660f, 0.220f}, {0.825f, 0.440f}, 12, true);

  // 4) Internal oral roof: gum behind teeth -> hard palate (aligned with nose base) -> velum -> rear pharynx.
  const float velumY = 0.345f + nas * 0.080f;
  out.roof.clear();
  out.roof.reserve(25);
  appendCubic(out.roof, {0.288f, ulY + 0.008f}, {0.355f, 0.295f}, {0.585f, 0.275f}, {0.755f, velumY}, 12, true);
  appendCubic(out.roof, {0.755f, velumY}, {0.835f, velumY + 0.070f}, {0.865f, 0.650f}, {0.845f, 0.955f}, 12, false);

  // 5) Inner oral floor (strictly INSIDE lower jaw silhouette) & matched tongue dorsal surface.
  // tongue[i].x == floor[i].x and tongue[i].y <= floor[i].y for every i, guaranteeing zero bleed!
  const Pt2 f0{0.298f + open * 0.014f, std::min(0.810f, llY + 0.026f)};
  const Pt2 f1{0.440f, std::min(0.855f, chY - 0.024f)};
  const Pt2 f2{0.610f, std::min(0.875f, jwY - 0.032f)};
  const Pt2 f3{0.745f, 0.875f};

  out.floor.clear();
  out.floor.reserve(17);
  appendCubic(out.floor, f0, f1, f2, f3, 16, true);

  const float humpX = 0.700f - tFront * 0.385f;  // s/t/n: ~0.33 (alveolar), i: ~0.34, e: ~0.42, u: ~0.56, o/k: ~0.67
  const float ceilY = 0.320f;
  const float midFloorY = f0.y * 0.45f + f3.y * 0.55f;
  const float peakY = std::clamp(midFloorY - tHigh * (midFloorY - ceilY), ceilY, midFloorY - 0.022f);

  out.tongue.clear();
  out.tongue.reserve(out.floor.size());
  const int nPts = static_cast<int>(out.floor.size());
  for (int i = 0; i < nPts; ++i) {
    const float u = static_cast<float>(i) / static_cast<float>(nPts - 1);
    const float fx = out.floor[static_cast<size_t>(i)].first;
    const float fy = out.floor[static_cast<size_t>(i)].second;
    const float d = (fx - humpX) / 0.160f;
    const float hump = std::exp(-d * d);
    // Smooth cosine taper to exact endpoints f0 (u=0) and f3 (u=1) so tongue closes cleanly on floor!
    const float endTaper = std::sin(std::clamp(u, 0.0f, 1.0f) * static_cast<float>(og::kPi));
    const float liftEnv = std::pow(std::max(0.0f, endTaper), 0.55f);
    // Gentle body bulk + targeted articulatory hump, strictly <= fy (never crosses floor!).
    const float bodyLift = (0.042f + tHigh * 0.075f) * liftEnv;
    const float humpLift = std::max(0.0f, fy - peakY) * hump * liftEnv;
    const float ty = std::clamp(fy - std::max(bodyLift, humpLift), ceilY, fy);
    out.tongue.emplace_back(fx, ty);
  }
}

void computeVoiceMouth(float vowel, float f1Trim, float f2Trim, bool nasalN, VoiceMouthViz& out) {
  VoiceMouthPose pose;
  float dx = 0.5f, dy = 0.5f, ef1 = 500.0f, ef2 = 1500.0f;
  voiceMouthTargetPose(vowel, f1Trim, f2Trim, nasalN, pose, dx, dy, &ef1, &ef2);
  buildVoiceMouthFromPose(pose, dx, dy, out, ef1, ef2);
}

void waveAnalyzeHarmonics(const float* cycle2048, float* outMag64, float* outPhase64) {
  if (!outMag64) return;
  for (int i = 0; i < kWaveHarmonicsCount; ++i) {
    outMag64[i] = 0.0f;
    if (outPhase64) outPhase64[i] = -static_cast<float>(og::kPi * 0.5);
  }
  if (!cycle2048) return;
  std::vector<double> re(og::kWaveSize), im(og::kWaveSize, 0.0);
  double mean = 0.0;
  for (int i = 0; i < og::kWaveSize; ++i) {
    const double v = std::isfinite(cycle2048[i]) ? static_cast<double>(cycle2048[i]) : 0.0;
    re[static_cast<size_t>(i)] = v;
    mean += v;
  }
  mean /= og::kWaveSize;
  for (int i = 0; i < og::kWaveSize; ++i) re[static_cast<size_t>(i)] -= mean;
  og::fft(re.data(), im.data(), og::kWaveSize, false);
  double maxMag = 0.0;
  std::array<double, kWaveHarmonicsCount> mags{};
  for (int h = 1; h <= kWaveHarmonicsCount; ++h) {
    const double r = re[static_cast<size_t>(h)];
    const double g = im[static_cast<size_t>(h)];
    const double m = std::hypot(r, g);
    mags[static_cast<size_t>(h - 1)] = m;
    if (m > maxMag) maxMag = m;
    if (outPhase64) {
      outPhase64[h - 1] = m > 1e-9 ? static_cast<float>(std::atan2(g, r)) : -static_cast<float>(og::kPi * 0.5);
    }
  }
  if (maxMag > 1e-12) {
    for (int i = 0; i < kWaveHarmonicsCount; ++i) {
      outMag64[i] = std::clamp(static_cast<float>(mags[static_cast<size_t>(i)] / maxMag), 0.0f, 1.0f);
    }
  }
}

void waveSynthesizeFromHarmonics(const float* mag64, const float* phase64, float* outCycle2048) {
  if (!outCycle2048) return;
  if (!mag64) {
    std::fill(outCycle2048, outCycle2048 + og::kWaveSize, 0.0f);
    return;
  }
  std::vector<double> re(og::kWaveSize, 0.0), im(og::kWaveSize, 0.0);
  const double defaultPh = -og::kPi * 0.5;  // cos(2*pi*h*x - pi/2) = +sin(2*pi*h*x)
  for (int h = 1; h <= kWaveHarmonicsCount; ++h) {
    const float rawM = mag64[h - 1];
    const double m = std::isfinite(rawM) ? std::clamp(static_cast<double>(rawM), 0.0, 1.0) : 0.0;
    if (m <= 0.0) continue;
    const double ph = (phase64 && std::isfinite(phase64[h - 1])) ? static_cast<double>(phase64[h - 1]) : defaultPh;
    const double r = m * std::cos(ph);
    const double g = m * std::sin(ph);
    re[static_cast<size_t>(h)] = r;
    im[static_cast<size_t>(h)] = g;
    re[static_cast<size_t>(og::kWaveSize - h)] = r;
    im[static_cast<size_t>(og::kWaveSize - h)] = -g;
  }
  og::fft(re.data(), im.data(), og::kWaveSize, true);
  double peak = 0.0;
  for (int i = 0; i < og::kWaveSize; ++i) {
    const double v = re[static_cast<size_t>(i)] / og::kWaveSize;
    re[static_cast<size_t>(i)] = v;
    peak = std::max(peak, std::fabs(v));
  }
  const double scale = peak > 1e-12 ? 1.0 / peak : 0.0;
  for (int i = 0; i < og::kWaveSize; ++i) {
    outCycle2048[i] = std::clamp(static_cast<float>(re[static_cast<size_t>(i)] * scale), -1.0f, 1.0f);
  }
}

void waveTransformCycle(float* cycle2048, WaveTransformOp op) {
  if (!cycle2048) return;
  for (int i = 0; i < og::kWaveSize; ++i) {
    if (!std::isfinite(cycle2048[i])) cycle2048[i] = 0.0f;
  }
  switch (op) {
    case WaveTransformOp::Smooth: {
      std::array<float, og::kWaveSize> tmp{};
      for (int pass = 0; pass < 3; ++pass) {
        for (int i = 0; i < og::kWaveSize; ++i) {
          const int prev = (i + og::kWaveSize - 1) & (og::kWaveSize - 1);
          const int next = (i + 1) & (og::kWaveSize - 1);
          tmp[static_cast<size_t>(i)] = 0.25f * cycle2048[prev] + 0.50f * cycle2048[i] + 0.25f * cycle2048[next];
        }
        std::copy(tmp.begin(), tmp.end(), cycle2048);
      }
      break;
    }
    case WaveTransformOp::FlipX:
      std::reverse(cycle2048, cycle2048 + og::kWaveSize);
      break;
    case WaveTransformOp::FlipY:
      for (int i = 0; i < og::kWaveSize; ++i) cycle2048[i] = -cycle2048[i];
      break;
    case WaveTransformOp::Normalize: {
      float peak = 0.0f;
      for (int i = 0; i < og::kWaveSize; ++i) peak = std::max(peak, std::fabs(cycle2048[i]));
      if (peak > 1e-6f) {
        const float inv = 1.0f / peak;
        for (int i = 0; i < og::kWaveSize; ++i) cycle2048[i] = std::clamp(cycle2048[i] * inv, -1.0f, 1.0f);
      }
      break;
    }
    case WaveTransformOp::RemoveDc: {
      double sum = 0.0;
      for (int i = 0; i < og::kWaveSize; ++i) sum += cycle2048[i];
      const float mean = static_cast<float>(sum / og::kWaveSize);
      for (int i = 0; i < og::kWaveSize; ++i) cycle2048[i] = std::clamp(cycle2048[i] - mean, -1.0f, 1.0f);
      break;
    }
    case WaveTransformOp::Seamless: {
      // Remove linear ramp so both ends meet at their midpoint, then gently
      // smooth the 16 samples on each side of the wrap seam so slope matches too.
      const float s0 = cycle2048[0];
      const float s1 = cycle2048[og::kWaveSize - 1];
      const float gap = s1 - s0;
      const float denom = static_cast<float>(og::kWaveSize - 1);
      for (int i = 0; i < og::kWaveSize; ++i) {
        const float t = static_cast<float>(i) / denom - 0.5f;
        cycle2048[i] = std::clamp(cycle2048[i] - gap * t, -1.0f, 1.0f);
      }
      // 4 local circular smoothing passes near the seam (radius 20) to remove corner kink.
      constexpr int kRadius = 20;
      std::array<float, og::kWaveSize> tmp{};
      std::copy(cycle2048, cycle2048 + og::kWaveSize, tmp.begin());
      for (int pass = 0; pass < 4; ++pass) {
        for (int k = -kRadius; k <= kRadius; ++k) {
          const int i = (k + og::kWaveSize) & (og::kWaveSize - 1);
          const int prev = (i + og::kWaveSize - 1) & (og::kWaveSize - 1);
          const int next = (i + 1) & (og::kWaveSize - 1);
          const float w = 0.5f * (1.0f + std::cos(static_cast<float>(og::kPi) * std::fabs(static_cast<float>(k)) /
                                                  static_cast<float>(kRadius + 1)));
          const float sm = 0.25f * cycle2048[prev] + 0.50f * cycle2048[i] + 0.25f * cycle2048[next];
          tmp[static_cast<size_t>(i)] = cycle2048[i] + (sm - cycle2048[i]) * w;
        }
        std::copy(tmp.begin(), tmp.end(), cycle2048);
      }
      // Guarantee exact end match after smoothing.
      const float mid = 0.5f * (cycle2048[0] + cycle2048[og::kWaveSize - 1]);
      cycle2048[0] = mid;
      cycle2048[og::kWaveSize - 1] = mid;
      break;
    }
  }
}

float waveEdgeGap(const float* cycle2048) {
  if (!cycle2048) return 0.0f;
  const float a = std::isfinite(cycle2048[0]) ? cycle2048[0] : 0.0f;
  const float b = std::isfinite(cycle2048[og::kWaveSize - 1]) ? cycle2048[og::kWaveSize - 1] : 0.0f;
  return std::fabs(b - a);
}

void sampleWavePreview(const og::MipWave* wave, int count, float* out) {
  if (!out || count <= 0) return;
  if (!wave || wave->empty()) {
    std::fill(out, out + count, 0.0f);
    return;
  }
  for (int i = 0; i < count; ++i) {
    const double ph = static_cast<double>(i) / static_cast<double>(count);
    out[i] = std::clamp(wave->readRaw(ph), -1.0f, 1.0f);
  }
}

// --- Image slots (v0.99.4) ------------------------------------------------------

void imageHistogram64(const og::ImageGrid& grid, float* out64) {
  if (!out64) return;
  int bins[64] = {};
  const int cols = grid.cols();
  for (int r = 0; r < og::ImageGrid::kRows; ++r)
    for (int c = 0; c < cols; ++c) {
      const float v = std::clamp(grid.at(og::ImageGrid::Luma, r, c), 0.0f, 1.0f);
      ++bins[std::min(63, static_cast<int>(v * 64.0f))];
    }
  int top = 1;
  for (int b : bins) top = std::max(top, b);
  for (int i = 0; i < 64; ++i) out64[i] = static_cast<float>(bins[i]) / static_cast<float>(top);
}

namespace {

float slotParam(const og::ProcSlotPatch& sp, const char* key) {
  const og::ParamLayout& lay = *og::procOps(sp.type).layout;
  const int idx = lay.find(key);
  return idx >= 0 ? sp.params[static_cast<size_t>(idx)] : 0.0f;
}

float midiOf(double hz) { return hz > 0.0 ? static_cast<float>(69.0 + 12.0 * std::log2(hz / 440.0)) : 0.0f; }

// The C lines: where log2(f) of each C falls between the band centres
// (bands top to bottom, the frequency rising upwards).
void octaveLines(ImageGuides& g) {
  const size_t n = g.bands.size();
  if (n < 2) return;
  const float top = g.bands.front().note, bottom = g.bands.back().note;
  const float lo = std::min(top, bottom), hi = std::max(top, bottom);
  for (int c = static_cast<int>(std::ceil(lo / 12.0f)) * 12; c <= hi + 1e-3f; c += 12) {
    for (size_t i = 0; i + 1 < n; ++i) {
      const ImageGuideBand& a = g.bands[i];      // higher
      const ImageGuideBand& b = g.bands[i + 1];  // lower
      const float na = a.note, nb = b.note;
      if (!((c <= na + 1e-3f && c >= nb - 1e-3f) || (c >= na - 1e-3f && c <= nb + 1e-3f))) continue;
      const float ya = 0.5f * (a.y0 + a.y1), yb = 0.5f * (b.y0 + b.y1);
      const float t = std::fabs(na - nb) < 1e-6f ? 0.0f : (static_cast<float>(c) - na) / (nb - na);
      g.octaves.push_back({ya + (yb - ya) * t, c / 12 - 1});
      break;
    }
  }
}

}  // namespace

std::vector<ImageGuideUser> imageGuideUsers(const og::Patch& p, int slot) {
  std::vector<ImageGuideUser> out;
  const int ref = slot + 1;
  for (int ch = 0; ch < og::config::kNumChannels; ++ch) {
    const og::ChannelPatch& cp = p.channels[static_cast<size_t>(ch)];
    if (!cp.enabled) continue;
    const std::string letter(1, static_cast<char>('A' + ch));
    if (cp.mode == og::SynthMode::ImageSynth && static_cast<int>(std::lround(modeParam(cp, "image"))) == ref)
      out.push_back({ch, -1, letter + " IMAGE SYNTH"});
    for (int s = 0; s < og::config::kNumProcSlots; ++s) {
      const og::ProcSlotPatch& sp = cp.slots[static_cast<size_t>(s)];
      if (sp.type != og::ProcType::ImageFilter) continue;
      if (static_cast<int>(std::lround(slotParam(sp, "image"))) != ref) continue;
      out.push_back({ch, s, letter + " SLOT " + std::to_string(s + 1) + " IMG FLT"});
    }
  }
  return out;
}

ImageGuides imageGuides(const og::Patch& p, const ImageGuideUser& user, double tempo, const og::ImageGrid* sounding) {
  ImageGuides g;
  if (user.ch < 0 || user.ch >= og::config::kNumChannels) return g;
  const og::ChannelPatch& cp = p.channels[static_cast<size_t>(user.ch)];
  const double bpm = tempo > 1.0 ? tempo : 120.0;
  if (user.procSlot < 0) {
    if (cp.mode != og::SynthMode::ImageSynth) return g;
    og::ImageSynthPitch ip;
    ip.rows = og::kImageSynthRowCounts[std::clamp(static_cast<int>(modeParam(cp, "rows")), 0, 3)];
    ip.mapping = static_cast<int>(modeParam(cp, "mapping"));
    ip.scale = static_cast<int>(modeParam(cp, "scale"));
    ip.lowHz = modeParam(cp, "low_hz");
    ip.highHz = modeParam(cp, "high_hz");
    ip.lowNote = modeParam(cp, "low_note");
    ip.spread = modeParam(cp, "spread");
    g.imageSynth = true;
    g.notes = ip.mapping != 0;
    if (ip.mapping == 2 && ip.scale >= 0 && ip.scale < og::kScaleCount) g.scale = og::kScaleNames[ip.scale];
    // Band r (0 = top) covers the grid rows ImageGrid::rowValue() averages.
    for (int r = 0; r < ip.rows; ++r) {
      ImageGuideBand b;
      const int r0 = r * og::ImageGrid::kRows / ip.rows;
      const int r1 = std::max(r0 + 1, (r + 1) * og::ImageGrid::kRows / ip.rows);
      b.y0 = static_cast<float>(r0) / og::ImageGrid::kRows;
      b.y1 = static_cast<float>(r1) / og::ImageGrid::kRows;
      b.hz = og::imageSynthRowFrequency(ip, ip.rows - 1 - r);
      b.note = midiOf(b.hz);
      g.bands.push_back(b);
    }
    // Time, as Image Synth plays it (TIME BY WIDTH included).
    g.synced = modeParam(cp, "sync") >= 0.5f;
    double beats = modeParam(cp, "beats"), seconds = modeParam(cp, "duration");
    if (sounding && modeParam(cp, "time_mode") >= 0.5f) {
      const double share = std::clamp(static_cast<double>(sounding->widthShare()), 0.01, 1.0);
      if (g.synced)
        beats = std::max(0.25, std::round(beats * share * 4.0) / 4.0);
      else
        seconds *= share;
    }
    g.beats = beats;
    g.seconds = g.synced ? beats * 60.0 / bpm : seconds;
    g.u0 = std::clamp(modeParam(cp, "start"), 0.0f, 1.0f);
    g.u1 = std::clamp(modeParam(cp, "end"), 0.0f, 1.0f);
  } else {
    if (user.procSlot >= og::config::kNumProcSlots) return g;
    const og::ProcSlotPatch& sp = cp.slots[static_cast<size_t>(user.procSlot)];
    if (sp.type != og::ProcType::ImageFilter) return g;
    // As the Image Filter designs its bank: BANDS log-spaced from LOW to HIGH.
    const int bands = std::clamp(static_cast<int>(slotParam(sp, "bands")), 16, 64);
    const double low = slotParam(sp, "low_hz");
    const double high = std::max(static_cast<double>(slotParam(sp, "high_hz")), low * 2.0);
    const double spacing = std::log2(high / low) / (bands - 1);
    g.imageSynth = false;
    for (int r = 0; r < bands; ++r) {
      ImageGuideBand b;
      const int r0 = r * og::ImageGrid::kRows / bands;
      const int r1 = std::max(r0 + 1, (r + 1) * og::ImageGrid::kRows / bands);
      b.y0 = static_cast<float>(r0) / og::ImageGrid::kRows;
      b.y1 = static_cast<float>(r1) / og::ImageGrid::kRows;
      b.hz = low * std::exp2(spacing * (bands - 1 - r));
      b.note = midiOf(b.hz);
      g.bands.push_back(b);
    }
    const int mode = static_cast<int>(slotParam(sp, "time_mode"));
    g.synced = mode == 2;
    g.beats = slotParam(sp, "beats");
    g.seconds = g.synced ? g.beats * 60.0 / bpm : slotParam(sp, "duration");
  }
  octaveLines(g);
  g.valid = !g.bands.empty();
  return g;
}

}  // namespace og::ui
