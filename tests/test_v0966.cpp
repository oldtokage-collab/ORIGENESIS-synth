// v0.96.6: the sample levels from a table of taps (bit for bit as before),
// patches prepared in the background, the VOCODER's breath detector judged
// against the modulator's own vowels and its noise low-passed at 5.5 kHz.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "core/dsp_util.h"
#include "core/engine.h"
#include "core/patch.h"
#include "core/resources.h"
#include "modes/mode.h"
#include "modes/vocoder.h"
#include "patch_json.h"
#include "resource_loader.h"
#include "synth.h"
#include "test.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;

// The windowed sinc of v0.96.5, every tap computed: the reference.
std::vector<float> resampleTapByTap(const std::vector<float>& in, double inRate, double outRate) {
  const double ratio = outRate / inRate;
  const double fc = 0.5 * std::min(1.0, ratio) * 0.92;
  const double half = 16 / (2.0 * fc);
  const size_t outLen = static_cast<size_t>(std::llround(static_cast<double>(in.size()) * ratio));
  std::vector<float> out(outLen, 0.0f);
  const int64_t n = static_cast<int64_t>(in.size());
  for (size_t o = 0; o < outLen; ++o) {
    const double t = static_cast<double>(o) / ratio;
    const int64_t k0 = static_cast<int64_t>(std::ceil(t - half));
    const int64_t k1 = static_cast<int64_t>(std::floor(t + half));
    double acc = 0.0;
    for (int64_t k = std::max<int64_t>(k0, 0); k <= std::min<int64_t>(k1, n - 1); ++k) {
      const double x = t - static_cast<double>(k);
      const double s = std::fabs(x) < 1e-12 ? 2.0 * fc : std::sin(2.0 * kPi * fc * x) / (kPi * x);
      const double w = 0.42 + 0.5 * std::cos(kPi * x / half) + 0.08 * std::cos(2.0 * kPi * x / half);
      acc += in[static_cast<size_t>(k)] * s * w;
    }
    out[o] = static_cast<float>(acc);
  }
  return out;
}

void render(Engine& e, int n, std::vector<float>* out = nullptr) {
  std::vector<float> l(128), r(128);
  while (n > 0) {
    const int m = std::min(n, 128);
    e.process(l.data(), r.data(), m);
    if (out) out->insert(out->end(), l.begin(), l.begin() + m);
    n -= m;
  }
}

double rmsOf(const std::vector<float>& x, size_t from, size_t to) {
  double s = 0.0;
  to = std::min(to, x.size());
  for (size_t i = from; i < to; ++i) s += static_cast<double>(x[i]) * x[i];
  return to > from ? std::sqrt(s / static_cast<double>(to - from)) : 0.0;
}

// The robot choir of v0.96.4 (VOICE on B singing "o ri je ne shi su",
// VOCODER on A listening to it), B silenced, one chord a syllable.
std::vector<float> choir(float unvoiced, const char* lyrics) {
  Patch p;
  if (!loadPatchFile(std::string(OG_SOURCE_DIR) + "/assets/patches/v0.96.4/vocoder_choir.json", p).ok) return {};
  p.channels[1].level = 0.0f;
  const int u = modeOps(SynthMode::Vocoder).layout->find("unvoiced");
  if (u < 0) return {};
  p.channels[0].params[static_cast<size_t>(u)] = unvoiced;
  p.lyrics.setText(lyrics);
  Engine e;
  e.prepare(kSr);
  std::vector<float> out;
  if (!e.setPatch(p)) return out;
  const int step = static_cast<int>(0.75 * kSr);
  for (int s = 0; s < 6; ++s) {
    for (int note : {48, 52, 55}) e.postEvent(Event::noteOn(note, 1.0f));
    render(e, step - 2400, &out);
    for (int note : {48, 52, 55}) e.postEvent(Event::noteOff(note));
    render(e, 2400, &out);
  }
  return out;
}

}  // namespace

TEST(resample, halving_table_is_bit_identical) {
  // The 2:1 halving of the sample levels and an up / down conversion of
  // other ratios (a mix of table and tap-by-tap outputs).
  Rng rng(11);
  std::vector<float> x(20000);
  for (size_t i = 0; i < x.size(); ++i) x[i] = 0.5f * std::sin(0.013f * static_cast<float>(i)) + 0.2f * rng.bi();
  for (const auto& rates : {std::pair<double, double>{2.0, 1.0}, {48000.0, 44100.0}, {44100.0, 48000.0}, {24000.0, 48000.0}}) {
    const std::vector<float> a = resample(x, rates.first, rates.second), b = resampleTapByTap(x, rates.first, rates.second);
    REQUIRE(a.size() == b.size());
    CHECK(std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0);
  }
}

