// v0.99.13: per-channel Key Split, Velocity Split, and Fixed Pitch (Key Track).
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "core/amp_params.h"
#include "core/engine.h"
#include "core/patch.h"
#include "offline_render.h"
#include "patch_card.h"
#include "patch_json.h"
#include "score.h"
#include "test.h"
#include "channel.h"
#include "gfx/font.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;
constexpr float kSine = 3.0f;

Patch sineChannelPatch() {
  Patch p = makeInitPatch();
  p.channels[0].setParam("main_wave", kSine);
  p.channels[0].amp.velSens = 0.0f;
  p.channels[0].amp.env = envAdsr(1.0f, 10.0f, 1.0f, 20.0f);
  p.channels[0].level = 0.8f;
  p.voice.voices = 8;
  sanitize(p);
  return p;
}

void runMs(Engine& e, double ms, std::vector<float>* outL = nullptr, std::vector<float>* outR = nullptr) {
  const int total = static_cast<int>(std::lround(ms * kSr / 1000.0));
  std::vector<float> l(128), r(128);
  int done = 0;
  while (done < total) {
    const int n = std::min(128, total - done);
    e.process(l.data(), r.data(), n);
    if (outL) outL->insert(outL->end(), l.begin(), l.begin() + n);
    if (outR) outR->insert(outR->end(), r.begin(), r.begin() + n);
    done += n;
  }
}

float rmsRange(const std::vector<float>& x, size_t a, size_t b) {
  b = std::min(b, x.size());
  if (a >= b) return 0.0f;
  double s = 0.0;
  for (size_t i = a; i < b; ++i) s += static_cast<double>(x[i]) * x[i];
  return static_cast<float>(std::sqrt(s / static_cast<double>(b - a)));
}

double estimateFreqHz(const std::vector<float>& x, size_t a, size_t b) {
  b = std::min(b, x.size());
  int crossings = 0;
  size_t first = 0, last = 0;
  for (size_t i = a + 1; i < b; ++i) {
    if (x[i - 1] <= 0.0f && x[i] > 0.0f) {
      if (crossings == 0) first = i;
      last = i;
      ++crossings;
    }
  }
  if (crossings < 2 || last <= first) return 0.0;
  return static_cast<double>(crossings - 1) * kSr / static_cast<double>(last - first);
}

}  // namespace

