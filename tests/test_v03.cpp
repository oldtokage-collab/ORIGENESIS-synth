// v0.3: resources (resampling, samples, wave tables, images), Sampler, Tape,
// Granular, Wavetable, the file loader and patch JSON for samples / tables.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "alloc_guard.h"
#include "analysis.h"
#include "core/engine.h"
#include "core/fft.h"
#include "core/resources.h"
#include "modes/mode.h"
#include "offline_render.h"
#include "patch_json.h"
#include "resource_loader.h"
#include "score.h"
#include "test.h"
#include "wav.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;

std::string tmpPath(const char* name) { return std::string(OG_TEST_TMP_DIR) + "/" + name; }

double measureHz(const std::vector<float>& x, double a, double b) {
  const size_t s = static_cast<size_t>(a * kSr), e = std::min(x.size(), static_cast<size_t>(b * kSr));
  int crossings = 0;
  size_t first = 0, last = 0;
  for (size_t i = s + 1; i < e; ++i) {
    if (x[i - 1] < 0.0f && x[i] >= 0.0f) {
      if (crossings == 0) first = i;
      last = i;
      ++crossings;
    }
  }
  return crossings < 2 ? 0.0 : (crossings - 1) * kSr / static_cast<double>(last - first);
}

float peakIn(const std::vector<float>& x, double a, double b) {
  float p = 0.0f;
  for (size_t i = static_cast<size_t>(a * kSr); i < std::min(x.size(), static_cast<size_t>(b * kSr)); ++i)
    p = std::max(p, std::fabs(x[i]));
  return p;
}

// Frequency of the strongest component between lo and hi (Goertzel scan).
double peakHz(const std::vector<float>& x, double a, double b, double lo, double hi) {
  const size_t s = static_cast<size_t>(a * kSr), e = static_cast<size_t>(b * kSr);
  double best = 0.0, bestF = lo;
  for (double f = lo; f <= hi; f += 0.25) {
    double re = 0.0, im = 0.0;
    for (size_t i = s; i < e; ++i) {
      const double w = 2.0 * 3.14159265358979 * f * i / kSr;
      re += x[i] * std::cos(w);
      im += x[i] * std::sin(w);
    }
    if (re * re + im * im > best) {
      best = re * re + im * im;
      bestF = f;
    }
  }
  return bestF;
}

Patch modePatch(SynthMode m) {
  Patch p = makeInitPatch();
  p.channels[0].setMode(m);
  p.channels[0].amp.velSens = 0.0f;
  p.channels[0].amp.env = envAdsr(2.0f, 10.0f, 1.0f, 20.0f);
  return p;
}

RenderResult renderWith(const Patch& p, const char* score, int block = 128,
                        const std::vector<float>& input = {}, ResourceLoader* loader = nullptr,
                        double sampleRate = kSr) {
  Score s;
  std::string err;
  if (!parseScore(score, s, err)) std::printf("score error: %s\n", err.c_str());
  RenderOptions o;
  o.blockSize = block;
  o.input = input;
  o.loader = loader;
  o.sampleRate = sampleRate;
  RenderResult r;
  if (!renderOffline(p, s, o, r, err)) std::printf("render error: %s\n", err.c_str());
  return r;
}

// Loader that serves in-memory data (tests without files).
class MemoryLoader : public ResourceLoader {
 public:
  ImageData image;
  AudioData audio;
  bool loadImage(const std::string&, ImageData& out, std::string&) override {
    out = image;
    return true;
  }
  bool loadAudio(const std::string&, AudioData& out, std::string&) override {
    out = audio;
    return true;
  }
};

// Minimal 24-bit BMP writer for loader tests.
void writeBmp(const std::string& path, int w, int h, const std::vector<uint8_t>& rgb) {
  const int rowBytes = (w * 3 + 3) & ~3;
  const uint32_t dataSize = static_cast<uint32_t>(rowBytes * h);
  std::vector<uint8_t> b(54 + dataSize, 0);
  auto put32 = [&b](size_t o, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[o + i] = static_cast<uint8_t>(v >> (8 * i));
  };
  b[0] = 'B';
  b[1] = 'M';
  put32(2, 54 + dataSize);
  put32(10, 54);
  put32(14, 40);
  put32(18, static_cast<uint32_t>(w));
  put32(22, static_cast<uint32_t>(h));
  b[26] = 1;
  b[28] = 24;
  put32(34, dataSize);
  for (int y = 0; y < h; ++y) {
    const int row = h - 1 - y;  // bottom-up
    for (int x = 0; x < w; ++x) {
      const size_t s = (static_cast<size_t>(y) * w + x) * 3;
      const size_t d = 54 + static_cast<size_t>(row) * rowBytes + x * 3;
      b[d] = rgb[s + 2];
      b[d + 1] = rgb[s + 1];
      b[d + 2] = rgb[s];
    }
  }
  std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(b.data()),
                                              static_cast<std::streamsize>(b.size()));
}

}  // namespace

// --- Resources -----------------------------------------------------------------

