// v0.98.5: Tape Stop (SPEC 10.3): the speed curves, the output left alone
// while idle, no clicks through a stop and a start (held, let go early, at
// once, SPINBACK, GLITCH), the engine's events and view, GLITCH's TAPE STOP,
// the settings (settings.json, MIDI Learn), and the keys (fn + T held and
// toggled, the device's late fn release, PERF > TAPE, PANIC).
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "perform/tape_stop.h"
#include "settings.h"
#include "synth.h"
#include "test.h"

using namespace og;
using og::ui::Key;

namespace {

constexpr double kSr = 48000.0;

ui::Fonts& fonts() {
  static ui::Fonts f;
  static bool once = false;
  if (!once) {
    once = true;
    f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts");
  }
  return f;
}

void run(Engine& e, double ms) {
  std::vector<float> l(128), r(128);
  for (int done = 0; done < static_cast<int>(ms * kSr / 1000.0); done += 128) e.process(l.data(), r.data(), 128);
}

std::string freshDir(const char* name) {
  const std::string dir = (std::filesystem::temp_directory_path() / (std::string("og_test_") + name)).string();
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  return dir;
}

// A sine through the processor, `ms` long, in blocks of 64; returns the
// largest step between neighbouring output samples (left), the output
// appended to `out`.
struct SineRig {
  TapeStop t;
  int64_t n = 0;
  float last = 0.0f;
  float maxStep = 0.0f;
  std::vector<float> out;
  SineRig() {
    t.prepare(kSr);
    run(50.0);
  }
  float in(int64_t i) const { return 0.5f * std::sin(6.2831853f * 220.0f * static_cast<float>(i) / static_cast<float>(kSr)); }
  void run(double ms) {
    const int total = static_cast<int>(ms * kSr / 1000.0);
    float l[64], r[64];
    for (int done = 0; done < total; done += 64) {
      const int m = std::min(64, total - done);
      for (int i = 0; i < m; ++i) l[i] = r[i] = in(n + i);
      t.process(l, r, m);
      for (int i = 0; i < m; ++i) {
        maxStep = std::max(maxStep, std::fabs(l[i] - last));
        last = l[i];
        out.push_back(l[i]);
      }
      n += m;
    }
  }
};

// The sine itself steps at most 2 pi 220 / 48000 * 0.5 = 0.0144 per sample.
constexpr float kSmooth = 0.05f;

struct UiRig {
  Engine engine;
  ui::Synth synth{engine};
  std::unique_ptr<ui::App> app;
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  explicit UiRig(const std::string& settings = "") {
    engine.prepare(kSr);
    synth.useInitPatch();
    if (!settings.empty()) synth.setSettingsDir(settings);
    app = std::make_unique<ui::App>(fonts(), &synth);
    run(engine, 20.0);
  }
  void send(std::vector<ui::KeyAction>& acts) {
    for (const auto& a : acts) app->handle(a, ms);
    acts.clear();
    app->publishKeys();
    run(engine, 30.0);
    ms += 30.0;
    app->draw(canvas, ms);
  }
  void tap(Key k, std::vector<Key> mods = {}) {
    std::vector<ui::KeyAction> acts;
    for (Key m : mods) in.keyDown(m, ms, acts);
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (Key m : mods) in.keyUp(m, ms + 6.0, acts);
    send(acts);
  }
  void down(Key k) {
    std::vector<ui::KeyAction> acts;
    in.keyDown(k, ms, acts);
    send(acts);
  }
  void up(Key k) {
    std::vector<ui::KeyAction> acts;
    in.keyUp(k, ms, acts);
    send(acts);
  }
  void toTab(ui::Tab t) {
    while (app->tab() != t) tap(Key::Tab);
  }
};

}  // namespace

// --- The curves ---------------------------------------------------------------------

