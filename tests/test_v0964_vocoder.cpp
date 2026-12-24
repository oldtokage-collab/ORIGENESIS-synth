// v0.96.4 (SPEC 6.14, 19 #89): the VOCODER mode: the carrier per voice, the
// analysis / synthesis stage per channel, its modulator sources, FREEZE,
// GATE, UNVOICED, the slots after the synthesis, the estimate.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "app.h"
#include "core/dsp_util.h"
#include "core/engine.h"
#include "core/patch.h"
#include "core/resources.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "mod.h"
#include "modes/mode.h"
#include "modes/vocoder.h"
#include "patch_json.h"
#include "perform/chaos.h"
#include "proc/proc.h"
#include "synth.h"
#include "test.h"

using namespace og;
using og::ui::Key;

namespace {

constexpr double kSr = 48000.0;

void set(ChannelPatch& ch, const char* key, float v) {
  const int i = modeOps(ch.mode).layout->find(key);
  REQUIRE(i >= 0);
  ch.params[static_cast<size_t>(i)] = v;
}
void setSlot(ChannelPatch& ch, int slot, ProcType t, const char* key, float v) {
  if (ch.slots[slot].type != t) ch.slots[slot].setType(t);
  const int i = procOps(t).layout->find(key);
  REQUIRE(i >= 0);
  ch.slots[slot].params[static_cast<size_t>(i)] = v;
}

// Channel A: a VOCODER listening to the microphone, the gate open.
Patch micPatch() {
  Patch p;
  p.voice.voices = 8;
  ChannelPatch& ch = p.channels[0];
  ch.enabled = true;
  ch.setMode(SynthMode::Vocoder);
  set(ch, "gate", 0.0f);
  ch.amp.velSens = 0.0f;
  return p;
}

std::vector<float> sine(double hz, float amp, int n) {
  std::vector<float> x(static_cast<size_t>(n));
  for (int i = 0; i < n; ++i) x[static_cast<size_t>(i)] = amp * static_cast<float>(std::sin(kTwoPi * hz * i / kSr));
  return x;
}
std::vector<float> noise(float amp, int n, uint32_t seed = 7) {
  Rng r(seed);
  std::vector<float> x(static_cast<size_t>(n));
  for (float& v : x) v = amp * r.bi();
  return x;
}

struct Out {
  std::vector<float> l, r;
};

// Renders n more samples in blocks; `mic` is read from the engine's sample
// count on (silence beyond its end).
void run(Engine& e, const std::vector<float>& mic, int64_t& at, int n, Out& out, int block = 128) {
  std::vector<float> l(static_cast<size_t>(block)), r(static_cast<size_t>(block)), in(static_cast<size_t>(block));
  while (n > 0) {
    const int m = std::min(n, block);
    for (int i = 0; i < m; ++i) {
      const int64_t k = at + i;
      in[static_cast<size_t>(i)] = k < static_cast<int64_t>(mic.size()) ? mic[static_cast<size_t>(k)] : 0.0f;
    }
    e.process(l.data(), r.data(), m, in.data());
    out.l.insert(out.l.end(), l.begin(), l.begin() + m);
    out.r.insert(out.r.end(), r.begin(), r.begin() + m);
    at += m;
    n -= m;
  }
}

// One chord (or one note) held over the whole render.
Out hold(const Patch& p, const std::vector<float>& mic, int n, std::initializer_list<int> notes = {36},
         ResourceLoader* loader = nullptr, int block = 128) {
  Engine e;
  e.prepare(kSr);
  CHECK(e.setPatch(p, loader));
  for (int note : notes) e.postEvent(Event::noteOn(note, 1.0f));
  Out o;
  int64_t at = 0;
  run(e, mic, at, n, o, block);
  return o;
}

double rms(const std::vector<float>& x, size_t from, size_t to) {
  double s = 0.0;
  to = std::min(to, x.size());
  for (size_t i = from; i < to; ++i) s += static_cast<double>(x[i]) * x[i];
  return to > from ? std::sqrt(s / static_cast<double>(to - from)) : 0.0;
}
float peak(const std::vector<float>& x) {
  float p = 0.0f;
  for (float v : x) p = std::max(p, std::fabs(v));
  return p;
}
// Level of the band lo .. hi Hz (a sum of Goertzel bins every 20 Hz).
double band(const std::vector<float>& x, size_t from, size_t to, double lo, double hi) {
  double sum = 0.0;
  to = std::min(to, x.size());
  for (double hz = lo; hz <= hi; hz += 20.0) {
    double re = 0.0, im = 0.0;
    for (size_t i = from; i < to; ++i) {
      const double ph = kTwoPi * hz * static_cast<double>(i) / kSr;
      re += x[i] * std::cos(ph);
      im += x[i] * std::sin(ph);
    }
    sum += (re * re + im * im) / (static_cast<double>(to - from) * static_cast<double>(to - from));
  }
  return std::sqrt(sum);
}
double db(double a, double b) { return 20.0 * std::log10((a + 1e-12) / (b + 1e-12)); }

}  // namespace

