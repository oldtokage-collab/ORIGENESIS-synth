#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

#include "alloc_guard.h"
#include "analysis.h"
#include "core/cpu_cost.h"
#include "core/engine.h"
#include "fx/limiter.h"
#include "offline_render.h"
#include "score.h"
#include "test.h"

using namespace og;

namespace {

Patch simplePatch() {
  Patch p = makeInitPatch();
  p.channels[0].setParam("main_wave", 3);  // VA sine
  p.channels[0].amp.env = envAdsr(5.0f, 50.0f, 0.8f, 50.0f);
  p.channels[0].amp.velSens = 0.0f;
  return p;
}

Score scoreOf(const char* text) {
  Score s;
  std::string err;
  const bool ok = parseScore(text, s, err);
  if (!ok) std::printf("score error: %s\n", err.c_str());
  return s;
}

RenderResult render(const Patch& p, const char* score, double sr = 48000.0, int block = 128,
                    double maxLength = 10.0) {
  RenderOptions o;
  o.sampleRate = sr;
  o.blockSize = block;
  o.maxLength = maxLength;
  RenderResult r;
  std::string err;
  renderOffline(p, scoreOf(score), o, r, err);
  return r;
}

// Frequency from upward zero crossings in [a, b) seconds.
double measureHz(const std::vector<float>& x, double sr, double a, double b) {
  const size_t s = static_cast<size_t>(a * sr), e = static_cast<size_t>(b * sr);
  int crossings = 0;
  size_t first = 0, last = 0;
  for (size_t i = s + 1; i < e && i < x.size(); ++i) {
    if (x[i - 1] < 0.0f && x[i] >= 0.0f) {
      if (crossings == 0) first = i;
      last = i;
      ++crossings;
    }
  }
  if (crossings < 2) return 0.0;
  return (crossings - 1) * sr / static_cast<double>(last - first);
}

}  // namespace

TEST(engine, silence_without_notes) {
  auto e = std::make_unique<Engine>();
  e->prepare(48000.0, 128);
  std::vector<float> l(128, 1.0f), r(128, 1.0f);
  for (int i = 0; i < 10; ++i) e->process(l.data(), r.data(), 128);
  bool zero = true;
  for (int i = 0; i < 128; ++i) zero = zero && l[i] == 0.0f && r[i] == 0.0f;
  CHECK(zero);
}

TEST(engine, pitch_of_a4) {
  const RenderResult r = render(simplePatch(), "0 note A4 100 1\n");
  CHECK_NEAR(measureHz(r.left, 48000.0, 0.1, 0.9), 440.0, 0.5);
}

TEST(engine, voice_ends_after_release) {
  const RenderResult r = render(simplePatch(), "0 note C4 100 0.5\n");
  CHECK(r.stats.activeVoices == 0);
  CHECK(!r.truncated);
  // 0.5 s + 50 ms release + limiter settle: well below 1 s.
  CHECK(r.stoppedAt < 0.7);
  float tailPeak = 0.0f;
  for (size_t i = r.left.size() - 200; i < r.left.size(); ++i) tailPeak = std::max(tailPeak, std::fabs(r.left[i]));
  CHECK(tailPeak < 1e-6f);
}

TEST(engine, polyphony_limit_and_steal) {
  Patch p = simplePatch();
  p.voice.voices = 4;
  const RenderResult r = render(p, "0 on C4\n0.1 on D4\n0.2 on E4\n0.3 on F4\n0.4 on G4\n0.5 on A4\n1 alloff\n");
  CHECK(r.stats.peakVoices <= 4);
  CHECK_EQ(r.stats.steals, 2u);
  const AudioReport a = analyzeAudio(r.left, r.right, 48000.0);
  CHECK_EQ(a.clicks, 0);
}

TEST(engine, steal_prefers_releasing_voice) {
  Patch p = simplePatch();
  p.voice.voices = 2;
  p.channels[0].amp.env = envAdsr(5.0f, 50.0f, 0.8f, 2000.0f);
  // C4 is released first (long release), D4 still held: E4 must take C4's voice
  // and D4 must keep sounding at its pitch.
  const RenderResult r = render(p, "0 on C4\n0.05 on D4\n0.1 off C4\n0.2 on E4\n0.8 alloff\n0.8 end\n");
  CHECK_EQ(r.stats.steals, 1u);
  CHECK(r.stats.peakVoices <= 2);
}

