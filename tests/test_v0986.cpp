// v0.98.6 (SPEC 15): MIDI input on the device. The MidiRouter sends what makes
// sound to the engine at once (its own queue), MidiInput keeps the ports a
// transport announces (ALL or one port, a port pulled out lets go of its
// notes), and PERF > GLITCH's KEY row is saved.
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "midi_input.h"
#include "midi_router.h"
#include "synth.h"
#include "test.h"

using namespace og;
using og::platform::MidiInput;
using og::platform::MidiInputEvent;
using og::ui::Key;
using og::ui::MidiRouter;

namespace {

constexpr double kSr = 48000.0;

struct Eng {
  Engine e;
  std::vector<float> l = std::vector<float>(128), r = std::vector<float>(128);
  Eng() {
    e.prepare(kSr, 128);
    Patch p = makeInitPatch();
    p.voice.voices = 8;
    e.setPatch(p);
    run(4);
  }
  void run(int blocks) {
    for (int i = 0; i < blocks; ++i) e.process(l.data(), r.data(), 128);
  }
  int voices() const { return e.stats().activeVoices; }
};

std::vector<MidiInputEvent> drain(MidiInput& in) {
  std::vector<MidiInputEvent> out;
  MidiInputEvent e;
  while (in.pop(e)) out.push_back(e);
  return out;
}

}  // namespace

TEST(midi_router, notes_go_to_the_engine_through_their_own_queue) {
  Eng g;
  MidiRouter r;
  r.setEngine(&g.e);
  bool routed = false;
  CHECK(r.route(0, 0x90, 60, 100, 10.0, routed));
  CHECK(routed);
  CHECK(r.route(0, 0x91, 64, 100, 10.0, routed));  // omni
  CHECK(routed);
  g.run(1);
  CHECK_EQ(g.voices(), 2);
  CHECK(r.route(0, 0x90, 60, 0, 20.0, routed));  // velocity 0: off
  CHECK(routed);
  CHECK(r.route(0, 0x81, 64, 0, 20.0, routed));
  g.run(400);
  CHECK_EQ(g.voices(), 0);
}

TEST(midi_router, channel_learning_and_what_stays_with_the_app) {
  Eng g;
  MidiRouter r;
  r.setEngine(&g.e);
  r.setChannel(2);
  bool routed = true;
  CHECK(r.route(0, 0x90, 60, 100, 0.0, routed));  // channel 1: on to the app (it ignores it), not played
  CHECK(!routed);
  g.run(1);
  CHECK_EQ(g.voices(), 0);
  CHECK(r.route(0, 0x91, 60, 100, 0.0, routed));
  CHECK(routed);
  CHECK(r.route(0, 0xC1, 5, 0, 0.0, routed));  // program change: the app's
  CHECK(!routed);
  CHECK(r.route(0, 0xB1, 1, 64, 0.0, routed));  // a CC to the matrix
  CHECK(routed);
  r.setLearning(true);
  CHECK(r.route(0, 0xB1, 1, 70, 0.0, routed));  // SET waits to learn: learnt only
  CHECK(!routed);
  CHECK(!r.route(0, 0xFE, 0, 0, 0.0, routed));  // active sensing: dropped
  CHECK(r.route(0, 0xF8, 0, 0, 0.0, routed));   // the clock: at once
  CHECK(routed);
}

TEST(midi_input, a_port_pulled_out_lets_go_of_its_notes_only) {
  Eng g;
  MidiRouter r;
  r.setEngine(&g.e);
  MidiInput in(r);
  const int a = in.addSource("PCR", "PCR MIDI 1");
  const int b = in.addSource("Other", "Other");
  CHECK(a >= 0 && b >= 0 && a != b);
  in.message(a, 0x90, 60, 100, 0.0);
  in.message(a, 0x90, 64, 100, 0.0);
  in.message(a, 0xB0, 64, 127, 0.0);  // the pedal down: it would hold everything
  in.message(b, 0x90, 67, 100, 0.0);
  g.run(1);
  CHECK_EQ(g.voices(), 3);
  in.removeSource(a);  // unplugged: its notes off, the pedal up
  g.run(400);
  CHECK_EQ(g.voices(), 1);  // the other instrument's note goes on
  // The app hears of both ports, the messages (routed) and the one gone.
  int added = 0, removed = 0, routed = 0;
  for (const MidiInputEvent& e : drain(in)) {
    if (e.type == MidiInputEvent::Type::Added) ++added;
    if (e.type == MidiInputEvent::Type::Removed) {
      ++removed;
      CHECK(in.deviceName(e.source) == "PCR");  // still readable
      in.forget(e.source);
    }
    if (e.type == MidiInputEvent::Type::Message && e.routed) ++routed;
  }
  CHECK_EQ(added, 2);
  CHECK_EQ(removed, 1);
  CHECK_EQ(routed, 4);
  CHECK_EQ(in.ports().size(), size_t{1});
  CHECK_EQ(in.devicePorts("PCR"), 0);
  // Plugged in again: a new port, played at once.
  const int a2 = in.addSource("PCR", "PCR MIDI 1");
  CHECK(a2 >= 0);
  in.message(a2, 0x90, 72, 100, 0.0);
  g.run(1);
  CHECK_EQ(g.voices(), 2);
}