TEST(vocoder, registered_with_its_targets) {
  CHECK_EQ(static_cast<int>(SynthMode::Vocoder), 12);
  const ModeOps& ops = modeOps(SynthMode::Vocoder);
  CHECK(std::string(ops.name) == "vocoder");
  const ParamLayout& l = *ops.layout;
  const char* const targets[7] = {"formant", "release_ms", "unvoiced", "q", "tilt", "input_gain", "noise_mix"};
  for (int k = 0; k < 7; ++k) CHECK_EQ(l.targets[static_cast<size_t>(k)], l.find(targets[k]));
  CHECK_EQ(l.targets[7], -1);
  CHECK_EQ(vocoder::bandCount(0.0f), 8);
  CHECK_EQ(vocoder::bandCount(3.0f), 20);
  CHECK_NEAR(vocoder::bandHz(0, 16, 120.0f, 8000.0f), 120.0f, 0.01f);
  CHECK_NEAR(vocoder::bandHz(15, 16, 120.0f, 8000.0f), 8000.0f, 1.0f);
}

TEST(vocoder, silent_without_a_modulator_or_without_a_key) {
  const std::vector<float> voice = sine(700.0, 0.25f, 48000);
  // No modulator: the carrier does not come through.
  CHECK(peak(hold(micPatch(), {}, 24000).l) < 1e-5f);
  // A modulator but no key: nothing, UNVOICED included.
  Patch p = micPatch();
  set(p.channels[0], "unvoiced", 1.0f);
  CHECK(peak(hold(p, noise(0.3f, 24000), 24000, {}).l) < 1e-6f);
  // Both: it speaks; mono, in the centre.
  const Out o = hold(micPatch(), voice, 24000);
  CHECK(rms(o.l, 12000, 24000) > 0.02 * 0.631);  // v0.98.11.8: VOCODER trim -4 dB
  CHECK(o.l == o.r);
}

TEST(vocoder, bands_follow_the_modulator_and_formant_moves_them) {
  // A saw at C2 has harmonics everywhere; the output has them where the modulator is.
  for (int bands = 0; bands < 4; ++bands) {
    Patch p = micPatch();
    set(p.channels[0], "bands", static_cast<float>(bands));
    const Out low = hold(p, sine(500.0, 0.25f, 24000), 24000);
    const Out high = hold(p, sine(4000.0, 0.25f, 24000), 24000);
    const double ll = band(low.l, 12000, 24000, 300.0, 800.0), lh = band(low.l, 12000, 24000, 3000.0, 5000.0);
    const double hl = band(high.l, 12000, 24000, 300.0, 800.0), hh = band(high.l, 12000, 24000, 3000.0, 5000.0);
    std::printf("    %d bands: 500 Hz in -> %.1f dB low over high; 4 kHz in -> %.1f dB high over low\n",
                vocoder::bandCount(static_cast<float>(bands)), db(ll, lh), db(hh, hl));
    CHECK(db(ll, lh) > 20.0);
    CHECK(db(hh, hl) > 20.0);
  }
  // FORMANT +12: what was at 500 Hz comes out an octave higher.
  Patch p = micPatch();
  set(p.channels[0], "formant", 12.0f);
  const Out up = hold(p, sine(500.0, 0.25f, 24000), 24000);
  CHECK(db(band(up.l, 12000, 24000, 800.0, 1250.0), band(up.l, 12000, 24000, 300.0, 600.0)) > 10.0);
  set(p.channels[0], "formant", -12.0f);
  const Out down = hold(p, sine(1000.0, 0.25f, 24000), 24000);
  CHECK(db(band(down.l, 12000, 24000, 400.0, 620.0), band(down.l, 12000, 24000, 800.0, 1250.0)) > 10.0);
}