TEST(resources, resample_keeps_pitch_and_level) {
  std::vector<float> in(44100);
  for (size_t i = 0; i < in.size(); ++i) in[i] = 0.5f * std::sin(2.0 * 3.14159265358979 * 440.0 * i / 44100.0);
  const std::vector<float> out = resample(in, 44100.0, 48000.0);
  CHECK_EQ(out.size(), 48000u);
  CHECK_NEAR(measureHz(out, 0.1, 0.9), 440.0, 0.2);
  CHECK_NEAR(peakIn(out, 0.1, 0.9), 0.5, 0.01);
  // Downsampling removes content above the new Nyquist.
  std::vector<float> hi(48000);
  for (size_t i = 0; i < hi.size(); ++i) hi[i] = std::sin(2.0 * 3.14159265358979 * 15000.0 * i / 48000.0);
  const std::vector<float> down = resample(hi, 48000.0, 24000.0);
  float midPeak = 0.0f;  // away from the truncated ends
  for (size_t i = down.size() / 4; i < down.size() * 3 / 4; ++i) midPeak = std::max(midPeak, std::fabs(down[i]));
  CHECK(midPeak < 0.01f);
}

TEST(resources, sample_data_levels) {
  AudioData a;
  REQUIRE(builtinSample("sine", a));
  SampleData d;
  d.build(a, 44100.0);  // converted to the engine rate
  CHECK_EQ(d.channels(), 1);
  CHECK_NEAR(static_cast<double>(d.frames()), 44100.0, 1.0);
  for (int l = 1; l < SampleData::kLevels; ++l) {
    CHECK_NEAR(static_cast<double>(d.frames(l)), static_cast<double>(d.frames()) / (1 << l), 2.0);
  }
  // Guard samples: reading just past the ends is safe and silent.
  CHECK_EQ(d.data(0, 0)[-SampleData::kGuard], 0.0f);
  CHECK_EQ(d.data(0, 0)[d.frames() + SampleData::kGuard - 1], 0.0f);
  CHECK_EQ(sampleLevelFor(1.0), 0);
  CHECK_EQ(sampleLevelFor(2.0), 1);
  CHECK_EQ(sampleLevelFor(-5.0), 2);
  CHECK(builtinSample("pluck", a) && builtinSample("noise", a) && !builtinSample("nope", a));
}

TEST(resources, wavetable_levels_band_limited) {
  std::vector<float> frames;
  REQUIRE(builtinTable("basic", frames));
  CHECK_EQ(frames.size(), 64u * kWaveSize);
  WavetableData t;
  t.build(frames.data(), 64);
  CHECK_EQ(t.frameCount(), 64);
  CHECK_EQ(WavetableData::levelSize(0), kWaveSize);
  CHECK_EQ(WavetableData::levelSize(3), 512);
  CHECK_EQ(WavetableData::levelSize(10), 64);
  // Frame 63 (square), level 5: harmonics <= 32 only.
  const int n = WavetableData::levelSize(5);
  std::vector<double> re(n), im(n, 0.0);
  for (int i = 0; i < n; ++i) re[i] = t.frame(5, 63)[i];
  fft(re.data(), im.data(), n, false);
  double below = 0.0, above = 0.0;
  for (int h = 1; h < n / 2; ++h) (h <= 32 ? below : above) += re[h] * re[h] + im[h] * im[h];
  CHECK(above < below * 1e-9);
  CHECK(t.frame(5, 63)[n] == t.frame(5, 63)[0]);  // guard sample
  for (const char* name : {"pwm", "harmonics", "formant"}) CHECK(builtinTable(name, frames));
  CHECK(!builtinTable("nope", frames));
}

TEST(resources, table_from_image_and_audio) {
  ImageData img;
  img.width = 64;
  img.height = 128;
  img.channels = 3;
  img.pixels.assign(static_cast<size_t>(64) * 128 * 3, 0.0f);
  for (int y = 0; y < 128; ++y) {
    for (int x = 0; x < 64; ++x) {
      // Row y: a bright band whose width grows with y (+ an offset to test DC).
      const float v = x < 4 + y / 4 ? 0.9f : 0.3f;
      for (int c = 0; c < 3; ++c) img.pixels[(static_cast<size_t>(y) * 64 + x) * 3 + c] = v;
    }
  }
  std::vector<float> f = tableFromImage(img, 16, true, TableNormalize::Row);
  REQUIRE(f.size() == 16u * kWaveSize);
  for (int r = 0; r < 16; ++r) {
    double mean = 0.0;
    float peak = 0.0f;
    for (int i = 0; i < kWaveSize; ++i) {
      mean += f[static_cast<size_t>(r) * kWaveSize + i];
      peak = std::max(peak, std::fabs(f[static_cast<size_t>(r) * kWaveSize + i]));
    }
    CHECK(std::fabs(mean / kWaveSize) < 1e-4);
    CHECK_NEAR(peak, 1.0, 1e-5);
  }
  // Rows grow wider from top to bottom: the bright part of the last frame is longer.
  auto brightLen = [&f](int r) {
    int c = 0;
    for (int i = 0; i < kWaveSize; ++i) c += f[static_cast<size_t>(r) * kWaveSize + i] > 0.0f;
    return c;
  };
  CHECK(brightLen(15) > brightLen(0) * 3);
  // More rows than the image has, or 1 row.
  CHECK_EQ(tableFromImage(img, 200, true, TableNormalize::Row).size(), 64u * kWaveSize);
  CHECK_EQ(tableFromImage(img, 1, true, TableNormalize::Off).size(), 1u * kWaveSize);

  AudioData a;
  a.channels = 1;
  a.sampleRate = 48000.0;
  a.samples.assign(1, std::vector<float>(3 * kWaveSize + 100, 0.25f));
  for (size_t i = 0; i < a.samples[0].size(); ++i) a.samples[0][i] += 0.5f * std::sin(i * 0.01f);
  CHECK_EQ(tableFromAudio(a, TableNormalize::Global).size(), 3u * kWaveSize);
}