TEST(split, key_gain_and_equal_power_crossfade) {
  ChannelPatch a, b;
  // Default full range stays 1.0 everywhere.
  for (int n = 0; n < 128; ++n) CHECK_NEAR(channelKeyGain(a, n), 1.0f, 1e-6f);

  // Domain edge exemption: keyLow == 0 does not fade at 0; keyHigh == 127 does not fade at 127.
  a.keyLow = 0;
  a.keyHigh = 65;
  a.keyFadeLo = 12;
  a.keyFadeHi = 6;
  b.keyLow = 60;
  b.keyHigh = 127;
  b.keyFadeLo = 6;
  b.keyFadeHi = 12;
  CHECK_NEAR(channelKeyGain(a, 0), 1.0f, 1e-6f);
  CHECK_NEAR(channelKeyGain(a, 59), 1.0f, 1e-6f);
  CHECK_NEAR(channelKeyGain(a, 66), 0.0f, 1e-6f);
  CHECK_NEAR(channelKeyGain(b, 59), 0.0f, 1e-6f);
  CHECK_NEAR(channelKeyGain(b, 66), 1.0f, 1e-6f);
  CHECK_NEAR(channelKeyGain(b, 127), 1.0f, 1e-6f);

  // Complementary inward equal-power crossfade across notes 60..65: gA^2 + gB^2 == 1.
  float prevA = 2.0f, prevB = -1.0f;
  for (int n = 60; n <= 65; ++n) {
    const float ga = channelKeyGain(a, n);
    const float gb = channelKeyGain(b, n);
    CHECK(ga > 0.0f && ga < 1.0f);
    CHECK(gb > 0.0f && gb < 1.0f);
    CHECK(ga < prevA);
    CHECK(gb > prevB);
    CHECK_NEAR(ga * ga + gb * gb, 1.0f, 1e-5f);
    prevA = ga;
    prevB = gb;
  }

  // Single-key zone still sounds even with fade > 0.
  ChannelPatch single;
  single.keyLow = 60;
  single.keyHigh = 60;
  single.keyFadeLo = 6;
  single.keyFadeHi = 6;
  CHECK(channelKeyGain(single, 60) > 0.01f);
  CHECK_NEAR(channelKeyGain(single, 59), 0.0f, 1e-6f);
  CHECK_NEAR(channelKeyGain(single, 61), 0.0f, 1e-6f);

  // Audio verification: CH A panned hard left, CH B panned hard right across crossfade 60..65.
  Patch p = sineChannelPatch();
  p.channels[0].pan = -1.0f;
  p.channels[0].keyLow = 0;
  p.channels[0].keyHigh = 65;
  p.channels[0].keyFadeHi = 6;
  p.channels[1] = p.channels[0];
  p.channels[1].enabled = true;
  p.channels[1].pan = 1.0f;
  p.channels[1].keyLow = 60;
  p.channels[1].keyHigh = 127;
  p.channels[1].keyFadeLo = 6;
  p.channels[1].keyFadeHi = 0;
  sanitize(p);

  float refPower = 0.0f;
  float lastL = 2.0f, lastR = -1.0f;
  for (int n = 59; n <= 66; ++n) {
    Engine e;
    e.prepare(kSr, 128);
    e.setPatch(p);
    runMs(e, 5.0);
    e.postEvent(Event::noteOn(n, 0.8f));
    std::vector<float> L, R;
    runMs(e, 80.0, &L, &R);
    const float rl = rmsRange(L, 960, L.size());
    const float rr = rmsRange(R, 960, R.size());
    const float pwr = rl * rl + rr * rr;
    if (n == 59) {
      CHECK(rl > 0.05f && rr < 1e-5f);
      refPower = pwr;
    } else if (n == 66) {
      CHECK(rr > 0.05f && rl < 1e-5f);
    } else {
      CHECK(rl < lastL);
      CHECK(rr > lastR);
      CHECK_NEAR(pwr / refPower, 1.0f, 0.06f);
    }
    lastL = rl;
    lastR = rr;
  }
}

TEST(split, velocity_split_and_crossfade) {
  Patch p = sineChannelPatch();
  p.channels[0].pan = -1.0f;
  p.channels[0].velLow = 1;
  p.channels[0].velHigh = 80;
  p.channels[0].velFadeHi = 20;
  p.channels[1] = p.channels[0];
  p.channels[1].enabled = true;
  p.channels[1].pan = 1.0f;
  p.channels[1].velLow = 61;
  p.channels[1].velHigh = 127;
  p.channels[1].velFadeLo = 20;
  p.channels[1].velFadeHi = 0;
  sanitize(p);

  // Complementary equal-power across velocities 61..80.
  for (int v = 61; v <= 80; ++v) {
    const float ga = channelVelGain(p.channels[0], v);
    const float gb = channelVelGain(p.channels[1], v);
    CHECK_NEAR(ga * ga + gb * gb, 1.0f, 1e-5f);
  }

  auto measure = [&](float vel, float& rl, float& rr) {
    Engine e;
    e.prepare(kSr, 128);
    e.setPatch(p);
    runMs(e, 5.0);
    e.postEvent(Event::noteOn(60, vel));
    std::vector<float> L, R;
    runMs(e, 60.0, &L, &R);
    rl = rmsRange(L, 960, L.size());
    rr = rmsRange(R, 960, R.size());
  };

  float rl = 0.0f, rr = 0.0f;
  measure(40.0f / 127.0f, rl, rr);  // soft: CH A only
  CHECK(rl > 0.05f && rr < 1e-5f);
  measure(70.0f / 127.0f, rl, rr);  // overlap: both CH A & CH B
  CHECK(rl > 0.03f && rr > 0.03f);
  measure(110.0f / 127.0f, rl, rr);  // hard: CH B only
  CHECK(rl < 1e-5f && rr > 0.05f);
}

