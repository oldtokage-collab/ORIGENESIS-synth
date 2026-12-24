// v0.98.8.4 (SPEC 6.3, SPEC 19 #129): a Wavetable table from a recording,
// cut at its pitch (app/table_maker), and the table file the engine reads.
#include <cmath>
#include <string>
#include <vector>

#include "core/resources.h"
#include "table_maker.h"
#include "test.h"
#include "wav.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;
constexpr double kPi = 3.14159265358979;

// `hz` for `seconds`; `bright(t)` 0 .. 1 adds the 2nd .. 6th harmonics.
template <class F>
std::vector<float> voice(double hz, double seconds, F bright, double vibratoCents = 0.0) {
  std::vector<float> x(static_cast<size_t>(seconds * kSr));
  double ph = 0.0;
  for (size_t i = 0; i < x.size(); ++i) {
    const double t = static_cast<double>(i) / x.size();
    const double f = hz * std::pow(2.0, vibratoCents / 1200.0 * std::sin(2.0 * kPi * 5.0 * i / kSr));
    ph += f / kSr;
    const double b = bright(t);
    double v = std::sin(2.0 * kPi * ph);
    for (int h = 2; h <= 6; ++h) v += b * std::sin(2.0 * kPi * ph * h) / h;
    x[i] = static_cast<float>(0.4 * v);
  }
  return x;
}

// The share of a frame's energy above the fundamental (0 .. 1).
double harmonics(const float* f) {
  double total = 0.0, fund = 0.0;
  double c = 0.0, s = 0.0;
  for (int t = 0; t < kTableFrameSize; ++t) {
    total += static_cast<double>(f[t]) * f[t];
    c += f[t] * std::cos(2.0 * kPi * t / kTableFrameSize);
    s += f[t] * std::sin(2.0 * kPi * t / kTableFrameSize);
  }
  fund = 2.0 * (c * c + s * s) / kTableFrameSize;
  return total > 0.0 ? 1.0 - fund / total : 0.0;
}

double correlation(const float* a, const float* b) {
  double ab = 0.0, aa = 0.0, bb = 0.0;
  for (int t = 0; t < kTableFrameSize; ++t) {
    ab += static_cast<double>(a[t]) * b[t];
    aa += static_cast<double>(a[t]) * a[t];
    bb += static_cast<double>(b[t]) * b[t];
  }
  return ab / std::sqrt(aa * bb + 1e-30);
}

}  // namespace

TEST(material, table_from_a_sine) {
  const auto x = voice(220.0, 1.0, [](double) { return 0.0; });
  TableMakeParams p;
  p.frames = 4;
  const TableMakeResult t = makeTable(x, kSr, 0, x.size(), p);
  REQUIRE(t.ok);
  CHECK_EQ(t.count, 4);
  CHECK_NEAR(t.hz, 220.0, 0.5);
  REQUIRE(t.frames.size() == 4u * kTableFrameSize);
  // Each frame is one cycle from a rising zero crossing: 0.9 sin.
  double worst = 0.0;
  for (int k = 0; k < 4; ++k)
    for (int i = 0; i < kTableFrameSize; ++i)
      worst = std::max(worst, std::fabs(t.frames[static_cast<size_t>(k * kTableFrameSize + i)] - 0.9 * std::sin(2.0 * kPi * i / kTableFrameSize)));
  CHECK(worst < 0.02);
  // The pitch given instead: the same.
  p.hz = 220.0;
  const TableMakeResult g = makeTable(x, kSr, 0, x.size(), p);
  REQUIRE(g.ok);
  CHECK(correlation(g.frames.data(), t.frames.data()) > 0.999);
}

TEST(material, table_follows_the_timbre_and_stays_aligned) {
  // The timbre goes from a sine to a bright tone (a vowel moving), with a
  // little vibrato: the first frame is plain, the last bright; neighbours
  // are alike (aligned); the wrap has no step.
  const auto x = voice(200.0, 2.0, [](double t) { return t; }, 20.0);
  TableMakeParams p;
  p.frames = 16;
  const TableMakeResult t = makeTable(x, kSr, 0, x.size(), p);
  REQUIRE(t.ok);
  CHECK(harmonics(t.frames.data()) < 0.05);
  CHECK(harmonics(t.frames.data() + 15 * kTableFrameSize) > 0.15);
  for (int k = 1; k < 16; ++k)
    CHECK(correlation(t.frames.data() + (k - 1) * kTableFrameSize, t.frames.data() + k * kTableFrameSize) > 0.95);
  for (int k = 0; k < 16; ++k) {
    const float* f = t.frames.data() + k * kTableFrameSize;
    const double step = std::fabs(f[0] - f[kTableFrameSize - 1]);
    const double slope = std::fabs(f[1] - f[0]) + std::fabs(f[kTableFrameSize - 1] - f[kTableFrameSize - 2]);
    CHECK(step < slope + 0.02);  // no bigger than the slope there
  }
}