TEST(resources, zone_selection) {
  PatchResources res;
  SampleData d;
  AudioData a;
  builtinSample("sine", a);
  d.build(a, kSr);
  auto zone = [&d](int root, int lo, int hi, int vlo, int vhi, int group) {
    SampleZone z;
    z.data = &d;
    z.root = root;
    z.lowKey = lo;
    z.highKey = hi;
    z.lowVel = vlo;
    z.highVel = vhi;
    z.group = group;
    return z;
  };
  res.samples[0] = zone(48, 0, 54, 1, 127, 0);
  res.samples[1] = zone(60, 55, 66, 1, 127, 0);
  res.samples[2] = zone(72, 67, 127, 1, 127, 0);
  res.samples[3] = zone(60, 0, 127, 1, 63, 1);
  res.samples[4] = zone(60, 0, 127, 64, 127, 1);
  CHECK(res.findZone(0, 50, 100) == &res.samples[0]);
  CHECK(res.findZone(0, 60, 100) == &res.samples[1]);
  CHECK(res.findZone(0, 100, 100) == &res.samples[2]);
  CHECK(res.findZone(1, 60, 30) == &res.samples[3]);
  CHECK(res.findZone(1, 60, 100) == &res.samples[4]);
  CHECK(res.findZone(2, 60, 100) == nullptr);
  CHECK(res.sample(2) == &res.samples[1]);
  CHECK(res.sample(6) == nullptr);
  CHECK(res.sample(0) == nullptr);
}

// --- Sampler -----------------------------------------------------------------------

TEST(sampler, pitch_oneshot_loop_reverse) {
  Patch p = modePatch(SynthMode::Sampler);
  p.samples[0].set("builtin:sine");  // 1 s sine at C4, root 60
  // One octave up: 523 Hz, and the 1 s sample ends after 0.5 s.
  RenderResult r = renderWith(p, "0 note C5 100 2\n");
  CHECK_NEAR(measureHz(r.left, 0.1, 0.4), 523.25, 1.0);
  CHECK(peakIn(r.left, 0.1, 0.4) > 0.1f);
  CHECK(peakIn(r.left, 0.55, 1.5) < 1e-4f);
  CHECK_EQ(analyzeAudio(r.left, r.right, kSr).clicks, 0);
  // Loop: keeps sounding while the key is held.
  p.channels[0].setParam("play_mode", 1);
  r = renderWith(p, "0 note C4 100 3\n");
  CHECK(peakIn(r.left, 2.0, 2.9) > 0.1f);
  CHECK_NEAR(measureHz(r.left, 1.5, 2.5), 261.63, 0.5);
  CHECK_EQ(analyzeAudio(r.left, r.right, kSr).clicks, 0);
  // Ping-pong and reverse are finite and keep the pitch.
  p.channels[0].setParam("play_mode", 2);
  p.channels[0].setParam("reverse", 1);
  r = renderWith(p, "0 note C4 100 2\n");
  CHECK_EQ(analyzeAudio(r.left, r.right, kSr).nonFinite, 0u);
  CHECK(peakIn(r.left, 1.0, 1.9) > 0.1f);
}

TEST(sampler, multisample_zones_and_velocity) {
  Patch p = modePatch(SynthMode::Sampler);
  p.samples[0].set("builtin:sine");
  p.samples[0].root = 60;
  p.samples[0].highKey = 63;
  p.samples[1].set("builtin:sine");
  p.samples[1].root = 72;  // the same C4 sine, mapped as if it were C5
  p.samples[1].lowKey = 64;
  // Key 64 uses zone 2 (root 72): plays 8 semitones below the sample's pitch.
  const RenderResult r = renderWith(p, "0 note E4 100 0.4\n");
  CHECK_NEAR(measureHz(r.left, 0.05, 0.35), 261.63 * std::exp2(-8.0 / 12.0), 0.5);
}

// --- Tape ----------------------------------------------------------------------------