TEST(vocoder, level_over_bands_and_q) {
  // White noise at -12 dBFS peak into every band, a three-note saw chord: the
  // output stays within a few dB whatever BANDS and Q are, and never clips.
  const std::vector<float> mic = noise(0.25f, 48000);
  double lo = 1e9, hi = 0.0;
  float pk = 0.0f;
  for (int bands = 0; bands < 4; ++bands) {
    for (float q : {0.0f, 0.5f, 1.0f}) {
      Patch p = micPatch();
      set(p.channels[0], "bands", static_cast<float>(bands));
      set(p.channels[0], "q", q);
      const Out o = hold(p, mic, 48000, {48, 55, 60});
      const double r = rms(o.l, 24000, 48000);
      std::printf("    %2d bands, Q %.1f: rms %.3f peak %.3f\n", vocoder::bandCount(static_cast<float>(bands)), q, r,
                  peak(o.l));
      lo = std::min(lo, r);
      hi = std::max(hi, r);
      pk = std::max(pk, peak(o.l));
    }
  }
  CHECK(db(hi, lo) < 6.0);
  CHECK(lo > 0.02 * 0.631);  // v0.98.11.8: VOCODER trim -4 dB
  CHECK(pk < 1.0f);
}

TEST(vocoder, attack_release_freeze_and_gate) {
  // 0.5 s of modulator, then silence.
  const std::vector<float> mic = sine(700.0, 0.25f, 24000);
  auto tail = [&](float releaseMs, bool freeze) {
    Patch p = micPatch();
    set(p.channels[0], "release_ms", releaseMs);
    Engine e;
    e.prepare(kSr);
    CHECK(e.setPatch(p));
    e.postEvent(Event::noteOn(36, 1.0f));
    Out o;
    int64_t at = 0;
    run(e, mic, at, 19200, o);
    if (freeze) e.postEvent(Event::make(EventType::VocoderFreeze, 1.0f, 0, 0));
    run(e, mic, at, 4800 + 24000, o);
    if (freeze) {  // released: it follows the (silent) modulator again
      e.postEvent(Event::make(EventType::VocoderFreeze, 0.0f, 0, 127));
      run(e, mic, at, 24000, o);
    }
    return o;
  };
  const Out fast = tail(5.0f, false), slow = tail(500.0f, false), held = tail(5.0f, true);
  const double on = rms(fast.l, 12000, 24000);
  // 100 .. 150 ms after the modulator stopped.
  CHECK(db(rms(fast.l, 28800, 31200), on) < -40.0);
  CHECK(db(rms(slow.l, 28800, 31200), on) > -12.0);
  // FREEZE: the shape stays, half a second later as loud as before.
  CHECK(std::fabs(db(rms(held.l, 43200, 48000), on)) < 1.5);
  // GATE: a modulator at -60 dBFS is cut at GATE 0.5 (-45 dBFS), heard at 0.
  Patch p = micPatch();
  set(p.channels[0], "gate_auto", 0.0f);  // v0.98.2: the fixed GATE (AUTO follows a steady tone)
  const std::vector<float> quiet = sine(700.0, 0.001f, 24000);
  const double open = rms(hold(p, quiet, 24000).l, 12000, 24000);
  set(p.channels[0], "gate", 0.5f);
  const double shut = rms(hold(p, quiet, 24000).l, 12000, 24000);
  CHECK(open > 1e-5);
  CHECK(db(shut, open) < -40.0);
  // INPUT GAIN +24 dB lifts it over the gate.
  set(p.channels[0], "input_gain", 24.0f);
  CHECK(db(rms(hold(p, quiet, 24000).l, 12000, 24000), open) > 12.0);
}

