// v0.98.9.1: the fixes of Claude Code's review of v0.98.9 (devdocs/REVIEW_CLAUDECODE_V0989.md):
// N1 unsaved loop after CLEAR, N2 / G1 / G2 export in PLAY / STOP only, N3 overdubbing again
// before the consolidation has finished, N4 FEEDBACK ramp, G4 REC -> OVERDUB seam, N6 meter,
// G5 / G6 / G10 the 30 s limit and BARS, G7 MIDI Start + clock, G9 microphone, G12, G13 grids,
// N5 / G8 fn+Shift+Q, G11 SAVE toast, G14 PERF redraw.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "i18n.h"
#include "input/input.h"
#include "perform/looper.h"
#include "settings.h"
#include "synth.h"
#include "test.h"
#include "wav.h"

using namespace og;
using og::ui::Key;

namespace {

constexpr double kSr = 48000.0;
namespace fs = std::filesystem;

ui::Fonts& fonts() {
  static ui::Fonts f;
  static bool once = false;
  if (!once) {
    once = true;
    f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts");
    std::string err;
    ui::setLanguage(std::string(OG_SOURCE_DIR) + "/lang", "ja", &err);
    f.setCjkFirst(ui::languageFont());
  }
  return f;
}

std::string freshDir(const char* name) {
  const std::string dir = (fs::path(OG_TEST_TMP_DIR) / (std::string("v09891_") + name)).string();
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(fs::path(dir) / "Samples", ec);
  fs::create_directories(fs::path(dir) / "Patches", ec);
  return dir;
}

void runFrames(Engine& e, int frames, float micValue = 0.0f, bool withMic = false) {
  float l[128], r[128], m[128];
  std::fill(std::begin(m), std::end(m), micValue);
  int pos = 0;
  while (pos < frames) {
    const int n = std::min(128, frames - pos);
    e.process(l, r, n, withMic ? m : nullptr);
    pos += n;
  }
}

struct UiRig {
  Engine engine;
  ui::Synth synth{engine};
  std::unique_ptr<ui::App> app;
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;

  explicit UiRig(const std::string& dataDir) {
    engine.prepare(kSr);
    synth.useInitPatch();
    synth.setSettingsDir(dataDir);
    synth.scanData(dataDir);
    synth.useInitPatch();
    app = std::make_unique<ui::App>(fonts(), &synth);
    runFrames(engine, 512);
    app->draw(canvas, ms, true);
  }
  void mic(int state) {
    ui::HeaderStatus hs;
    hs.mic = state;
    app->setStatus(hs);
  }
  void advance(double dtMs, float micValue = 0.0f) {
    runFrames(engine, static_cast<int>(std::lround(dtMs * kSr / 1000.0)), micValue, true);
    ms += dtMs;
    app->draw(canvas, ms);
  }
  void tap(Key k, std::vector<Key> mods = {}) {
    std::vector<ui::KeyAction> acts;
    for (Key mod : mods) in.keyDown(mod, ms, acts);
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (Key mod : mods) in.keyUp(mod, ms + 6.0, acts);
    for (const auto& a : acts) app->handle(a, ms);
    app->publishKeys();
    advance(25.0);
  }
  void toTab(ui::Tab t) {
    for (int guard = 0; guard < 20 && app->tab() != t; ++guard) tap(Key::Tab);
  }
  void toLoopPage() {
    toTab(ui::Tab::Perf);
    tap(Key::Esc);
    // To LOOP from whichever page is shown (v0.98.9.4: the pages wrap around).
    for (int guard = 0; guard < 6 && app->perfScreen().state().page != 5; ++guard) tap(Key::C);
    tap(Key::Enter);
  }
};

// A Looper on its own with a 30 s storage, fed in 32-frame calls (as the engine does).
struct LoopRig {
  Looper lp;
  LooperStorage st;
  int64_t now = 0;
  explicit LoopRig(const LooperSettings& s) {
    st.allocate(kSr);
    lp.prepare(kSr);
    lp.setStorage(&st);
    lp.setSettings(s);
    float l[32] = {}, r[32] = {};
    lp.process(l, r, nullptr, 32, now, 120.0);
    now += 32;
  }
  void cmd(LooperCommand c) { lp.command(c, now, 120.0, -1); }
  // `frames` of mic input from `mic(t)`; the loop's output (the synth side is silent) into `out`.
  template <typename F>
  void run(int64_t frames, F mic, std::vector<float>* out = nullptr) {
    float l[32], r[32], m[32];
    for (int64_t done = 0; done < frames; done += 32) {
      const int n = static_cast<int>(std::min<int64_t>(32, frames - done));
      for (int i = 0; i < n; ++i) {
        l[i] = r[i] = 0.0f;
        m[i] = mic(now + i);
      }
      lp.process(l, r, m, n, now, 120.0);
      if (out)
        for (int i = 0; i < n; ++i) out->push_back(l[i]);
      now += n;
    }
  }
  void silent(int64_t frames) {
    run(frames, [](int64_t) { return 0.0f; });
  }
  std::vector<float> exportL() {
    std::vector<float> a, b;
    double sr = 0.0;
    CHECK(lp.copyForExport(a, b, sr));
    return a;
  }
};

LooperSettings micFree(int feedback = 100) {
  LooperSettings s;
  s.source = LooperSource::Mic;
  s.length = LooperLength::Free;
  s.quantize = LooperQuantize::Off;
  s.feedback = feedback;
  return s;
}

float tone(int64_t t, float w = 0.0137f, float a = 0.3f) { return a * std::sin(w * static_cast<float>(t)); }

}  // namespace