TEST(tapestop, stop_and_start_curves) {
  for (int curve : {0, 50, 100}) {
    TapeStopSettings s;
    s.curve = curve;
    CHECK(std::fabs(tapeStopSpeed(s, 0.0f) - 1.0f) < 1e-6f);
    CHECK(std::fabs(tapeStopSpeed(s, 1.0f)) < 1e-6f);
    CHECK(std::fabs(tapeStartSpeed(s, 0.0f)) < 1e-6f);
    CHECK(std::fabs(tapeStartSpeed(s, 1.0f) - 1.0f) < 1e-6f);
    float prev = 2.0f, prevUp = -1.0f;
    for (int i = 0; i <= 100; ++i) {
      const float x = static_cast<float>(i) / 100.0f;
      const float v = tapeStopSpeed(s, x), u = tapeStartSpeed(s, x);
      CHECK(v <= prev + 1e-6f);  // slowing all the way
      CHECK(u >= prevUp - 1e-6f);
      prev = v;
      prevUp = u;
    }
  }
  // CURVE 0 is a straight line; 100 keeps the speed longer, then drops.
  TapeStopSettings s;
  CHECK(std::fabs(tapeStopSpeed(s, 0.5f) - 0.5f) < 1e-5f);
  s.curve = 100;
  CHECK(tapeStopSpeed(s, 0.5f) > 0.9f);
  // BRAKE: a quarter of STOP TIME (at least 50 ms), the most slowing first.
  s.mode = TapeStopMode::Brake;
  s.stopMs = 1000;
  CHECK_EQ(tapeStopDurationMs(s), 250);
  s.stopMs = 100;
  CHECK_EQ(tapeStopDurationMs(s), 50);
  CHECK(tapeStopSpeed(s, 0.2f) < 0.5f);
  // SPINBACK: down to -3, back to rest.
  s.mode = TapeStopMode::Spinback;
  CHECK(std::fabs(tapeStopSpeed(s, 0.25f) - kTapeSpinbackSpeed) < 1e-4f);
  CHECK(std::fabs(tapeStopSpeed(s, 1.0f)) < 1e-6f);
  // The level follows the speed below 0.25.
  CHECK(tapeSpeedGain(1.0f) == 1.0f);
  CHECK(tapeSpeedGain(0.0f) == 0.0f);
  CHECK(tapeSpeedGain(-0.5f) == 1.0f);
  CHECK(tapeSpeedGain(0.1f) > 0.0f && tapeSpeedGain(0.1f) < 1.0f);
}

// --- The processor ------------------------------------------------------------------

TEST(tapestop, idle_leaves_the_output_alone) {
  TapeStop t;
  t.prepare(kSr);
  uint32_t rng = 1;
  for (int b = 0; b < 200; ++b) {
    float l[64], r[64], l0[64], r0[64];
    for (int i = 0; i < 64; ++i) {
      rng = rng * 1664525u + 1013904223u;
      l[i] = l0[i] = static_cast<float>(rng >> 8) / 16777216.0f - 0.5f;
      r[i] = r0[i] = -l[i];
    }
    t.process(l, r, 64);
    for (int i = 0; i < 64; ++i) CHECK(l[i] == l0[i] && r[i] == r0[i]);
  }
  CHECK(!t.active());
}

TEST(tapestop, held_stop_then_start_without_clicks) {
  for (int curve : {0, 100}) {
    SineRig s;
    TapeStopSettings set;
    set.stopMs = 500;
    set.startMs = 1000;
    set.curve = curve;
    s.t.setSettings(set);
    s.t.engage();
    CHECK(s.t.phase() == TapeStop::Phase::Stopping);
    s.run(250.0);
    CHECK(s.t.speed() > 0.0f && s.t.speed() < 1.0f);
    s.run(300.0);
    CHECK(s.t.phase() == TapeStop::Phase::Stopped);
    CHECK_EQ(s.t.speed(), 0.0f);
    const size_t quiet = s.out.size();
    s.run(400.0);  // held: silent
    float peak = 0.0f;
    for (size_t i = quiet; i < s.out.size(); ++i) peak = std::max(peak, std::fabs(s.out[i]));
    CHECK(peak == 0.0f);
    s.t.release();
    CHECK(s.t.phase() == TapeStop::Phase::Starting);
    s.run(1100.0);
    CHECK(!s.t.active());
    CHECK(s.maxStep < kSmooth);
    // Back to the input itself.
    const size_t live = s.out.size();
    s.run(20.0);
    for (size_t i = live; i < s.out.size(); ++i) CHECK(s.out[i] == s.in(static_cast<int64_t>(i)));
  }
}