TEST(vocoder, unvoiced_adds_noise_for_breath_only) {
  // A "vowel" (700 Hz) and an "s" (noise above 4 kHz: here a 6 kHz tone with noise).
  std::vector<float> s = sine(6000.0, 0.15f, 24000);
  const std::vector<float> nz = noise(0.05f, 24000);
  for (size_t i = 0; i < s.size(); ++i) s[i] += nz[i] * 0.2f;
  auto high = [&](const std::vector<float>& mic, float unvoiced) {
    Patch p = micPatch();
    set(p.channels[0], "unvoiced", unvoiced);
    const Out o = hold(p, mic, 24000);
    return band(o.l, 12000, 24000, 4500.0, 7500.0);
  };
  const double sOff = high(s, 0.0f), sOn = high(s, 1.0f);
  std::printf("    's': %.1f dB more above 4.5 kHz with UNVOICED 1\n", db(sOn, sOff));
  CHECK(db(sOn, sOff) > 6.0);
  const std::vector<float> vowel = sine(700.0, 0.25f, 24000);
  CHECK(std::fabs(db(high(vowel, 1.0f), high(vowel, 0.0f))) < 1.0);
}

TEST(vocoder, another_channel_or_a_sample_is_the_modulator) {
  // B: a VA saw two octaves up, heard too. A listens to it.
  auto patch = [](float bLevel, float source) {
    Patch p = micPatch();
    set(p.channels[0], "input_gain", -12.0f);  // far from the limiter
    set(p.channels[0], "source", source);
    ChannelPatch& b = p.channels[1];
    b.enabled = true;
    b.setMode(SynthMode::VA);
    b.transpose = 24;
    b.level = bLevel;
    b.amp.velSens = 0.0f;
    return p;
  };
  Patch alone = patch(0.8f, static_cast<float>(vocoder::kChB));
  alone.channels[0].enabled = false;
  const Out b = hold(alone, {}, 24000);
  const Out both = hold(patch(0.8f, static_cast<float>(vocoder::kChB)), {}, 24000);
  const Out muted = hold(patch(0.0f, static_cast<float>(vocoder::kChB)), {}, 24000);
  // LEVEL 0 on B silences B, not what A hears of it: A alone is "both minus B".
  CHECK(rms(muted.l, 12000, 24000) > 0.001);
  double diff = 0.0;
  for (size_t i = 0; i < muted.l.size(); ++i) diff = std::max(diff, static_cast<double>(std::fabs(both.l[i] - b.l[i] - muted.l[i])));
  CHECK(diff < 1e-5);
  // Its own channel, or a channel that is off: silence.
  CHECK(peak(hold(patch(0.8f, static_cast<float>(vocoder::kChA)), {}, 12000).l) <
        peak(b.l) * 1.001f);  // only B itself
  Patch off = patch(0.8f, static_cast<float>(vocoder::kChC));
  off.channels[1].enabled = false;
  CHECK(peak(hold(off, {}, 12000).l) < 1e-6f);

  // A sample: looped from the first note.
  class Loader : public ResourceLoader {
   public:
    AudioData audio;
    bool loadImage(const std::string&, ImageData&, std::string&) override { return false; }
    bool loadAudio(const std::string&, AudioData& out, std::string&) override {
      out = audio;
      return true;
    }
  } loader;
  loader.audio.sampleRate = kSr;
  loader.audio.channels = 1;
  loader.audio.samples = {noise(0.25f, 4800)};
  Patch p = micPatch();
  set(p.channels[0], "source", static_cast<float>(vocoder::kSample));
  p.samples[0].set("Samples/loop.wav");
  const Out smp = hold(p, {}, 24000, {36}, &loader);
  CHECK(rms(smp.l, 12000, 24000) > 0.004);  // beyond the sample's 0.1 s: it loops
}