TEST(ui, patch_prepared_in_the_background) {
  // 09 Tape Flute (twelve tapes) asked for from the screens: the old patch
  // keeps sounding while the tapes are prepared on another thread.
  Engine e;
  e.prepare(kSr);
  ui::Synth s(e);
  REQUIRE(s.scanData(OG_TEST_DATA_DIR) == 19);
  REQUIRE(s.selectPatch(0));  // 01 VA Warm Pad
  render(e, 4800);
  s.noteOn(60, 0.8f);
  render(e, 9600);
  std::string err;
  REQUIRE(s.requestPatch(8, &err));
  CHECK(err.empty());
  CHECK(s.loading());
  CHECK(s.patchIndex() == 0 && s.pendingIndex() == 8);
  // Audio goes on (the UI thread here plays the audio thread's part).
  std::vector<float> during;
  const auto start = std::chrono::steady_clock::now();
  while (s.loading() && std::chrono::steady_clock::now() - start < std::chrono::seconds(60)) {
    render(e, 256, &during);
    std::string w;
    if (!s.pollLoad(&w)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  std::printf("    09 Tape Flute prepared in the background in %.0f ms, %zu samples played meanwhile\n",
              std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(), during.size());
  CHECK(!s.loading());
  CHECK(s.patchIndex() == 8);
  CHECK(s.patchName() == "09 Tape Flute");
  CHECK(rmsOf(during, 0, std::min<size_t>(during.size(), 4800)) > 0.003);  // the pad sounded on
  s.noteOff(60);
  render(e, 48000);
  s.noteOn(64, 0.8f);
  std::vector<float> flute;
  render(e, 24000, &flute);
  CHECK(rmsOf(flute, 4800, 24000) > 0.003);
  // Asked twice quickly: the second waits and wins; the first is thrown away.
  REQUIRE(s.requestPatch(1));
  REQUIRE(s.requestPatch(s.pendingIndex() + 1));
  CHECK(s.pendingIndex() == 2);
  s.waitLoad();
  CHECK(s.patchIndex() == 2);
}

TEST(vocoder, breath_found_in_the_voice_mode) {
  // v0.96.5: the VOICE mode's consonants never reached the 30 % of the
  // detector: UNVOICED 0 and 0.5 gave the same samples. Now "shi" / "su"
  // get noise; a phrase of vowels next to none (the first few ms of the
  // first note, while the narrow low bands still rise, are all it gets).
  auto added = [](const std::vector<float>& on, const std::vector<float>& off) {
    double d = 0.0, e = 0.0;
    for (size_t i = 0; i < on.size() && i < off.size(); ++i) {
      const double q = static_cast<double>(on[i]) - off[i];
      d += q * q;
      e += static_cast<double>(off[i]) * off[i];
    }
    return 10.0 * std::log10(d / e + 1e-30);  // dB against the sound without noise
  };
  const std::vector<float> words0 = choir(0.0f, "o ri je ne shi su"), words = choir(1.0f, "o ri je ne shi su");
  const std::vector<float> vowels0 = choir(0.0f, "a i u e o a"), vowels = choir(1.0f, "a i u e o a");
  REQUIRE(!words.empty() && words.size() == words0.size() && vowels.size() == vowels0.size());
  const double w = added(words, words0), v = added(vowels, vowels0);
  std::printf("    noise added (UNVOICED 1): words %.1f dB, vowels %.1f dB\n", w, v);
  CHECK(w > -45.0);
  CHECK(v < -65.0);
  CHECK(w - v > 25.0);
}

TEST(vocoder, breath_noise_stops_short_of_the_top) {
  // The UNVOICED noise goes through a 2nd order low pass at 5.5 kHz.
  vocoder::Stage st;
  vocoder::reset(st, kSr);
  // Feed the low pass a long white noise and read the response at 2 and 12 kHz.
  Rng rng(3);
  std::vector<float> y(1 << 15);
  float z1 = 0.0f, z2 = 0.0f;
  for (float& v : y) {
    const float w = rng.bi();
    const float o = st.nzB0 * w + z1;
    z1 = st.nzB1 * w - st.nzA1 * o + z2;
    z2 = st.nzB0 * w - st.nzA2 * o;
    v = o;
  }
  auto bin = [&](double hz) {
    double re = 0.0, im = 0.0;
    for (size_t i = 0; i < y.size(); ++i) {
      re += y[i] * std::cos(kTwoPi * hz * static_cast<double>(i) / kSr);
      im += y[i] * std::sin(kTwoPi * hz * static_cast<double>(i) / kSr);
    }
    return std::sqrt(re * re + im * im);
  };
  double lo = 0.0, hi = 0.0;
  for (double hz = 1500.0; hz <= 2500.0; hz += 50.0) lo += bin(hz);
  for (double hz = 11500.0; hz <= 12500.0; hz += 50.0) hi += bin(hz);
  std::printf("    noise at 12 kHz against 2 kHz: %.1f dB\n", 20.0 * std::log10(hi / lo));
  CHECK(20.0 * std::log10(hi / lo) < -12.0);
}
