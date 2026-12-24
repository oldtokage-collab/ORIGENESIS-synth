// v0.71: FM aligned with MORPHASE (waveforms, modulation depth, carrier
// scaling, key scaling), quadratic envelope curve.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "core/patch.h"
#include "core/wavetable.h"
#include "modes/mode.h"
#include "offline_render.h"
#include "patch_json.h"
#include "score.h"
#include "test.h"

using namespace og;

TEST(fm, morphase_waveforms) {
  // MORPHASE waveSample(), DC removed and peak 1 (normalizeTable()).
  auto ref = [](int w, double x) {
    const double tp = 2.0 * 3.14159265358979, sx = std::sin(tp * x);
    switch (w) {
      case 0: return sx;
      case 1: return std::sin(tp * (x + 0.6 * sx));
      case 2: return x < 0.5 ? sx : 0.0;
      case 3: {
        const double u = x < 0.5 ? (x - 0.25) / 0.25 : (x - 0.75) / 0.25;
        return x < 0.5 ? 1.0 - u * u : -(1.0 - u * u);
      }
      case 4: return std::tanh(2.5 * sx);
      case 5: return std::sin(tp * (x + 0.8 * std::sin(2.0 * tp * x)));
      case 6: return 2.0 * ((std::exp(3.0 * x) - 1.0) / (std::exp(3.0) - 1.0)) - 1.0;
      default: return std::tanh(4.0 * std::sin(tp * (x + 0.3 * sx)));
    }
  };
  for (int w = 0; w < kMorphWaveCount; ++w) {
    std::vector<double> t(kWaveSize);
    double dc = 0.0;
    for (int i = 0; i < kWaveSize; ++i) dc += t[static_cast<size_t>(i)] = ref(w, static_cast<double>(i) / kWaveSize);
    dc /= kWaveSize;
    double peak = 0.0;
    for (double& v : t) peak = std::max(peak, std::fabs(v -= dc));
    const float* raw = waveLibrary().morph[static_cast<size_t>(w)].raw();
    double err = 0.0;
    for (int i = 0; i < kWaveSize; ++i) err = std::max(err, std::fabs(raw[i] - t[static_cast<size_t>(i)] / peak));
    CHECK(err < 1e-5);
  }
}

namespace {
std::vector<float> fmRender(Patch p, const char* score) {
  Score s;
  std::string err;
  parseScore(score, s, err);
  RenderResult r;
  renderOffline(p, s, RenderOptions{}, r, err);
  return r.left;
}
double toneMag(const std::vector<float>& x, double f) {
  double c = 0.0, s = 0.0;
  for (size_t i = 9600; i < 33600; ++i) {
    const double t = 2.0 * 3.14159265358979 * f * static_cast<double>(i) / 48000.0;
    c += x[i] * std::cos(t);
    s += x[i] * std::sin(t);
  }
  return 2.0 * std::sqrt(c * c + s * s) / 24000.0;
}
Patch twoOp(float modLevel) {
  Patch p = makeInitPatch();
  ChannelPatch& c = p.channels[0];
  c.setMode(SynthMode::FM);
  c.amp.velSens = 0.0f;
  c.amp.env = envAdsr(1.0f, 10.0f, 1.0f, 20.0f);
  c.setParam("algorithm", 4);  // 4>3 + 2>1
  c.setParam("op1_level", 1.0f);
  c.setParam("op2_level", modLevel);
  c.setParam("op3_level", 0.0f);
  return p;
}
}  // namespace

TEST(fm, modulation_depth_one_cycle_and_carrier_scaling) {
  // Sine modulator 1:1 at level L: beta = 2 pi L; the carrier's fundamental
  // follows J0(beta) - J2(beta) (sidebands of a 1:1 pair fold onto it).
  // Level 0.2: beta = 1.2566 -> J0 - J2 = 0.6425 - 0.1727 = 0.4698.
  const std::vector<float> x = fmRender(twoOp(0.2f), "0 note A3 100 1\n1 end\n");
  // Output = carrier x 1/sqrt(2) (two carriers in algorithm 5) x headroom 0.5
  // x channel level 0.8 x centre pan 0.7071.
  const double expect = 0.4698 * 0.70710678 * 0.5 * 0.8 * 0.70710678;
  CHECK(std::fabs(toneMag(x, 220.0) - expect) < 0.002);
}

TEST(fm, key_scaling_modulators_above_c4) {
  // Key scale 1 on the modulator: C5 has half the modulation of C4; C3 the
  // same as C4 (below C4 nothing changes); the carrier is never scaled.
  auto second = [](const char* note, float ks) {
    Patch p = twoOp(0.15f);
    p.channels[0].setParam("op2_keyscale", ks);
    p.channels[0].setParam("op1_keyscale", 1.0f);  // carrier: ignored
    const std::string sc = std::string("0 note ") + note + " 100 1\n1 end\n";
    const std::vector<float> x = fmRender(p, sc.c_str());
    const double f0 = std::string(note) == "C5" ? 523.25 : (std::string(note) == "C4" ? 261.63 : 130.81);
    return toneMag(x, 2.0 * f0) / toneMag(x, f0);
  };
  CHECK(std::fabs(second("C3", 1.0f) - second("C3", 0.0f)) < 1e-3);
  CHECK(second("C5", 1.0f) < 0.6 * second("C5", 0.0f));
  CHECK(second("C5", 1.0f) > 0.3 * second("C5", 0.0f));  // about half the index
}

TEST(envelope, quadratic_curve) {
  EnvelopeDef e;
  e.points[0] = EnvPoint{0.0f, 0.0f};
  e.points[1] = EnvPoint{100.0f, 1.0f, CurveType::Quadratic};
  e.numPoints = 2;
  EnvelopeRunner r;
  EnvelopeRunner::Context ctx;
  ctx.sampleRate = 48000.0;
  r.start(e, ctx, false);
  const float half = r.advance(e, ctx, 2400);  // 50 ms of 100
  CHECK(std::fabs(half - 0.75f) < 1e-3f);      // 1 - (1 - 0.5)^2
  // Patch files keep the curve.
  Patch p = makeInitPatch();
  p.envelopes[0] = e;
  Patch q;
  CHECK(patchFromJson(patchToJson(p), q).ok);
  CHECK(q.envelopes[0].points[1].curve == CurveType::Quadratic);
}

TEST(fm, level_range_up_to_two) {
  // v0.72: operator levels 0..2; modulation stops at 2; 0..1 unchanged.
  const ParamLayout& l = *modeOps(SynthMode::FM).layout;
  const int i = l.find("op2_level");
  CHECK_NEAR(l.clampValue(i, 2.7f), 2.0, 0);
  CHECK_NEAR(l.modulate(i, 1.5f, 1.0f), 2.0, 0);
  CHECK_NEAR(l.modulate(i, 0.5f, 0.25f), 0.75, 1e-6);
  // Level 0.2 keeps the v0.71 result (one cycle at level 1); level 0.4
  // doubles the index (beta = 2 pi x 0.4 = 2.513: J0 - J2 = -0.055 - 0.446).
  const std::vector<float> a = fmRender(twoOp(0.4f), "0 note A3 100 1\n1 end\n");
  const double expect = std::fabs(-0.055 - 0.446) * 0.70710678 * 0.5 * 0.8 * 0.70710678;
  CHECK(std::fabs(toneMag(a, 220.0) - expect) < 0.003);
  Patch p = twoOp(1.8f);
  Patch q;
  CHECK(patchFromJson(patchToJson(p), q).ok);
  CHECK_NEAR(q.channels[0].param("op2_level"), 1.8, 1e-6);
}
