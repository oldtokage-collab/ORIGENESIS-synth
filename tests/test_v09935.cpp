// v0.99.35: VOICES, MONO and GAIN of the patch on A / B / C > AMP, and the
// mistakes the manual brought to light.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "i18n.h"
#include "input/input.h"
#include "material_lists.h"
#include "modes/mode.h"
#include "patch_json.h"
#include "synth.h"
#include "test.h"

using namespace og;
using ui::Key;
using ui::Tab;
using CS = ui::ChannelScreen;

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

struct Rig {
  Engine engine;
  ui::Synth synth{engine};
  ui::App app{fonts(), &synth};
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  explicit Rig(const std::string& data = "") {
    std::string err;
    CHECK(ui::setLanguage(std::string(OG_SOURCE_DIR) + "/lang", "en", &err));
    engine.prepare(48000.0);
    if (data.empty() || synth.scanData(data) <= 0) synth.useInitPatch();
    frame();
  }
  void frame() {
    ms += 30.0;
    app.draw(canvas, ms);
  }
  void send(std::vector<ui::KeyAction>& acts) {
    for (const auto& a : acts) app.handle(a, ms);
    acts.clear();
  }
  void tap(Key k, Key mod = Key::None) {
    std::vector<ui::KeyAction> acts;
    if (mod != Key::None) in.keyDown(mod, ms, acts);
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms, acts);
    if (mod != Key::None) in.keyUp(mod, ms, acts);
    send(acts);
    frame();
  }
  void to(Tab t) {
    for (int i = 0; i < 2 * ui::kTabCount && app.tab() != t; ++i) tap(Key::Tab);
    CHECK(app.tab() == t);
  }
  CS& cs() { return app.channelScreen(); }
  // Channel `ch` > AMP, the cursor on the PATCH row `index`.
  void toPatchRow(int ch, int index) {
    to(static_cast<Tab>(static_cast<int>(Tab::A) + ch));
    while (cs().state(ch).focus == CS::Focus::Body) tap(Key::Esc);
    while (cs().state(ch).page != 3) tap(Key::X);
    tap(Key::Enter);
    for (int i = 0; i < 60; ++i) {
      const CS::Row r = row(ch);
      if (r.kind == CS::Row::PatchCommon && r.index == index) return;
      tap(r.kind == CS::Row::PatchCommon && r.index > index ? Key::F : Key::X);
    }
    CHECK(false);
  }
  CS::Row row(int ch) { return cs().rows(ch)[static_cast<size_t>(cs().state(ch).row)]; }
  // Seconds of sound; the voices left at the end.
  int run(double seconds) {
    std::vector<float> l(256), r(256);
    for (int i = 0; i < static_cast<int>(seconds * 48000.0 / 256.0); ++i) engine.process(l.data(), r.data(), 256);
    return engine.activeVoices();
  }
};

}  // namespace

TEST(v09935, patch_rows_change_the_whole_patch) {
  Rig r;
  CHECK(!r.synth.edited());
  for (int ch = 0; ch < 3; ++ch) {  // from any channel: the same values
    r.toPatchRow(ch, CS::PatchVoices);
    const int before = r.synth.patch().voice.voices;
    r.tap(Key::Z);
    CHECK_EQ(r.synth.patch().voice.voices, before - 1);
    CHECK(r.synth.edited());
    CHECK(r.cs().rowValue(0, {CS::Row::PatchCommon, CS::PatchVoices}) ==
          r.cs().rowValue(2, {CS::Row::PatchCommon, CS::PatchVoices}));
  }
  r.tap(Key::Del);
  CHECK_EQ(r.synth.patch().voice.voices, 8);
  for (int i = 0; i < 20; ++i) r.tap(Key::C);
  CHECK_EQ(r.synth.patch().voice.voices, 16);
  for (int i = 0; i < 20; ++i) r.tap(Key::Z);
  CHECK_EQ(r.synth.patch().voice.voices, 1);
  // GAIN: 0.5 dB, with Shift 3 dB, -60 .. +12, DEL: 0.
  r.toPatchRow(1, CS::PatchGain);
  r.tap(Key::Z);
  CHECK_NEAR(r.synth.patch().gainDb, -0.5, 1e-6);
  r.tap(Key::C, Key::Shift);
  CHECK_NEAR(r.synth.patch().gainDb, 2.5, 1e-6);
  for (int i = 0; i < 6; ++i) r.tap(Key::C, Key::Shift);
  CHECK_NEAR(r.synth.patch().gainDb, 12.0, 1e-6);
  r.tap(Key::Del);
  CHECK_NEAR(r.synth.patch().gainDb, 0.0, 1e-6);
}

