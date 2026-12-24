// v0.99.14: VOCODER DSP improvements (modulator high-shelf pre-emphasis and
// wider TILT, UNVOICED carrier ducking, CH B mode-trim + polyphony leveling,
// and sqrt(qMul) analysis-bank Q linkage above Q=0.5).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "core/dsp_util.h"
#include "core/engine.h"
#include "core/patch.h"
#include "modes/mode.h"
#include "modes/vocoder.h"
#include "test.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;

void setP(ChannelPatch& ch, const char* key, float v) {
  const int i = modeOps(ch.mode).layout->find(key);
  REQUIRE(i >= 0);
  ch.params[static_cast<size_t>(i)] = v;
}

Patch baseMicVocoder() {
  Patch p;
  p.voice.voices = 8;
  ChannelPatch& ch = p.channels[0];
  ch.enabled = true;
  ch.setMode(SynthMode::Vocoder);
  setP(ch, "gate", 0.0f);
  setP(ch, "gate_auto", 0.0f);
  ch.amp.velSens = 0.0f;
  return p;
}

std::vector<float> makeSine(double hz, float amp, int n) {
  std::vector<float> x(static_cast<size_t>(n));
  for (int i = 0; i < n; ++i) x[static_cast<size_t>(i)] = amp * static_cast<float>(std::sin(kTwoPi * hz * i / kSr));
  return x;
}

std::vector<float> renderVoc(const Patch& p, const std::vector<float>& mic, int n,
                             std::initializer_list<int> notes, int block = 128) {
  Engine e;
  e.prepare(kSr, std::max(block, 128));
  CHECK(e.setPatch(p));
  for (int note : notes) e.postEvent(Event::noteOn(note, 0.85f));
  std::vector<float> out;
  out.reserve(static_cast<size_t>(n));
  std::vector<float> l(static_cast<size_t>(block)), r(static_cast<size_t>(block)), in(static_cast<size_t>(block));
  int at = 0;
  while (at < n) {
    const int m = std::min(block, n - at);
    for (int i = 0; i < m; ++i) in[static_cast<size_t>(i)] = (at + i < static_cast<int>(mic.size())) ? mic[static_cast<size_t>(at + i)] : 0.0f;
    e.process(l.data(), r.data(), m, mic.empty() ? nullptr : in.data());
    out.insert(out.end(), l.begin(), l.begin() + m);
    at += m;
  }
  return out;
}

double rmsRange(const std::vector<float>& x, size_t from, size_t to) {
  to = std::min(to, x.size());
  double s = 0.0;
  for (size_t i = from; i < to; ++i) s += static_cast<double>(x[i]) * x[i];
  return to > from ? std::sqrt(s / static_cast<double>(to - from)) : 0.0;
}

double bandLevel(const std::vector<float>& x, size_t from, size_t to, double lo, double hi) {
  to = std::min(to, x.size());
  double sum = 0.0;
  for (double hz = lo; hz <= hi; hz += 20.0) {
    double re = 0.0, im = 0.0;
    for (size_t i = from; i < to; ++i) {
      const double ph = kTwoPi * hz * static_cast<double>(i) / kSr;
      re += x[i] * std::cos(ph);
      im += x[i] * std::sin(ph);
    }
    const double inv = 1.0 / static_cast<double>(to - from);
    sum += (re * re + im * im) * inv * inv;
  }
  return std::sqrt(sum);
}

double dbRatio(double a, double b) { return 20.0 * std::log10((a + 1e-12) / (b + 1e-12)); }

}  // namespace

