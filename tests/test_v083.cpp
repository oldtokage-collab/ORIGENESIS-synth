// v0.83: VOICE consonant fixes from the third listening notes: softer burst
// edges, the burst band share per consonant, a stronger g, n / m from their
// own place, shorter glides for sh / ch / j / ry, the fresh-note r.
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

double bandEnergy(const std::vector<float>& x, double a, double b, double lo, double hi) {
  const size_t s = static_cast<size_t>(a * kSr), n = static_cast<size_t>((b - a) * kSr);
  double e = 0.0;
  for (double f = lo; f <= hi; f += 10.0) {
    double re = 0.0, im = 0.0;
    for (size_t i = 0; i < n; ++i) {
      const double w = 0.5 - 0.5 * std::cos(2.0 * 3.14159265358979 * i / n);
      const double ph = 2.0 * 3.14159265358979 * f * i / kSr;
      re += x[s + i] * w * std::cos(ph);
      im += x[s + i] * w * std::sin(ph);
    }
    e += re * re + im * im;
  }
  return e;
}

}  // namespace

TEST(voice, burst_band_share_by_place) {
  // Alveolars keep more band noise (their high "t / d" colour), labials less.
  CHECK(phonemeDef(Consonant::T).burstBand > phonemeDef(Consonant::K).burstBand);
  CHECK(phonemeDef(Consonant::D).burstBand > phonemeDef(Consonant::B).burstBand);
  CHECK(phonemeDef(Consonant::P).burstBand < 0.3f);
  // The g burst is as long as the k burst (v0.82: gu / go sounded like ru / o).
  CHECK(phonemeDef(Consonant::G).burstMs >= phonemeDef(Consonant::K).burstMs);
}

TEST(voice, burst_rises_softly) {
  // "ka": the first 1 ms of the burst is clearly below its peak (2.5 ms rise).
  const PhonemeDef& k = phonemeDef(Consonant::K);
  const std::vector<float> x = sing("ka");
  const double b0 = 0.3 * k.closureMs * 0.001 + 0.0007;  // past the block edge
  CHECK(rmsDb(x, b0, b0 + 0.001) < rmsDb(x, b0 + 0.002, b0 + 0.004) - 1.0);
}

TEST(voice, n_and_m_part_by_their_transition) {
  // n starts from F2 1800 Hz, m from 1000 Hz (their own places, v0.83): in
  // the first 20 ms after the murmur, na has more energy near 1.8 kHz.
  const PhonemeDef& n = phonemeDef(Consonant::N);
  const PhonemeDef& m = phonemeDef(Consonant::M);
  CHECK(n.locus[1] - m.locus[1] >= 600.0f);
  const std::vector<float> a = sing("na"), b = sing("ma");
  const double ta = n.fricMs * 0.001 + 0.002, tb = m.fricMs * 0.001 + 0.002;
  const double ra = bandEnergy(a, ta, ta + 0.02, 1500.0, 2100.0) / bandEnergy(a, ta, ta + 0.02, 700.0, 1300.0);
  const double rb = bandEnergy(b, tb, tb + 0.02, 1500.0, 2100.0) / bandEnergy(b, tb, tb + 0.02, 700.0, 1300.0);
  CHECK(ra > 2.0 * rb);
}

TEST(voice, fresh_r_starts_with_a_weak_closure) {
  // A fresh "ra": a weak voiced start (not silence, not the vowel), then the
  // vowel within about 40 ms.
  const std::vector<float> x = sing("ra");
  const double vowel = rmsDb(x, 0.3, 0.5);
  const double start = rmsDb(x, 0.003, 0.013);
  CHECK(start > vowel - 22.0 && start < vowel - 6.0);
  CHECK(rmsDb(x, 0.045, 0.07) > vowel - 3.0);
}
