// v0.97.1: the SET tab (UI_SPEC 14, SPEC 19 #97): settings.json format 4,
// MIDI in through the app, MIDI Learn (values and switches), the PAD's
// return / sensitivity / directions, the keyboard from the settings.
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "i18n.h"
#include "input/input.h"
#include "modes/mode.h"
#include "settings.h"
#include "synth.h"
#include "test.h"

using namespace og;
using og::ui::Key;
using og::ui::SetScreen;

namespace {

constexpr double kSr = 48000.0;
namespace fs = std::filesystem;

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

// A data folder with factory patch 14 (WEST: FOLD is mode1) and 19 (VOCODER).
std::string dataDir(const char* name) {
  const std::string d = std::string(OG_TEST_TMP_DIR) + "/" + name;
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d + "/Patches", ec);
  for (const char* f : {"14_West_Tilt_Metal.json", "19_Vocoder_Mic_Talk.json"})
    fs::copy_file(std::string(OG_SOURCE_DIR) + "/tests/fixtures/factory_v0.98/" + f, d + "/Patches/" + f);
  return d;
}

struct Rig {
  Engine engine;
  ui::Synth synth{engine};
  std::unique_ptr<ui::App> app;
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  explicit Rig(const std::string& data, int patch = 0) {
    engine.prepare(kSr);
    synth.scanData(data);
    synth.setSettingsDir(data);
    synth.selectPatch(patch);
    app = std::make_unique<ui::App>(fonts(), &synth);
    run(engine, 20.0);
  }
  void tap(Key k, const std::vector<Key>& mods = {}) {
    std::vector<ui::KeyAction> acts;
    for (Key m : mods) in.keyDown(m, ms, acts);
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (Key m : mods) in.keyUp(m, ms + 6.0, acts);
    for (const auto& a : acts) app->handle(a, ms);
    step(30.0);
  }
  void step(double dt) {
    run(engine, dt);
    ms += dt;
    app->draw(canvas, ms);
  }
  void cc(int n, int v) {
    app->midi(0xB0, static_cast<uint8_t>(n), static_cast<uint8_t>(v), ms);
    step(5.0);
  }
  void toSet() {
    while (app->tab() != ui::Tab::Set) tap(Key::Tab);
  }
  const SetScreen& set() { return app->setScreen(); }
};

}  // namespace

TEST(settings, device_settings_round_trip) {
  Settings s;
  s.device.glitchToggle = true;
  s.device.portaLegato = true;
  s.device.midiPort = "PCR-1";
  s.device.midiChannel = 3;
  s.device.clockOut = true;
  LearnEntry a;
  a.cc = 1;
  a.dest = ModDest::AMode1;
  LearnEntry b;
  b.cc = 20;
  b.kind = LearnKind::Switch;
  b.sw = LearnSwitch::LyricsReset;
  b.momentary = true;
  LearnEntry p;
  p.cc = 7;
  p.kind = LearnKind::PadY;
  s.device.learn = {a, b, p};
  s.device.padCenter = true;
  s.device.tiltSens = 1.5f;
  s.device.invertY = true;
  s.device.buffer = 128;
  const std::string text = settingsToJson(s);
  CHECK(text.find("\"format\": 4") != std::string::npos);
  CHECK(text.find("\"lyrics_reset\"") != std::string::npos);
  Settings r;
  REQUIRE(settingsFromJson(text, r).ok);
  CHECK(r.device == s.device);
  // Format 3 files (no device part): the defaults.
  Settings old;
  REQUIRE(settingsFromJson("{\"format\": 3, \"tempo\": 100}", old).ok);
  CHECK(old.device == DeviceSettings{});
  // Out of range: clamped; an unknown destination is left out with a warning.
  Settings bad;
  const SettingsIoResult br = settingsFromJson(
      "{\"keyboard\": {\"key\": 40}, \"audio\": {\"buffer\": 300}, \"pad\": {\"sens\": 9},"
      " \"midi\": {\"channel\": 30, \"learn\": [{\"cc\": 5, \"to\": \"nowhere\"}, {\"cc\": 6, \"to\": \"pad_x\"}]}}",
      bad);
  REQUIRE(br.ok);
  // v0.98.4: "keyboard.key" (the old scale layout's key) is read no more.
  CHECK_EQ(bad.device.buffer, 256);
  CHECK_NEAR(bad.device.tiltSens, 2.0f, 1e-6);
  CHECK_EQ(bad.device.midiChannel, 16);
  REQUIRE(bad.device.learn.size() == 1);
  CHECK(bad.device.learn[0].kind == LearnKind::PadX);
  CHECK(!br.warnings.empty());
}