TEST(tapestop, let_go_early_start_at_once_spinback_and_cancel) {
  {  // let go half way: the start goes on from the speed there
    SineRig s;
    TapeStopSettings set;
    set.stopMs = 1000;
    set.startMs = 500;
    s.t.setSettings(set);
    s.t.engage();
    s.run(400.0);
    const float v = s.t.speed();
    s.t.release();
    CHECK(s.t.phase() == TapeStop::Phase::Starting);
    s.run(1.5);
    CHECK(std::fabs(s.t.speed() - v) < 0.05f);
    s.run(600.0);
    CHECK(!s.t.active());
    CHECK(s.maxStep < kSmooth);
  }
  {  // START TIME 0: back at once (silent when stopped; 5 ms when not)
    SineRig s;
    TapeStopSettings set;
    set.stopMs = 200;
    set.startMs = 0;
    s.t.setSettings(set);
    s.t.engage();
    s.run(300.0);
    s.t.release();
    CHECK(!s.t.active());
    s.t.engage();
    s.run(100.0);
    s.t.release();
    CHECK(s.t.phase() == TapeStop::Phase::Return);
    s.run(10.0);
    CHECK(!s.t.active());
    CHECK(s.maxStep < kSmooth);
  }
  {  // SPINBACK: backwards (faster than 1x) and to rest, then the start
    SineRig s;
    TapeStopSettings set;
    set.mode = TapeStopMode::Spinback;
    set.stopMs = 4000;
    set.startMs = 500;
    s.t.setSettings(set);
    s.t.engage();
    s.run(1000.0);
    CHECK(s.t.speed() < -2.5f);
    s.run(3100.0);
    CHECK(s.t.phase() == TapeStop::Phase::Stopped);
    s.t.release();
    s.run(600.0);
    CHECK(!s.t.active());
    // The low-pass at 3x keeps the steps of a 220 Hz sine played at 660 Hz.
    CHECK(s.maxStep < 3.0f * kSmooth);
  }
  {  // PANIC: back to the live output in 5 ms
    SineRig s;
    s.t.engage();
    s.run(300.0);
    s.t.cancel();
    s.run(6.0);
    CHECK(!s.t.active());
    CHECK(s.maxStep < kSmooth);
  }
}

TEST(tapestop, glitch_event_stops_and_comes_back) {
  SineRig s;
  const int64_t len = static_cast<int64_t>(0.25 * kSr);
  s.t.glitchEvent(len);
  CHECK(s.t.fromGlitch());
  s.run(100.0);
  CHECK(s.t.phase() == TapeStop::Phase::Stopping);
  s.run(160.0);
  CHECK(!s.t.active());
  CHECK(s.maxStep < kSmooth);
  // The key takes over a GLITCH stop (it then waits for the release).
  s.t.glitchEvent(len);
  s.run(50.0);
  s.t.engage();
  CHECK(!s.t.fromGlitch());
  s.run(400.0);
  CHECK(s.t.phase() == TapeStop::Phase::Stopped);
}

// --- The engine -------------------------------------------------------------------

TEST(tapestop, engine_events_view_and_glitch_tapestop) {
  Engine e;
  e.prepare(kSr);
  e.setPatch(makeInitPatch());
  TapeStopSettings s;
  s.stopMs = 200;
  s.startMs = 200;
  e.setTapeStopSettings(s);
  e.postEvent(Event::noteOn(60, 0.8f));
  run(e, 100.0);
  CHECK(e.tapePhase() == TapeStop::Phase::Idle);
  e.postEvent(Event::make(EventType::TapeStop, 1.0f));
  run(e, 100.0);
  CHECK(e.tapePhase() == TapeStop::Phase::Stopping);
  CHECK(e.tapeSpeed() < 0.7f);
  run(e, 200.0);
  CHECK(e.tapePhase() == TapeStop::Phase::Stopped);
  e.postEvent(Event::make(EventType::TapeStop, 0.0f));
  run(e, 100.0);
  CHECK(e.tapePhase() == TapeStop::Phase::Starting);
  run(e, 200.0);
  CHECK(e.tapePhase() == TapeStop::Phase::Idle);
  // PANIC brings the output back.
  e.postEvent(Event::make(EventType::TapeStop, 1.0f));
  run(e, 100.0);
  e.postEvent(Event::make(EventType::AllSoundOff, 0.0f));
  run(e, 20.0);
  CHECK(e.tapePhase() == TapeStop::Phase::Idle);
  // GLITCH's TAPE STOP: an event works the Tape Stop over its length.
  GlitchSettings g;
  g.on = true;
  g.prob = 100;
  g.buffer = GlitchBuffer::TapeStop;
  g.chaos = GlitchChaos::Off;
  g.length = GlitchLength::Q8;
  e.setGlitchSettings(g);
  e.postEvent(Event::noteOn(64, 0.8f));
  bool seen = false;
  for (int i = 0; i < 100 && !seen; ++i) {
    run(e, 10.0);
    seen = e.tapePhase() != TapeStop::Phase::Idle;
  }
  CHECK(seen);
  CHECK(e.stats().glitchEvents > 0u);
  // RANDOM never chooses it (SPEC 19 #114).
  g.buffer = GlitchBuffer::Random;
  e.setGlitchSettings(g);
  run(e, 600.0);
  int tapes = 0;
  for (int i = 0; i < 300; ++i) {
    run(e, 10.0);
    if (e.tapePhase() != TapeStop::Phase::Idle) ++tapes;
  }
  CHECK_EQ(tapes, 0);
}