// N1: a loop recorded after CLEAR is unsaved, even when the one saved before had the same serial.
TEST(looperfix, unsaved_after_clear) {
  Engine e;
  ui::Synth synth{e};
  e.prepare(kSr);
  synth.useInitPatch();
  LooperSettings s = micFree();
  synth.setLooperSettings(s);
  auto take = [&] {
    synth.looperCommand(LooperCommand::Trigger);
    runFrames(e, 24000, 0.2f, true);
    synth.looperCommand(LooperCommand::Trigger);
    runFrames(e, 1024, 0.0f, true);
    REQUIRE(e.looperView().state == LooperState::Play);
  };
  take();
  CHECK(synth.loopUnsaved());
  synth.markLoopSaved(e.looperView().serial);
  CHECK(!synth.loopUnsaved());
  synth.looperCommand(LooperCommand::Clear);
  runFrames(e, 1024);
  CHECK(!synth.loopUnsaved());  // EMPTY
  take();
  CHECK(synth.loopUnsaved());  // v0.98.9: false (the serial was 2 again)
}

// N2 / G1 / G2: no export during OVERDUB; PERF > LOOP > SAVE is dim and says why; the
// copy runs on the worker thread while the audio goes on; OVERDUB keeps its written run.
TEST(looperfix, save_only_in_play_or_stop) {
  const std::string dir = freshDir("save");
  UiRig rig(dir);
  rig.mic(1);
  LooperSettings s = micFree();
  rig.synth.setLooperSettings(s);
  rig.toLoopPage();
  REQUIRE(rig.app->perfScreen().state().page == 5);
  rig.tap(Key::Q, {Key::Fn});
  rig.advance(500.0, 0.25f);
  rig.tap(Key::Q, {Key::Fn});
  rig.advance(50.0);
  REQUIRE(rig.synth.looperView().state == LooperState::Play);

  rig.tap(Key::Q, {Key::Fn});  // OVERDUB
  rig.advance(50.0, 0.1f);
  REQUIRE(rig.synth.looperView().state == LooperState::Overdub);
  CHECK(rig.app->perfScreen().softKeys()[4].disabled);
  std::vector<float> l, r;
  double sr = 0.0;
  CHECK(!rig.engine.copyLoopForExport(l, r, sr));
  rig.tap(Key::K8);  // SAVE
  CHECK(!rig.app->perfScreen().textActive());
  CHECK(rig.app->perfScreen().message() == ui::tr("loop.save_dub"));

  rig.tap(Key::Q, {Key::Fn});  // back to PLAY
  rig.advance(50.0);
  REQUIRE(rig.synth.looperView().state == LooperState::Play);
  CHECK(!rig.app->perfScreen().softKeys()[4].disabled);

  // Save from the worker while the audio thread renders: the hold waits for it.
  rig.tap(Key::K8);
  REQUIRE(rig.app->perfScreen().textActive());
  std::atomic<bool> stop{false};
  std::thread audio([&] {
    float bl[128], br[128];
    while (!stop.load()) rig.engine.process(bl, br, 128);
  });
  {  // Enter only (no rendering on this thread while `audio` renders)
    std::vector<ui::KeyAction> acts;
    rig.in.keyDown(Key::Enter, rig.ms, acts);
    rig.in.keyUp(Key::Enter, rig.ms + 5.0, acts);
    for (const auto& a : acts) rig.app->handle(a, rig.ms);
  }
  rig.app->perfScreen().waitJobs();  // the worker copies and writes
  stop.store(true);
  audio.join();
  rig.advance(20.0);
  CHECK(fs::exists(dir + "/Samples/LOOP_001.wav"));
  CHECK(!rig.synth.loopUnsaved());

  // Off the tab, the result is a toast (G11).
  rig.toLoopPage();
  rig.tap(Key::K8);
  REQUIRE(rig.app->perfScreen().textActive());
  rig.tap(Key::Enter);
  rig.toTab(ui::Tab::Play);
  rig.app->perfScreen().waitJobs();
  for (int i = 0; i < 20 && rig.app->toastText().find("LOOP_002") == std::string::npos; ++i) rig.advance(30.0);
  CHECK(rig.app->toastText().find("LOOP_002") != std::string::npos);
}