TEST(v09935, mono_only_with_one_voice) {
  Rig r;
  r.toPatchRow(0, CS::PatchMono);
  r.tap(Key::C);
  CHECK(r.synth.patch().voice.monoMode == MonoMode::Legato);
  CHECK(r.cs().rowKnob(0, {CS::Row::PatchCommon, CS::PatchMono}).dim);
  CHECK(!r.synth.edited());
  r.synth.setPatchVoices(1);
  r.tap(Key::C);
  CHECK(r.synth.patch().voice.monoMode == MonoMode::Retrigger);
  CHECK(r.cs().rowValue(0, {CS::Row::PatchCommon, CS::PatchMono}) == "RETRIGGER");
  r.tap(Key::Del);
  CHECK(r.synth.patch().voice.monoMode == MonoMode::Legato);
}

// The rows that were there stay where they were, and the soft keys lead to them.
TEST(v09935, the_other_rows_are_where_they_were) {
  Rig r;
  const auto rs = [&] {
    r.to(Tab::A);
    while (r.cs().state(0).page != 3) r.tap(Key::X);
    return r.cs().rows(0);
  }();
  REQUIRE(rs.size() > 5);
  CHECK(rs[0].kind == CS::Row::Amp && rs[0].index == 0);
  const size_t n = rs.size();
  CHECK(rs[n - 5].kind == CS::Row::CopyTo);
  CHECK(rs[n - 4].kind == CS::Row::Heading);
  r.tap(Key::Enter);
  CHECK_EQ(r.cs().state(0).row, 0);
  std::vector<int> down;
  for (size_t i = 0; i < n + 2; ++i) {
    down.push_back(r.cs().state(0).row);
    CHECK(r.row(0).kind != CS::Row::Heading);  // stepped over
    r.tap(Key::X);
  }
  CHECK_EQ(r.cs().state(0).row, static_cast<int>(n) - 1);
  for (size_t i = 0; i < n; ++i) {
    CHECK(r.row(0).kind != CS::Row::Heading);
    r.tap(Key::F);
  }
  CHECK_EQ(r.cs().state(0).row, 0);
  const std::pair<Key, CS::Row::Kind> soft[] = {{Key::K4, CS::Row::Amp}, {Key::K5, CS::Row::Amp}, {Key::K6, CS::Row::Split}, {Key::K7, CS::Row::Amp}};
  for (const auto& [k, kind] : soft) {
    r.toPatchRow(0, CS::PatchGain);
    r.tap(k);
    CHECK(r.row(0).kind == kind);
  }
}

// Saved and read again; back with RANDOM's undo; the values of an edited patch marked.
TEST(v09935, patch_rows_saved_and_undone) {
  Rig r;
  r.toPatchRow(2, CS::PatchVoices);
  for (int i = 0; i < 7; ++i) r.tap(Key::Z);
  r.toPatchRow(2, CS::PatchMono);
  r.tap(Key::C);
  r.toPatchRow(2, CS::PatchGain);
  r.tap(Key::Z, Key::Shift);
  const Patch p = r.synth.patch();
  CHECK_EQ(p.voice.voices, 1);
  Patch q;
  REQUIRE(patchFromJson(patchToJson(p), q).ok);
  CHECK_EQ(q.voice.voices, 1);
  CHECK(q.voice.monoMode == MonoMode::Retrigger);
  CHECK_NEAR(q.gainDb, -3.0, 1e-6);
  r.synth.generateRandomPatch(11);
  r.synth.setPatchVoices(5);
  r.synth.setPatchGainDb(4.0f);
  REQUIRE(r.synth.undoRandomPatch());
  CHECK_EQ(r.synth.patch().voice.voices, 1);
  CHECK(r.synth.patch().voice.monoMode == MonoMode::Retrigger);
  CHECK_NEAR(r.synth.patch().gainDb, -3.0, 1e-6);
  CHECK(r.synth.edited());
}