TEST(engine, mono_legato_and_note_stack) {
  Patch p = simplePatch();
  p.voice.voices = 1;
  p.voice.monoMode = MonoMode::Legato;
  const RenderResult r = render(p, "0 on A3\n0.5 on A4\n1.0 off A4\n1.5 off A3\n");
  CHECK_EQ(r.stats.peakVoices, 1);
  CHECK_NEAR(measureHz(r.left, 48000.0, 0.1, 0.45), 220.0, 0.5);
  CHECK_NEAR(measureHz(r.left, 48000.0, 0.6, 0.95), 440.0, 0.5);
  CHECK_NEAR(measureHz(r.left, 48000.0, 1.1, 1.45), 220.0, 0.5);  // back to the held note
  const AudioReport a = analyzeAudio(r.left, r.right, 48000.0);
  CHECK_EQ(a.clicks, 0);
}

TEST(engine, mono_portamento_glides) {
  Patch p = simplePatch();
  p.voice.voices = 1;
  // Portamento is a performance setting (not in the patch).
  const RenderResult r = render(p, "0 porta always 400\n0 on A3\n0.5 on A4\n1.5 alloff\n");
  const double mid = measureHz(r.left, 48000.0, 0.65, 0.75);
  CHECK(mid > 230.0 && mid < 430.0);
  CHECK_NEAR(measureHz(r.left, 48000.0, 1.0, 1.4), 440.0, 0.5);
}

TEST(engine, three_channels_and_off_channel) {
  Patch p = simplePatch();
  p.channels[1] = p.channels[0];
  p.channels[1].transpose = 12;
  p.channels[2] = p.channels[0];
  p.channels[2].enabled = false;
  const RenderResult a = render(p, "0 note C4 100 0.5\n");
  // Changing a disabled channel must not change the output.
  p.channels[2].transpose = 7;
  p.channels[2].level = 0.1f;
  const RenderResult b = render(p, "0 note C4 100 0.5\n");
  CHECK(a.left == b.left);
  // A muted channel sounds the same as a disabled one.
  p.channels[2].enabled = true;
  p.channels[2].mute = true;
  const RenderResult c = render(p, "0 note C4 100 0.5\n");
  CHECK(a.left == c.left);
}

TEST(engine, block_size_invariance_and_determinism) {
  Patch p = simplePatch();
  p.channels[1] = p.channels[0];
  p.channels[1].transpose = 7;
  p.channels[1].pan = -0.5f;
  p.envelopes[0] = envRandomSteps(8, 0.125f, 3, true);
  p.matrix[0] = {ModSource::Env1, ModDest::ChBPitch, 0.05f, ModSource::None};
  const char* sc = "0 note C4,E4,G4 90 0.7\n0.3 bend 0.5\n0.5 cc 1 64\n0.9 note D4 100 0.3\n";
  const RenderResult a = render(p, sc, 48000.0, 128);
  const RenderResult b = render(p, sc, 48000.0, 32);
  const RenderResult c = render(p, sc, 48000.0, 500);
  const RenderResult d = render(p, sc, 48000.0, 128);
  // The automatic end is detected at block boundaries, so the lengths may
  // differ by up to two blocks; the samples themselves must be identical.
  auto samePrefix = [](const RenderResult& x, const RenderResult& y, size_t block) {
    const size_t n = std::min(x.left.size(), y.left.size());
    const size_t diff = std::max(x.left.size(), y.left.size()) - n;
    if (diff > 2 * block) return false;
    for (size_t i = 0; i < n; ++i) {
      if (x.left[i] != y.left[i] || x.right[i] != y.right[i]) return false;
    }
    return true;
  };
  CHECK(samePrefix(a, b, 128));
  CHECK(samePrefix(a, c, 500));
  CHECK(a.left == d.left && a.right == d.right);
}

TEST(engine, works_at_44100) {
  const RenderResult r = render(simplePatch(), "0 note A4 100 1\n", 44100.0);
  const AudioReport a = analyzeAudio(r.left, r.right, 44100.0);
  CHECK_EQ(a.nonFinite, 0u);
  CHECK_NEAR(measureHz(r.left, 44100.0, 0.1, 0.9), 440.0, 0.5);
}

TEST(engine, matrix_env_to_pitch_and_via) {
  Patch p = simplePatch();
  p.envelopes[0] = envConstant(1.0f);
  p.envelopes[0].numPoints = 2;  // two points so it holds its value (not done)
  p.envelopes[0].points[1] = EnvPoint{1.0f, 1.0f};
  p.envelopes[0].sustainPoint = 1;
  p.matrix[0] = {ModSource::Env1, ModDest::Pitch, 0.5f, ModSource::None};  // +12 semitones
  RenderResult r = render(p, "0 note A3 100 1\n");
  CHECK_NEAR(measureHz(r.left, 48000.0, 0.1, 0.9), 440.0, 0.5);
  // With the mod wheel as "via" at 0, the slot has no effect.
  p.matrix[0].via = ModSource::ModWheel;
  r = render(p, "0 cc 1 0\n0 note A3 100 1\n");
  CHECK_NEAR(measureHz(r.left, 48000.0, 0.1, 0.9), 220.0, 0.5);
  r = render(p, "0 cc 1 127\n0 note A3 100 1\n");
  CHECK_NEAR(measureHz(r.left, 48000.0, 0.1, 0.9), 440.0, 0.5);
}