TEST(ui, set_midi_learn_a_value) {
  const std::string data = dataDir("set_learn");
  Rig r(data);  // 14 West Tilt Metal: A is WEST
  REQUIRE(r.synth.patch().channels[0].mode == SynthMode::West);
  // Change FOLD on the CH screen: LEARN's first guess is that value.
  const ParamLayout& lay = *modeOps(SynthMode::West).layout;
  const int fold = lay.find("fold");
  r.synth.setParam(0, fold, 0.5f);
  CHECK(r.synth.lastDest() == ModDest::AMode1);
  r.toSet();
  r.tap(Key::K4);  // LEARN
  REQUIRE(r.set().learning());
  REQUIRE(r.synth.device().learn.size() == 1);
  CHECK(r.synth.device().learn[0].dest == ModDest::AMode1);
  CHECK(r.set().entryName(r.synth.device().learn[0]) == "A FOLD");
  // The CC while learning: learnt only (the value does not move). v0.97.1.1:
  // after the first 0.5 s, once its value has moved by 8 or more.
  r.step(600.0);
  r.cc(74, 100);
  CHECK(r.set().learning());  // the first value: not yet
  r.cc(74, 127);
  CHECK(!r.set().learning());
  CHECK_EQ(r.synth.device().learn[0].cc, 74);
  CHECK_NEAR(r.synth.patch().channels[0].params[static_cast<size_t>(fold)], 0.5f, 1e-6);
  // Then the knob sets FOLD over its range, as an edit.
  r.cc(74, 0);
  CHECK_NEAR(r.synth.patch().channels[0].params[static_cast<size_t>(fold)], lay.params[fold].min, 1e-5);
  r.cc(74, 127);
  CHECK_NEAR(r.synth.patch().channels[0].params[static_cast<size_t>(fold)], lay.params[fold].max, 1e-5);
  CHECK(r.synth.edited());
  CHECK(r.synth.lastDest() == ModDest::AMode1);  // a CC is not a screen edit
  // Saved: a new rig reads the row back.
  Rig r2(data);
  REQUIRE(r2.synth.device().learn.size() == 1);
  CHECK_EQ(r2.synth.device().learn[0].cc, 74);
  // LEARN on a learn row learns that row again; from the other rows it adds
  // one. A second row on the same CC is accepted with a warning.
  r.tap(Key::F);  // the row above the learn rows
  r.tap(Key::K4);
  r.step(600.0);
  r.cc(74, 64);
  r.cc(74, 80);
  CHECK(r.set().message().find("FOLD") != std::string::npos);
  CHECK_EQ(r.synth.device().learn.size(), 2u);
  // CLEAR removes the selected row.
  r.tap(Key::K5);
  CHECK_EQ(r.synth.device().learn.size(), 1u);
}

TEST(ui, set_midi_learn_cancel_and_timeout) {
  Rig r(dataDir("set_cancel"));
  r.toSet();
  r.tap(Key::K4);
  REQUIRE(r.set().learning());
  r.tap(Key::K4);  // LEARN again: cancelled, the empty row goes
  CHECK(!r.set().learning());
  CHECK(r.synth.device().learn.empty());
  r.tap(Key::K4);
  for (int i = 0; i < 40; ++i) r.step(300.0);  // 12 s
  CHECK(!r.set().learning());
  CHECK(r.synth.device().learn.empty());
}