TEST(material, table_refuses_unpitched_and_saves) {
  std::vector<float> noise(48000);
  uint32_t s = 7;
  for (float& v : noise) {
    s = s * 1664525u + 1013904223u;
    v = static_cast<float>((s >> 8) & 0xFFFF) / 65536.0f - 0.5f;
  }
  const TableMakeResult n = makeTable(noise, kSr, 0, noise.size(), TableMakeParams{});
  CHECK(!n.ok);
  CHECK(n.error == "unpitched");
  CHECK(!makeTable(noise, kSr, 0, 1000, TableMakeParams{}).ok);  // too short
  // Saved, the engine reads it as that many frames.
  const auto x = voice(330.0, 1.0, [](double t) { return 0.5 * t; });
  TableMakeParams p;
  p.frames = 8;
  const TableMakeResult t = makeTable(x, kSr, 0, x.size(), p);
  REQUIRE(t.ok);
  const std::string path = std::string(OG_TEST_TMP_DIR) + "/v09884_table.wav";
  REQUIRE(saveTable(path, t));
  WavInfo info;
  REQUIRE(readWavInfo(path, info));
  CHECK_EQ(info.frames, 8 * kTableFrameSize);
  WavData d;
  REQUIRE(readWav(path, d));
  AudioData a;
  a.channels = 1;
  a.sampleRate = d.sampleRate;
  a.samples = d.samples;
  CHECK_EQ(tableFromAudio(a, TableNormalize::Row).size(), 8u * kTableFrameSize);
  // One cycle (a user wave).
  const TableMakeResult w = makeSingleWave(x, kSr, 12000, x.size(), TableMakeParams{});
  REQUIRE(w.ok);
  CHECK_EQ(w.count, 1);
  CHECK_EQ(w.frames.size(), static_cast<size_t>(kTableFrameSize));
}

// --- The TABLE page ------------------------------------------------------------------

#include <chrono>
#include <filesystem>
#include <thread>

#include "app.h"
#include "core/engine.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "sample_edit.h"
#include "synth.h"

namespace {

ui::Fonts& tableFonts() {
  static ui::Fonts f;
  static bool once = false;
  if (!once) {
    once = true;
    f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts");
  }
  return f;
}

struct TableRig {
  Engine engine;
  ui::Synth synth{engine};
  ui::App app{tableFonts(), &synth};
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  explicit TableRig(const std::string& data) {
    engine.prepare(kSr);
    synth.scanData(data);
    synth.useInitPatch();
    step();
  }
  void step() {
    std::vector<float> l(128), r(128);
    for (int i = 0; i < 6; ++i) engine.process(l.data(), r.data(), 128);
    ms += 30.0;
    app.draw(canvas, ms);
  }
  void tap(ui::Key k, int times = 1) {
    for (int t = 0; t < times; ++t) {
      std::vector<ui::KeyAction> acts;
      in.keyDown(k, ms, acts);
      in.keyUp(k, ms + 5.0, acts);
      for (const auto& a : acts) app.handle(a, ms);
      step();
    }
  }
};

}  // namespace

TEST(material, table_page_save_and_one_wave) {
  namespace fs = std::filesystem;
  const fs::path root = fs::path(OG_TEST_TMP_DIR) / "v09884_data";
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root / "Samples");
  fs::create_directories(root / "Patches");
  AudioData a;
  a.channels = 1;
  a.sampleRate = kSr;
  a.samples.push_back(voice(220.0, 2.0, [](double t) { return t; }, 10.0));
  REQUIRE(saveSampleWav((root / "Samples/vowel.wav").string(), a));
  TableRig r(root.string());
  using ui::Key;
  r.tap(Key::Tab, 8);  // SMP
  r.tap(Key::Enter);   // FILES
  r.tap(Key::K8);      // EDIT
  REQUIRE(r.app.smpScreen().page() == ui::SmpScreen::Edit);
  r.tap(Key::Esc);     // the page column
  r.tap(Key::X);       // TABLE
  r.tap(Key::Enter);
  REQUIRE(r.app.smpScreen().page() == ui::SmpScreen::Table);
  for (int i = 0; i < 3000 && !(r.app.smpScreen().tableResult().ok && !r.app.smpScreen().tableBusy()); ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
    r.step();
  }
  REQUIRE(r.app.smpScreen().tableResult().ok);
  CHECK_EQ(r.app.smpScreen().tableResult().count, 16);
  CHECK_NEAR(r.app.smpScreen().tableResult().hz, 220.0, 2.0);
  r.tap(Key::K7);  // SAVE: the name, ENTER
  r.tap(Key::Enter);
  WavInfo info;
  REQUIRE(readWavInfo((root / "Tables/vowel_wt.wav").string(), info));
  CHECK_EQ(info.frames, 16 * kTableFrameSize);
  CHECK_EQ(info.channels, 1);
  r.tap(Key::K8);  // 1 WAVE at S
  r.tap(Key::Enter);
  REQUIRE(readWavInfo((root / "Tables/vowel_wave.wav").string(), info));
  CHECK_EQ(info.frames, kTableFrameSize);
}