// N3: overdubbing again before the previous overdub's consolidation has finished keeps every
// layer right (UNDO returns exactly the loop before the last overdub), also on a third punch-in
// that has to wait for it, and after UNDO then a new overdub.
TEST(looperfix, re_overdub_before_consolidation) {
  LoopRig g(micFree());
  const int64_t len = 2 * 48000;
  g.cmd(LooperCommand::Trigger);  // REC
  g.run(len, [](int64_t t) { return tone(t); });
  g.cmd(LooperCommand::Trigger);  // PLAY
  g.silent(4096);
  REQUIRE(g.lp.view().state == LooperState::Play);

  // First overdub: 1000 frames, then out.
  g.cmd(LooperCommand::Trigger);
  g.run(1000, [](int64_t t) { return tone(t, 0.041f, 0.2f); });
  g.cmd(LooperCommand::Trigger);
  g.silent(96);
  REQUIRE(g.lp.view().state == LooperState::Play);
  const std::vector<float> e1 = g.exportL();

  // Second overdub at once (its consolidation is far from done).
  g.cmd(LooperCommand::Trigger);
  g.run(3000, [](int64_t t) { return tone(t, 0.023f, 0.2f); });
  g.cmd(LooperCommand::Trigger);
  g.silent(96);
  const std::vector<float> e2 = g.exportL();
  g.cmd(LooperCommand::Undo);
  g.silent(256);
  const std::vector<float> u1 = g.exportL();
  REQUIRE(u1.size() == e1.size());
  int diff = 0;
  for (size_t i = 0; i < e1.size(); ++i)
    if (u1[i] != e1[i]) ++diff;
  CHECK_EQ(diff, 0);
  g.cmd(LooperCommand::Undo);  // REDO
  g.silent(256);
  const std::vector<float> r2 = g.exportL();
  diff = 0;
  for (size_t i = 0; i < e2.size(); ++i)
    if (r2[i] != e2[i]) ++diff;
  CHECK_EQ(diff, 0);
  // Outside the second overdub (FEEDBACK 100 %), the loop is the first one's.
  int outside = 0, changed = 0;
  for (size_t i = 0; i < e2.size(); ++i) {
    if (e2[i] != e1[i]) ++changed;
    else ++outside;
  }
  CHECK(changed > 2900 && changed < 3200);
  CHECK(outside > 0);

  // Third punch-in while the one before is still pending: it waits (briefly), then overdubs.
  g.cmd(LooperCommand::Trigger);
  g.run(1500, [](int64_t t) { return tone(t, 0.017f, 0.2f); });
  g.cmd(LooperCommand::Trigger);
  g.run(200, [](int64_t) { return 0.0f; });
  g.cmd(LooperCommand::Trigger);  // a third layer at once
  int waited = 0;
  while (g.lp.view().state != LooperState::Overdub && waited < 48000) {
    g.run(32, [](int64_t t) { return tone(t, 0.029f, 0.2f); });
    waited += 32;
  }
  CHECK(g.lp.view().state == LooperState::Overdub);
  CHECK(waited < 12000);  // 0.25 s at most
  g.run(2000, [](int64_t t) { return tone(t, 0.029f, 0.2f); });
  g.cmd(LooperCommand::Trigger);
  g.silent(96);
  const std::vector<float> e4 = g.exportL();
  g.cmd(LooperCommand::Undo);
  g.silent(256);
  const std::vector<float> u3 = g.exportL();
  g.cmd(LooperCommand::Undo);
  g.silent(256);
  const std::vector<float> r4 = g.exportL();
  diff = 0;
  for (size_t i = 0; i < e4.size(); ++i)
    if (r4[i] != e4[i]) ++diff;
  CHECK_EQ(diff, 0);
  changed = 0;
  for (size_t i = 0; i < e4.size(); ++i)
    if (u3[i] != e4[i]) ++changed;
  CHECK(changed > 1900 && changed < 2300);  // UNDO took off the third layer only

  // UNDO, then a new overdub at once (the undone layer's own copy unfinished).
  g.cmd(LooperCommand::Undo);
  g.silent(64);
  const std::vector<float> base = g.exportL();
  g.cmd(LooperCommand::Trigger);
  waited = 0;
  while (g.lp.view().state != LooperState::Overdub && waited < 48000) {
    g.silent(32);
    waited += 32;
  }
  g.run(1000, [](int64_t t) { return tone(t, 0.051f, 0.2f); });
  g.cmd(LooperCommand::Trigger);
  g.silent(96);
  g.cmd(LooperCommand::Undo);
  g.silent(256);
  const std::vector<float> back = g.exportL();
  diff = 0;
  for (size_t i = 0; i < base.size(); ++i)
    if (back[i] != base[i]) ++diff;
  CHECK_EQ(diff, 0);
}