TEST(tape, length_stop_and_key_variation) {
  Patch p = modePatch(SynthMode::Tape);
  p.samples[0].set("builtin:sine");
  p.channels[0].setParam("tape_length", 0.4f);
  p.channels[0].setParam("hiss", 0.0f);
  p.channels[0].setParam("age", 0.0f);
  // The tape ends after 0.4 s although the key is held for 1.5 s.
  RenderResult r = renderWith(p, "0 note C4 100 1.5\n");
  CHECK(peakIn(r.left, 0.1, 0.3) > 0.1f);
  CHECK(peakIn(r.left, 0.5, 1.4) < 1e-4f);
  CHECK_EQ(analyzeAudio(r.left, r.right, kSr).clicks, 0);
  // Key-up with release_mode "stop": silent within ~20 ms even with a long
  // amp release.
  p.channels[0].setParam("tape_length", 8.0f);
  p.channels[0].amp.env = envAdsr(2.0f, 10.0f, 1.0f, 2000.0f);
  r = renderWith(p, "0 note C4 100 0.5\n");
  CHECK(peakIn(r.left, 0.53, 1.0) < 1e-4f);
  p.channels[0].setParam("release_mode", 1);  // envelope
  r = renderWith(p, "0 note C4 100 0.5\n");
  CHECK(peakIn(r.left, 0.6, 0.9) > 0.05f);
  // Per-key variation is fixed by the patch seed.
  p.channels[0].setParam("key_var", 1.0f);
  p.channels[0].setParam("wow", 0.0f);
  p.channels[0].setParam("flutter", 0.0f);
  const RenderResult a = renderWith(p, "0 note C4 100 0.6\n");
  const RenderResult b = renderWith(p, "0 note C4 100 0.6\n");
  CHECK(a.left == b.left);
  p.seed = 777;
  const RenderResult c = renderWith(p, "0 note C4 100 0.6\n");
  CHECK(std::fabs(measureHz(a.left, 0.1, 0.5) - measureHz(c.left, 0.1, 0.5)) > 0.05);
}

TEST(tape, motor_load_slows_down) {
  Patch p = modePatch(SynthMode::Tape);
  p.samples[0].set("builtin:sine");
  for (const char* k : {"wow", "flutter", "key_var", "age", "hiss", "onset_ms"}) p.channels[0].setParam(k, 0.0f);
  p.channels[0].setParam("motor", 1.0f);
  const RenderResult one = renderWith(p, "0 note C4 100 2.6\n");
  // Three more keys held (far from C4 in pitch; Tape allows 4 voices): every
  // voice runs slower.
  const RenderResult seven = renderWith(p, "0 note C4 100 2.6\n0 note C1,D1,C7 100 2.6\n");
  const double f1 = peakHz(one.left, 0.6, 1.1, 240.0, 270.0);
  const double f7 = peakHz(seven.left, 0.6, 1.1, 240.0, 270.0);
  CHECK_NEAR(f1, 261.6, 0.3);
  // v0.98.11.7: 3 extra keys x 0.17 % = 0.51 % slower once settled; the
  // motor follows with a time constant of 0.4 s, so over 0.6 .. 1.1 s it has
  // come 87 % of the way: 0.445 % slower.
  CHECK_NEAR(f7, 261.6 * (1.0 - 0.00445), 0.35);
  CHECK(f7 < f1 - 0.7);
}

// --- Granular ------------------------------------------------------------------------

TEST(granular, sample_source_and_grain_limits) {
  Patch p = modePatch(SynthMode::Granular);
  p.samples[0].set("builtin:sine");
  p.channels[0].setParam("density", 200.0f);
  p.channels[0].setParam("size_ms", 500.0f);
  p.channels[1] = p.channels[0];
  p.channels[2] = p.channels[0];
  p.voice.voices = 16;
  // At 48 kHz the voice limit (summed costs) already keeps the grains far
  // below 256; at 8 kHz there is time for more voices, so 6 voices x 3
  // channels x 32 grains = 576 would be possible: the total stays at 256.
  RenderResult r = renderWith(p, "0 note C3,E3,G3,A3,C4,E4 100 0.8\n", 128, {}, nullptr, 8000.0);
  CHECK_EQ(analyzeAudio(r.left, r.right, 8000.0).nonFinite, 0u);
  CHECK(r.stats.peakGrains > 200);
  CHECK(r.stats.peakGrains <= 256);
  // One voice, one channel: at most 32.
  Patch single = modePatch(SynthMode::Granular);
  single.samples[0].set("builtin:sine");
  single.channels[0].setParam("density", 200.0f);
  single.channels[0].setParam("size_ms", 500.0f);
  const RenderResult one = renderWith(single, "0 note C3 100 0.8\n");
  CHECK(one.stats.peakGrains > 20);
  CHECK(one.stats.peakGrains <= 32);
  // Pitch: key tracking relative to the root (C4 sample, play C5 -> 523 Hz).
  Patch q = modePatch(SynthMode::Granular);
  q.samples[0].set("builtin:sine");
  q.channels[0].setParam("jitter", 0.0f);
  q.channels[0].setParam("spread", 0.0f);
  q.channels[0].setParam("density", 20.0f);
  q.channels[0].setParam("size_ms", 400.0f);
  r = renderWith(q, "0 note C5 100 1\n");
  CHECK_NEAR(peakHz(r.left, 0.3, 0.9, 480.0, 560.0), 523.25, 1.0);
}

