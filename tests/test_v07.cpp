// v0.7: master FX modulation (global sources only), LFO rate destinations.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "analysis.h"
#include "core/patch.h"
#include "offline_render.h"
#include "patch_json.h"
#include "score.h"
#include "test.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;

RenderResult render7(const Patch& p, const std::string& score, int block = 128) {
  Score s;
  std::string err;
  if (!parseScore(score, s, err)) std::printf("score error: %s\n", err.c_str());
  RenderOptions o;
  o.blockSize = block;
  RenderResult r;
  if (!renderOffline(p, s, o, r, err)) std::printf("render error: %s\n", err.c_str());
  return r;
}

bool same7(const RenderResult& a, const RenderResult& b) {
  return a.left == b.left && a.right == b.right;
}

Patch base7() {
  Patch p = makeInitPatch();
  p.channels[0].amp.velSens = 0.0f;
  p.channels[0].amp.env = envAdsr(5.0f, 10.0f, 1.0f, 50.0f);
  return p;
}

// Number of level changes (loud <-> quiet, 5 ms windows) in [a, b).
int levelFlips(const std::vector<float>& x, size_t a, size_t b) {
  const size_t w = 240;
  int flips = 0;
  int state = -1;
  for (size_t i = a; i + w <= b; i += w) {
    double s = 0.0;
    for (size_t k = i; k < i + w; ++k) s += static_cast<double>(x[k]) * x[k];
    const double rms = std::sqrt(s / w);
    const int st = rms > 0.05 ? 1 : (rms < 0.01 ? 0 : state);
    if (state >= 0 && st != state) ++flips;
    state = st;
  }
  return flips;
}

}  // namespace

TEST(fx, modulation_from_global_sources_only) {
  // Mod wheel -> fx_reverb_p3 (mix); velocity does not reach the FX.
  auto render = [](ModSource src, int wheel) {
    Patch p = base7();
    p.matrix[0].source = src;
    p.matrix[0].dest = ModDest::FxReverbP3;
    p.matrix[0].amount = 0.8f;
    char sc[96];
    std::snprintf(sc, sizeof sc, "0 cc 1 %d\n0 note C4 127 0.5\n1.5 end\n", wheel);
    return render7(p, sc);
  };
  const RenderResult dry = render(ModSource::ModWheel, 0);
  const RenderResult wet = render(ModSource::ModWheel, 127);
  const RenderResult vel = render(ModSource::Velocity, 0);
  CHECK(same7(dry, vel));
  CHECK(!same7(dry, wet));
  // Reverb tail after the note only with the wheel up.
  double tailDry = 0.0, tailWet = 0.0;
  for (size_t i = 48000; i < 60000; ++i) {
    tailDry += std::fabs(dry.left[i]);
    tailWet += std::fabs(wet.left[i]);
  }
  CHECK(tailWet > 10.0 * tailDry + 1.0);
  // A Mono LFO on the drive amount: block-size invariant, bounded.
  Patch p = base7();
  p.fx.setParam(FxType::Drive, "mix", 1.0f);
  p.fx.setParam(FxType::Delay, "mix", 0.3f);
  p.lfos[0].poly = false;
  p.lfos[0].rateHz = 3.0f;
  p.matrix[0].source = ModSource::Lfo1;
  p.matrix[0].dest = ModDest::FxDriveP1;
  p.matrix[0].amount = 0.5f;
  p.matrix[1].source = ModSource::Lfo1;
  p.matrix[1].dest = ModDest::FxDelayP1;  // delay time
  p.matrix[1].amount = 0.3f;
  const std::string sc = "0 note C3,G3 100 1.5\n0.7 tempo 100\n2 end\n";
  const RenderResult a = render7(p, sc, 128);
  const RenderResult b = render7(p, sc, 37);
  CHECK(same7(a, b));
  const AudioReport rep = analyzeAudio(a.left, a.right, kSr);
  CHECK_EQ(rep.nonFinite, 0u);
  CHECK(rep.peak < 1.0f);
  // Names in patch files.
  Patch q;
  CHECK(patchFromJson(patchToJson(p), q).ok);
  CHECK(q.matrix[1].dest == ModDest::FxDelayP1);
  ModDest d;
  CHECK(modDestFromName("fx_multicomb_p4", d) && d == ModDest::FxMultiCombP4);
  CHECK(modDestFromName("lfo3_rate", d) && d == ModDest::Lfo3Rate);
}

TEST(lfo, rate_destination_mono_and_poly) {
  // Square LFO 2 Hz -> channel level (on / off). The mod wheel doubles the
  // rate through lfo1_rate (amount 1/3 = one octave).
  for (bool poly : {false, true}) {
    auto flips = [poly](int wheel) {
      Patch p = base7();
      p.channels[0].level = 0.5f;
      p.lfos[0].wave = LfoWave::Square;
      p.lfos[0].rateHz = 2.0f;
      p.lfos[0].poly = poly;
      p.matrix[0].source = ModSource::Lfo1;
      p.matrix[0].dest = ModDest::ChALevel;
      p.matrix[0].amount = 0.5f;
      p.matrix[1].source = ModSource::ModWheel;
      p.matrix[1].dest = ModDest::Lfo1Rate;
      p.matrix[1].amount = 1.0f / 3.0f;
      char sc[96];
      std::snprintf(sc, sizeof sc, "0 cc 1 %d\n0 note A3 127 2.2\n2.2 end\n", wheel);
      const RenderResult r = render7(p, sc);
      return levelFlips(r.left, 2400, 98400);
    };
    const int slow = flips(0), fast = flips(127);
    CHECK(slow >= 7 && slow <= 9);    // 2 Hz over 2 s: 8 changes
    CHECK(fast >= 15 && fast <= 17);  // 4 Hz
  }
  // Mono LFO rate modulated by another Mono LFO: block-size invariant.
  Patch p = base7();
  p.lfos[0].poly = false;
  p.lfos[1].poly = false;
  p.lfos[1].rateHz = 0.7f;
  p.matrix[0].source = ModSource::Lfo1;
  p.matrix[0].dest = ModDest::ChAPitch;
  p.matrix[0].amount = 0.05f;
  p.matrix[1].source = ModSource::Lfo2;
  p.matrix[1].dest = ModDest::Lfo1Rate;
  p.matrix[1].amount = 0.6f;
  const std::string sc = "0 note C4 100 1.8\n0.9 tempo 90\n2 end\n";
  CHECK(same7(render7(p, sc, 128), render7(p, sc, 41)));
}