// N4: FEEDBACK below 100 % ramps with the input: no step in the old layer at the punch points.
TEST(looperfix, feedback_ramps_at_punch_points) {
  LoopRig g(micFree(50));
  const int64_t len = 24000;
  g.cmd(LooperCommand::Trigger);
  g.run(len, [](int64_t) { return 0.4f; });  // a held level (0.4 * 0.707)
  g.cmd(LooperCommand::Trigger);
  g.silent(3000);
  g.cmd(LooperCommand::Trigger);  // punch in with silence: only FEEDBACK works
  g.silent(5000);
  g.cmd(LooperCommand::Trigger);
  g.silent(500);
  const std::vector<float> e = g.exportL();
  float maxStep = 0.0f;
  for (size_t i = 1; i < e.size(); ++i) maxStep = std::max(maxStep, std::fabs(e[i] - e[i - 1]));
  // The level halves over 64 frames: steps of ~0.0023; v0.98.9 stepped by ~0.14 at once.
  CHECK(maxStep < 0.01f);
}

// G4: an OVERDUB armed during REC starts from the blended head: the loop goes on without a
// step at its wrap from the second pass on.
TEST(looperfix, rec_into_overdub_seam) {
  LooperSettings s;
  s.source = LooperSource::Mic;
  s.length = LooperLength::Bars1;  // 2 s at 120 BPM
  LoopRig g(s);
  g.cmd(LooperCommand::Trigger);  // MIC: REC at once
  REQUIRE(g.lp.view().state == LooperState::Rec);
  g.run(1000, [](int64_t t) { return tone(t); });
  g.cmd(LooperCommand::Trigger);  // arm OVERDUB
  CHECK(g.lp.view().recIntoOverdub);
  std::vector<float> out;
  g.run(3 * 96000, [](int64_t t) { return tone(t); }, &out);
  CHECK(g.lp.view().state == LooperState::Overdub);
  // The loop's output from the 2nd pass on (out starts 1000 frames into REC).
  float maxStep = 0.0f;
  for (size_t i = 96000 + 200; i < out.size(); ++i) maxStep = std::max(maxStep, std::fabs(out[i] - out[i - 1]));
  // Two layers of a 0.3 * 0.707 sine, w 0.0137: slope <= ~0.006 per frame; v0.98.9 jumped ~0.2.
  CHECK(maxStep < 0.02f);
}