TEST(vocoder, slots_run_once_after_the_synthesis) {
  // A low-pass at 300 Hz after the vocoder removes what a 4 kHz modulator lets through.
  Patch p = micPatch();
  const std::vector<float> mic = sine(4000.0, 0.25f, 24000);
  const double open = rms(hold(p, mic, 24000).l, 12000, 24000);
  setSlot(p.channels[0], 0, ProcType::Filter, "cutoff", 300.0f);
  const double shut = rms(hold(p, mic, 24000).l, 12000, 24000);
  CHECK(db(shut, open) < -20.0);
  // LEVEL and PAN come after it.
  p = micPatch();
  p.channels[0].pan = -1.0f;
  const Out left = hold(p, mic, 24000);
  CHECK(rms(left.l, 12000, 24000) > 0.02 * 0.631);  // v0.98.11.8: VOCODER trim -4 dB
  CHECK(peak(left.r) < 1e-4f);
  p.channels[0].level = 0.0f;
  CHECK(peak(hold(p, mic, 24000).l) < 1e-6f);
  // The estimate: the stage and the slots count once, the carrier per voice.
  Patch e = micPatch();
  e.voice.voices = 16;
  const VoiceEstimate plain = estimateVoices(e);
  setSlot(e.channels[0], 0, ProcType::Filter, "cutoff", 300.0f);
  const VoiceEstimate withSlot = estimateVoices(e);
  CHECK(withSlot.channelNs > plain.channelNs);
  CHECK_EQ(withSlot.voiceNs, plain.voiceNs);
  std::printf("    VOCODER voices (model, 48 kHz), BANDS 8 / 12 / 16 / 20:");
  float last = 0.0f;
  for (int b = 0; b < 4; ++b) {
    set(e.channels[0], "bands", static_cast<float>(b));
    const VoiceEstimate v = estimateVoices(e);
    CHECK(v.channelNs > last);
    last = v.channelNs;
    std::printf(" %d", v.fit);
    CHECK(v.fit >= 8);
  }
  std::printf("\n");
}

TEST(vocoder, global_sources_move_the_stage) {
  // The mod wheel on mode1 (FORMANT) with amount 1: +12 semitones.
  Patch p = micPatch();
  p.matrix[0].source = ModSource::ModWheel;
  p.matrix[0].dest = ModDest::AMode1;
  p.matrix[0].amount = 1.0f;
  const std::vector<float> mic = sine(500.0, 0.25f, 24000);
  auto ratio = [&](float wheel) {
    Engine e;
    e.prepare(kSr);
    CHECK(e.setPatch(p));
    e.postEvent(Event::make(EventType::ControlChange, wheel, 0, 1));
    e.postEvent(Event::noteOn(36, 1.0f));
    Out o;
    int64_t at = 0;
    run(e, mic, at, 24000, o);
    return db(band(o.l, 12000, 24000, 800.0, 1250.0), band(o.l, 12000, 24000, 300.0, 600.0));
  };
  CHECK(ratio(0.0f) < -10.0);
  CHECK(ratio(1.0f) > 10.0);
}

