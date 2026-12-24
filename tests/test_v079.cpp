// v0.79: VOICE mode (SPEC 6.10): registration, vowels (formant positions),
// SHIFT, BREATH, TENSE, level normalization, determinism; patch cards with
// newer content (unknown modes / parameters) and the defaults snapshot.
#include <cmath>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/dsp_util.h"
#include "core/patch.h"
#include "core/wavetable.h"
#include "modes/mode_render.h"
#include "patch_card.h"
#include "patch_json.h"
#include "test.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;

const ParamLayout& voiceLayout() { return *modeOps(SynthMode::Voice).layout; }

std::vector<float> renderVoice(std::initializer_list<std::pair<const char*, float>> set, double pitch,
                               double seconds = 1.0) {
  initDspTables();
  auto p = defaultModeParams(SynthMode::Voice);
  for (const auto& [k, v] : set) p[static_cast<size_t>(voiceLayout().find(k))] = v;
  PatchResources res;
  AudioData a;
  if (!renderModeNote(SynthMode::Voice, p.data(), res, pitch, seconds, kSr, a)) return {};
  return a.samples[0];
}

// Energy at frequency f (Goertzel) over the last 16384 samples.
double energyAt(const std::vector<float>& x, double f) {
  const size_t n = 16384, from = x.size() - n;
  const double w = 2.0 * 3.14159265358979 * f / kSr, c = 2.0 * std::cos(w);
  double s1 = 0.0, s2 = 0.0;
  for (size_t i = 0; i < n; ++i) {
    const double win = 0.5 - 0.5 * std::cos(2.0 * 3.14159265358979 * i / n);
    const double s0 = x[from + i] * win + c * s1 - s2;
    s2 = s1;
    s1 = s0;
  }
  return s1 * s1 + s2 * s2 - c * s1 * s2;
}

// Energy of the harmonics of f0 within [lo, hi].
double band(const std::vector<float>& x, double f0, double lo, double hi) {
  double e = 0.0;
  for (int k = 1; k * f0 <= hi; ++k)
    if (k * f0 >= lo) e += energyAt(x, k * f0);
  return e;
}

double rmsDb(const std::vector<float>& x, size_t from) {
  double e = 0.0;
  for (size_t i = from; i < x.size(); ++i) e += static_cast<double>(x[i]) * x[i];
  return 10.0 * std::log10(e / static_cast<double>(x.size() - from));
}

}  // namespace

TEST(voice, registration_and_targets) {
  CHECK(kSynthModeCount >= 9);
  CHECK(std::string(modeOps(SynthMode::Voice).name) == "voice");
  SynthMode m = SynthMode::VA;
  CHECK(synthModeFromName("voice", m) && m == SynthMode::Voice);
  const ParamLayout& l = voiceLayout();
  // Matrix targets (author decision): mode1 vowel, mode2 shift, mode3 breath, mode4 tense.
  CHECK(l.targets[0] == l.find("vowel") && l.targets[1] == l.find("shift"));
  CHECK(l.targets[2] == l.find("breath") && l.targets[3] == l.find("tense"));
  CHECK(l.targets[4] == -1);
  CHECK(l.params[l.find("vowel")].chaos && l.params[l.find("shift")].chaos);
}

TEST(voice, vowels_place_their_formants) {
  // C3: dense harmonics. Formant regions from the vowel table (SPEC 6.10).
  const double f0 = noteToHz(48.0);
  std::vector<std::vector<float>> v(5);
  for (int i = 0; i < 5; ++i) v[static_cast<size_t>(i)] = renderVoice({{"vowel", static_cast<float>(i)}, {"jitter", 0.0f}}, 48.0);
  auto e = [&](int vowel, double centre) { return band(v[static_cast<size_t>(vowel)], f0, centre * 0.85, centre * 1.15); };
  // F1: a (800) vs i (300).
  CHECK(e(0, 800) > 4.0 * e(1, 800));
  CHECK(e(1, 300) > 2.0 * e(0, 300));
  // F2: i (2300) vs o (850).
  CHECK(e(1, 2300) > 4.0 * e(4, 2300));
  CHECK(e(4, 850) > 4.0 * e(1, 850));
  // e (1900) between them.
  CHECK(e(3, 1900) > 2.0 * e(4, 1900));
  // Halfway between a and i: F1 moves down from 800 towards 300.
  const std::vector<float> ai = renderVoice({{"vowel", 0.5f}, {"jitter", 0.0f}}, 48.0);
  CHECK(band(ai, f0, 500, 600) > band(v[0], f0, 500, 600));
}