// G6 / G10 / G12 / N6 on the looper itself.
TEST(looperfix, limits_display_and_small_fixes) {
  // G6: FREE + BAR at 55 BPM pressed at 29 s: 6 whole bars (26.2 s), not 7 capped at 30 s.
  {
    LooperSettings s = micFree();
    s.quantize = LooperQuantize::Bar;
    LoopRig g(s);
    g.lp.command(LooperCommand::Trigger, g.now, 55.0, -1);
    float l[32], r[32], m[32];
    for (int64_t done = 0; done < 29 * 48000; done += 32) {
      for (int i = 0; i < 32; ++i) l[i] = r[i] = 0.0f, m[i] = 0.1f;
      g.lp.process(l, r, m, 32, g.now, 55.0);
      g.now += 32;
    }
    g.lp.command(LooperCommand::Trigger, g.now, 55.0, -1);
    for (int k = 0; k < 10; ++k) {
      for (int i = 0; i < 32; ++i) l[i] = r[i] = 0.0f;
      g.lp.process(l, r, m, 32, g.now, 55.0);
      g.now += 32;
    }
    CHECK(g.lp.view().state == LooperState::Play);
    CHECK_EQ(g.lp.view().bars, 6);
    CHECK_NEAR(g.lp.view().loopSeconds, 6 * 4 * 60.0 / 55.0, 1e-3);
  }
  // G10: BARS waiting for the first note shows its bars.
  {
    LooperSettings s;
    s.length = LooperLength::Bars4;
    LoopRig g(s);
    g.cmd(LooperCommand::Trigger);
    CHECK(g.lp.view().state == LooperState::Waiting);
    CHECK_EQ(g.lp.view().bars, 4);
  }
  // G12: pressed again while OVERDUB ramps out: it goes on.
  {
    LoopRig g(micFree());
    g.cmd(LooperCommand::Trigger);
    g.run(9600, [](int64_t t) { return tone(t); });
    g.cmd(LooperCommand::Trigger);
    g.silent(256);
    g.cmd(LooperCommand::Trigger);  // OVERDUB
    g.silent(256);
    g.cmd(LooperCommand::Trigger);  // out ...
    g.cmd(LooperCommand::Trigger);  // ... and in again within the ramp
    g.silent(512);
    CHECK(g.lp.view().state == LooperState::Overdub);
  }
  // N6: the input meter falls back while EMPTY.
  {
    LoopRig g(micFree());
    g.run(4800, [](int64_t) { return 0.8f; });
    const float loud = g.lp.view().inPeak;
    CHECK(loud > 0.5f);
    g.silent(48000);
    CHECK(g.lp.view().inPeak < 0.01f);
  }
}

// G7: MIDI Start is followed by a MIDI clock at the same frame when the looper starts the transport.
TEST(looperfix, midi_start_with_first_clock) {
  Engine e;
  e.prepare(kSr, 128);
  e.ensureLooper();
  e.postEvent(Event::make(EventType::MidiOutSet, 0.0f, 0, 2));  // CLOCK OUT
  LooperSettings s;
  s.length = LooperLength::Bars1;  // SYNTH, no ARP: waits for the first note
  e.setLooperSettings(s);
  runFrames(e, 4096);
  Event ev;
  while (e.popMidiOut(ev)) {}
  e.looperCommand(LooperCommand::Trigger);
  runFrames(e, 256);
  REQUIRE(e.looperView().state == LooperState::Waiting);
  while (e.popMidiOut(ev)) {}
  Event on = Event::noteOn(60, 0.8f);
  on.frame = 40;
  e.postEvent(on);
  float l[128], r[128];
  e.process(l, r, 128);
  REQUIRE(e.looperView().state == LooperState::Rec);
  int startFrame = -1, clockFrame = -1;
  bool clockAfterStart = false;
  while (e.popMidiOut(ev)) {
    if (ev.type == EventType::MidiStart) startFrame = static_cast<int>(ev.frame);
    if (ev.type == EventType::MidiClock && startFrame >= 0 && clockFrame < 0) {
      clockFrame = static_cast<int>(ev.frame);
      clockAfterStart = true;
    }
  }
  CHECK_EQ(startFrame, 40);
  CHECK(clockAfterStart);
  CHECK_EQ(clockFrame, 40);
}

