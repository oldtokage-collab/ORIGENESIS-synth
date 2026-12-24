// v0.4: image grid, sine bank, Additive, Image Synth (incl. export), Image
// Filter (channel level), scales, patch JSON for images.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "alloc_guard.h"
#include "analysis.h"
#include "core/engine.h"
#include "core/fft.h"
#include "core/resources.h"
#include "core/scales.h"
#include "core/sine_bank.h"
#include "modes/mode.h"
#include "offline_render.h"
#include "patch_json.h"
#include "score.h"
#include "test.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;

// Image with given size; fill(x, y) -> brightness (gray) or (r, g, b).
ImageData makeImage(int w, int h, int ch, float (*fill)(int x, int y, int c)) {
  ImageData img;
  img.width = w;
  img.height = h;
  img.channels = ch;
  img.pixels.resize(static_cast<size_t>(w) * h * ch);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x)
      for (int c = 0; c < ch; ++c) img.pixels[(static_cast<size_t>(y) * w + x) * ch + c] = fill(x, y, c);
  return img;
}

class ImageLoader : public ResourceLoader {
 public:
  ImageData image;
  bool loadImage(const std::string&, ImageData& out, std::string&) override {
    out = image;
    return true;
  }
};

RenderResult renderWith(const Patch& p, const char* score, ResourceLoader* loader, int block = 128) {
  Score s;
  std::string err;
  if (!parseScore(score, s, err)) std::printf("score error: %s\n", err.c_str());
  RenderOptions o;
  o.blockSize = block;
  o.loader = loader;
  RenderResult r;
  if (!renderOffline(p, s, o, r, err)) std::printf("render error: %s\n", err.c_str());
  return r;
}

