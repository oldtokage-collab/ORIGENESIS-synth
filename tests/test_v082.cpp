// v0.82: VOICE consonant fixes from the second listening notes: the burst
// through the formants, voiced closures kept on fresh notes, r from its own
// place, the palatal glide of sh / ch / j, nasal zeros, voice-pulsed z / j.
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

std::vector<float> sing(const char* lyrics, const char* score) {
  Patch p = makeInitPatch();
  p.channels[0].setMode(SynthMode::Voice);
  p.channels[0].amp.velSens = 0.0f;
  p.channels[0].amp.env = envAdsr(2.0f, 10.0f, 1.0f, 30.0f);
  p.voice.voices = 1;
  p.lyrics.setText(lyrics);
  sanitize(p);
  Score s;
  std::string err;
  if (!parseScore(score, s, err)) std::printf("score error: %s\n", err.c_str());
  RenderOptions o;
  o.sampleRate = kSr;
  o.blockSize = 128;
  o.maxLength = 4.0;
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

// Share of the energy above `hz` (two one-pole high-pass stages).
double hiShare(const std::vector<float>& x, double a, double b, double hz) {
  const size_t s = static_cast<size_t>(a * kSr), e = std::min(x.size(), static_cast<size_t>(b * kSr));
  const double k = std::exp(-2.0 * 3.14159265358979 * hz / kSr);
  double lp1 = 0.0, lp2 = 0.0, all = 0.0, hi = 0.0;
  for (size_t i = s; i < e; ++i) {
    lp1 = (1.0 - k) * x[i] + k * lp1;
    const double h1 = x[i] - lp1;
    lp2 = (1.0 - k) * h1 + k * lp2;
    const double h2 = h1 - lp2;
    all += static_cast<double>(x[i]) * x[i];
    hi += h2 * h2;
  }
  return all > 0.0 ? hi / all : 0.0;
}

const char* kOne = "0 note C3 100 0.6\n0.8 end\n";

}  // namespace

TEST(voice, voiced_closure_kept_on_a_fresh_note) {
  // g d b z j: the voice bar sounds for the whole closure, at about the
  // table's level (v0.81 shortened it to 0.3 on a fresh note).
  for (const char* syl : {"ga", "da", "ba"}) {
    const std::vector<float> x = sing(syl, kOne);
    const double vowel = rmsDb(x, 0.3, 0.5);
    const PhonemeDef& d = phonemeDef(std::string(syl) == "ga" ? Consonant::G
                                     : std::string(syl) == "da" ? Consonant::D
                                                                : Consonant::B);
    const double bar = rmsDb(x, 0.005, d.closureMs * 0.001 - 0.003);
    CHECK(std::fabs((bar - vowel) - d.voiceDb) < 4.0);
  }
}

TEST(voice, burst_goes_through_the_formants) {
  // "ka": the burst is not louder than the vowel and not mostly hiss above
  // 5 kHz (v0.81's bare band-noise tick was heard as a click).
  const std::vector<float> x = sing("ka", kOne);
  const PhonemeDef& k = phonemeDef(Consonant::K);
  const double b0 = 0.3 * k.closureMs * 0.001;
  const double burst = rmsDb(x, b0, b0 + k.burstMs * 0.001);
  const double vowel = rmsDb(x, 0.3, 0.5);
  CHECK(burst < vowel - 6.0);
  CHECK(burst > vowel - 25.0);
  CHECK(hiShare(x, b0, b0 + k.burstMs * 0.001, 5000.0) < 0.3);
}

// Energy in [lo, hi] Hz (Hann-windowed DFT bins every 10 Hz) over [a, b) s.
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

TEST(voice, sh_ch_j_glide_from_the_i_mouth) {
  // "sho" starts its transition from the i mouth (F2 2300 Hz), "so" from
  // halfway to the s locus (F2 about 1300 Hz): 8-22 ms into the transition
  // (after the noise tail) the F2 region around 2.3 kHz is much stronger for
  // sho (without the glide only about 2 x; v0.81 was heard as su / so).
  const PhonemeDef& sh = phonemeDef(Consonant::Sh);
  const PhonemeDef& s = phonemeDef(Consonant::S);
  const std::vector<float> a = sing("sho", kOne), b = sing("so", kOne);
  const double ta = sh.fricMs * 0.001 + 0.008, tb = s.fricMs * 0.001 + 0.008;
  const double ra = bandEnergy(a, ta, ta + 0.014, 1800.0, 2600.0) / bandEnergy(a, ta, ta + 0.014, 1000.0, 1600.0);
  const double rb = bandEnergy(b, tb, tb + 0.014, 1800.0, 2600.0) / bandEnergy(b, tb, tb + 0.014, 1000.0, 1600.0);
  CHECK(ra > 10.0 * rb);
}


TEST(voice, nasal_murmur_level_with_its_zero) {
  // m / n have an anti-resonance; the murmur level still follows the table.
  for (Consonant c : {Consonant::M, Consonant::N}) {
    const PhonemeDef& d = phonemeDef(c);
    CHECK(d.zeroHz > 500.0f);
    const std::vector<float> x = sing(c == Consonant::M ? "ma" : "na", kOne);
    const double murmur = rmsDb(x, 0.005, d.fricMs * 0.001 - 0.005);
    CHECK(std::fabs((murmur - rmsDb(x, 0.3, 0.5)) - d.voiceDb) < 3.0);
  }
  CHECK(kNasalNZero > 500.0f);
}

TEST(voice, z_noise_pulses_with_the_voice) {
  // "za": during the frication the noise follows the glottal cycle, so the
  // level of the high band changes within a period (C3: 7.6 ms).
  const PhonemeDef& z = phonemeDef(Consonant::Z);
  const std::vector<float> x = sing("za", kOne);
  const double f0 = z.closureMs * 0.001 + z.burstMs * 0.001 + 0.01;
  // High-passed envelope in 1 ms frames over 3 periods: max / min > 2.
  double mx = 0.0, mn = 1e9;
  const double k = std::exp(-2.0 * 3.14159265358979 * 4000.0 / kSr);
  double lp = 0.0;
  for (int f = 0; f < 22; ++f) {
    double e = 0.0;
    for (int i = 0; i < 48; ++i) {
      const size_t n = static_cast<size_t>((f0 + f * 0.001) * kSr) + static_cast<size_t>(i);
      lp = (1.0 - k) * x[n] + k * lp;
      const double h = x[n] - lp;
      e += h * h;
    }
    if (f > 0) {
      mx = std::max(mx, e);
      mn = std::min(mn, e);
    }
  }
  CHECK(mx > 2.0 * mn);
}