TEST(voice, shift_tense_breath) {
  const double f0 = noteToHz(48.0);
  const auto a = renderVoice({{"jitter", 0.0f}}, 48.0);
  const auto up = renderVoice({{"jitter", 0.0f}, {"shift", 12.0f}}, 48.0);
  // An octave up: F1 of "a" moves from 800 to 1600.
  CHECK(band(up, f0, 1400, 1800) > 3.0 * band(a, f0, 1400, 1800));
  CHECK(band(a, f0, 700, 900) > 3.0 * band(up, f0, 700, 900));
  // Tense: brighter (more energy above 3 kHz relative to below 1 kHz).
  const auto soft = renderVoice({{"jitter", 0.0f}, {"tense", 0.0f}}, 48.0);
  const auto tense = renderVoice({{"jitter", 0.0f}, {"tense", 1.0f}}, 48.0);
  auto tilt = [&](const std::vector<float>& x) { return band(x, f0, 3000, 5000) / band(x, f0, 100, 1000); };
  CHECK(tilt(tense) > 2.0 * tilt(soft));
  // Breath 1: a whisper - no harmonic lines (energy between harmonics as
  // high as on them), 6 dB quieter.
  const auto voiced = renderVoice({{"jitter", 0.0f}, {"breath", 0.0f}}, 48.0);
  const auto whisper = renderVoice({{"jitter", 0.0f}, {"breath", 1.0f}}, 48.0);
  auto harmonicity = [&](const std::vector<float>& x) {
    double on = 0.0, off = 0.0;
    for (int k = 2; k < 12; ++k) {
      on += energyAt(x, k * f0);
      off += energyAt(x, (k + 0.5) * f0);
    }
    return on / off;
  };
  CHECK(harmonicity(voiced) > 100.0);
  CHECK(harmonicity(whisper) < 4.0);
  CHECK_NEAR(rmsDb(voiced, 24000) - rmsDb(whisper, 24000), 6.0, 1.0);
}

TEST(voice, level_is_held_and_deterministic) {
  // Every vowel at every pitch settles at the same RMS (-12 dBFS); a voice
  // never exceeds the level by much at the start.
  for (double pitch : {36.0, 48.0, 60.0, 72.0, 84.0}) {
    for (int vowel = 0; vowel < 5; ++vowel) {
      const auto x = renderVoice({{"vowel", static_cast<float>(vowel)}}, pitch);
      CHECK_NEAR(rmsDb(x, 24000), -12.0, 1.0);
      double e = 0.0;
      for (size_t i = 0; i < 1440; ++i) e += static_cast<double>(x[i]) * x[i];
      CHECK(10.0 * std::log10(e / 1440.0) < -12.0 + 3.0);
    }
  }
  // Same note, same seed: the same samples (jitter is seeded).
  CHECK(renderVoice({{"jitter", 1.0f}}, 60.0, 0.3) == renderVoice({{"jitter", 1.0f}}, 60.0, 0.3));
  // Vibrato after its delay changes the sound, not before.
  const auto plain = renderVoice({{"jitter", 0.0f}}, 60.0, 0.6);
  const auto vib = renderVoice({{"jitter", 0.0f}, {"vib_depth", 100.0f}, {"vib_delay", 200.0f}}, 60.0, 0.6);
  CHECK(std::equal(plain.begin(), plain.begin() + 9000, vib.begin()));
  CHECK(!std::equal(plain.begin() + 19200, plain.end(), vib.begin() + 19200));
  // The glottal tables: soft to tense, all built.
  for (int i = 0; i < kGlottalWaveCount; ++i) CHECK(waveLibrary().glottal[static_cast<size_t>(i)].raw() != nullptr);
}