// G13: a BARS take waiting for the ARP's next bar follows a tempo change; one waiting for the
// external clock starts on the downbeat clock (96 after MIDI Start).
TEST(looperfix, bar_grids_follow_tempo_and_clock) {
  // ARP grid: 120 BPM, then 90 BPM while waiting.
  {
    Engine e;
    e.prepare(kSr, 128);
    e.ensureLooper();
    e.postEvent(Event::make(EventType::Tempo, 120.0f));
    LooperSettings s;
    s.source = LooperSource::Mic;
    s.length = LooperLength::Bars1;
    e.setLooperSettings(s);
    ArpSettings a;
    a.on = true;
    a.latch = true;
    a.rate = ArpRate::Q16;
    e.setArpSettings(a);
    runFrames(e, 128);
    int64_t t = 128;
    e.postEvent(Event::noteOn(60, 0.8f));
    runFrames(e, 128);
    const int64_t origin = t;  // the ARP starts with the note (first sample of that block)
    t += 128;
    runFrames(e, 12000);  // 0.25 s = half a beat
    t += 12000;
    e.looperCommand(LooperCommand::Trigger);
    runFrames(e, 128);
    t += 128;
    REQUIRE(e.looperView().state == LooperState::Waiting);
    const int64_t change = t;
    e.postEvent(Event::make(EventType::Tempo, 90.0f));
    // Beats at `change`: (change - origin) at 120 BPM; then the bar at 4 beats at 90 BPM.
    const double beats = static_cast<double>(change - origin) * 120.0 / (60.0 * kSr);
    const int64_t expected = change + static_cast<int64_t>(std::llround((4.0 - beats) * 60.0 * kSr / 90.0));
    while (e.looperView().state == LooperState::Waiting && t < 10 * 48000) {
      runFrames(e, 128);
      t += 128;
    }
    REQUIRE(e.looperView().state == LooperState::Rec);
    const int64_t started = t - static_cast<int64_t>(std::llround(e.looperView().loopSeconds * kSr));
    CHECK_NEAR(static_cast<double>(started), static_cast<double>(expected), 2.0);
  }
  // External clock: MIDI Start, then clocks of 500 frames (240 BPM); the take starts on clock 96.
  {
    Engine e;
    e.prepare(kSr, 64);
    e.ensureLooper();
    ArpSettings a;
    a.clockSync = true;
    e.setArpSettings(a);
    LooperSettings s;
    s.source = LooperSource::Mic;
    s.length = LooperLength::Bars1;
    e.setLooperSettings(s);
    runFrames(e, 64);
    int64_t t = 64;
    e.postMidiEvent(Event::make(EventType::MidiStart, 0.0f));
    runFrames(e, 100);
    t += 100;
    int64_t clock96 = -1;
    for (int c = 0; c < 200; ++c) {
      if (c == 10) e.looperCommand(LooperCommand::Trigger);  // waits for the downbeat
      if (c == 96) clock96 = t;
      e.postMidiEvent(Event::make(EventType::MidiClock, 0.0f));
      runFrames(e, 500);
      t += 500;
      if (c == 50) CHECK(e.looperView().state == LooperState::Waiting);
      if (c == 96) {
        CHECK(e.looperView().state == LooperState::Rec);
        const int64_t started = t - static_cast<int64_t>(std::llround(e.looperView().loopSeconds * kSr));
        CHECK_EQ(started, clock96);
      }
    }
  }
}