TEST(split, dead_zone_does_not_steal_voices_or_advance_lyrics) {
  // CH A = VOICE (60..72) with lyrics, CH B = VA (36..59), CH C = VA (73..84).
  // Notes < 36 or > 84 (or velocity outside 40..127) are outside ALL 3 channels.
  Patch p = sineChannelPatch();
  p.voice.voices = 2;
  p.lyrics.setText("a i u e o");
  p.channels[0].setMode(SynthMode::Voice);
  p.channels[0].enabled = true;
  p.channels[0].keyLow = 60;
  p.channels[0].keyHigh = 72;
  p.channels[0].velLow = 40;
  p.channels[0].velHigh = 127;
  p.channels[0].amp.env = envAdsr(1.0f, 10.0f, 1.0f, 40.0f);

  p.channels[1] = sineChannelPatch().channels[0];
  p.channels[1].enabled = true;
  p.channels[1].keyLow = 36;
  p.channels[1].keyHigh = 59;
  p.channels[1].velLow = 40;
  p.channels[1].velHigh = 127;

  p.channels[2] = sineChannelPatch().channels[0];
  p.channels[2].enabled = true;
  p.channels[2].keyLow = 73;
  p.channels[2].keyHigh = 84;
  p.channels[2].velLow = 40;
  p.channels[2].velHigh = 127;
  sanitize(p);

  Engine e;
  e.prepare(kSr, 128);
  e.setPatch(p);
  runMs(e, 10.0);

  // Fill both voices: note 64 (VOICE) and note 48 (VA).
  e.postEvent(Event::noteOn(64, 0.8f));
  runMs(e, 100.0);
  CHECK_EQ(e.stats().lyricAdvances, 1u);
  CHECK_EQ(e.stats().lyricSyllable, 0);
  CHECK_EQ(e.stats().steals, 0u);

  // Playing note 48 (CH B VA only, outside VOICE CH A) must NOT advance lyrics.
  e.postEvent(Event::noteOn(48, 0.8f));
  runMs(e, 100.0);
  CHECK_EQ(e.stats().lyricAdvances, 1u);
  CHECK_EQ(e.stats().lyricSyllable, 0);
  CHECK_EQ(e.stats().steals, 0u);

  // Measure held sound before dead-zone notes.
  std::vector<float> preL, preR;
  runMs(e, 50.0, &preL, &preR);
  const float preRms = rmsRange(preL, 0, preL.size());
  CHECK(preRms > 0.02f);

  // Play multiple dead-zone notes (below all 3, above all 3, and below velLow).
  e.postEvent(Event::noteOn(20, 0.8f));
  runMs(e, 20.0);
  e.postEvent(Event::noteOn(100, 0.8f));
  runMs(e, 20.0);
  e.postEvent(Event::noteOn(65, 10.0f / 127.0f));  // velocity below 40 (different key so held 64 is untouched)
  runMs(e, 20.0);

  // Neither voice was stolen, sounding notes kept ringing, lyrics did not advance.
  CHECK_EQ(e.stats().steals, 0u);
  CHECK_EQ(e.stats().lyricAdvances, 1u);
  CHECK_EQ(e.stats().lyricSyllable, 0);
  CHECK(e.display().noteSounding(64));
  CHECK(e.display().noteSounding(48));
  CHECK(!e.display().noteSounding(20));
  CHECK(!e.display().noteSounding(100));

  std::vector<float> postL, postR;
  runMs(e, 50.0, &postL, &postR);
  CHECK(rmsRange(postL, 0, postL.size()) > preRms * 0.5f);

  // Releasing dead-zone notes must also leave held notes untouched.
  e.postEvent(Event::noteOff(20));
  e.postEvent(Event::noteOff(100));
  runMs(e, 30.0);
  CHECK(e.display().noteSounding(64));
  CHECK(e.display().noteSounding(48));

  // Playing another in-range VOICE note (67) advances lyrics to syllable 1.
  e.postEvent(Event::noteOff(48));
  runMs(e, 100.0);
  e.postEvent(Event::noteOn(67, 0.8f));
  runMs(e, 80.0);
  CHECK_EQ(e.stats().lyricAdvances, 2u);
  CHECK_EQ(e.stats().lyricSyllable, 1);
}

