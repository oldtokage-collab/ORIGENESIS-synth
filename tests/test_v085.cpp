// v0.85: VOICE consonant fix from the fifth listening notes: a low-pass on
// the noise band of s sh t ts ch (5600 Hz) and z j d (3900 Hz), the top of
// the noise being the piercing "su" / "chi" at the onset.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "core/patch.h"
#include "modes/voice_phonemes.h"
#include "offline_render.h"
#include "score.h"
#include "test.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;

std::vector<float> sing(const char* lyrics) {
  Patch p = makeInitPatch();
  p.channels[0].setMode(SynthMode::Voice);
  p.channels[0].amp.velSens = 0.0f;
  p.channels[0].amp.env = envAdsr(2.0f, 10.0f, 1.0f, 30.0f);
  p.voice.voices = 1;
  p.lyrics.setText(lyrics);
  sanitize(p);
  Score s;
  std::string err;
  parseScore("0 note C3 100 0.6\n0.8 end\n", s, err);
  RenderOptions o;
  o.sampleRate = kSr;
  o.blockSize = 128;
  o.maxLength = 2.0;
  RenderResult r;
  renderOffline(p, s, o, r, err);
  return r.left;
}

double rmsDb(const std::vector<float>& x, double a, double b) {
  const size_t s = static_cast<size_t>(a * kSr), e = std::min(x.size(), static_cast<size_t>(b * kSr));
  double sum = 0.0;
  for (size_t i = s; i < e; ++i) sum += static_cast<double>(x[i]) * x[i];
  return 10.0 * std::log10(sum / static_cast<double>(std::max<size_t>(1, e - s)) + 1e-30);
}

// Level (dB) above `hz` over [a, b) s: four RBJ high-pass stages (steep, so
// the band below does not leak in), run from 10 ms before `a`.
double hiDb(const std::vector<float>& x, double a, double b, double hz) {
  const double w = 2.0 * 3.14159265358979 * hz / kSr, c = std::cos(w), al = std::sin(w) / (2.0 * 0.7071);
  const double a0 = 1.0 + al, b0 = (1.0 + c) / 2.0 / a0, b1 = -(1.0 + c) / a0, a1 = -2.0 * c / a0,
               a2 = (1.0 - al) / a0;
  double st[4][4] = {};
  auto stage = [&](double* q, double v) {
    const double y = b0 * v + b1 * q[0] + b0 * q[1] - a1 * q[2] - a2 * q[3];
    q[1] = q[0];
    q[0] = v;
    q[3] = q[2];
    q[2] = y;
    return y;
  };
  const size_t from = static_cast<size_t>(std::max(0.0, a - 0.01) * kSr), s = static_cast<size_t>(a * kSr),
               e = std::min(x.size(), static_cast<size_t>(b * kSr));
  double sum = 0.0;
  for (size_t i = from; i < e; ++i) {
    double h = x[i];
    for (auto& q : st) h = stage(q, h);
    if (i >= s) sum += h * h;
  }
  return 10.0 * std::log10(sum / static_cast<double>(std::max<size_t>(1, e - s)) + 1e-30);
}

}  // namespace

TEST(voice, s_noise_top_is_low_passed) {
  // "sa" (SHIFT 0): above 9 kHz the frication is far below its total
  // (v0.84: 20 dB; with the 5600 Hz low-pass 33 dB).
  const PhonemeDef& d = phonemeDef(Consonant::S);
  const std::vector<float> x = sing("sa");
  const double a = 0.015, b = d.fricMs * 0.001 - 0.01;
  CHECK(hiDb(x, a, b, 9000.0) < rmsDb(x, a, b) - 26.0);
}

TEST(voice, z_noise_top_is_low_passed) {
  // "za": above 6 kHz the frication is far below its total (v0.84: 16 dB;
  // with the 3900 Hz low-pass 36 dB).
  const PhonemeDef& d = phonemeDef(Consonant::Z);
  const std::vector<float> x = sing("za");
  const double a = (d.closureMs + d.burstMs) * 0.001 + 0.01, b = a + d.fricMs * 0.001 - 0.02;
  CHECK(hiDb(x, a, b, 6000.0) < rmsDb(x, a, b) - 26.0);
}

TEST(voice, noise_low_pass_per_consonant) {
  // Voiced z j d darker than s sh t ts ch; k g b p and the others without.
  for (Consonant c : {Consonant::S, Consonant::Sh, Consonant::T, Consonant::Ts, Consonant::Ch})
    CHECK(phonemeDef(c).noiseLpHz > 0.0f && phonemeDef(c).noiseLpHz <= 6000.0f);
  for (Consonant c : {Consonant::Z, Consonant::J, Consonant::D})
    CHECK(phonemeDef(c).noiseLpHz > 0.0f && phonemeDef(c).noiseLpHz < phonemeDef(Consonant::S).noiseLpHz);
  for (Consonant c : {Consonant::K, Consonant::G, Consonant::B, Consonant::P, Consonant::H, Consonant::F})
    CHECK(phonemeDef(c).noiseLpHz == 0.0f);
}
