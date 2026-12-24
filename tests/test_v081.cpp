// v0.81: VOICE consonant fixes from the listening notes: VOT for unvoiced
// stops, a quick voice onset after stops and nasals, the deeper r, the
// transition starting halfway to the locus, the 4th-order noise band, and
// consonant levels from the real glottal spectrum.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "core/patch.h"
#include "core/wavetable.h"
#include "modes/voice_phonemes.h"
#include "offline_render.h"
#include "score.h"
#include "test.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;

RenderResult sing(const char* lyrics, const char* score, bool legato = false) {
  Patch p = makeInitPatch();
  p.channels[0].setMode(SynthMode::Voice);
  p.channels[0].amp.velSens = 0.0f;
  p.channels[0].amp.env = envAdsr(2.0f, 10.0f, 1.0f, 30.0f);
  p.voice.voices = 1;
  if (legato) p.voice.monoMode = MonoMode::Legato;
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
  return r;
}

double rmsDb(const std::vector<float>& x, double a, double b) {
  const size_t s = static_cast<size_t>(a * kSr), e = std::min(x.size(), static_cast<size_t>(b * kSr));
  double sum = 0.0;
  for (size_t i = s; i < e; ++i) sum += static_cast<double>(x[i]) * x[i];
  return 10.0 * std::log10(sum / static_cast<double>(std::max<size_t>(1, e - s)) + 1e-30);
}

// Share of the energy below `hz` (one-pole low-pass), [a, b) seconds.
double lowShare(const std::vector<float>& x, double a, double b, double hz) {
  const size_t s = static_cast<size_t>(a * kSr), e = std::min(x.size(), static_cast<size_t>(b * kSr));
  const double k = std::exp(-2.0 * 3.14159265358979 * hz / kSr);
  double lp = 0.0, lp2 = 0.0, all = 0.0, lo = 0.0;  // two poles
  for (size_t i = s; i < e; ++i) {
    lp = (1.0 - k) * x[i] + k * lp;
    all += static_cast<double>(x[i]) * x[i];
    lp2 = (1.0 - k) * lp + k * lp2;
    lo += lp2 * lp2;
  }
  return all > 0.0 ? lo / all : 0.0;
}

}  // namespace

TEST(voice, unvoiced_stop_has_vot_then_a_quick_onset) {
  // A fresh "ka": closure 55 x 0.3 = 16.5 ms, burst 10 ms, VOT 35 ms of
  // breath only, then the voice comes in within ~6 ms.
  const PhonemeDef& k = phonemeDef(Consonant::K);
  CHECK(k.votMs >= 25.0f);
  const RenderResult r = sing("ka", "0 note C3 100 0.6\n0.8 end\n");
  const std::vector<float>& x = r.left;
  const double vowel = rmsDb(x, 0.3, 0.5);
  const double vot0 = (0.3 * k.closureMs + k.burstMs) * 0.001;
  const double votDb = rmsDb(x, vot0 + 0.005, vot0 + k.votMs * 0.001 - 0.003);
  CHECK(votDb < vowel - 10.0);  // breath, not voice
  CHECK(votDb > vowel - 30.0);
  const double on = vot0 + k.votMs * 0.001;
  CHECK(rmsDb(x, on + 0.012, on + 0.025) > vowel - 4.0);  // the voice is in
}

TEST(voice, voiced_stop_and_nasal_onset_is_quick) {
  // v0.80 faded the voice in over the whole transition (heard as r).
  const PhonemeDef& g = phonemeDef(Consonant::G);
  RenderResult r = sing("ga", "0 note C3 100 0.6\n0.8 end\n");
  double vowel = rmsDb(r.left, 0.3, 0.5);
  const double on = (g.closureMs + g.burstMs) * 0.001;  // v0.82: a voiced closure is not shortened
  CHECK(rmsDb(r.left, on + 0.010, on + 0.022) > vowel - 4.0);
  const PhonemeDef& n = phonemeDef(Consonant::N);
  r = sing("na", "0 note C3 100 0.6\n0.8 end\n");
  vowel = rmsDb(r.left, 0.3, 0.5);
  const double nOn = n.fricMs * 0.001;
  CHECK(rmsDb(r.left, 0.01, nOn - 0.01) < vowel - 2.0);  // murmur below the vowel
  CHECK(rmsDb(r.left, nOn + 0.010, nOn + 0.022) > vowel - 4.0);
}

TEST(voice, flap_r_dips_and_comes_back_smoothly) {
  // Mono legato "u ru": a short dip (v0.81's -25 dB with a 6 ms return
  // sounded like b; v0.82: about -14 dB, back over 15 ms).
  const PhonemeDef& rr = phonemeDef(Consonant::R);
  CHECK(rr.voiceDb > -20.0f && rr.voiceDb < -8.0f);
  const RenderResult r = sing("u ru", "0 note C3 100 1.0\n0.5 note C3 100 0.5\n1.2 end\n", true);
  const double vowel = rmsDb(r.left, 0.3, 0.45);
  const double dipEnd = 0.5 + rr.closureMs * 0.001 + 0.001;
  const double dip = rmsDb(r.left, 0.509, dipEnd);
  CHECK(dip < vowel - 6.0 && dip > vowel - 22.0);
  CHECK(rmsDb(r.left, dipEnd, dipEnd + 0.005) < vowel - 2.0);  // still coming back
  CHECK(rmsDb(r.left, dipEnd + 0.03, dipEnd + 0.1) > vowel - 3.0);
}

TEST(voice, frication_band_is_narrow) {
  // "sa": the s noise (band around 6 kHz) has little energy below 1.5 kHz
  // (a 4th-order band; v0.80's 2nd order leaked a hiss / hi-hat).
  const RenderResult r = sing("sa", "0 note C3 100 0.6\n0.8 end\n");
  CHECK(lowShare(r.left, 0.01, 0.07, 1500.0) < 0.05);
  // The glottal spectrum used by the level estimates.
  const WaveLibrary& lib = waveLibrary();
  for (const auto& h : lib.glottalHarmonics) {
    CHECK(h[0] > 0.05f && h[0] < 1.0f);
    CHECK(h[63] < h[0]);
  }
}