TEST(granular, live_input) {
  Patch p = modePatch(SynthMode::Granular);
  p.channels[0].setParam("source", 1.0f);   // live
  p.channels[0].setParam("key_track", 0.0f);
  p.channels[0].setParam("position", 0.95f);
  p.channels[0].setParam("jitter", 0.0f);
  p.channels[0].setParam("spread", 0.0f);
  p.channels[0].setParam("density", 20.0f);
  p.channels[0].setParam("size_ms", 300.0f);
  std::vector<float> in(static_cast<size_t>(2.0 * kSr));
  for (size_t i = 0; i < in.size(); ++i) in[i] = 0.5f * std::sin(2.0 * 3.14159265358979 * 300.0 * i / kSr);
  // Input starts at once; the note at 0.8 s grains from the recent input.
  const RenderResult r = renderWith(p, "0.8 note C4 100 1\n", 128, in);
  CHECK_NEAR(measureHz(r.left, 1.1, 1.7), 300.0, 2.0);
  // Silent input -> silence.
  const RenderResult s = renderWith(p, "0.8 note C4 100 1\n", 128, {});
  CHECK(peakIn(s.left, 0.8, 1.8) < 1e-6f);
}

TEST(granular, speed_playhead_wrap_freeze_live_mod_and_legacy_patch) {
  // 1) Param descriptor, stepping (0.05 / 0.25), and ratio formatting (-1.00x / 0.00x / 1.00x).
  const ParamLayout& lay = *modeOps(SynthMode::Granular).layout;
  const int speedIdx = lay.find("speed");
  REQUIRE(speedIdx >= 0);
  const ParamDesc& sd = lay.params[speedIdx];
  CHECK_NEAR(sd.min, -2.0f, 1e-6f);
  CHECK_NEAR(sd.max, 2.0f, 1e-6f);
  CHECK_NEAR(sd.def, 1.0f, 1e-6f);
  CHECK_NEAR(stepParam(sd, 1.0f, -1, false), 0.95f, 1e-5f);
  CHECK_NEAR(stepParam(sd, 1.0f, -1, true), 0.75f, 1e-5f);
  CHECK_NEAR(stepParam(sd, 0.05f, -1, false), 0.0f, 1e-6f);
  CHECK(formatParam(sd, -1.0f) == "-1.00x");
  CHECK(formatParam(sd, 0.0f) == "0.00x");
  CHECK(formatParam(sd, 1.0f) == "1.00x");
  CHECK(formatParam(sd, 2.0f) == "2.00x");

  // 2) Legacy patch without "speed" defaults to 1.0x and renders bit-identically to explicit 1.0x.
  Patch base = modePatch(SynthMode::Granular);
  base.samples[0].set("builtin:sine");
  base.channels[0].setParam("position", 0.2f);
  base.channels[0].setParam("jitter", 0.0f);
  base.channels[0].setParam("spread", 0.0f);
  base.channels[0].setParam("density", 25.0f);
  base.channels[0].setParam("size_ms", 120.0f);
  nlohmann::json oldJson = nlohmann::json::parse(patchToJson(base));
  oldJson["channels"][0]["params"].erase("speed");
  Patch loadedOld;
  CHECK(patchFromJson(oldJson.dump(), loadedOld).ok);
  CHECK_NEAR(loadedOld.channels[0].param("speed"), 1.0f, 1e-6f);
  const RenderResult rBase = renderWith(base, "0 note C4 100 0.4\n");
  const RenderResult rOld = renderWith(loadedOld, "0 note C4 100 0.4\n");
  REQUIRE(rBase.left.size() == rOld.left.size());
  float maxDiff = 0.0f;
  for (size_t i = 0; i < rBase.left.size(); ++i) {
    maxDiff = std::max(maxDiff, std::fabs(rBase.left[i] - rOld.left[i]));
    maxDiff = std::max(maxDiff, std::fabs(rBase.right[i] - rOld.right[i]));
  }
  CHECK_NEAR(maxDiff, 0.0f, 1e-7f);

  // 3) Playhead movement & wrap in ModeDisplay::pos for 0x, 1x, 2x, -1x, -2x, FREEZE, and AMode9 mod.
  const std::string rampWav = tmpPath("gran_speed_ramp.wav");
  {
    std::vector<float> ramp(48000);  // exactly 1.0 s at 48 kHz
    for (size_t i = 0; i < ramp.size(); ++i) ramp[i] = static_cast<float>(i) / 48000.0f;
    CHECK(writeWavMono(rampWav, ramp, static_cast<int>(kSr), WavFormat::Pcm16));
  }
  auto measurePosAtQuarterSec = [](float speed, float freeze, bool modByVel = false) {
    Patch p = modePatch(SynthMode::Granular);
    p.samples[0].set("gran_speed_ramp.wav");
    p.channels[0].setParam("position", 0.2f);
    p.channels[0].setParam("speed", speed);
    p.channels[0].setParam("freeze", freeze);
    p.channels[0].setParam("jitter", 0.0f);
    p.channels[0].setParam("density", 20.0f);
    p.channels[0].setParam("size_ms", 80.0f);
    if (modByVel) {
      p.matrix[0].source = ModSource::Velocity;
      p.matrix[0].dest = ModDest::AMode9;
      p.matrix[0].amount = 0.5f;  // modRange = 2.0 -> +1.0x at full velocity
    }
    FileResourceLoader loader(OG_TEST_TMP_DIR);
    Engine eng;
    eng.prepare(kSr, 128);
    eng.setPatch(p, &loader);
    eng.postEvent(Event::noteOn(60, 1.0f));
    eng.display().touch();
    float l[128], r[128];
    for (int done = 0; done < 12000; done += 128) {
      const int n = std::min(128, 12000 - done);
      eng.process(l, r, n);
    }
    ModeDisplay md{};
    CHECK(eng.display().modeDisplay(0, md));
    return md.pos;
  };
  CHECK_NEAR(measurePosAtQuarterSec(0.0f, 0.0f), 0.20f, 0.01f);   // stopped
  CHECK_NEAR(measurePosAtQuarterSec(1.0f, 0.0f), 0.45f, 0.01f);   // +1x -> +0.25
  CHECK_NEAR(measurePosAtQuarterSec(2.0f, 0.0f), 0.70f, 0.01f);   // +2x -> +0.50
  CHECK_NEAR(measurePosAtQuarterSec(-1.0f, 0.0f), 0.95f, 0.01f);  // -1x -> 0.20 - 0.25 wraps to 0.95
  CHECK_NEAR(measurePosAtQuarterSec(-2.0f, 0.0f), 0.70f, 0.01f);  // -2x -> 0.20 - 0.50 wraps to 0.70
  CHECK_NEAR(measurePosAtQuarterSec(2.0f, 1.0f), 0.20f, 0.01f);   // FREEZE overrides +2x
  CHECK_NEAR(measurePosAtQuarterSec(-2.0f, 1.0f), 0.20f, 0.01f);  // FREEZE overrides -2x
  CHECK_NEAR(measurePosAtQuarterSec(0.0f, 0.0f, true), 0.45f, 0.01f);  // AMode9 modulates speed 0 -> +1x

  // 4) Grain pitch is independent of SPEED (C5 -> 523.25 Hz at 1x, 2x, -1x).
  for (float sp : {1.0f, 2.0f, -1.0f}) {
    Patch q = modePatch(SynthMode::Granular);
    q.samples[0].set("builtin:sine");
    q.channels[0].setParam("speed", sp);
    q.channels[0].setParam("jitter", 0.0f);
    q.channels[0].setParam("spread", 0.0f);
    q.channels[0].setParam("density", 20.0f);
    q.channels[0].setParam("size_ms", 400.0f);
    const RenderResult r = renderWith(q, "0 note C5 100 1\n");
    CHECK_NEAR(peakHz(r.left, 0.3, 0.9, 480.0, 560.0), 523.25, 1.5);
  }

  // 5) Live input: speed > 1.0 is capped at +1.0x (matches 1.0x bit-for-bit); reverse/stop stay safe & finite.
  std::vector<float> in(static_cast<size_t>(2.0 * kSr));
  for (size_t i = 0; i < in.size(); ++i) in[i] = 0.5f * std::sin(2.0 * 3.14159265358979 * 300.0 * i / kSr);
  auto renderLive = [&](float sp) {
    Patch p = modePatch(SynthMode::Granular);
    p.channels[0].setParam("source", 1.0f);
    p.channels[0].setParam("key_track", 0.0f);
    p.channels[0].setParam("position", 0.90f);
    p.channels[0].setParam("speed", sp);
    p.channels[0].setParam("jitter", 0.0f);
    p.channels[0].setParam("spread", 0.0f);
    p.channels[0].setParam("density", 20.0f);
    p.channels[0].setParam("size_ms", 200.0f);
    return renderWith(p, "0.6 note C4 100 1.0\n", 128, in);
  };
  const RenderResult rLive1 = renderLive(1.0f);
  const RenderResult rLive2 = renderLive(2.0f);
  REQUIRE(rLive1.left.size() == rLive2.left.size());
  float liveDiff = 0.0f;
  for (size_t i = 0; i < rLive1.left.size(); ++i) {
    liveDiff = std::max(liveDiff, std::fabs(rLive1.left[i] - rLive2.left[i]));
  }
  CHECK_NEAR(liveDiff, 0.0f, 1e-7f);
  for (float sp : {0.0f, -1.0f, -2.0f}) {
    const RenderResult rRev = renderLive(sp);
    CHECK_EQ(analyzeAudio(rRev.left, rRev.right, kSr).nonFinite, 0u);
    CHECK(peakIn(rRev.left, 0.8, 1.5) > 0.05f);
  }
}