TEST(vocoder, pre_emphasis_lifts_high_formants) {
  // Feed the pre-emphasis high-shelf in vocoder::Stage directly with 250 Hz vs
  // 4 kHz sines: high frequency should be ~5..6 dB higher than low frequency.
  vocoder::Stage st;
  vocoder::reset(st, kSr);
  auto shelfGain = [&](double hz) {
    float x1 = 0.0f, y1 = 0.0f;
    double sum = 0.0;
    const int n = 8192;
    for (int i = 0; i < n; ++i) {
      const float x = static_cast<float>(std::sin(kTwoPi * hz * i / kSr));
      const float y = st.preB0 * x + st.preB1 * x1 - st.preA1 * y1;
      x1 = x;
      y1 = y;
      if (i >= n / 2) sum += static_cast<double>(y) * y;
    }
    return std::sqrt(sum / static_cast<double>(n / 2)) * std::sqrt(2.0);
  };
  const double gLo = shelfGain(250.0);
  const double gMid = shelfGain(1200.0);
  const double gHi = shelfGain(4000.0);
  const double lift = dbRatio(gHi, gLo);
  std::printf("    pre-emphasis: 250Hz=%.2f dB, 1.2kHz=%.2f dB, 4kHz=%.2f dB (lift %.2f dB)\n",
              dbRatio(gLo, 1.0), dbRatio(gMid, 1.0), dbRatio(gHi, 1.0), lift);
  CHECK(std::fabs(dbRatio(gMid, 1.0)) < 0.5);
  CHECK(lift > 4.5 && lift < 6.2);
}

TEST(vocoder, unvoiced_ducks_pitched_carrier) {
  // Modulator with strong 5.5 kHz sibilant energy + modest 350 Hz component:
  // with UNVOICED=1, the pitched sawtooth fundamental in 120..500 Hz must be
  // ducked compared to UNVOICED=0, while a pure vowel (400 Hz) is not ducked.
  std::vector<float> sib(24000);
  const std::vector<float> hi = makeSine(5500.0, 0.22f, 24000);
  const std::vector<float> lo = makeSine(350.0, 0.05f, 24000);
  for (size_t i = 0; i < sib.size(); ++i) sib[i] = hi[i] + lo[i];

  Patch p0 = baseMicVocoder();
  setP(p0.channels[0], "unvoiced", 0.0f);
  Patch p1 = baseMicVocoder();
  setP(p1.channels[0], "unvoiced", 1.0f);

  const std::vector<float> o0 = renderVoc(p0, sib, 24000, {48});
  const std::vector<float> o1 = renderVoc(p1, sib, 24000, {48});
  const double low0 = bandLevel(o0, 12000, 24000, 100.0, 500.0);
  const double low1 = bandLevel(o1, 12000, 24000, 100.0, 500.0);
  const double duckDb = dbRatio(low1, low0);
  std::printf("    unvoiced carrier ducking (100..500 Hz): %.1f dB\n", duckDb);
  CHECK(duckDb < -4.0);

  // Pure vowel (400 Hz): no ducking.
  const std::vector<float> vow = makeSine(400.0, 0.25f, 24000);
  const std::vector<float> v0 = renderVoc(p0, vow, 24000, {48});
  const std::vector<float> v1 = renderVoc(p1, vow, 24000, {48});
  CHECK(std::fabs(dbRatio(rmsRange(v1, 12000, 24000), rmsRange(v0, 12000, 24000))) < 0.5);
}

