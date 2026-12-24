// v0.98.8.5 (SPEC 19 #130): GROUP shown from 1, the edit job that keeps
// what it loaded, the phase table of the whole-number resampling, TABLE with
// the view's pitch track, PERF > ARP's TEMPO, PLAY's chord name.
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "core/params.h"
#include "core/resources.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "modes/mode.h"
#include "pitch.h"
#include "play.h"
#include "sample_edit.h"
#include "synth.h"
#include "table_maker.h"
#include "test.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;
constexpr double kPi2 = 3.14159265358979323846;

// The resampling as it was computed before v0.98.8.5 (every tap's sin / cos).
std::vector<float> tapByTap(const std::vector<float>& in, double inRate, double outRate) {
  const double ratio = outRate / inRate;
  const double fc = 0.5 * std::min(1.0, ratio) * 0.92;
  const int zeros = 16;
  const double half = zeros / (2.0 * fc);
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
      const double s = std::fabs(x) < 1e-12 ? 2.0 * fc : std::sin(2.0 * kPi2 * fc * x) / (kPi2 * x);
      const double w = 0.42 + 0.5 * std::cos(kPi2 * x / half) + 0.08 * std::cos(2.0 * kPi2 * x / half);
      acc += in[static_cast<size_t>(k)] * s * w;
    }
    out[o] = static_cast<float>(acc);
  }
  return out;
}

std::vector<float> testSignal(size_t n, double rate) {
  std::vector<float> x(n);
  uint32_t s = 5;
  for (size_t i = 0; i < n; ++i) {
    s = s * 1664525u + 1013904223u;
    x[i] = static_cast<float>(0.4 * std::sin(2.0 * kPi2 * 440.0 * i / rate) + 0.2 * std::sin(2.0 * kPi2 * 3700.0 * i / rate) +
                              0.05 * ((s >> 8) / 16777216.0 - 0.5));
  }
  return x;
}

ui::Fonts& fonts() {
  static ui::Fonts f;
  static bool once = false;
  if (!once) {
    once = true;
    f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts");
  }
  return f;
}

}  // namespace

TEST(material, group_shown_from_one) {
  // The CH screen's GROUP row counts as the tape set screens do (1 .. 4);
  // the patch keeps 0 .. 3.
  for (SynthMode m : {SynthMode::Tape, SynthMode::Sampler}) {
    const ParamLayout& lay = *modeOps(m).layout;
    const int g = lay.find("group");
    REQUIRE(g >= 0);
    CHECK(formatParam(lay.params[g], 0.0f) == "1");
    CHECK(formatParam(lay.params[g], 3.0f) == "4");
    CHECK(lay.params[g].max == 3.0f);
  }
}

TEST(resample, whole_rates_by_the_phase_table) {
  // 44.1 k -> 48 k (147 : 160) and back, 22.05 k, 32 k: the phase table gives
  // what the taps computed one by one gave (to float's last bits).
  const std::vector<float> x = testSignal(30000, 44100.0);
  for (const auto& rates : {std::pair<double, double>{44100.0, 48000.0}, {48000.0, 44100.0}, {22050.0, 48000.0}, {32000.0, 48000.0}}) {
    const std::vector<float> a = resample(x, rates.first, rates.second), b = tapByTap(x, rates.first, rates.second);
    REQUIRE(a.size() == b.size());
    float worst = 0.0f;
    for (size_t i = 0; i < a.size(); ++i) worst = std::max(worst, std::fabs(a[i] - b[i]));
    CHECK(worst < 1e-6f);
  }
  // The 2:1 halving (every sample level) is still bit for bit the same.
  const std::vector<float> h = resample(x, 2.0, 1.0), ht = tapByTap(x, 2.0, 1.0);
  REQUIRE(h.size() == ht.size());
  CHECK(std::memcmp(h.data(), ht.data(), h.size() * sizeof(float)) == 0);
  // And much faster (7.5 s of a 44.1 k tape).
  const std::vector<float> tape = testSignal(static_cast<size_t>(7.5 * 44100), 44100.0);
  auto t0 = std::chrono::steady_clock::now();
  const std::vector<float> fast = resample(tape, 44100.0, 48000.0);
  const double fastMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  t0 = std::chrono::steady_clock::now();
  const std::vector<float> slow = tapByTap(tape, 44100.0, 48000.0);
  const double slowMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  std::printf("    resample 7.5 s 44.1k -> 48k: %.1f ms (taps one by one %.1f ms)\n", fastMs, slowMs);
  CHECK(fastMs * 4.0 < slowMs);
}