// --- Wavetable -----------------------------------------------------------------------

TEST(wavetable, position_morph_and_image_table) {
  Patch p = modePatch(SynthMode::Wavetable);
  // No table: the built-in basic table. Position 0 = sine.
  RenderResult r = renderWith(p, "0 note A4 100 0.5\n");
  CHECK_NEAR(measureHz(r.left, 0.1, 0.4), 440.0, 0.5);
  const float sinePeak = peakIn(r.left, 0.1, 0.4);
  p.channels[0].setParam("position", 1.0f);  // square
  r = renderWith(p, "0 note A4 100 0.5\n");
  CHECK(peakIn(r.left, 0.1, 0.4) > sinePeak * 1.05f);  // square (with Gibbs) is louder than the sine
  // Table from an image (through a loader).
  MemoryLoader loader;
  loader.image.width = 32;
  loader.image.height = 8;
  loader.image.channels = 1;
  loader.image.pixels.assign(32 * 8, 0.0f);
  for (int y = 0; y < 8; ++y)
    for (int x = 0; x < 32; ++x) loader.image.pixels[static_cast<size_t>(y) * 32 + x] = x < 16 ? 1.0f : 0.0f;
  p.tables[0].set("Images/test.png");
  p.tables[0].rows = 8;
  PreparedPatch pp;
  preparePatch(p, pp, &loader, kSr);
  REQUIRE(pp.res.table(1) != nullptr);
  CHECK_EQ(pp.res.table(1)->frameCount(), 8);
  CHECK(pp.warnings.empty());
  r = renderWith(p, "0 note A4 100 0.5\n", 128, {}, &loader);
  CHECK_NEAR(measureHz(r.left, 0.1, 0.4), 440.0, 0.5);
  // A missing file falls back to the built-in table with a warning.
  PreparedPatch none;
  preparePatch(p, none, nullptr, kSr);
  CHECK(none.res.table(1) == nullptr);
  CHECK(!none.warnings.empty());
}