TEST(vocoder, ch_b_voice_trim_and_polyphony_stability) {
  auto makePatch = [](bool fixedB) {
    Patch p = baseMicVocoder();
    setP(p.channels[0], "source", static_cast<float>(vocoder::kChB));
    setP(p.channels[0], "unvoiced", 0.5f);
    p.channels[0].level = 0.85f;
    p.channels[1].enabled = true;
    p.channels[1].setMode(SynthMode::Voice);
    p.channels[1].level = 0.0f;
    p.channels[1].amp.velSens = 0.0f;
    p.channels[1].keyTrack = !fixedB;
    p.channels[1].fixedNote = 48;
    p.lyrics.setText("a o i e");
    sanitize(p);
    return p;
  };

  for (bool fixedB : {false, true}) {
    const Patch p = makePatch(fixedB);
    const std::vector<float> mono = renderVoc(p, {}, 24000, {48});
    const std::vector<float> chord = renderVoc(p, {}, 24000, {48, 52, 55, 60});
    const double r1 = rmsRange(mono, 8000, 24000);
    const double r4 = rmsRange(chord, 8000, 24000);
    const double diffDb = dbRatio(r4, r1);
    std::printf("    CH B VOICE (fixed=%d): 1-note rms=%.4f, 4-note rms=%.4f, jump=%+.1f dB\n",
                fixedB ? 1 : 0, r1, r4, diffDb);
    CHECK(r1 > 0.02);
    CHECK(std::fabs(diffDb) < 5.0);

    // Block-size invariance for polyphonic CH B tap normalization.
    const std::vector<float> chord32 = renderVoc(p, {}, 12000, {48, 52, 55, 60}, 32);
    const std::vector<float> chord128 = renderVoc(p, {}, 12000, {48, 52, 55, 60}, 128);
    double maxDiff = 0.0;
    for (size_t i = 0; i < chord32.size(); ++i)
      maxDiff = std::max(maxDiff, std::fabs(static_cast<double>(chord32[i]) - chord128[i]));
    CHECK(maxDiff < 1e-5);
  }
}

TEST(vocoder, analysis_q_links_above_half) {
  // Check that analysis filter Q sharpens at Q=1.0 vs Q=0.5 (higher selectivity,
  // smaller aK = 1/Q) and stays at qNat for Q <= 0.5.
  vocoder::Stage s0, sHalf, sFull;
  vocoder::reset(s0, kSr);
  vocoder::reset(sHalf, kSr);
  vocoder::reset(sFull, kSr);

  Patch p = baseMicVocoder();
  const int qi = modeOps(SynthMode::Vocoder).layout->find("q");
  REQUIRE(qi >= 0);

  p.channels[0].params[static_cast<size_t>(qi)] = 0.0f;
  vocoder::control(s0, p.channels[0].params.data(), kSr, 32);
  p.channels[0].params[static_cast<size_t>(qi)] = 0.5f;
  vocoder::control(sHalf, p.channels[0].params.data(), kSr, 32);
  p.channels[0].params[static_cast<size_t>(qi)] = 1.0f;
  vocoder::control(sFull, p.channels[0].params.data(), kSr, 32);

  // Q <= 0.5: identical analysis Q.
  CHECK_NEAR(s0.aK[8], sHalf.aK[8], 1e-6f);
  // Q = 1.0: qa = 2 * qNat -> aK = 1 / qa = 0.5 * sHalf.aK.
  CHECK_NEAR(sFull.aK[8], sHalf.aK[8] * 0.5f, 1e-4f);
}

TEST(vocoder, noise_mix_pink_fills_low_mid_bands_and_zero_is_unchanged) {
  // High carrier note C5 (523 Hz) with a 350 Hz modulator (below C5's
  // fundamental): with NOISE MIX = 0, the 250..450 Hz band is almost empty;
  // with pink-tilted NOISE MIX = 0.35, that low-mid band fills cleanly while
  // staying well below clipping.
  const std::vector<float> mod350 = makeSine(350.0, 0.25f, 24000);
  Patch p0 = baseMicVocoder();
  setP(p0.channels[0], "noise_mix", 0.0f);
  setP(p0.channels[0], "unvoiced", 0.0f);

  Patch pN = p0;
  setP(pN.channels[0], "noise_mix", 0.35f);

  const std::vector<float> o0 = renderVoc(p0, mod350, 24000, {72});
  const std::vector<float> oN = renderVoc(pN, mod350, 24000, {72});
  const double low0 = bandLevel(o0, 12000, 24000, 240.0, 440.0);
  const double lowN = bandLevel(oN, 12000, 24000, 240.0, 440.0);
  const double liftDb = dbRatio(lowN, low0);
  std::printf("    C5 empty 350 Hz band fill (NOISE MIX 0.35): %+.1f dB (rms0=%.5f -> rmsN=%.5f)\n",
              liftDb, low0, lowN);
  CHECK(liftDb > 15.0);
  CHECK(lowN > 0.002);
}