// Changed while notes sound: nothing hangs when the keys are let go.
TEST(v09935, nothing_hangs_when_changed_while_sounding) {
  struct Case { int from, to; bool hold, arp; };
  for (const Case k : {Case{8, 1, false, false}, {8, 1, true, false}, {8, 1, false, true}, {8, 3, false, false}, {1, 8, false, false},
                       {1, 8, true, false}, {8, 2, true, false}}) {
    Rig r;
    r.synth.setPatchVoices(k.from);
    if (k.arp) r.synth.setArp(true);
    if (k.hold) r.synth.setHold(true);
    r.run(0.05);
    for (const int n : {48, 55, 60, 64}) r.synth.noteOn(n, 0.8f);
    CHECK(r.run(0.4) > 0);
    r.synth.setPatchVoices(k.to);
    r.run(0.2);
    r.synth.setPatchMonoMode(MonoMode::Retrigger);
    r.synth.setPatchGainDb(-6.0f);
    r.run(0.2);
    for (const int n : {48, 55, 60, 64}) r.synth.noteOff(n);
    r.run(0.2);
    if (k.hold) r.synth.setHold(false);
    const int left = r.run(4.0);
    if (left != 0)
      ogtest::fail(__FILE__, __LINE__, std::to_string(k.from) + " -> " + std::to_string(k.to) + (k.hold ? " hold" : "") +
                                           (k.arp ? " arp" : "") + ": " + std::to_string(left) + " voices hang");
    // And the keys play again as before.
    r.synth.setArp(false);
    r.synth.noteOn(60, 0.8f);
    CHECK_EQ(r.run(0.2), 1);
    r.synth.noteOff(60);
    CHECK_EQ(r.run(4.0), 0);
  }
}

// MIDI LEARN's A / B / C FREEZE: the VOCODER and GRANULAR; nothing in another mode.
TEST(v09935, learn_freeze_works_in_granular) {
  Rig r;
  DeviceSettings d = r.synth.device();
  LearnEntry e;
  e.cc = 85;
  e.kind = LearnKind::Switch;
  e.sw = LearnSwitch::FreezeB;
  d.learn = {e};
  r.synth.setDevice(d);
  auto freeze = [&] {
    const ChannelPatch& cp = r.synth.patch().channels[1];
    const int k = modeOps(cp.mode).layout->find("freeze");
    return k < 0 ? -1 : cp.params[static_cast<size_t>(k)] >= 0.5f ? 1 : 0;
  };
  auto press = [&] {
    r.app.midi(0xB0, 85, 127, r.ms);
    r.frame();
    r.app.midi(0xB0, 85, 0, r.ms);
    r.frame();
  };
  for (const SynthMode m : {SynthMode::Granular, SynthMode::Vocoder}) {
    r.synth.setChannelMode(1, true, m);
    r.frame();
    CHECK_EQ(freeze(), 0);
    press();
    CHECK_EQ(freeze(), 1);
    press();
    CHECK_EQ(freeze(), 0);
  }
  r.synth.setChannelMode(1, true, SynthMode::VA);
  press();
  CHECK_EQ(freeze(), -1);
}

// SET > DISPLAY: Enter switches LIZARD, as it does THEME and BIG KNOB.
TEST(v09935, enter_switches_lizard) {
  Rig r;
  r.to(Tab::Set);
  while (r.app.setScreen().state().page != ui::SetScreen::Display) r.tap(Key::X);
  r.tap(Key::Enter);
  for (int i = 0; i < 3; ++i) r.tap(Key::X);
  const bool before = r.synth.device().lizard;
  r.tap(Key::Enter);
  CHECK(r.synth.device().lizard != before);
  r.tap(Key::Enter);
  CHECK(r.synth.device().lizard == before);
}

// The number in "the slots are full" is the program's.
TEST(v09935, slots_full_says_the_real_number) {
  for (const char* l : {"ja", "en", "zh-Hans", "zh-Hant"}) {
    std::string err;
    CHECK(ui::setLanguage(std::string(OG_SOURCE_DIR) + "/lang", l, &err));
    CHECK(ui::trf("ch.slots_full", {std::to_string(kNumSampleSlots)}).find("48") != std::string::npos);
    CHECK(ui::tr("ch.slots_full").find("16") == std::string::npos);
  }
}

// og_uishot --disk-free: the material lists say the given free space.
TEST(v09935, free_space_given_for_pictures) {
  ui::MaterialLists::setInline(true);
  ui::MaterialLists::setFreeBytesForTest(12 * 1024 * 1024);
  ui::MaterialLists m;
  m.request(std::string(OG_SOURCE_DIR) + "/assets", ui::MaterialLists::kAll);
  m.update();
  CHECK_EQ(m.freeBytes(), uint64_t{12 * 1024 * 1024});
  ui::MaterialLists::setFreeBytesForTest(-1);
}