// --- Files, JSON ---------------------------------------------------------------------

TEST(loader, wav_and_bmp_files) {
  // WAV at 44.1 kHz, stereo -> loaded and converted to the engine rate.
  std::vector<float> l(4410), r(4410);
  for (size_t i = 0; i < l.size(); ++i) {
    l[i] = 0.5f * std::sin(i * 0.05f);
    r[i] = -l[i];
  }
  const std::string wav = tmpPath("loader.wav");
  REQUIRE(writeWavStereo(wav, l, r, 44100, WavFormat::Pcm24));
  FileResourceLoader fl(OG_TEST_TMP_DIR);
  Patch p = modePatch(SynthMode::Sampler);
  p.samples[0].set("loader.wav");
  PreparedPatch pp;
  preparePatch(p, pp, &fl, kSr);
  REQUIRE(pp.res.sample(1) != nullptr);
  CHECK_EQ(pp.res.sample(1)->data->channels(), 2);
  CHECK_NEAR(static_cast<double>(pp.res.sample(1)->data->frames()), 4800.0, 1.0);
  // BMP image -> wave table.
  std::vector<uint8_t> rgb(16 * 4 * 3);
  for (int y = 0; y < 4; ++y)
    for (int x = 0; x < 16; ++x)
      for (int c = 0; c < 3; ++c) rgb[(static_cast<size_t>(y) * 16 + x) * 3 + c] = static_cast<uint8_t>(x * 16);
  writeBmp(tmpPath("loader.bmp"), 16, 4, rgb);
  ImageData img;
  std::string err;
  REQUIRE(fl.loadImage("loader.bmp", img, err));
  CHECK_EQ(img.width, 16);
  CHECK_EQ(img.height, 4);
  CHECK_NEAR(img.luma(15, 2), 240.0 / 255.0, 1e-3);
  std::vector<float> cycle;
  CHECK(fl.loadWave("loader.bmp?row=1", cycle, err));
  CHECK_EQ(cycle.size(), static_cast<size_t>(kWaveSize));
  AudioData missing;
  CHECK(!fl.loadAudio("missing.wav", missing, err));
  std::remove(wav.c_str());
}

TEST(loader, committed_png_asset_decodes) {
  ImageData img;
  std::string err;
  const std::string path = std::string(OG_SOURCE_DIR) + "/assets/images/stripes.png";
  REQUIRE(loadImageFile(path, img, err));
  CHECK(img.width > 0 && img.height > 0);
}

TEST(patch_json, v03_samples_and_tables) {
  Patch p = makeInitPatch();
  p.samples[3].set("Samples/piano_c4.wav");
  p.samples[3].root = 62;
  p.samples[3].lowKey = 40;
  p.samples[3].highVel = 90;
  p.samples[3].group = 2;
  p.samples[3].fine = -7.5f;
  p.tables[1].set("Images/photo.png");
  p.tables[1].rows = 32;
  p.tables[1].dcRemove = false;
  p.tables[1].normalize = TableNormalize::Global;
  const std::string a = patchToJson(p);
  Patch q;
  const PatchIoResult r = patchFromJson(a, q);
  REQUIRE(r.ok);
  CHECK(r.warnings.empty());
  CHECK(patchToJson(q) == a);
  CHECK(std::string(q.samples[3].source.data()) == "Samples/piano_c4.wav");
  CHECK_EQ(static_cast<int>(q.samples[3].root), 62);
  CHECK_EQ(static_cast<int>(q.samples[3].group), 2);
  CHECK_EQ(q.tables[1].rows, 32);
  CHECK(q.tables[1].normalize == TableNormalize::Global);
  CHECK(q.samples[0].empty());
}