// G5 / G9 in the UI: a MIC take waits for the microphone; the microphone stays open in PLAY;
// BARS cut while waiting are shown and LENGTH follows.
TEST(looperfix, ui_microphone_and_30s_notice) {
  const std::string dir = freshDir("ui");
  UiRig rig(dir);
  LooperSettings s = micFree();
  rig.synth.setLooperSettings(s);
  rig.mic(0);  // closed
  rig.toTab(ui::Tab::Play);
  rig.tap(Key::Q, {Key::Fn});
  CHECK(rig.app->micWanted());
  CHECK(rig.synth.looperView().state == LooperState::Empty);  // waits for the microphone
  rig.mic(1);  // the platform opened it
  rig.advance(30.0, 0.2f);
  rig.advance(30.0, 0.2f);
  CHECK(rig.synth.looperView().state == LooperState::Rec);
  rig.tap(Key::Q, {Key::Fn});
  rig.advance(30.0);
  REQUIRE(rig.synth.looperView().state == LooperState::Play);
  CHECK(rig.app->micWanted());  // open in PLAY, for an OVERDUB from its first sample

  // G5: 8 BARS waiting for the first note; the tempo falls to 50 BPM; the take is 4 bars.
  rig.synth.looperCommand(LooperCommand::Clear);
  rig.advance(30.0);
  REQUIRE(rig.synth.looperView().state == LooperState::Empty);
  s.source = LooperSource::Synth;
  s.length = LooperLength::Bars8;
  rig.synth.setLooperSettings(s);
  rig.synth.setTempo(120.0);
  rig.advance(30.0);
  rig.tap(Key::Q, {Key::Fn});
  CHECK(rig.synth.looperView().state == LooperState::Waiting);
  CHECK(rig.synth.looperSettings().length == LooperLength::Bars8);
  rig.synth.setTempo(50.0);
  rig.advance(30.0);
  rig.engine.postEvent(Event::noteOn(60, 0.8f));
  rig.advance(60.0);
  CHECK(rig.synth.looperView().state == LooperState::Rec);
  CHECK_EQ(rig.synth.looperView().bars, 4);
  CHECK(rig.synth.looperSettings().length == LooperLength::Bars4);
  CHECK(rig.app->toastText().find("4 BARS") != std::string::npos);
}

// N5 / G8: fn+Shift+Q never drops an unsaved take, and saves what it stops.
TEST(looperfix, shortcut_rec_keeps_takes) {
  const std::string dir = freshDir("smp");
  UiRig rig(dir);
  rig.mic(1);  // SMP > REC's default source is MIC (recorded at once)
  auto waitFile = [&](const std::string& f) {
    for (int i = 0; i < 60 && !fs::exists(dir + "/Samples/" + f); ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(15));
      rig.advance(30.0, 0.3f);
    }
    return fs::exists(dir + "/Samples/" + f);
  };
  auto sound = [&](double ms) {
    for (int i = 0; i < 10; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      rig.advance(ms, 0.3f);
    }
  };

  // Started on SMP > REC, stopped by fn+Shift+Q from PLAY: saved (G8).
  rig.toTab(ui::Tab::Smp);
  rig.tap(Key::X);  // the page column: FILES -> REC
  rig.tap(Key::Enter);
  REQUIRE(rig.app->smpScreen().page() == ui::SmpScreen::Rec);
  rig.tap(Key::K4);  // REC
  sound(30.0);
  REQUIRE(!rig.app->smpScreen().headerRec().empty());
  rig.toTab(ui::Tab::Play);
  rig.tap(Key::Q, {Key::Fn, Key::Shift});
  CHECK(waitFile("REC_001.wav"));

  // A take waiting on SMP > REC (stopped there) is kept: fn+Shift+Q says so and does not start.
  rig.toTab(ui::Tab::Smp);
  rig.tap(Key::K4);  // REC
  sound(30.0);
  rig.tap(Key::K4);  // STOP: the take waits here
  for (int i = 0; i < 60 && !rig.app->smpScreen().takeShown(); ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    rig.advance(30.0);
  }
  CHECK(!fs::exists(dir + "/Samples/REC_002.wav"));  // not saved by itself
  REQUIRE(rig.app->smpScreen().takeShown());
  rig.toTab(ui::Tab::Play);
  rig.tap(Key::Q, {Key::Fn, Key::Shift});
  CHECK(rig.app->toastText() == ui::tr("smp.take_pending"));
  CHECK(rig.app->smpScreen().takeShown());
  CHECK(rig.app->smpScreen().headerRec().empty());  // no take started
}

// G14: PERF pages other than TAPE do not redraw for the Tape Stop's fine speed.
TEST(looperfix, perf_redraw_only_on_tape_page) {
  const std::string dir = freshDir("perf");
  UiRig rig(dir);
  rig.toTab(ui::Tab::Perf);
  ui::Synth::TapeView tv;
  tv.phase = ui::Synth::TapeView::Stopping;
  tv.speed = 0.5f;
  rig.synth.setTapeViewForShot(tv);
  rig.app->perfScreen().update(rig.ms);
  rig.app->perfScreen().update(rig.ms);
  tv.speed = 0.4995f;  // the header's 0.01 steps do not change
  rig.synth.setTapeViewForShot(tv);
  CHECK(!rig.app->perfScreen().update(rig.ms));
}
