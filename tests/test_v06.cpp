// v0.6: master FX (Drive, Crush, Chorus, Tape, MultiComb, Delay, Reverb),
// FX shortcuts, GLITCH position (post / pre), voice-limit margin fix.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "alloc_guard.h"
#include "analysis.h"
#include "core/engine.h"
#include "core/cpu_cost.h"
#include "core/patch.h"
#include "fx/master_fx.h"
#include "offline_render.h"
#include "patch_json.h"
#include "score.h"
#include "settings.h"
#include "test.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;

RenderResult render6(const Patch& p, const char* score, int block = 128) {
  Score s;
  std::string err;
  if (!parseScore(score, s, err)) std::printf("score error: %s\n", err.c_str());
  RenderOptions o;
  o.blockSize = block;
  RenderResult r;
  if (!renderOffline(p, s, o, r, err)) std::printf("render error: %s\n", err.c_str());
  return r;
}

bool same(const RenderResult& a, const RenderResult& b) {
  if (a.left.size() != b.left.size()) return false;
  for (size_t i = 0; i < a.left.size(); ++i) {
    if (a.left[i] != b.left[i] || a.right[i] != b.right[i]) return false;
  }
  return true;
}

Patch sinePatch() {
  Patch p = makeInitPatch();
  p.channels[0].setParam("main_wave", 3);  // sine
  p.channels[0].amp.velSens = 0.0f;
  p.channels[0].amp.env = envAdsr(5.0f, 10.0f, 1.0f, 50.0f);
  return p;
}

// Magnitude of frequency f in x[a, b).
double mag(const std::vector<float>& x, size_t a, size_t b, double f) {
  double c = 0.0, s = 0.0;
  for (size_t i = a; i < b; ++i) {
    const double t = 2.0 * 3.14159265358979 * f * static_cast<double>(i) / kSr;
    c += x[i] * std::cos(t);
    s += x[i] * std::sin(t);
  }
  return 2.0 * std::sqrt(c * c + s * s) / static_cast<double>(b - a);
}

}  // namespace

TEST(fx, mix_zero_passes_through) {
  MasterFx fx;
  fx.prepare(kSr);
  FxPatch p;  // all mixes 0
  std::vector<float> l(512), r(512), l0, r0;
  for (int i = 0; i < 512; ++i) {
    l[i] = std::sin(i * 0.05f) * 0.5f;
    r[i] = std::cos(i * 0.03f) * 0.4f;
  }
  l0 = l;
  r0 = r;
  fx.process(p, 120.0, l.data(), r.data(), 512, 0, kFxCount);
  CHECK(l == l0 && r == r0);
  CHECK_NEAR(MasterFx::cpuCost(p), 0.0, 0);
}

TEST(fx, all_units_bounded_and_block_invariant) {
  Patch p = makeInitPatch();
  p.channels[0].amp.env = envAdsr(5.0f, 200.0f, 0.7f, 300.0f);
  for (int t = 0; t < kFxCount; ++t) p.fx.units[static_cast<size_t>(t)].params[static_cast<size_t>(fxMixIndex(static_cast<FxType>(t)))] = 0.5f;
  p.fx.setParam(FxType::Delay, "sync", 1.0f);
  p.fx.setParam(FxType::Delay, "pingpong", 1.0f);
  const char* score =
      "0 note C3,G3,E4 100 1\n"
      "0.5 tempo 90\n"
      "1.2 bypass chorus on\n"
      "1.4 bypass reverb on\n"
      "1.8 bypass chorus off\n"
      "2.5 end\n";
  const RenderResult a = render6(p, score, 128);
  const RenderResult b = render6(p, score, 37);
  CHECK(same(a, b));
  const AudioReport rep = analyzeAudio(a.left, a.right, kSr);
  CHECK_EQ(rep.nonFinite, 0u);
  CHECK(rep.peak < 1.0f);
  CHECK_EQ(rep.clicks, 0);
  // No allocation while the FX run.
  Engine e;
  e.prepare(kSr, 128);
  e.setPatch(p);
  e.postEvent(Event::noteOn(60, 0.8f));
  std::vector<float> l(128), r(128);
  for (int i = 0; i < 4; ++i) e.process(l.data(), r.data(), 128);
  ogtest::AllocGuard guard;
  for (int i = 0; i < 200; ++i) e.process(l.data(), r.data(), 128);
  CHECK_EQ(guard.count(), 0u);
}