TEST(material, table_with_the_views_track_is_the_same) {
  // SMP > TABLE passes the pitch track it made for the view: the same table.
  std::vector<float> x(96000);
  double ph = 0.0;
  for (size_t i = 0; i < x.size(); ++i) {
    const double t = static_cast<double>(i) / x.size();
    ph += 200.0 * (1.0 + 0.01 * std::sin(2.0 * kPi2 * 5.0 * i / kSr)) / kSr;
    x[i] = static_cast<float>(0.4 * (std::sin(2.0 * kPi2 * ph) + t * 0.5 * std::sin(4.0 * kPi2 * ph)));
  }
  TableMakeParams p;
  p.frames = 16;
  const TableMakeResult a = makeTable(x, kSr, 1000, x.size() - 1000, p);
  const std::vector<PitchFrame> track = pitchTrack(x, kSr, 1000, x.size() - 1000, 512);
  const TableMakeResult b = makeTable(x, kSr, 1000, x.size() - 1000, p, &track);
  REQUIRE(a.ok);
  REQUIRE(b.ok);
  REQUIRE(a.frames.size() == b.frames.size());
  CHECK(std::memcmp(a.frames.data(), b.frames.data(), a.frames.size() * sizeof(float)) == 0);
  CHECK(a.hz == b.hz);
}

TEST(ui, edit_job_keeps_what_it_loaded) {
  // A tape being loaded on the worker and a knob turned meanwhile: the job
  // starts again with the material it loaded (it threw it away and loaded
  // every tape again, so new tapes did not sound while anything was touched).
  namespace fs = std::filesystem;
  const fs::path root = fs::path(OG_TEST_TMP_DIR) / "v09885_data";
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root / "Patches");
  fs::create_directories(root / "Tapes");
  {
    std::ofstream f(root / "Patches" / "tape.json");
    f << R"({"format": 2, "name": "T", "channels": [{"mode": "tape"}]})";
  }
  AudioData a;
  a.channels = 1;
  a.sampleRate = 44100.0;
  a.samples.push_back(testSignal(static_cast<size_t>(20 * 44100), 44100.0));
  REQUIRE(saveSampleWav((root / "Tapes" / "long.wav").string(), a));
  Engine e;
  e.prepare(kSr);
  ui::Synth s(e);
  REQUIRE(s.scanData(root.string()) == 1);
  REQUIRE(s.selectPatch(0));
  s.setBackgroundEdits(true);
  SampleSlot slot;
  slot.set("Tapes/long.wav");
  s.setSampleSlots({{0, slot}}, {});
  s.setParam(0, modeOps(SynthMode::Tape).layout->find("age"), 0.7f);  // while it loads
  s.waitLoad();
  const ui::Synth::PrepStats st = s.prepStats();
  CHECK_EQ(st.edits, 2);
  std::printf("    the load %.1f ms, the job again %.1f ms\n", st.editMaxMs, st.editSumMs - st.editMaxMs);
  CHECK(st.editSumMs - st.editMaxMs < st.editMaxMs / 4.0);  // the second did not load the tape again
}

TEST(ui, chord_names_on_play) {
  CHECK(ui::PlayScreen::chordOf({60, 64, 67, 71}) == "CM7");
  CHECK(ui::PlayScreen::chordOf({57, 60, 64}) == "Am");
  CHECK(ui::PlayScreen::chordOf({64, 67, 72}) == "C/E");  // the first inversion
  CHECK(ui::PlayScreen::chordOf({60, 64}) == "");          // two notes: no name
  CHECK(ui::PlayScreen::chordOf({60, 72, 84}) == "");      // one pitch class
}

TEST(ui, perf_arp_tempo_row) {
  // PERF > ARP: TEMPO before RATE, +-1 (Shift +-10), 40 .. 300.
  Engine engine;
  engine.prepare(kSr);
  ui::Synth synth(engine);
  synth.useInitPatch();
  ui::App app(fonts(), &synth);
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  auto step = [&] {
    std::vector<float> l(128), r(128);
    engine.process(l.data(), r.data(), 128);
    ms += 30.0;
    app.draw(canvas, ms);
  };
  auto tap = [&](ui::Key k, bool shift = false) {
    std::vector<ui::KeyAction> acts;
    if (shift) in.keyDown(ui::Key::Shift, ms, acts);
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    if (shift) in.keyUp(ui::Key::Shift, ms + 6.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    step();
  };
  synth.setTempo(120.0);
  step();
  for (int i = 0; i < 5; ++i) tap(ui::Key::Tab);  // PERF
  tap(ui::Key::Enter);                            // the ARP rows
  tap(ui::Key::X);                                // TEMPO
  tap(ui::Key::C);
  CHECK(std::fabs(synth.tempo() - 121.0) < 1e-9);
  tap(ui::Key::C, true);
  CHECK(std::fabs(synth.tempo() - 131.0) < 1e-9);
  for (int i = 0; i < 20; ++i) tap(ui::Key::C, true);
  CHECK(std::fabs(synth.tempo() - 300.0) < 1e-9);
  for (int i = 0; i < 30; ++i) tap(ui::Key::Z, true);
  CHECK(std::fabs(synth.tempo() - 40.0) < 1e-9);
}