TEST(split, mono_legato_crosses_split_boundary) {
  Patch p = sineChannelPatch();
  p.voice.voices = 1;
  p.voice.monoMode = MonoMode::Legato;
  p.channels[0].pan = -1.0f;
  p.channels[0].keyLow = 0;
  p.channels[0].keyHigh = 59;
  p.channels[1] = p.channels[0];
  p.channels[1].enabled = true;
  p.channels[1].pan = 1.0f;
  p.channels[1].keyLow = 60;
  p.channels[1].keyHigh = 127;
  sanitize(p);

  Engine e;
  e.prepare(kSr, 128);
  e.setPatch(p);
  runMs(e, 5.0);

  // Hold C3 (CH A left).
  e.postEvent(Event::noteOn(48, 0.8f));
  std::vector<float> l1, r1;
  runMs(e, 60.0, &l1, &r1);
  CHECK(rmsRange(l1, 960, l1.size()) > 0.05f);
  CHECK(rmsRange(r1, 960, r1.size()) < 1e-5f);

  // Legato press C5 (CH B right) while holding C3.
  e.postEvent(Event::noteOn(72, 0.8f));
  std::vector<float> l2, r2;
  runMs(e, 60.0, &l2, &r2);
  CHECK(rmsRange(l2, 960, l2.size()) < 1e-5f);
  CHECK(rmsRange(r2, 960, r2.size()) > 0.05f);

  // Release C5 -> legato returns to C3 (CH A left).
  e.postEvent(Event::noteOff(72));
  std::vector<float> l3, r3;
  runMs(e, 60.0, &l3, &r3);
  CHECK(rmsRange(l3, 960, l3.size()) > 0.05f);
  CHECK(rmsRange(r3, 960, r3.size()) < 1e-5f);
}

TEST(split, fixed_pitch_ignores_keys_transpose_and_bend_keeps_mod) {
  Patch p = sineChannelPatch();
  p.channels[0].keyTrack = false;
  p.channels[0].fixedNote = 69;  // A4 = 440 Hz
  p.channels[0].transpose = 12;  // ignored when keyTrack == false
  p.channels[0].fine = 0.0f;
  sanitize(p);

  auto playFreq = [&](int note, float bend) {
    Engine e;
    e.prepare(kSr, 128);
    e.setPatch(p);
    runMs(e, 5.0);
    if (bend != 0.0f) e.postEvent(Event::make(EventType::PitchBend, bend));
    e.postEvent(Event::noteOn(note, 0.8f));
    std::vector<float> L, R;
    runMs(e, 100.0, &L, &R);
    return estimateFreqHz(L, 960, L.size());
  };

  CHECK_NEAR(playFreq(48, 0.0f), 440.0, 3.0);
  CHECK_NEAR(playFreq(72, 0.0f), 440.0, 3.0);
  CHECK_NEAR(playFreq(60, 1.0f), 440.0, 3.0);  // pitch bend ignored

  // Matrix pitch mod (e.g., drum pitch envelope) still moves fixed pitch.
  p.envelopes[0] = envAdsr(0.5f, 10.0f, 1.0f, 10.0f);
  p.matrix[0] = {ModSource::Env1, ModDest::ChAPitch, 0.5f, ModSource::None, 1, 1};  // +12 st -> 880 Hz
  sanitize(p);
  CHECK_NEAR(playFreq(48, 0.0f), 880.0, 6.0);
}