TEST(voice, cards_and_newer_content) {
  // A VOICE patch card reads back through its QR code (the snapshot of card
  // format 1 has the VOICE defaults).
  Patch p = makeInitPatch();
  p.channels[0].setMode(SynthMode::Voice);
  p.channels[0].setParam("vowel", 2.5f);
  p.channels[0].setParam("shift", -5.0f);
  p.setName("Robot voice");
  ImageData spec;
  spec.width = 8;
  spec.height = 128;
  spec.channels = 3;
  spec.pixels.assign(8 * 128 * 3, 0.2f);
  PatchCard card;
  REQUIRE(makePatchCard(p, spec, CardOptions{}, card));
  CardReadResult r = readPatchCardBytes(encodePatchCardPng(card, false));
  REQUIRE(r.ok);
  CHECK(r.source == CardSource::Qr);
  CHECK(patchToJson(r.patch) == patchToJson(p));

  // A newer version's card: an unknown mode in the chunk.
  nlohmann::json cj = nlohmann::json::parse(card.chunkText);
  cj["version"] = "9.9";
  cj["patch"]["channels"][0]["mode"] = 99;
  PatchCard newer = card;
  newer.chunkText = cj.dump();
  r = readPatchCardBytes(encodePatchCardPng(newer, true));
  CHECK(!r.ok && r.isCard && r.newer);
  CHECK(r.error.find("This card needs a newer version of ORIGENESIS (made with v9.9)") == 0);
  CHECK(r.error.find("channels[0].mode") != std::string::npos);
  // An unknown parameter.
  cj = nlohmann::json::parse(card.chunkText);
  cj["patch"]["channels"][0]["params"]["future_param"] = 1.0;
  newer.chunkText = cj.dump();
  r = readPatchCardBytes(encodePatchCardPng(newer, true));
  CHECK(!r.ok && r.newer);
  CHECK(r.error.find("channels[0].params.future_param") != std::string::npos);
  // An unknown key of the patch (a feature of a later version).
  cj = nlohmann::json::parse(card.chunkText);
  cj["patch"]["lyrics"] = "ko n ni chi wa";
  newer.chunkText = cj.dump();
  r = readPatchCardBytes(encodePatchCardPng(newer, true));
  CHECK(!r.ok && r.newer && r.error.find("lyrics") != std::string::npos);
  // The QR code path: a mode the snapshot does not know, and an unknown parameter.
  Patch out;
  PatchIoResult pr = patchFromCompactJson(R"({"format":3,"name":"x","channels":[{"enabled":true,"mode":42}]})", 1, out);
  CHECK(!pr.ok && pr.error.find("This card needs a newer version") == 0 && pr.error.find("synthesis mode 42") != std::string::npos);
  pr = patchFromCompactJson(R"({"format":3,"name":"x","channels":[{"enabled":true,"mode":8,"params":{"lyric_speed":2}}]})", 1, out);
  CHECK(!pr.ok && pr.error.find("lyric_speed") != std::string::npos);
}

TEST(voice, defaults_appended_to_the_snapshot) {
  // Adding defaults is append-only: format 1 without VOICE gets exactly
  // modes.8 added, nothing changed.
  nlohmann::json snap = nlohmann::json::parse(cardDefaultsSnapshot(kCardFormat));
  snap["modes"].erase("8");
  std::vector<std::string> added, changed;
  const std::string merged = appendCardDefaults(snap.dump(), added, changed);
  CHECK(changed.empty());
  REQUIRE(added.size() == 1);
  CHECK(added[0] == "modes.8");
  CHECK(nlohmann::json::parse(merged) == nlohmann::json::parse(cardDefaultsSnapshot(kCardFormat)));
  // A changed default is reported, not written over.
  snap = nlohmann::json::parse(cardDefaultsSnapshot(kCardFormat));
  snap["modes"]["8"]["breath"] = 0.5;
  added.clear();
  appendCardDefaults(snap.dump(), added, changed);
  REQUIRE(changed.size() == 1);
  CHECK(changed[0].find("modes.8.breath") == 0);
}