TEST(vocoder, block_size_does_not_change_the_sound) {
  // Everything at once: B as the modulator, a slot, an LFO on FORMANT, TILT
  // and the pan, unison, notes that start and stop.
  Patch p = micPatch();
  ChannelPatch& a = p.channels[0];
  set(a, "source", static_cast<float>(vocoder::kChB));
  set(a, "unison", 3.0f);
  set(a, "unvoiced", 0.8f);
  set(a, "noise_mix", 0.2f);
  setSlot(a, 1, ProcType::Filter, "cutoff", 2500.0f);
  ChannelPatch& b = p.channels[1];
  b.enabled = true;
  b.setMode(SynthMode::VA);
  b.transpose = 12;
  p.lfos[0].poly = false;
  p.lfos[0].rateHz = 3.0f;
  p.matrix[0] = ModSlot{};
  p.matrix[0].source = ModSource::Lfo1;
  p.matrix[0].dest = ModDest::AMode1;
  p.matrix[0].amount = 0.5f;
  p.matrix[1] = p.matrix[0];
  p.matrix[1].dest = ModDest::AMode5;
  p.matrix[2] = p.matrix[0];
  p.matrix[2].dest = ModDest::ChAPan;
  const std::vector<float> mic = noise(0.2f, 30000);
  auto render = [&](int block, float source) {
    Patch q = p;
    set(q.channels[0], "source", source);
    Engine e;
    e.prepare(kSr);
    CHECK(e.setPatch(q));
    Out o;
    int64_t at = 0;
    e.postEvent(Event::noteOn(40, 0.9f));
    run(e, mic, at, 7000, o, block);
    e.postEvent(Event::noteOn(47, 0.6f));
    run(e, mic, at, 9000, o, block);
    e.postEvent(Event::noteOff(40));
    e.postEvent(Event::make(EventType::VocoderFreeze, 1.0f, 0, 0));
    run(e, mic, at, 8000, o, block);
    return o;
  };
  for (float source : {static_cast<float>(vocoder::kChB), static_cast<float>(vocoder::kMic)}) {
    const Out x = render(128, source), y = render(37, source);
    CHECK(rms(x.l, 0, x.l.size()) > 0.005);
    CHECK(x.l == y.l);
    CHECK(x.r == y.r);
    CHECK(x.l != x.r);  // the pan moves
  }
}

TEST(vocoder, extremes_stay_finite_and_bounded) {
  // Loud modulator, +24 dB, the narrowest bands, 20 of them, FORMANT and TILT at their ends, 8 unison chords.
  for (float formant : {-12.0f, 12.0f}) {
    Patch p = micPatch();
    ChannelPatch& a = p.channels[0];
    set(a, "bands", 3.0f);
    set(a, "q", 1.0f);
    set(a, "input_gain", 24.0f);
    set(a, "formant", formant);
    set(a, "tilt", formant > 0.0f ? 1.0f : -1.0f);
    set(a, "range_lo", 1000.0f);
    set(a, "range_hi", 12000.0f);
    set(a, "attack_ms", 1.0f);
    set(a, "release_ms", 5.0f);
    set(a, "unison", 4.0f);
    set(a, "unvoiced", 1.0f);
    set(a, "noise_mix", 1.0f);
    const Out o = hold(p, noise(1.0f, 48000), 48000, {36, 43, 48, 52, 55, 60, 64, 67});
    bool finite = true;
    for (float v : o.l) finite = finite && std::isfinite(v);
    CHECK(finite);
    std::printf("    extremes (FORMANT %+.0f): peak %.2f after the limiter\n", formant, peak(o.l));
    CHECK(peak(o.l) <= 1.0f);
  }
}

TEST(vocoder, freeze_is_not_stored) {
  Patch p = micPatch();
  set(p.channels[0], "freeze", 1.0f);
  const std::string text = patchToJson(p);
  CHECK(text.find("freeze") == std::string::npos);
  CHECK(text.find("\"formant\"") != std::string::npos);
  // A file that has it anyway loads with FREEZE off.
  std::string with = text;
  const size_t at = with.find("\"formant\"");
  REQUIRE(at != std::string::npos);
  with.insert(at, "\"freeze\": 1, ");
  Patch q;
  REQUIRE(patchFromJson(with, q).ok);
  REQUIRE(q.channels[0].mode == SynthMode::Vocoder);
  CHECK_EQ(q.channels[0].params[static_cast<size_t>(vocoder::freezeParam())], 0.0f);
}