// --- Settings ---------------------------------------------------------------------

TEST(tapestop, settings_json_and_midi_learn_round_trip) {
  Settings s;
  s.tapeStop.mode = TapeStopMode::Spinback;
  s.tapeStop.stopMs = 2500;
  s.tapeStop.startMs = 0;
  s.tapeStop.curve = 70;
  s.glitch.buffer = GlitchBuffer::TapeStop;
  s.device.tapeToggle = true;
  LearnEntry a;
  a.cc = 30;
  a.kind = LearnKind::Switch;
  a.sw = LearnSwitch::TapeStop;
  a.momentary = true;
  s.device.learn.push_back(a);
  LearnEntry b;
  b.cc = 31;
  b.kind = LearnKind::Tape;
  b.tape = LearnTape::StartTime;
  s.device.learn.push_back(b);
  const std::string text = settingsToJson(s);
  CHECK(text.find("\"tape_stop\"") != std::string::npos);
  CHECK(text.find("\"spinback\"") != std::string::npos);
  CHECK(text.find("\"tapestop\"") != std::string::npos);
  CHECK(text.find("\"tape_start_time\"") != std::string::npos);
  Settings t;
  CHECK(settingsFromJson(text, t).ok);
  CHECK(t.tapeStop == s.tapeStop);
  CHECK(t.glitch.buffer == GlitchBuffer::TapeStop);
  CHECK(t.device == s.device);
  // Missing (older files): the defaults; out of range: clamped.
  Settings u;
  CHECK(settingsFromJson("{\"format\":4,\"tape_stop\":{\"stop_ms\":9,\"curve\":400}}", u).ok);
  CHECK_EQ(u.tapeStop.stopMs, kTapeStopMinMs);
  CHECK_EQ(u.tapeStop.curve, 100);
  CHECK(u.tapeStop.mode == TapeStopMode::Stop);
  CHECK_EQ(u.tapeStop.startMs, 500);
}

// --- The keys and screens ----------------------------------------------------------

TEST(tapestop, fn_t_hold_toggle_and_late_fn_release) {
  UiRig r;
  // HOLD: stopped while T is down.
  std::vector<ui::KeyAction> acts;
  r.in.keyDown(Key::Fn, r.ms, acts);
  r.in.keyDown(Key::T, r.ms, acts);
  r.send(acts);
  CHECK(r.synth.tapeHeld());
  CHECK(r.engine.tapePhase() == TapeStop::Phase::Stopping);
  // The device's driver: fn's release comes before T's (or with it): T's
  // release still ends the stop.
  r.in.keyUp(Key::Fn, r.ms, acts);
  r.send(acts);
  CHECK(r.synth.tapeHeld());
  r.in.keyUp(Key::T, r.ms, acts);
  r.send(acts);
  CHECK(!r.synth.tapeHeld());
  // T alone is a note, not the Tape Stop.
  r.down(Key::T);
  CHECK(!r.synth.tapeHeld());
  r.up(Key::T);
  // TOGGLE (PERF > TAPE > KEY, saved with the device settings).
  r.toTab(ui::Tab::Perf);
  for (int i = 0; i < 4; ++i) r.tap(Key::C);
  CHECK_EQ(r.app->perfScreen().state().page, 4);
  r.tap(Key::Enter);
  for (int i = 0; i < 4; ++i) r.tap(Key::X);  // the KEY row
  r.tap(Key::C);
  CHECK(r.app->playScreen().keyboard().tapeToggle);
  CHECK(r.synth.device().tapeToggle);
  r.tap(Key::T, {Key::Fn});
  CHECK(r.synth.tapeHeld());
  r.tap(Key::T, {Key::Fn});
  CHECK(!r.synth.tapeHeld());
  // PERF > TAPE's TAPE soft key works it as fn + T; PANIC lets it go.
  r.tap(Key::K8);
  CHECK(r.synth.tapeHeld());
  r.toTab(ui::Tab::Play);
  r.tap(Key::Del);
  CHECK(!r.synth.tapeHeld());
  run(r.engine, 20.0);
  CHECK(r.engine.tapePhase() == TapeStop::Phase::Idle);
}