TEST(ui, set_midi_switches) {
  Rig r(dataDir("set_switch"));
  DeviceSettings d = r.synth.device();
  LearnEntry hold;
  hold.cc = 64 + 20;
  hold.kind = LearnKind::Switch;
  hold.sw = LearnSwitch::Hold;
  LearnEntry arp;
  arp.cc = 85;
  arp.kind = LearnKind::Switch;
  arp.sw = LearnSwitch::Arp;
  arp.momentary = true;
  LearnEntry next;
  next.cc = 86;
  next.kind = LearnKind::Switch;
  next.sw = LearnSwitch::PatchNext;
  LearnEntry padx;
  padx.cc = 87;
  padx.kind = LearnKind::PadX;
  d.learn = {hold, arp, next, padx};
  r.synth.setDevice(d);
  // TOGGLE: each press (>= 64 after < 64) switches; the PLAY state follows.
  r.cc(84, 127);
  CHECK(r.app->play().hold);
  r.cc(84, 127);  // still held: no new press
  CHECK(r.app->play().hold);
  r.cc(84, 0);
  r.cc(84, 127);
  CHECK(!r.app->play().hold);
  // MOMENTARY: on while >= 64.
  r.cc(85, 100);
  CHECK(r.app->play().arp);
  r.cc(85, 10);
  CHECK(!r.app->play().arp);
  // PATCH +: as the PLAY key 0 (in the background).
  r.cc(86, 127);
  r.synth.waitLoad();
  CHECK_EQ(r.synth.patchIndex(), 1);
  // PAD X from a knob.
  r.cc(87, 127);
  CHECK_NEAR(r.app->padX(), 1.0f, 1e-6);
  r.cc(87, 0);
  CHECK_NEAR(r.app->padX(), -1.0f, 1e-6);
}

TEST(ui, set_midi_notes_and_channel) {
  Rig r(dataDir("set_notes"));
  DeviceSettings d = r.synth.device();
  d.midiChannel = 2;
  r.synth.setDevice(d);
  r.app->midi(0x90, 60, 100, r.ms);  // channel 1: not ours
  r.step(50.0);
  CHECK_EQ(r.engine.activeVoices(), 0);
  r.app->midi(0x91, 60, 100, r.ms);  // channel 2
  r.step(50.0);
  CHECK(r.engine.activeVoices() > 0);
  CHECK(r.app->platform().lastMidiMs > 0.0);
}

TEST(ui, set_pad_return_and_sensitivity) {
  Rig r(dataDir("set_pad"));
  DeviceSettings d = r.synth.device();
  d.padCenter = true;
  d.tiltSens = 2.0f;
  d.invertX = true;
  r.synth.setDevice(d);
  r.tap(Key::C, {Key::Alt});  // alt + →: 0.05, released: back to the centre
  CHECK_NEAR(r.app->padX(), 0.0f, 1e-6);
  r.app->setPad(0.25f, 0.3f);
  CHECK_NEAR(r.app->padX(), 0.25f, 1e-6);  // the screens show the PAD as moved
  r.app->padReleased();
  CHECK_NEAR(r.app->padX(), 0.0f, 1e-6);
  d.padCenter = false;
  r.synth.setDevice(d);
  r.tap(Key::C, {Key::Alt});
  CHECK_NEAR(r.app->padX(), 0.05f, 1e-6);  // HOLD: stays
}

TEST(ui, set_keyboard_and_scale_pages) {
  const std::string data = dataDir("set_keys");
  {
    Rig r(data);
    r.toSet();
    r.tap(Key::X);      // KEYBOARD
    r.tap(Key::Enter);  // into the page
    r.tap(Key::C);      // v0.98.4: APPLY TO MIDI IN
    CHECK(r.synth.keyMidiIn());
    r.tap(Key::X);      // CHORD WINDOW
    r.tap(Key::C);
    CHECK_NEAR(r.synth.chordWindow(), 65.0f, 1e-4);
    r.tap(Key::X);      // BEND RANGE
    r.tap(Key::C, {Key::Shift});
    CHECK_NEAR(r.synth.bendRange(), 14.0f, 1e-4);
  }
  // The values come back from settings.json.
  Rig r(data);
  CHECK(r.synth.keyMidiIn());
  CHECK_NEAR(r.synth.bendRange(), 14.0f, 1e-4);
}

TEST(ui, set_language_switches_at_once) {
  Rig r(dataDir("set_lang"));
  fs::create_directories(std::string(OG_TEST_TMP_DIR) + "/set_lang/Lang");
  for (const char* f : {"en.json", "ja.json"})
    fs::copy_file(std::string(OG_SOURCE_DIR) + "/lang/" + f, std::string(OG_TEST_TMP_DIR) + "/set_lang/Lang/" + f);
  r.toSet();
  for (int i = 0; i < 4; ++i) r.tap(Key::X);  // LANGUAGE (v0.98.4: no SCALE page)
  r.tap(Key::Enter);
  r.tap(Key::X);      // 日本語 (en, ja)
  r.tap(Key::Enter);
  CHECK(ui::languageCode() == "ja");
  CHECK(r.synth.language() == "ja");
  r.tap(Key::F);
  r.tap(Key::Enter);  // back to English
  CHECK(ui::languageCode() == "en");
}