TEST(vocoder, chaos_pool_tiers) {
  const ChaosPoolItem* items = nullptr;
  const int n = chaosPool(static_cast<int>(SynthMode::Vocoder), &items);
  REQUIRE(n == 6);
  auto tier = [&](const char* key) {
    for (int i = 0; i < n; ++i)
      if (std::strcmp(items[i].key, key) == 0) return items[i].tier;
    return 0;
  };
  CHECK_EQ(tier("formant"), 1);
  CHECK_EQ(tier("q"), 2);
  CHECK_EQ(tier("release_ms"), 2);
  CHECK_EQ(tier("tilt"), 2);
  CHECK_EQ(tier("wave"), 3);
  CHECK_EQ(tier("bands"), 3);
}

TEST(vocoder, live_input_is_asked_for_only_when_used) {
  Patch p = micPatch();
  CHECK(usesLiveInput(p));
  set(p.channels[0], "source", static_cast<float>(vocoder::kSample));
  CHECK(!usesLiveInput(p));
  p.channels[1].enabled = true;
  p.channels[1].setMode(SynthMode::Granular);
  CHECK(!usesLiveInput(p));
  set(p.channels[1], "source", 1.0f);
  CHECK(usesLiveInput(p));
  p.channels[1].enabled = false;
  CHECK(!usesLiveInput(p));
}

// The screen ------------------------------------------------------------------

namespace {

ui::Fonts& fonts() {
  static ui::Fonts f;
  static bool once = false;
  if (!once) {
    once = true;
    f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts");
  }
  return f;
}

struct Rig {
  Engine engine;
  ui::Synth synth{engine};
  ui::App app{fonts(), &synth};
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  Rig() {
    engine.prepare(kSr);
    synth.useInitPatch();
  }
  void tap(Key k) {
    std::vector<ui::KeyAction> acts;
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    ms += 30.0;
    app.draw(canvas, ms);
  }
  void toMode(SynthMode m) {
    while (app.tab() != ui::Tab::A) tap(Key::Tab);
    if (app.channelScreen().state(0).focus != ui::ChannelScreen::Focus::Body) tap(Key::C);
    for (int i = 0; i < kSynthModeCount && a().mode != m; ++i) tap(Key::C);
  }
  const ChannelPatch& a() const { return synth.patch().channels[0]; }
  const ModSlot* routeTo(ModDest d) const {
    for (const ModSlot& m : synth.patch().matrix)
      if (m.source != ModSource::None && m.dest == d) return &m;
    return nullptr;
  }
};

}  // namespace

TEST(vocoder, mode_makes_and_removes_the_tilt_route) {
  Rig r;
  r.toMode(SynthMode::Vocoder);
  REQUIRE(r.a().mode == SynthMode::Vocoder);
  // MODAL's tilt X -> POSITION went on the way; tilt Y -> FORMANT (mode1) 0.5 came.
  CHECK(r.routeTo(ModDest::AMode4) == nullptr);
  REQUIRE(r.routeTo(ModDest::AMode1) != nullptr);
  CHECK(r.routeTo(ModDest::AMode1)->source == ModSource::ImuTiltY);
  CHECK_EQ(r.routeTo(ModDest::AMode1)->amount, 0.5f);
  CHECK(ui::modDestLabel(r.synth.patch(), ModDest::AMode1) == std::string("A FORMANT"));
  CHECK(ui::modDestLabel(r.synth.patch(), ModDest::AMode7) == std::string("A NOISE MIX"));
  r.tap(Key::Z);  // the mode shown before it (VOICE)
  CHECK(r.a().mode == SynthMode::Voice);
  CHECK(r.routeTo(ModDest::AMode1) == nullptr);
}