TEST(split, json_and_card_compatibility) {
  // Default patch must omit all v0.99.13 keys.
  const std::string initJson = patchToJson(makeInitPatch());
  for (const char* k : {"key_low", "key_high", "key_fade_lo", "key_fade_hi", "vel_low", "vel_high",
                        "vel_fade_lo", "vel_fade_hi", "key_track", "fixed_note"}) {
    CHECK(initJson.find(k) == std::string::npos);
  }

  // Non-default split & fixed pitch round-trip through JSON and Patch Card (iTXt + QR).
  Patch p = makeInitPatch();
  ChannelPatch& c = p.channels[0];
  c.keyLow = 36;
  c.keyHigh = 72;
  c.keyFadeLo = 4;
  c.keyFadeHi = 8;
  c.velLow = 20;
  c.velHigh = 110;
  c.velFadeLo = 10;
  c.velFadeHi = 15;
  c.keyTrack = false;
  c.fixedNote = 48;
  sanitize(p);

  Patch q;
  const PatchIoResult jr = patchFromJson(patchToJson(p), q);
  REQUIRE(jr.ok);
  const ChannelPatch& qc = q.channels[0];
  CHECK_EQ(qc.keyLow, 36);
  CHECK_EQ(qc.keyHigh, 72);
  CHECK_EQ(qc.keyFadeLo, 4);
  CHECK_EQ(qc.keyFadeHi, 8);
  CHECK_EQ(qc.velLow, 20);
  CHECK_EQ(qc.velHigh, 110);
  CHECK_EQ(qc.velFadeLo, 10);
  CHECK_EQ(qc.velFadeHi, 15);
  CHECK(!qc.keyTrack);
  CHECK_EQ(qc.fixedNote, 48);

  // Patch card round-trip (compact QR JSON as well).
  const std::string compact = patchToCompactJson(p);
  CHECK(compact.find("\"key_low\"") != std::string::npos);
  CHECK(compact.find("\"key_track\"") != std::string::npos);
  Patch cOut;
  const PatchIoResult cr = patchFromCompactJson(compact, kCardFormat, cOut);
  REQUIRE(cr.ok);
  CHECK_EQ(cOut.channels[0].keyLow, 36);
  CHECK_EQ(cOut.channels[0].keyHigh, 72);
  CHECK_EQ(cOut.channels[0].keyFadeLo, 4);
  CHECK_EQ(cOut.channels[0].keyFadeHi, 8);
  CHECK_EQ(cOut.channels[0].velLow, 20);
  CHECK_EQ(cOut.channels[0].velHigh, 110);
  CHECK_EQ(cOut.channels[0].velFadeLo, 10);
  CHECK_EQ(cOut.channels[0].velFadeHi, 15);
  CHECK(!cOut.channels[0].keyTrack);
  CHECK_EQ(cOut.channels[0].fixedNote, 48);

  // Malformed negative values clamp cleanly instead of wrapping uint8_t.
  Patch bad;
  const PatchIoResult br = patchFromJson(
      R"({"format":3,"channels":[{"mode":"va","key_low":-5,"key_high":200,"key_fade_lo":99,"vel_low":0,"fixed_note":-1}]})",
      bad);
  REQUIRE(br.ok);
  CHECK_EQ(bad.channels[0].keyLow, 0);
  CHECK_EQ(bad.channels[0].keyHigh, 127);
  CHECK_EQ(bad.channels[0].keyFadeLo, 24);
  CHECK_EQ(bad.channels[0].velLow, 1);
  CHECK_EQ(bad.channels[0].fixedNote, 0);
}

TEST(split, live_event_and_ui_key_learn) {
  // Live ChanSplitSet event updates active patch cleanly.
  Patch p = sineChannelPatch();
  Engine e;
  e.prepare(kSr, 128);
  e.setPatch(p);
  runMs(e, 5.0);
  Event ev;
  ev.type = EventType::ChanSplitSet;
  ev.data = 0;
  ev.note = static_cast<uint8_t>(SplitParam::KeyLow);
  ev.value = 60.0f;
  e.postEvent(ev);
  runMs(e, 5.0);
  e.postEvent(Event::noteOn(48, 0.8f));  // below new keyLow 60 -> silent
  std::vector<float> L, R;
  runMs(e, 40.0, &L, &R);
  CHECK(rmsRange(L, 0, L.size()) < 1e-6f);

  // Device UI CH > AMP: SPLIT soft key + ENTER Key Learn.
  ui::Fonts fonts;
  ui::ChannelScreen chScr(fonts, nullptr);
  ui::KeyAction up;
  up.type = ui::KeyAction::Press;
  up.key = ui::Key::F;  // Up arrow wraps page 0 -> 3 (AMP)
  chScr.handle(0, up);
  CHECK_EQ(chScr.state(0).page, 3);
  ui::KeyAction press;
  press.type = ui::KeyAction::Press;
  press.key = ui::Key::K6;
  chScr.softKey(0, 2, press);  // SPLIT soft key -> jumps to KEY LO
  ui::KeyAction enter;
  enter.type = ui::KeyAction::Press;
  enter.key = ui::Key::Enter;
  chScr.handle(0, enter);
  CHECK(chScr.splitLearning());
  CHECK(chScr.learnSplitNote(64));
  CHECK(!chScr.splitLearning());
  CHECK_EQ(chScr.patch().channels[0].keyLow, 64);
}