TEST(tapestop, perf_tape_rows_and_midi_learn) {
  const std::string dir = freshDir("v0985_tape");
  UiRig r(dir);
  r.toTab(ui::Tab::Perf);
  for (int i = 0; i < 4; ++i) r.tap(Key::C);
  r.tap(Key::Enter);
  r.tap(Key::C);  // MODE: BRAKE
  CHECK(r.synth.tapeStopSettings().mode == TapeStopMode::Brake);
  r.tap(Key::X);
  r.tap(Key::Z);  // STOP TIME 1000 -> 990 ms
  CHECK_EQ(r.synth.tapeStopSettings().stopMs, 990);
  r.tap(Key::C);
  r.tap(Key::C, {Key::Shift});  // 990 -> 1000 -> 1500
  CHECK_EQ(r.synth.tapeStopSettings().stopMs, 1500);
  // Saved at once (settings.json).
  Settings s;
  CHECK(loadSettingsFile(dir + "/settings.json", s).ok);
  CHECK(s.tapeStop.mode == TapeStopMode::Brake);
  CHECK_EQ(s.tapeStop.stopMs, 1500);
  // MIDI Learn: a momentary switch row and STOP TIME.
  DeviceSettings d = r.synth.device();
  LearnEntry a;
  a.cc = 40;
  a.kind = LearnKind::Switch;
  a.sw = LearnSwitch::TapeStop;
  a.momentary = true;
  d.learn.push_back(a);
  LearnEntry b;
  b.cc = 41;
  b.kind = LearnKind::Tape;
  b.tape = LearnTape::StopTime;
  d.learn.push_back(b);
  r.synth.setDevice(d);
  r.app->midi(0xB0, 40, 127, r.ms);
  CHECK(r.synth.tapeHeld());
  r.app->midi(0xB0, 40, 0, r.ms);
  CHECK(!r.synth.tapeHeld());
  r.app->midi(0xB0, 41, 127, r.ms);
  CHECK_EQ(r.synth.tapeStopSettings().stopMs, kTapeStopMaxMs);
  r.app->midi(0xB0, 41, 0, r.ms);
  CHECK_EQ(r.synth.tapeStopSettings().stopMs, kTapeStopMinMs);
}

TEST(tapestop, key_learn_plays_the_keys_and_restores_the_mode) {
  UiRig r;
  r.toTab(ui::Tab::Perf);
  for (int i = 0; i < 3; ++i) r.tap(Key::C);  // KEY
  CHECK(!r.app->keysMode());
  r.tap(Key::K8);  // LEARN
  CHECK(r.app->perfScreen().learning());
  CHECK(r.app->keysMode());
  r.down(Key::A);
  r.down(Key::D);
  r.down(Key::G);
  r.up(Key::A);
  r.up(Key::D);
  r.up(Key::G);
  r.tap(Key::Enter);
  CHECK(!r.app->perfScreen().learning());
  CHECK(r.synth.keySettings().chord == ChordMode::Memory);
  CHECK(!r.app->keysMode());
  // ESC drops it and puts the mode back.
  r.tap(Key::K8);
  CHECK(r.app->keysMode());
  r.tap(Key::Esc);
  CHECK(!r.app->perfScreen().learning());
  CHECK(!r.app->keysMode());
}