TEST(vocoder, screen_rows_and_soft_keys) {
  Rig r;
  r.toMode(SynthMode::Vocoder);
  ui::ChannelScreen& cs = r.app.channelScreen();
  using Row = ui::ChannelScreen::Row;
  const ParamLayout& lay = *modeOps(SynthMode::Vocoder).layout;
  auto cur = [&]() { return cs.rows(0)[static_cast<size_t>(cs.state(0).row)]; };
  auto has = [&](const char* key) {
    for (const Row& row : cs.rows(0))
      if (row.kind == Row::Param && row.index == lay.find(key)) return true;
    return false;
  };
  auto value = [&](const char* key) { return r.a().params[static_cast<size_t>(lay.find(key))]; };
  // MODE + 18 values (v0.98.2: AUTO GATE): no SAMPLE (SOURCE MIC), no USER WAVE (SAW), no DETUNE (UNISON 1).
  CHECK_EQ(static_cast<int>(cs.rows(0).size()), 19);
  CHECK(!has("sample") && !has("user_wave") && !has("detune") && has("shape") && has("freeze") && has("gate_auto"));
  const char* const labels[5] = {"SOURCE", "BANDS", "FORMANT", "WAVE", "FREEZE"};
  const Key soft[5] = {Key::K4, Key::K5, Key::K6, Key::K7, Key::K8};
  for (int i = 0; i < 5; ++i) CHECK(cs.softKeys(0)[static_cast<size_t>(i)].label == std::string(labels[i]));
  // SOURCE steps round and never to this channel (A): MIC, SAMPLE, CH B, CH C, MIC.
  CHECK_EQ(value("source"), static_cast<float>(vocoder::kMic));
  r.tap(soft[0]);
  CHECK_EQ(value("source"), static_cast<float>(vocoder::kSample));
  CHECK(has("sample"));
  r.tap(soft[0]);
  CHECK_EQ(value("source"), static_cast<float>(vocoder::kChB));
  r.tap(soft[0]);
  CHECK_EQ(value("source"), static_cast<float>(vocoder::kChC));
  r.tap(soft[0]);
  CHECK_EQ(value("source"), static_cast<float>(vocoder::kMic));
  // The row's arrows step over it too.
  r.tap(Key::C);
  r.tap(Key::C);
  CHECK_EQ(value("source"), static_cast<float>(vocoder::kChB));
  r.tap(Key::Z);
  CHECK_EQ(value("source"), static_cast<float>(vocoder::kSample));
  r.tap(Key::Z);
  r.tap(Key::Z);
  CHECK_EQ(value("source"), static_cast<float>(vocoder::kMic));
  // BANDS, FORMANT, WAVE go to their rows.
  const char* const keys[5] = {"source", "bands", "formant", "wave", "freeze"};
  for (int i = 1; i < 4; ++i) {
    r.tap(soft[i]);
    CHECK(cur().kind == Row::Param && cur().index == lay.find(keys[i]));
    CHECK(cs.softKeys(0)[static_cast<size_t>(i)].on);
  }
  // FREEZE toggles where it stands; its key is lit while the bands are held.
  CHECK(!cs.softKeys(0)[4].on);
  r.tap(soft[4]);
  CHECK_EQ(value("freeze"), 1.0f);
  CHECK(cs.softKeys(0)[4].on);
  CHECK(cur().index == lay.find("wave"));
  CHECK(ui::modeShortName(SynthMode::Vocoder) == std::string("VOCODER"));
  // The engine follows, and the screen draws with a sounding voice (the bars).
  r.synth.noteOn(60, 0.9f);
  std::vector<float> l(4800), rr(4800);
  r.engine.process(l.data(), rr.data(), 4800);
  r.app.draw(r.canvas, r.ms + 100.0);
  r.tap(soft[4]);
  CHECK_EQ(value("freeze"), 0.0f);
  // No microphone: the chip says so (drawn without trouble).
  cs.setMicState(-1);
  r.app.draw(r.canvas, r.ms + 200.0);
  CHECK(r.a().mode == SynthMode::Vocoder);
}