TEST(fx, only_drive_distorts) {
  // A 220 Hz sine through Chorus, Delay, Reverb, MultiComb (no Drive): no 3rd
  // harmonic; with Drive: clearly one.
  auto third = [](bool drive) {
    Patch p = sinePatch();
    p.fx.setParam(FxType::Chorus, "mix", 0.5f);
    p.fx.setParam(FxType::Delay, "mix", 0.3f);
    p.fx.setParam(FxType::Reverb, "mix", 0.3f);
    if (drive) {
      p.fx.setParam(FxType::Drive, "drive", 0.8f);
      p.fx.setParam(FxType::Drive, "mix", 1.0f);
    }
    const RenderResult r = render6(p, "0 note A3 127 1.5\n1.5 end\n");
    return mag(r.left, 24000, 72000, 660.0) / std::max(1e-9, mag(r.left, 24000, 72000, 220.0));
  };
  CHECK(third(false) < 0.003);
  CHECK(third(true) > 0.05);
}

TEST(fx, delay_echo_time_and_shortcut) {
  MasterFx fx;
  fx.prepare(kSr);
  FxPatch p;
  p.setParam(FxType::Delay, "time_ms", 100.0f);
  p.setParam(FxType::Delay, "feedback", 0.5f);
  p.setParam(FxType::Delay, "tone", 1.0f);
  p.setParam(FxType::Delay, "mix", 1.0f);
  const int n = 48000;
  std::vector<float> l(n, 0.0f), r(n, 0.0f);
  // Mix ramps from 0 (10 ms); start the click after it.
  l[2400] = r[2400] = 1.0f;
  fx.process(p, 120.0, l.data(), r.data(), n, 0, kFxCount);
  int peak = 0;
  for (int i = 2500; i < n; ++i) {
    if (std::fabs(l[i]) > std::fabs(l[peak])) peak = i;
  }
  CHECK(std::abs(peak - (2400 + 4800)) <= 2);
  // Shortcut: the input closes, the echoes go on.
  MasterFx g;
  g.prepare(kSr);
  std::vector<float> a(n, 0.0f), b(n, 0.0f);
  a[2400] = b[2400] = 1.0f;
  g.process(p, 120.0, a.data(), b.data(), 6000, 0, kFxCount);
  g.setBypass(FxType::Delay, true);
  a[7000] = b[7000] = 1.0f;  // after the bypass: not echoed
  g.process(p, 120.0, a.data() + 6000, b.data() + 6000, n - 6000, 0, kFxCount);
  CHECK(std::fabs(a[2400 + 2 * 4800]) > 0.1f);   // 2nd echo of the first click
  CHECK(std::fabs(a[7000 + 4800]) < 1e-3f);      // the second click is not echoed
}

TEST(fx, drive_shortcut_fades_in_one_buffer) {
  MasterFx fx;
  fx.prepare(kSr);
  FxPatch p;
  p.setParam(FxType::Drive, "drive", 1.0f);
  p.setParam(FxType::Drive, "mix", 1.0f);
  std::vector<float> l(4800, 0.5f), r(4800, 0.5f);
  fx.process(p, 120.0, l.data(), r.data(), 2400, 0, kFxCount);
  CHECK(std::fabs(l[2399] - 0.5f) > 0.01f);  // driven
  fx.setBypass(FxType::Drive, true);
  fx.process(p, 120.0, l.data() + 2400, r.data() + 2400, 2400, 0, kFxCount);
  CHECK(std::fabs(l[2400 + MasterFx::kBypassFade + 1] - 0.5f) < 1e-6f);  // dry after 128 samples
  float maxStep = 0.0f;
  for (int i = 2401; i < 2400 + MasterFx::kBypassFade; ++i) maxStep = std::max(maxStep, std::fabs(l[i] - l[i - 1]));
  CHECK(maxStep < 0.01f);
}