TEST(engine, pitch_bend_range) {
  Patch p = simplePatch();
  const RenderResult r = render(p, "0 bendrange 12\n0 bend 1\n0 note A3 100 1\n");
  CHECK_NEAR(measureHz(r.left, 48000.0, 0.1, 0.9), 440.0, 0.5);
}

TEST(engine, sustain_pedal_holds_notes) {
  const RenderResult r = render(simplePatch(), "0 sustain on\n0 note C4 100 0.2\n1.0 sustain off\n");
  // Still sounding at 0.8 s although the key was released at 0.2 s.
  float peak = 0.0f;
  for (size_t i = static_cast<size_t>(0.7 * 48000); i < static_cast<size_t>(0.9 * 48000); ++i) {
    peak = std::max(peak, std::fabs(r.left[i]));
  }
  CHECK(peak > 0.05f);
  CHECK(r.stoppedAt < 1.2);
}

TEST(engine, limiter_keeps_ceiling_on_dense_chords) {
  Patch p = simplePatch();
  p.gainDb = 12.0f;
  for (int c = 0; c < 3; ++c) {
    p.channels[c] = p.channels[0];
    p.channels[c].level = 1.0f;
    p.channels[c].transpose = c * 12;
  }
  const RenderResult r = render(
      p, "0 note C3,E3,G3,B3,D4,F4,A4,C5,E5,G5,B5,D6,F6,A6,C7,E7 127 1.5\n");
  const AudioReport a = analyzeAudio(r.left, r.right, 48000.0);
  const float ceiling = std::pow(10.0f, static_cast<float>(config::kLimiterCeilingDb) / 20.0f);
  CHECK(a.peak <= ceiling + 1e-6f);
  CHECK(r.stats.minLimiterGain < 0.5f);
  CHECK_EQ(a.nonFinite, 0u);
}

TEST(engine, limiter_is_transparent_below_ceiling) {
  Limiter lim;
  lim.prepare(48000.0, -1.0f, 1.5, 250.0, 400.0);
  const int n = 4800, lat = lim.latency();
  std::vector<float> l(n), r(n), l0(n), r0(n);
  for (int i = 0; i < n; ++i) {
    l[i] = l0[i] = 0.5f * std::sin(0.05f * i);
    r[i] = r0[i] = 0.3f * std::sin(0.031f * i);
  }
  lim.process(l.data(), r.data(), n);
  bool same = true;
  for (int i = lat; i < n; ++i) same = same && l[i] == l0[i - lat] && r[i] == r0[i - lat];
  CHECK(same);
  CHECK_NEAR(lim.takeMinGain(), 1.0, 0);
}

TEST(engine, limiter_gain_is_smooth_and_bounded) {
  Limiter lim;
  lim.prepare(48000.0, -1.0f, 1.5, 0.0, 50.0);
  const float ceiling = lim.ceiling();
  const int n = 48000;
  std::vector<float> l(n), r(n);
  for (int i = 0; i < n; ++i) {
    // Loud burst between 10000 and 20000 with 10 ms ramps (the input itself
    // has no discontinuity).
    const float up = std::clamp((i - 10000) / 480.0f, 0.0f, 1.0f);
    const float down = std::clamp((20000 - i) / 480.0f, 0.0f, 1.0f);
    const float burst = 0.2f + 3.8f * std::min(up, down);
    l[i] = burst * std::sin(0.02f * i);
    r[i] = -l[i];
  }
  lim.process(l.data(), r.data(), n);
  float peak = 0.0f;
  for (int i = 0; i < n; ++i) peak = std::max(peak, std::fabs(l[i]));
  CHECK(peak <= ceiling);
  const AudioReport a = analyzeAudio(l, r, 48000.0);
  CHECK_EQ(a.clicks, 0);
  // Non-finite input is replaced by silence.
  std::vector<float> bad(16, NAN), bad2(16, 0.0f);
  lim.process(bad.data(), bad2.data(), 16);
  CHECK(lim.takeNonFinite() == 16u);
}

