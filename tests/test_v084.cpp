// v0.84: VOICE consonant fixes from the fourth listening notes: the burst
// rises from zero, the frication stops with the voice onset, the burst band
// part decays within the burst, quieter z / j noise.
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

// Level (dB) above 4 kHz over [a, b) s: two RBJ high-pass stages, run from
// 10 ms before `a` so they have settled.
double hiDb(const std::vector<float>& x, double a, double b) {
  const double w = 2.0 * 3.14159265358979 * 4000.0 / kSr, c = std::cos(w), al = std::sin(w) / (2.0 * 0.7071);
  const double a0 = 1.0 + al, b0 = (1.0 + c) / 2.0 / a0, b1 = -(1.0 + c) / a0, a1 = -2.0 * c / a0,
               a2 = (1.0 - al) / a0;
  double s1[4] = {0, 0, 0, 0}, s2[4] = {0, 0, 0, 0};
  auto stage = [&](double* st, double v) {
    const double y = b0 * v + b1 * st[0] + b0 * st[1] - a1 * st[2] - a2 * st[3];
    st[1] = st[0];
    st[0] = v;
    st[3] = st[2];
    st[2] = y;
    return y;
  };
  const size_t from = static_cast<size_t>(std::max(0.0, a - 0.01) * kSr), s = static_cast<size_t>(a * kSr),
               e = std::min(x.size(), static_cast<size_t>(b * kSr));
  double sum = 0.0;
  for (size_t i = from; i < e; ++i) {
    const double h = stage(s2, stage(s1, x[i]));
    if (i >= s) sum += h * h;
  }
  return 10.0 * std::log10(sum / static_cast<double>(std::max<size_t>(1, e - s)) + 1e-30);
}

}  // namespace

TEST(voice, burst_starts_from_zero) {
  // "ka": the first 0.7 ms of the burst is far below its peak (v0.83 jumped
  // to a quarter of the peak at once: a tiny click).
  const PhonemeDef& k = phonemeDef(Consonant::K);
  const std::vector<float> x = sing("ka");
  // The burst starts at the first control step after the closure.
  size_t on = static_cast<size_t>(0.3 * k.closureMs * 0.001 * kSr);
  while (on < x.size() && std::fabs(x[on]) < 1e-6f) ++on;
  const double b0 = static_cast<double>(on) / kSr;
  const double first = rmsDb(x, b0, b0 + 0.0007), peak = rmsDb(x, b0 + 0.003, b0 + 0.005);
  CHECK(first < peak - 22.0);
}

TEST(voice, frication_stops_with_the_voice) {
  // "sa", "za": 8-20 ms after the frication the hiss above 4 kHz is far
  // below the frication (v0.83: about 15 dB, heard as "su" after the onset).
  for (Consonant c : {Consonant::S, Consonant::Z}) {
    const PhonemeDef& d = phonemeDef(c);
    const std::vector<float> x = sing(c == Consonant::S ? "sa" : "za");
    const double start = c == Consonant::S ? 0.0 : d.closureMs * 0.001 + d.burstMs * 0.001;
    const double end = start + d.fricMs * 0.001;
    const double fric = hiDb(x, end - 0.03, end - 0.005);
    CHECK(hiDb(x, end + 0.008, end + 0.02) < fric - 22.0);
  }
}

TEST(voice, burst_band_part_decays_within_the_burst) {
  // "da": the band part decays within the burst (v0.83 held 40 % of
  // it to the end: a "chi" on top of the voice). 3-8 ms after the burst the
  // band above 4 kHz is far below the burst.
  const PhonemeDef& d = phonemeDef(Consonant::D);
  const std::vector<float> x = sing("da");
  const double b0 = d.closureMs * 0.001, b1 = b0 + d.burstMs * 0.001;
  CHECK(hiDb(x, b1 + 0.003, b1 + 0.008) < hiDb(x, b0, b1 + 0.001) - 12.0);
}

TEST(voice, z_j_noise_near_s) {
  // z / j at most 3 dB above s / sh (v0.83: 5 dB, heard as "su" in the za row).
  CHECK(phonemeDef(Consonant::Z).noiseDb <= phonemeDef(Consonant::S).noiseDb + 3.0f);
  CHECK(phonemeDef(Consonant::J).noiseDb <= phonemeDef(Consonant::Sh).noiseDb + 3.0f);
}