double peakHz(const std::vector<float>& x, double a, double b, double lo, double hi, double step = 0.5) {
  const size_t s = static_cast<size_t>(a * kSr), e = std::min(x.size(), static_cast<size_t>(b * kSr));
  double best = 0.0, bestF = lo;
  for (double f = lo; f <= hi; f += step) {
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

// Magnitude at f (Goertzel-like DFT over [a, b)).
double magAt(const std::vector<float>& x, double a, double b, double f) {
  const size_t s = static_cast<size_t>(a * kSr), e = std::min(x.size(), static_cast<size_t>(b * kSr));
  double re = 0.0, im = 0.0;
  for (size_t i = s; i < e; ++i) {
    const double w = 2.0 * 3.14159265358979 * f * i / kSr;
    re += x[i] * std::cos(w);
    im += x[i] * std::sin(w);
  }
  return std::sqrt(re * re + im * im) * 2.0 / static_cast<double>(e - s);
}

float peakIn(const std::vector<float>& x) {
  float p = 0.0f;
  for (float v : x) p = std::max(p, std::fabs(v));
  return p;
}

float rms(const std::vector<float>& x, double a, double b) {
  double s = 0.0;
  size_t n = 0;
  for (size_t i = static_cast<size_t>(a * kSr); i < std::min(x.size(), static_cast<size_t>(b * kSr)); ++i) {
    s += static_cast<double>(x[i]) * x[i];
    ++n;
  }
  return n ? static_cast<float>(std::sqrt(s / n)) : 0.0f;
}

Patch basePatch(SynthMode m) {
  Patch p = makeInitPatch();
  p.channels[0].setMode(m);
  p.channels[0].amp.velSens = 0.0f;
  p.channels[0].amp.env = envAdsr(2.0f, 10.0f, 1.0f, 20.0f);
  return p;
}

}  // namespace

// --- Image grid, sine bank, scales ---------------------------------------------

TEST(image, grid_resampling_and_rows) {
  // 2048 x 32 gray image: brightness = row / 31.
  const ImageData img = makeImage(2048, 32, 1, [](int, int y, int) { return y / 31.0f; });
  ImageGrid g;
  g.build(img);
  CHECK_EQ(g.cols(), ImageGrid::kMaxCols);
  CHECK(!g.color());
  CHECK(g.at(ImageGrid::Luma, 0, 0) < 0.05f);
  CHECK(g.at(ImageGrid::Luma, ImageGrid::kRows - 1, 500) > 0.95f);
  // 32 rows view of a 128-row grid: averages of 4 grid rows, increasing.
  float prev = -1.0f;
  for (int r = 0; r < 32; ++r) {
    const float v = g.rowValue(ImageGrid::Luma, 32, r, 10);
    CHECK(v > prev);
    prev = v;
  }
  // Colour planes.
  const ImageData rgb = makeImage(16, 256, 3, [](int, int, int c) { return c == 0 ? 1.0f : 0.0f; });
  g.build(rgb);
  CHECK(g.color());
  CHECK_EQ(g.cols(), 16);
  CHECK_NEAR(g.at(ImageGrid::Red, 50, 3), 1.0, 1e-6);
  CHECK_NEAR(g.at(ImageGrid::Green, 50, 3), 0.0, 1e-6);
  CHECK_NEAR(g.at(ImageGrid::Luma, 50, 3), 0.299, 1e-3);
}

TEST(image, sine_bank_accuracy) {
  initDspTables();
  std::vector<float> mem(SineBank::floatsFor(8));
  SineBank bank;
  bank.attach(mem.data(), 8);
  bank.resetPeriod();
  const uint32_t inc440 = static_cast<uint32_t>(440.0 / kSr * 4294967296.0);
  const uint32_t inc30 = static_cast<uint32_t>(30.0 / kSr * 4294967296.0);
  std::vector<float> out(static_cast<size_t>(kSr * 4), 0.0f);
  for (size_t pos = 0; pos < out.size(); pos += 32) {
    bank.update(0, inc440, 0.5f, 0.5f, 32, pos == 0);
    bank.update(1, inc30, 0.25f, 0.25f, 32, pos == 0);
    bank.setCount(2);
    bank.endUpdate(32);
    bank.render(out.data() + pos, nullptr, 32);
  }
  // No amplitude drift after 4 s, exact frequencies, no clicks.
  CHECK_NEAR(magAt(out, 3.0, 4.0, 440.0), 0.5, 0.01);
  CHECK_NEAR(magAt(out, 3.0, 4.0, 30.0), 0.25, 0.01);
  CHECK_EQ(analyzeAudio(out, out, kSr).clicks, 0);
}

TEST(image, scales) {
  CHECK_EQ(scaleDegreeOffset(1, 0), 0);    // major
  CHECK_EQ(scaleDegreeOffset(1, 2), 4);
  CHECK_EQ(scaleDegreeOffset(1, 7), 12);
  CHECK_EQ(scaleDegreeOffset(1, 9), 16);
  CHECK_EQ(scaleDegreeOffset(14, 5), 12);  // major pentatonic
  CHECK_EQ(scaleDegreeOffset(0, 13), 13);  // chromatic
  CHECK(std::string(kScaleNames[15]) == "Minor Pentatonic");
}

// --- Additive ----------------------------------------------------------------------

TEST(additive, spectrum_shapes_stretch_and_nyquist) {
  Patch p = basePatch(SynthMode::Additive);
  p.channels[0].setParam("random_phase", 0.0f);
  // Saw: partial h has amplitude 1/h.
  RenderResult r = renderWith(p, "0 note A2 100 1\n", nullptr);
  const double h1 = magAt(r.left, 0.2, 0.9, 110.0), h2 = magAt(r.left, 0.2, 0.9, 220.0),
               h3 = magAt(r.left, 0.2, 0.9, 330.0);
  CHECK_NEAR(h2 / h1, 0.5, 0.03);
  CHECK_NEAR(h3 / h1, 1.0 / 3.0, 0.03);
  // Square (spectrum B at morph 1): no even partials.
  p.channels[0].setParam("morph", 1.0f);
  p.channels[0].setParam("tilt_b", 0.0f);
  r = renderWith(p, "0 note A2 100 1\n", nullptr);
  CHECK(magAt(r.left, 0.2, 0.9, 220.0) < 0.01 * magAt(r.left, 0.2, 0.9, 110.0));
  CHECK_NEAR(magAt(r.left, 0.2, 0.9, 330.0) / magAt(r.left, 0.2, 0.9, 110.0), 1.0 / 3.0, 0.03);
  // Stretch: partial 2 at 2^(1 + 0.2) x f0.
  p.channels[0].setParam("morph", 0.0f);
  p.channels[0].setParam("stretch", 0.2f);
  r = renderWith(p, "0 note A2 100 1\n", nullptr);
  CHECK_NEAR(peakHz(r.left, 0.2, 0.9, 230.0, 270.0), 110.0 * std::pow(2.0, 1.2), 1.0);
  // A high note: partials above Nyquist are not computed (no aliasing):
  // A6 = 1760 Hz, 64 partials would reach 112 kHz.
  p.channels[0].setParam("stretch", 0.0f);
  p.channels[0].setParam("partials", 64);
  r = renderWith(p, "0 note A6 100 1\n", nullptr);
  double harm = 0.0;
  for (int h = 1; h * 1760.0 < 24000.0; ++h) harm += std::pow(magAt(r.left, 0.2, 0.9, 1760.0 * h), 2.0);
  const double total = 2.0 * std::pow(rms(r.left, 0.2, 0.9), 2.0);
  CHECK(harm > 0.95 * total);
  CHECK_EQ(analyzeAudio(r.left, r.right, kSr).nonFinite, 0u);
  // Sine shape: amplitude 1 (x channel gains).
  p.channels[0].setParam("shape_a", 3.0f);
  r = renderWith(p, "0 note A4 100 1\n", nullptr);
  CHECK_NEAR(magAt(r.left, 0.2, 0.9, 440.0), 0.8 * 0.7071 * 0.5, 0.01);
}

TEST(additive, morph_is_smooth) {
  Patch p = basePatch(SynthMode::Additive);
  p.envelopes[0] = envAdsr(400.0f, 10.0f, 1.0f, 10.0f);
  p.matrix[0] = {ModSource::Env1, ModDest::AMode1, 1.0f, ModSource::None};  // morph
  const RenderResult r = renderWith(p, "0 note C3 100 1\n", nullptr);
  CHECK_EQ(analyzeAudio(r.left, r.right, kSr).clicks, 0);
  CHECK(peakIn(r.left) > 0.05f);
}

// --- Image Synth -------------------------------------------------------------------

TEST(imagesynth, row_pitch_time_and_transpose) {
  // 64 x 64 image; left half: row 40 bright, right half: row 20 bright.
  ImageLoader loader;
  loader.image = makeImage(64, 64, 1, [](int x, int y, int) {
    return (x < 32 && y == 40) || (x >= 32 && y == 20) ? 1.0f : 0.0f;
  });
  Patch p = basePatch(SynthMode::ImageSynth);
  p.images[0].set("test.png");
  p.channels[0].setParam("rows", 1);        // 64 rows
  p.channels[0].setParam("mapping", 1);     // semitones
  p.channels[0].setParam("low_note", 36);
  p.channels[0].setParam("duration", 2.0f);
  p.channels[0].setParam("threshold", 0.0f);
  // Row 40 from the top of 64 = 23 from the bottom -> note 59; row 20 -> 79.
  RenderResult r = renderWith(p, "0 note C4 100 2\n", &loader);
  CHECK_NEAR(peakHz(r.left, 0.2, 0.8, 200.0, 300.0), 440.0 * std::exp2((59 - 69) / 12.0), 1.0);
  CHECK_NEAR(peakHz(r.left, 1.2, 1.8, 700.0, 900.0), 440.0 * std::exp2((79 - 69) / 12.0), 2.0);
  // The played key transposes (base key 60): C5 = +12.
  r = renderWith(p, "0 note C5 100 1\n", &loader);
  CHECK_NEAR(peakHz(r.left, 0.2, 0.8, 400.0, 600.0), 440.0 * std::exp2((71 - 69) / 12.0), 1.0);
  // Loop off: silence after the duration.
  p.channels[0].setParam("loop", 0.0f);
  r = renderWith(p, "0 note C4 100 3\n", &loader);
  CHECK(rms(r.left, 0.2, 1.8) > 0.003f);
  CHECK(rms(r.left, 2.2, 2.9) < 1e-4f);
  CHECK_EQ(analyzeAudio(r.left, r.right, kSr).clicks, 0);
}

TEST(imagesynth, colour_stereo_and_continuous_mapping) {
  ImageLoader loader;
  // Red only: left channel only.
  loader.image = makeImage(16, 16, 3, [](int, int y, int c) { return c == 0 && y == 8 ? 1.0f : 0.0f; });
  Patch p = basePatch(SynthMode::ImageSynth);
  p.images[0].set("red.png");
  p.channels[0].setParam("rows", 0);  // 32
  const RenderResult r = renderWith(p, "0 note C4 100 1\n", &loader);
  CHECK(rms(r.left, 0.2, 0.9) > 0.005f);
  CHECK(rms(r.right, 0.2, 0.9) < 0.1f * rms(r.left, 0.2, 0.9));
  // Continuous mapping: top row = high_hz, bottom = low_hz.
  ImageLoader top;
  top.image = makeImage(8, 32, 1, [](int, int y, int) { return y == 0 ? 1.0f : 0.0f; });
  Patch q = basePatch(SynthMode::ImageSynth);
  q.images[0].set("top.png");
  q.channels[0].setParam("rows", 0);
  q.channels[0].setParam("high_hz", 2000.0f);
  const RenderResult t = renderWith(q, "0 note C4 100 1\n", &top);
  CHECK_NEAR(peakHz(t.left, 0.2, 0.9, 1900.0, 2100.0), 2000.0, 1.0);
}

TEST(imagesynth, export_as_sample) {
  ImageLoader loader;
  loader.image = makeImage(64, 64, 1, [](int x, int y, int) { return ((x / 8 + y / 8) % 2) ? 0.9f : 0.1f; });
  Patch p = basePatch(SynthMode::Sampler);
  p.samples[0].set("imagesynth:img.png?seconds=1.5&rows=32&mapping=scale&scale=minor_pentatonic");
  PreparedPatch pp;
  preparePatch(p, pp, &loader, kSr);
  CHECK(pp.warnings.empty());
  REQUIRE(pp.res.sample(1) != nullptr);
  CHECK_NEAR(static_cast<double>(pp.res.sample(1)->data->frames()), 1.5 * kSr, 2.0);
  // The exported sample plays polyphonically.
  const RenderResult r = renderWith(p, "0 note C4,E4,G4 100 1\n", &loader);
  CHECK(rms(r.left, 0.1, 0.9) > 0.01f);
  CHECK_EQ(r.stats.peakVoices, 3);
  // Unknown keys are reported.
  p.samples[0].set("imagesynth:img.png?nope=1");
  PreparedPatch bad;
  preparePatch(p, bad, &loader, kSr);
  CHECK(!bad.warnings.empty());
}

// --- Image Filter ------------------------------------------------------------------

TEST(imagefilter, bands_and_time_axis) {
  ImageLoader loader;
  // Only the bottom quarter bright: a low-pass-like response.
  loader.image = makeImage(32, 64, 1, [](int, int y, int) { return y >= 48 ? 1.0f : 0.0f; });
  Patch p = basePatch(SynthMode::VA);
  p.channels[0].setParam("main_wave", 4);  // white noise
  p.channels[0].slots[0].setType(ProcType::ImageFilter);
  p.images[0].set("low.png");
  RenderResult r = renderWith(p, "0 note C4 100 1\n", &loader);
  std::vector<float> lo = r.left;
  // Compare band energy: low band much louder than high band.
  CHECK(magAt(lo, 0.2, 0.9, 150.0) > 4.0 * magAt(lo, 0.2, 0.9, 6000.0));
  // Time axis (reset): left half bright, right half dark, 1 s duration.
  loader.image = makeImage(32, 64, 1, [](int x, int, int) { return x < 16 ? 1.0f : 0.0f; });
  p.channels[0].setSlotParam(0, "duration", 1.0f);
  p.channels[0].setSlotParam(0, "loop", 0.0f);
  r = renderWith(p, "0.5 note C4 100 1.2\n", &loader);  // reset at the first note-on (0.5 s)
  CHECK(rms(r.left, 0.6, 0.9) > 4.0f * rms(r.left, 1.1, 1.5));
  CHECK_EQ(analyzeAudio(r.left, r.right, kSr).nonFinite, 0u);
  // All gains at 1: about unity loudness (normalization).
  loader.image = makeImage(8, 64, 1, [](int, int, int) { return 1.0f; });
  Patch flat = p;
  flat.channels[0].slots[0].setType(ProcType::Off);
  const RenderResult dry = renderWith(flat, "0 note C4 100 1\n", &loader);
  r = renderWith(p, "0 note C4 100 1\n", &loader);
  const float ratio = rms(r.left, 0.2, 0.9) / rms(dry.left, 0.2, 0.9);
  CHECK(ratio > 0.5f && ratio < 1.6f);
}

TEST(imagefilter, runs_once_per_channel_and_block_invariant) {
  ImageLoader loader;
  loader.image = makeImage(64, 64, 3, [](int x, int y, int c) {
    return static_cast<float>(((x * (c + 1) + y * 3) % 17) / 16.0);
  });
  Patch p = makeInitPatch();
  p.channels[0].slots[1].setType(ProcType::ImageFilter);
  p.channels[0].setSlotParam(1, "time_mode", 2);  // sync loop
  p.channels[1].enabled = true;
  p.channels[1].setMode(SynthMode::Additive);
  p.channels[2].enabled = true;
  p.channels[2].setMode(SynthMode::ImageSynth);
  p.images[0].set("x.png");
  const char* sc = "0 note C3,G3 90 0.6\n0.3 tempo 140\n0.4 note E4 100 0.4\n";
  const RenderResult a = renderWith(p, sc, &loader, 128);
  const RenderResult b = renderWith(p, sc, &loader, 37);
  const size_t n = std::min(a.left.size(), b.left.size());
  bool same = n > 30000;
  for (size_t i = 0; i < n && same; ++i) same = a.left[i] == b.left[i] && a.right[i] == b.right[i];
  CHECK(same);

  auto e = std::make_unique<Engine>();
  e->prepare(kSr, 128);
  p.voice.voices = 3;
  e->setPatch(p, &loader);
  std::vector<float> l(128), r(128);
  size_t allocs;
  {
    ogtest::AllocGuard guard;
    for (int k = 0; k < 200; ++k) {
      if (k % 5 == 0) e->postEvent(Event::noteOn(48 + (k / 5) % 24, 0.8f));
      if (k % 5 == 0 && k >= 30) e->postEvent(Event::noteOff(48 + ((k - 30) / 5) % 24));
      e->process(l.data(), r.data(), 128);
    }
    allocs = guard.count();
  }
  CHECK_EQ(allocs, 0u);
  CHECK_EQ(e->stats().nonFiniteSamples, 0u);
  e->collectGarbage();
}

TEST(patch_json, v04_images) {
  Patch p = makeInitPatch();
  p.images[2].set("Images/photo.jpg");
  p.channels[0].slots[0].setType(ProcType::ImageFilter);
  p.channels[0].setSlotParam(0, "bands", 32);
  p.channels[1].enabled = true;
  p.channels[1].setMode(SynthMode::ImageSynth);
  p.channels[1].setParam("scale", 12);
  const std::string a = patchToJson(p);
  Patch q;
  const PatchIoResult r = patchFromJson(a, q);
  REQUIRE(r.ok);
  CHECK(r.warnings.empty());
  CHECK(patchToJson(q) == a);
  CHECK(std::string(q.images[2].source.data()) == "Images/photo.jpg");
  CHECK_NEAR(q.channels[1].param("scale"), 12.0, 0);
}