TEST(fx, patch_json_roundtrip) {
  Patch p = makeInitPatch();
  p.fx.setParam(FxType::Reverb, "mix", 0.35f);
  p.fx.setParam(FxType::Reverb, "size", 0.9f);
  p.fx.setParam(FxType::MultiComb, "count", 6.0f);
  p.fx.setParam(FxType::Delay, "sync", 1.0f);
  const std::string text = patchToJson(p);
  CHECK(text.find("\"reverb\"") != std::string::npos);
  Patch q;
  CHECK(patchFromJson(text, q).ok);
  CHECK_NEAR(q.fx.param(FxType::Reverb, "mix"), 0.35, 1e-6);
  CHECK_NEAR(q.fx.param(FxType::Reverb, "size"), 0.9, 1e-6);
  CHECK_NEAR(q.fx.param(FxType::MultiComb, "count"), 6.0, 0);
  CHECK_NEAR(q.fx.param(FxType::Delay, "sync"), 1.0, 0);
  // Older patches: no "fx" -> every mix 0.
  Patch old;
  CHECK(patchFromJson(R"({"format":2,"channels":[{"mode":"va"}]})", old).ok);
  for (int t = 0; t < kFxCount; ++t) CHECK_NEAR(old.fx.units[static_cast<size_t>(t)].params[static_cast<size_t>(fxMixIndex(static_cast<FxType>(t)))], 0.0, 0);
  // FX cost counts once (idle), not per voice.
  const VoiceEstimate e0 = estimateVoices(makeInitPatch());
  const VoiceEstimate e1 = estimateVoices(p);
  CHECK(e1.idleNs > e0.idleNs);
  CHECK_NEAR(e1.voiceNs, e0.voiceNs, 1e-4);
}

TEST(glitch, position_post_pre_and_switch) {
  Patch p = sinePatch();
  p.fx.setParam(FxType::Reverb, "mix", 0.4f);
  p.fx.setParam(FxType::Delay, "mix", 0.3f);
  const char* post =
      "0 glitch on on\n0 glitch prob 100\n0 glitch buffer stutter\n0 glitch chaos off\n"
      "0 note A3,E4 100 1.5\n2.5 end\n";
  const std::string pre = std::string("0 glitch position pre\n") + post;
  const RenderResult a = render6(p, post);
  const RenderResult b = render6(p, pre.c_str());
  CHECK(!same(a, b));
  CHECK(a.stats.glitchEvents > 0 && b.stats.glitchEvents > 0);
  // Switching during play: no clicks, block invariant.
  const std::string sw = std::string(post) + "0.7 glitch position pre\n1.3 glitch position post\n";
  const RenderResult c = render6(p, sw.c_str(), 128);
  const RenderResult d = render6(p, sw.c_str(), 53);
  CHECK(same(c, d));
  CHECK_EQ(analyzeAudio(c.left, c.right, kSr).clicks, 0);
  // settings.json key.
  Settings s;
  s.glitch.position = GlitchPosition::Pre;
  Settings t;
  CHECK(settingsFromJson(settingsToJson(s), t).ok);
  CHECK(t.glitch.position == GlitchPosition::Pre);
  CHECK(settingsToJson(s).find("\"position\": \"pre\"") != std::string::npos);
}

TEST(engine, voice_limit_margin_on_voice_cost) {
  // SPEC 19 decision 19: the voice count uses the cost with the margin.
  Patch p = makeInitPatch();
  for (auto& c : p.channels) {
    c.enabled = true;
    c.setMode(SynthMode::FM);
  }
  const VoiceEstimate e = estimateVoices(p);
  const float avail = e.budgetNs - e.idleNs - e.channelNs;
  CHECK_EQ(e.fitSteady, static_cast<int>(std::floor(avail / e.voiceNs)));
  // v0.98.2: and the call in which they all start (the note-on cost, with the margin too).
  CHECK_EQ(e.fitOnset, static_cast<int>(std::floor(avail * cost::kOnsetFrames / (e.voiceNs * cost::kOnsetFrames + e.noteOnNs))));
  CHECK_NEAR(e.noteOnNs, 3.0f * cost::kNoteOnNs[static_cast<int>(SynthMode::FM)] * cost::kModelMargin, 1.0f);
  CHECK_EQ(e.fit, std::min(e.fitSteady, e.fitOnset));
}

// --- Resampling and sample processing --------------------------------------------

#include "sample_edit.h"