// --- v0.97.1.1 / v0.97.1.2 -----------------------------------------------------------
// MIDI Learn as MORPHASE v0.33 (200 ms thrown away, then a move of 8 or
// more), with each CC's last value from before LEARN as its base (v0.97.1.2).

TEST(ui, set_learn_takes_a_knob_turned_right_after) {
  // v0.97.1.2: no 0.5 s exclusion any more: a knob turned just after the
  // 200 ms is learnt.
  Rig r(dataDir("set_soon"));
  r.toSet();
  r.tap(Key::K4);  // LEARN (30 ms pass)
  r.step(180.0);   // 210 ms after LEARN
  r.cc(30, 0);
  CHECK(r.set().learning());  // its base
  r.cc(30, 20);
  CHECK(!r.set().learning());
  CHECK_EQ(r.synth.device().learn[0].cc, 30);
}

TEST(ui, set_learn_ignores_the_first_200_ms) {
  Rig r(dataDir("set_deaf"));
  r.toSet();
  r.tap(Key::K4);
  // A big move right after LEARN: thrown away, not even the base.
  r.cc(30, 0);
  r.cc(30, 127);
  CHECK(r.set().learning());
  r.step(250.0);
  r.cc(30, 127);  // the base now (the values of the first 200 ms do not count)
  CHECK(r.set().learning());
  r.cc(30, 122);  // 5 away: not yet
  CHECK(r.set().learning());
  r.cc(30, 110);  // 17 away: learnt
  CHECK(!r.set().learning());
  CHECK_EQ(r.synth.device().learn[0].cc, 30);
}

TEST(ui, set_learn_skips_a_small_jitter) {
  // A knob nobody touches wandering by less than 8 is never learnt; turning
  // another knob learns that one.
  Rig r(dataDir("set_jitter"));
  r.cc(7, 60);  // it was sending before LEARN too
  r.toSet();
  r.tap(Key::K4);
  int v = 60;
  for (int i = 0; i < 30; ++i) {
    v = v == 60 ? 65 : 60;
    r.cc(7, v);
    r.step(25.0);
  }
  CHECK(r.set().learning());
  r.cc(21, 40);
  r.cc(7, 65);
  r.cc(21, 45);
  CHECK(r.set().learning());  // CC 21 moved 5: not yet
  r.cc(7, 60);
  r.cc(21, 48);
  CHECK(!r.set().learning());
  CHECK_EQ(r.synth.device().learn[0].cc, 21);
}

TEST(ui, set_learn_a_toggle_pad_with_one_press) {
  // v0.97.1.2: a toggle pad sends one value per press (127, then 0). Pressed
  // before LEARN, its last value is the base: one press learns it.
  Rig r(dataDir("set_pad_toggle"));
  r.cc(40, 127);
  r.cc(40, 0);
  CHECK_EQ(r.app->setScreen().lastCcValue(40), 0);
  r.toSet();
  r.tap(Key::K4);
  r.step(250.0);
  r.cc(40, 127);  // one press
  CHECK(!r.set().learning());
  CHECK_EQ(r.synth.device().learn[0].cc, 40);
  // A pad never pressed before: its first value is the base (MORPHASE), so
  // two presses.
  r.tap(Key::F);  // the row above the learn rows
  r.tap(Key::K4);
  r.step(250.0);
  r.cc(41, 127);
  CHECK(r.set().learning());
  r.cc(41, 0);
  CHECK(!r.set().learning());
  CHECK_EQ(r.synth.device().learn[1].cc, 41);
}