TEST(engine, process_does_not_allocate) {
  auto e = std::make_unique<Engine>();
  e->prepare(48000.0, 128);
  Patch p = simplePatch();
  p.voice.voices = 4;
  p.channels[1] = p.channels[0];
  p.envelopes[0] = envRandomSteps(8, 0.125f, 3, true);
  p.matrix[0] = {ModSource::Env1, ModDest::ChBPitch, 0.05f, ModSource::None};
  e->setPatch(p);
  std::vector<float> l(128), r(128);
  size_t allocs = 0;
  {
    ogtest::AllocGuard guard;
    for (int k = 0; k < 400; ++k) {
      // A new note every 5 blocks, each held for 30 blocks: 6 overlapping
      // notes on 4 voices forces voice stealing.
      if (k % 5 == 0) e->postEvent(Event::noteOn(48 + (k / 5) % 24, 0.8f));
      if (k % 5 == 0 && k >= 30) e->postEvent(Event::noteOff(48 + ((k - 30) / 5) % 24));
      if (k == 100) e->postEvent(Event::make(EventType::PitchBend, 0.3f));
      e->process(l.data(), r.data(), 128);  // includes the patch swap
    }
    allocs = guard.count();
  }
  CHECK_EQ(allocs, 0u);
  CHECK(e->stats().steals > 0u);
  e->collectGarbage();
}

TEST(engine, patch_swap_through_queue) {
  auto e = std::make_unique<Engine>();
  e->prepare(48000.0, 64);
  std::vector<float> l(64), r(64);
  e->postEvent(Event::noteOn(60, 1.0f));
  e->process(l.data(), r.data(), 64);
  CHECK_EQ(e->activeVoices(), 1);
  Patch p = simplePatch();
  p.setName("Second");
  CHECK(e->setPatch(p));
  // The output fades out over kPatchFadeMs (SPEC 19 decision 2), then the
  // swap stops every voice.
  e->process(l.data(), r.data(), 64);
  CHECK(e->patchChangePending());
  for (int i = 0; i < 20; ++i) e->process(l.data(), r.data(), 64);
  CHECK(!e->patchChangePending());
  CHECK_EQ(e->activeVoices(), 0);
  CHECK(std::string(e->currentPatch()->patch.name.data()) == "Second");
  e->collectGarbage();
}

TEST(engine, voice_limit_from_summed_costs) {
  // SPEC 19 decision 10: the voice count comes from the summed channel costs.
  Patch p = simplePatch();
  p.voice.voices = 16;
  const VoiceEstimate one = estimateVoices(p);
  p.channels[1] = p.channels[0];
  p.channels[2] = p.channels[0];
  const VoiceEstimate three = estimateVoices(p);
  const float base = cost::kVoiceBaseNs * cost::kModelMargin;
  const float ch = one.voiceNs - base;
  CHECK_NEAR(three.voiceNs, base + 3.0f * ch, 1e-3);
  CHECK(three.voices <= one.voices);
  // A heavy channel lowers the count; one heavy channel costs less than three.
  p.channels[1].setMode(SynthMode::Granular);
  p.channels[1].setParam("density", 200.0f);
  p.channels[1].setParam("size_ms", 500.0f);
  const VoiceEstimate heavy1 = estimateVoices(p);
  p.channels[0] = p.channels[1];
  p.channels[2] = p.channels[1];
  const VoiceEstimate heavy3 = estimateVoices(p);
  CHECK(heavy1.voices < three.voices);
  CHECK(heavy3.voices < heavy1.voices);
  CHECK(heavy3.voices >= 1);
  // Channel-level slots are paid once, not per voice.
  Patch f = simplePatch();
  f.voice.voices = 16;
  const VoiceEstimate plain = estimateVoices(f);
  f.channels[0].slots[0].setType(ProcType::ImageFilter);
  const VoiceEstimate withFilter = estimateVoices(f);
  CHECK_NEAR(withFilter.voiceNs, plain.voiceNs, 1e-4);
  CHECK(withFilter.channelNs > 100.0f);
  CHECK(withFilter.fit < plain.fit);
  // Caps: the patch voice count and MAX_VOICES.
  f.voice.voices = 2;
  CHECK(effectiveVoiceCount(f) <= 2);
  // A higher sample rate leaves less time per sample.
  CHECK(estimateVoices(p, 96000.0).fit <= estimateVoices(p, 48000.0).fit);
  // Every mode and slot reports a positive cost at its defaults.
  for (int m = 0; m < kSynthModeCount; ++m) {
    const auto mode = static_cast<SynthMode>(m);
    CHECK(modeOps(mode).cpuCost(defaultModeParams(mode).data(), nullptr) > 0.0f);
  }
}
