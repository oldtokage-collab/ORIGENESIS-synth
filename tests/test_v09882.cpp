// v0.98.8.2 (SPEC 8.2, SPEC 19 #126): SMP > EDIT. The eight processes on a
// part (editSample), stopping a long one, the lengths, mono saved as mono,
// and the page: open from FILES, S / E, TRIM then NORMALIZE applied, SAVE
// as a new file next to the original, DEL twice reads it again, the length
// limit.
#include <chrono>
#include <cmath>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "sample_edit.h"
#include "synth.h"
#include "test.h"
#include "wav.h"

using namespace og;
using og::ui::Key;

namespace {

constexpr double kSr = 48000.0;
namespace fs = std::filesystem;

AudioData tone(double seconds, int channels = 1, float amp = 0.25f) {
  AudioData a;
  a.channels = channels;
  a.sampleRate = kSr;
  a.samples.resize(static_cast<size_t>(channels));
  for (auto& c : a.samples) {
    c.resize(static_cast<size_t>(seconds * kSr));
    for (size_t i = 0; i < c.size(); ++i) c[i] = amp * std::sin(2.0f * 3.14159265f * 220.0f * static_cast<float>(i) / 48000.0f);
  }
  return a;
}

float peakOf(const AudioData& a) {
  float p = 0.0f;
  for (const auto& c : a.samples)
    for (float x : c) p = std::max(p, std::fabs(x));
  return p;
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

struct Rig {
  Engine engine;
  ui::Synth synth{engine};
  ui::App app{fonts(), &synth};
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  explicit Rig(const std::string& data) {
    engine.prepare(kSr);
    synth.scanData(data);
    synth.useInitPatch();
    step();
  }
  void step() {
    std::vector<float> l(128), r(128);
    for (int i = 0; i < 12; ++i) engine.process(l.data(), r.data(), 128);
    ms += 30.0;
    app.draw(canvas, ms);
  }
  void tap(Key k, int times = 1) {
    for (int t = 0; t < times; ++t) {
      std::vector<ui::KeyAction> acts;
      in.keyDown(k, ms, acts);
      in.keyUp(k, ms + 5.0, acts);
      for (const auto& a : acts) app.handle(a, ms);
      step();
    }
  }
  ui::SmpScreen& smp() { return app.smpScreen(); }
  void waitEdit() {
    for (int i = 0; i < 2000 && smp().editBusy(); ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
      step();
    }
    step();
  }
};

}  // namespace

TEST(material, edit_processes) {
  const AudioData a = tone(1.0, 2);
  EditParams p;
  const AudioData t = editSample(a, EditKind::Trim, p, 4800, 9600);
  CHECK_EQ(t.frames(), 4800u);
  CHECK_EQ(t.samples[1][0], a.samples[1][4800]);
  p.peakDb = -6.0;
  CHECK_NEAR(20.0 * std::log10(peakOf(editSample(a, EditKind::Normalize, p, 0, a.frames()))), -6.0, 0.01);
  const AudioData r = editSample(a, EditKind::Reverse, p, 0, 100);
  CHECK_EQ(r.samples[0][0], a.samples[0][99]);
  p.fadeInMs = 10.0;
  p.fadeOutMs = 10.0;
  const AudioData f = editSample(a, EditKind::Fade, p, 0, a.frames());
  CHECK_EQ(f.samples[0][0], 0.0f);
  p.gainDb = 6.0;
  CHECK_NEAR(peakOf(editSample(a, EditKind::Gain, p, 0, a.frames())) / peakOf(a), 1.995, 0.01);
  p.semitones = 12.0;
  const AudioData up = editSample(a, EditKind::Pitch, p, 0, a.frames());
  CHECK(std::abs(static_cast<long>(up.frames()) - 24000) < 50);
  CHECK(editLength(48000, EditKind::Pitch, p) >= up.frames());
  p.factor = 2.0;
  const AudioData st = editSample(a, EditKind::Stretch, p, 0, a.frames());
  CHECK_EQ(st.frames(), 96000u);
  CHECK(editLength(48000, EditKind::Stretch, p) >= st.frames());
  p.bits = 2;
  const AudioData cr = editSample(a, EditKind::Crush, p, 0, a.frames());
  for (size_t i = 0; i < 2000; ++i) CHECK(std::fabs(cr.samples[0][i] / 0.5f - std::round(cr.samples[0][i] / 0.5f)) < 1e-5f);
  // A long process stops when asked (and gives nothing).
  int calls = 0;
  const AudioData stopped = editSample(tone(4.0), EditKind::Stretch, p, 0, 4 * 48000, [&calls](double) { return ++calls < 3; });
  CHECK(stopped.samples.empty());
  // Mono stays mono in the file.
  const std::string path = std::string(OG_TEST_TMP_DIR) + "/v09882_mono.wav";
  REQUIRE(saveSampleWav(path, tone(0.5)));
  WavInfo info;
  REQUIRE(readWavInfo(path, info));
  CHECK_EQ(info.channels, 1);
  CHECK_EQ(info.frames, 24000);
}

TEST(material, edit_page_trim_normalize_save_revert) {
  const fs::path root = fs::path(OG_TEST_TMP_DIR) / "v09882_data";
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root / "Samples");
  fs::create_directories(root / "Patches");
  REQUIRE(saveSampleWav((root / "Samples/take.wav").string(), tone(2.0, 1, 0.1f)));
  Rig r(root.string());
  r.tap(Key::Tab, 8);  // SMP
  REQUIRE(r.app.tab() == ui::Tab::Smp);
  r.tap(Key::Enter);   // FILES
  r.tap(Key::K8);      // EDIT
  REQUIRE(r.smp().page() == ui::SmpScreen::Edit);
  REQUIRE(r.smp().editWork() != nullptr);
  CHECK_EQ(r.smp().editWork()->frames(), 96000u);
  // S to the right, E to the left (a step is 1/200 of the view).
  r.tap(Key::K4);        // S
  r.tap(Key::C, 50);     // 0.5 s
  r.tap(Key::K4);        // E
  r.tap(Key::Z, 50);     // 1.5 s
  CHECK_EQ(r.smp().editStart(), 24000);
  CHECK_EQ(r.smp().editEnd(), 72000);
  r.tap(Key::F);         // back to the rows (PROCESS)
  r.tap(Key::Z);         // NORMALIZE -> TRIM
  r.tap(Key::K7);        // APPLY
  r.waitEdit();
  CHECK_EQ(r.smp().editWork()->frames(), 48000u);
  r.tap(Key::C);         // NORMALIZE (-1 dB)
  r.tap(Key::K7);
  r.waitEdit();
  CHECK_NEAR(20.0 * std::log10(peakOf(*r.smp().editWork())), -1.0, 0.01);
  REQUIRE(r.smp().editApplied().size() == 2u);
  CHECK(r.smp().editApplied()[0] == "TRIM");
  CHECK(r.smp().editApplied()[1] == "NORM");
  r.tap(Key::K8);        // SAVE: a new file, the original stays
  CHECK(r.smp().editFile() == "Samples/take_e1.wav");
  WavInfo info;
  REQUIRE(readWavInfo((root / "Samples/take_e1.wav").string(), info));
  CHECK_EQ(info.frames, 48000);
  CHECK_EQ(info.channels, 1);
  REQUIRE(readWavInfo((root / "Samples/take.wav").string(), info));
  CHECK_EQ(info.frames, 96000);
  CHECK(r.smp().editApplied().empty());
  // GAIN applied, then DEL twice reads take_e1 again.
  r.tap(Key::C, 3);      // FADE, REVERSE, GAIN
  r.tap(Key::K7);
  r.waitEdit();
  CHECK_EQ(r.smp().editApplied().size(), 1u);
  r.tap(Key::Del);
  r.tap(Key::Del);
  CHECK(r.smp().editApplied().empty());
  CHECK_NEAR(20.0 * std::log10(peakOf(*r.smp().editWork())), -1.0, 0.01);
  // SAVE again: take_e2 (named after the first file).
  r.tap(Key::K8);
  CHECK(r.smp().editFile() == "Samples/take_e2.wav");
}