TEST(ui, set_perform_settings_survive_a_restart) {
  // v0.97.1.1: settings.json's "perform" is read back at start-up (it was
  // written but not read).
  const std::string data = dataDir("set_perform");
  {
    Engine e;
    e.prepare(kSr);
    ui::Synth s(e);
    s.setSettingsDir(data);
    s.setBendRange(7.0f);
    s.setPortaTime(250.0f);
    s.setChordWindow(90.0f);
  }
  Engine e;
  e.prepare(kSr);
  ui::Synth s(e);
  s.setSettingsDir(data);
  CHECK_NEAR(s.bendRange(), 7.0f, 1e-6);
  CHECK_NEAR(s.portaTime(), 250.0f, 1e-6);
  CHECK_NEAR(s.chordWindow(), 90.0f, 1e-6);
}

// --- v0.97.1.3: LOAD PATCH ------------------------------------------------------------

TEST(settings, load_patch_row_round_trip) {
  Settings s;
  LearnEntry e;
  e.cc = 36;
  e.kind = LearnKind::Switch;
  e.sw = LearnSwitch::LoadPatch;
  e.patch = "file:my.json";
  s.device.learn = {e};
  Settings r;
  REQUIRE(settingsFromJson(settingsToJson(s), r).ok);
  CHECK(r.device == s.device);
  CHECK(std::string(learnSwitchName(LearnSwitch::LoadPatch)) == "load_patch");
}

TEST(ui, set_load_patch_by_its_id) {
  const std::string data = dataDir("set_load");
  Rig r(data);  // 14 West Tilt Metal (index 0), 19 Vocoder Mic Talk (1)
  REQUIRE(r.synth.patchCount() == 2);
  const std::string key19 = r.synth.patchKey(1);
  CHECK(!key19.empty() && key19.rfind("file:", 0) != 0);  // the factory patch's meta id
  DeviceSettings d = r.synth.device();
  LearnEntry e;
  e.cc = 36;
  e.kind = LearnKind::Switch;
  e.sw = LearnSwitch::LoadPatch;
  e.patch = key19;
  LearnEntry gone = e;
  gone.cc = 37;
  gone.patch = "no-such-id";
  d.learn = {e, gone};
  r.synth.setDevice(d);
  CHECK(r.set().entryName(e) == "LOAD 19 Vocoder Mic Talk");
  CHECK(r.set().entryName(gone).find("LOAD ") == 0);
  // A patch no longer there: nothing happens.
  r.cc(37, 127);
  r.synth.waitLoad();
  CHECK_EQ(r.synth.patchIndex(), 0);
  // The pad: in the background, as 9 / 0.
  r.cc(36, 127);
  r.synth.waitLoad();
  r.step(20.0);
  CHECK_EQ(r.synth.patchIndex(), 1);
  r.cc(36, 0);
  // Unsaved edits: the first press only warns (on every tab), the second within 2 s loads.
  r.synth.selectPatch(0);
  r.synth.setParam(0, 0, r.synth.patch().channels[0].params[0] + 0.01f);
  REQUIRE(r.synth.edited());
  r.cc(36, 127);
  r.cc(36, 0);
  r.synth.waitLoad();
  CHECK_EQ(r.synth.patchIndex(), 0);
  CHECK(!r.app->playScreen().notice(r.ms).empty());
  r.cc(36, 127);
  r.synth.waitLoad();
  CHECK_EQ(r.synth.patchIndex(), 1);
}

TEST(ui, set_load_patch_picker) {
  Rig r(dataDir("set_pick"));
  DeviceSettings d = r.synth.device();
  LearnEntry e;
  e.cc = 36;
  e.kind = LearnKind::Switch;
  e.sw = LearnSwitch::LoadPatch;
  d.learn = {e};
  r.synth.setDevice(d);
  r.toSet();
  r.tap(Key::Enter);
  for (int i = 0; i < SetScreen::kMidiRows; ++i) r.tap(Key::X);  // the LOAD PATCH row
  r.tap(Key::Enter);                          // the patch list
  REQUIRE(r.set().state().picker);
  r.tap(Key::V);  // "19 Vocoder ...": the letter after the number
  CHECK_EQ(r.set().state().pickRow, 1);
  r.tap(Key::W);  // "14 West ..."
  CHECK_EQ(r.set().state().pickRow, 0);
  r.tap(Key::X);  // an arrow here
  CHECK_EQ(r.set().state().pickRow, 1);
  r.tap(Key::Enter);
  CHECK(!r.set().state().picker);
  CHECK(r.synth.device().learn[0].patch == r.synth.patchKey(1));
}