TEST(engine, v03_block_invariance_and_no_alloc) {
  Patch p = makeInitPatch();
  p.samples[0].set("builtin:pluck");
  p.samples[1].set("builtin:noise");
  p.channels[0].setMode(SynthMode::Sampler);
  p.channels[0].setParam("play_mode", 1);
  p.channels[1].enabled = true;
  p.channels[1].setMode(SynthMode::Tape);
  p.channels[2].enabled = true;
  p.channels[2].setMode(SynthMode::Granular);
  p.channels[2].setParam("sample", 2);
  const char* sc = "0 note C3,G3 90 0.7\n0.3 note E4 100 0.5\n";
  const RenderResult a = renderWith(p, sc, 128);
  const RenderResult b = renderWith(p, sc, 37);
  const size_t n = std::min(a.left.size(), b.left.size());
  bool same = n > 30000;
  for (size_t i = 0; i < n && same; ++i) same = a.left[i] == b.left[i] && a.right[i] == b.right[i];
  CHECK(same);
  Patch w = makeInitPatch();
  w.channels[0].setMode(SynthMode::Wavetable);
  w.tables[0].set("builtin:formant");
  w.lfos[0].wave = LfoWave::Triangle;
  w.matrix[0] = {ModSource::Lfo1, ModDest::AMode1, 0.5f, ModSource::None};
  const RenderResult c = renderWith(w, sc, 128);
  const RenderResult d = renderWith(w, sc, 37);
  CHECK(std::equal(c.left.begin(), c.left.begin() + static_cast<std::ptrdiff_t>(std::min(c.left.size(), d.left.size())),
                   d.left.begin()));

  auto e = std::make_unique<Engine>();
  e->prepare(kSr, 128);
  p.voice.voices = 3;
  e->setPatch(p);
  std::vector<float> l(128), r(128), in(128, 0.1f);
  size_t allocs;
  {
    ogtest::AllocGuard guard;
    for (int k = 0; k < 300; ++k) {
      if (k % 5 == 0) e->postEvent(Event::noteOn(48 + (k / 5) % 24, 0.8f));
      if (k % 5 == 0 && k >= 30) e->postEvent(Event::noteOff(48 + ((k - 30) / 5) % 24));
      e->process(l.data(), r.data(), 128, in.data());
    }
    allocs = guard.count();
  }
  CHECK_EQ(allocs, 0u);
  CHECK_EQ(e->stats().nonFiniteSamples, 0u);
  e->collectGarbage();
}

TEST(tape, rewind_returns_the_tape_at_its_speed) {
  // v0.96.7: a released key's tape returns to its head at REWIND x the
  // playing speed; played again before it is back, it starts from there and
  // runs out sooner. INSTANT (0, the default) is the tape at its head.
  Patch p = modePatch(SynthMode::Tape);
  p.samples[0].set("builtin:sine");  // 1 s
  for (const char* k : {"hiss", "age", "wow", "flutter", "key_var", "motor"}) p.channels[0].setParam(k, 0.0f);
  p.channels[0].setParam("tape_length", 0.9f);
  // 0.6 s played, released (the stop fade: about 0.615 s of tape), played
  // again 0.1 s later and held.
  const char* score = "0 note C4 100 0.6\n0.7 note C4 100 1.5\n";
  RenderResult r = renderWith(p, score);
  CHECK(peakIn(r.left, 1.45, 1.55) > 0.1f);  // INSTANT: 0.9 s again
  p.channels[0].setParam("rewind", 4.0f);    // 0.34 s back in 85 ms: 0.63 s left
  r = renderWith(p, score);
  CHECK(peakIn(r.left, 1.20, 1.28) > 0.1f);
  CHECK(peakIn(r.left, 1.40, 1.55) < 1e-4f);
  p.channels[0].setParam("rewind", 2.0f);  // 0.17 s back: 0.46 s left
  r = renderWith(p, score);
  CHECK(peakIn(r.left, 1.05, 1.12) > 0.1f);
  CHECK(peakIn(r.left, 1.22, 1.55) < 1e-4f);
  CHECK_EQ(analyzeAudio(r.left, r.right, kSr).clicks, 0);
  // Long enough after the release the tape is back at its head.
  r = renderWith(p, "0 note C4 100 0.6\n1.2 note C4 100 1.5\n");
  CHECK(peakIn(r.left, 1.95, 2.05) > 0.1f);
  // Other keys have tapes of their own.
  r = renderWith(p, "0 note C4 100 0.6\n0.7 note D4 100 1.5\n");
  CHECK(peakIn(r.left, 1.45, 1.55) > 0.1f);
  // The screen's name for 0.
  const ParamDesc& d = modeOps(SynthMode::Tape).layout->params[modeOps(SynthMode::Tape).layout->find("rewind")];
  CHECK(formatParam(d, 0.0f) == "INSTANT");
  CHECK(formatParam(d, 16.0f) == "x16.00");
  CHECK(stepParam(d, 0.0f, 1, false) == 2.0f);
  CHECK(stepParam(d, 2.0f, -1, false) == 0.0f);
}