TEST(resample, engine_records_final_output) {
  Engine e;
  e.prepare(kSr, 128);
  Patch p = sinePatch();
  p.fx.setParam(FxType::Reverb, "mix", 0.3f);
  e.setPatch(p);
  std::vector<float> recL(48000), recR(48000);
  CHECK(e.setRecordTarget(RecordTarget{recL.data(), recR.data(), 48000}));
  std::vector<float> outL, outR, l(128), r(128);
  e.postEvent(Event::make(EventType::RecordStart, 0.0f, 40));
  e.postEvent(Event::noteOn(69, 1.0f, 40));
  for (int i = 0; i < 100; ++i) {
    if (i == 60) e.postEvent(Event::make(EventType::RecordStop, 0.0f, 7));
    e.process(l.data(), r.data(), 128);
    outL.insert(outL.end(), l.begin(), l.end());
    outR.insert(outR.end(), r.begin(), r.end());
  }
  CHECK_EQ(e.recordedFrames(), 60 * 128 + 7 - 40);
  CHECK(!e.recording());
  bool equal = true;
  for (int64_t i = 0; i < e.recordedFrames(); ++i) equal = equal && recL[i] == outL[40 + i] && recR[i] == outR[40 + i];
  CHECK(equal);
  // As a sample (silence trimmed) for Sampler / Tape / Granular.
  const AudioData a = recordingToAudio(recL.data(), recR.data(), e.recordedFrames(), kSr, true);
  CHECK(a.frames() > 0 && a.frames() <= static_cast<size_t>(e.recordedFrames()));
  CHECK(std::fabs(a.samples[0][0]) >= 0.001f || std::fabs(a.samples[1][0]) >= 0.001f);
}

TEST(resample, sample_processing) {
  AudioData a;
  a.channels = 1;
  a.sampleRate = kSr;
  a.samples.assign(1, std::vector<float>(48000));
  for (size_t i = 0; i < 48000; ++i) a.samples[0][i] = 0.25f * static_cast<float>(std::sin(2.0 * 3.14159265 * 440.0 * i / kSr));
  CHECK_EQ(trimSample(a, 0.25, 0.75).frames(), 24000u);
  const AudioData n = normalizeSample(a, -1.0);
  float pk = 0.0f;
  for (float x : n.samples[0]) pk = std::max(pk, std::fabs(x));
  CHECK_NEAR(pk, std::pow(10.0, -1.0 / 20.0), 1e-3);
  const AudioData f = fadeSample(a, 100.0, 100.0);
  CHECK_NEAR(f.samples[0][0], 0.0, 1e-9);
  CHECK(std::fabs(f.samples[0][47999]) < 1e-3f);
  CHECK_NEAR(reverseSample(a).samples[0][0], a.samples[0][47999], 0);
  CHECK_NEAR(gainSample(a, 6.0206).samples[0][1000], 2.0 * a.samples[0][1000], 1e-4);
  // Pitch: an octave up = half as long, 880 Hz.
  const AudioData up = pitchSample(a, 12.0);
  CHECK(std::abs(static_cast<long>(up.frames()) - 24000) <= 2);
  CHECK(mag(up.samples[0], 2000, 22000, 880.0) > 10.0 * mag(up.samples[0], 2000, 22000, 440.0));
  // Stretch: twice as long, pitch kept.
  const AudioData st = stretchSample(a, 2.0);
  CHECK_EQ(st.frames(), 96000u);
  CHECK(mag(st.samples[0], 10000, 80000, 440.0) > 10.0 * mag(st.samples[0], 10000, 80000, 220.0));
  CHECK(mag(st.samples[0], 10000, 80000, 440.0) > 0.15);
  // Crush: 3 bits -> at most 9 levels.
  const AudioData c = crushSample(a, 3, 4);
  std::vector<float> levels;
  for (float x : c.samples[0]) {
    if (std::find(levels.begin(), levels.end(), x) == levels.end()) levels.push_back(x);
  }
  CHECK(levels.size() <= 9);
  CHECK_EQ(c.samples[0][1], c.samples[0][0]);
  // Saved as a new file.
  const std::string dir = OG_TEST_TMP_DIR;
  const std::string p1 = uniqueSamplePath(dir, "edit_test");
  CHECK(saveSampleWav(p1, st));
  const std::string p2 = uniqueSamplePath(dir, "edit_test");
  CHECK(p1 != p2);
  std::remove(p1.c_str());
}