TEST(midi_input, one_port_or_all) {
  Eng g;
  MidiRouter r;
  r.setEngine(&g.e);
  MidiInput in(r);
  const int a = in.addSource("PCR", "PCR MIDI 1");
  const int b = in.addSource("PCR", "PCR MIDI 2");
  in.setWanted("PCR MIDI 2");
  in.message(a, 0x90, 60, 100, 0.0);  // not listened to
  in.message(b, 0x90, 64, 100, 0.0);
  g.run(1);
  CHECK_EQ(g.voices(), 1);
  in.setWanted("");  // ALL
  in.message(a, 0x90, 67, 100, 0.0);
  g.run(1);
  CHECK_EQ(g.voices(), 2);
  in.setWanted("PCR MIDI 2");  // port 1 no longer listened to: its note let go (on the input thread)
  in.service();
  g.run(400);
  CHECK_EQ(g.voices(), 1);
  // A port SET names but not there yet is listened to when it comes.
  in.setWanted("Later");
  const int c = in.addSource("Later", "Later");
  in.message(c, 0x90, 70, 100, 0.0);
  g.run(1);
  CHECK_EQ(g.voices(), 2);
}

// --- The app: routed messages, the KEY row of PERF > GLITCH -------------------------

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

void runMs(Engine& e, double ms) {
  std::vector<float> l(128), r(128);
  for (int done = 0; done < static_cast<int>(ms * kSr / 1000.0); done += 128) e.process(l.data(), r.data(), 128);
}

std::string freshDir(const char* name) {
  const std::string dir = (std::filesystem::temp_directory_path() / (std::string("og_test_") + name)).string();
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  return dir;
}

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
    runMs(engine, 20.0);
  }
  void tap(Key k) {
    std::vector<ui::KeyAction> acts;
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (const auto& a : acts) app->handle(a, ms);
    app->publishKeys();
    runMs(engine, 30.0);
    ms += 30.0;
    app->draw(canvas, ms);
  }
};

}  // namespace

TEST(midi_input, the_app_does_not_play_a_routed_note_twice) {
  UiRig r;
  MidiInput in(r.app->midiRouter());
  const int a = in.addSource("PCR", "PCR MIDI 1");
  in.message(a, 0x90, 60, 100, 0.0);
  for (const MidiInputEvent& e : drain(in))
    if (e.type == MidiInputEvent::Type::Message) r.app->midi(e.status, e.data1, e.data2, e.ms, e.routed);
  runMs(r.engine, 10.0);
  CHECK_EQ(r.engine.stats().noteOns, 1u);
  CHECK_EQ(r.engine.stats().activeVoices, 1);
}

TEST(perf, glitch_key_row_is_saved) {
  const std::string dir = freshDir("v0986_glitch_key");
  {
    UiRig r(dir);
    CHECK(!r.synth.device().glitchToggle);
    while (r.app->tab() != ui::Tab::Perf) r.tap(Key::Tab);
    for (int i = 0; i < 2; ++i) r.tap(Key::C);  // ARP, STEP, GLITCH
    CHECK_EQ(r.app->perfScreen().state().page, 2);
    r.tap(Key::Enter);
    for (int i = 0; i < 9; ++i) r.tap(Key::X);  // the KEY row
    r.tap(Key::C);
    CHECK(r.app->playScreen().keyboard().glitchToggle);
    CHECK(r.synth.device().glitchToggle);
  }
  UiRig again(dir);  // read back from settings.json
  CHECK(again.synth.device().glitchToggle);
  CHECK(again.app->playScreen().keyboard().glitchToggle);
}