TEST(material, edit_length_limit) {
  const fs::path root = fs::path(OG_TEST_TMP_DIR) / "v09882_long";
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root / "Samples");
  fs::create_directories(root / "Patches");
  REQUIRE(saveSampleWav((root / "Samples/a_long.wav").string(), tone(20.0)));
  REQUIRE(saveSampleWav((root / "Samples/b_stereo.wav").string(), tone(31.0, 2)));
  Rig r(root.string());
  r.tap(Key::Tab, 8);
  r.tap(Key::Enter);
  r.tap(Key::X);   // b_stereo: 31 s stereo is over the limit
  r.tap(Key::K8);
  CHECK(r.smp().page() == ui::SmpScreen::Files);
  CHECK(!r.smp().message().empty());
  r.tap(Key::F);   // a_long: 20 s mono
  r.tap(Key::K8);
  REQUIRE(r.smp().page() == ui::SmpScreen::Edit);
  r.tap(Key::C, 5);  // STRETCH
  r.tap(Key::X);     // FACTOR
  for (int i = 0; i < 60; ++i) r.tap(Key::C);  // x4: 80 s is over the limit
  r.tap(Key::K7);
  r.waitEdit();
  CHECK_EQ(r.smp().editWork()->frames(), 20u * 48000u);  // not applied
  CHECK(r.smp().editApplied().empty());
}
