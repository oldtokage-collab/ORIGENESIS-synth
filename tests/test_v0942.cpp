// v0.94.2 (SPEC 19 #80): the PLAY ARP box shows up to 8 notes (spaced, the
// octave only where it changes, two lines when there is room, `+2` last) in
// a wider right column; the STEP slot files are named 1..8 (the old 0..7
// renamed once); fn + 1 .. 7 bypass on every screen but while typing.
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "gfx/theme.h"
#include "input/input.h"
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

struct Rig {
  Engine engine;
  ui::Synth synth{engine};
  ui::App app{fonts(), &synth};
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  Rig() {
    engine.prepare(kSr);
    synth.useInitPatch();
    run(engine, 20.0);
  }
  void tap(Key k, const std::vector<Key>& mods = {}) {
    std::vector<ui::KeyAction> acts;
    for (Key m : mods) in.keyDown(m, ms, acts);
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (Key m : mods) in.keyUp(m, ms + 6.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    run(engine, 30.0);
    ms += 30.0;
    app.draw(canvas, ms);
  }
};

bool orange(ui::Color c) {  // the `arp` colour family, also anti-aliased
  const int r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
  return r > 0x60 && g > 0x30 && b < r / 2;
}

std::string tmpDir(const char* name) {
  const std::string d = std::string(OG_TEST_TMP_DIR) + "/" + name;
  std::error_code ec;
  std::filesystem::remove_all(d, ec);
  std::filesystem::create_directories(d + "/Patterns", ec);
  return d;
}

void writeFile(const std::string& path, const std::string& text) {
  std::ofstream f(path, std::ios::binary);
  f << text;
}

}  // namespace

TEST(ui, play_note_rows) {
  Rig r;
  ui::PlayScreen& p = r.app.playScreen();
  const int w = 121 - 8;  // the ARP box's text width
  // One line: the octave only where it changes.
  auto one = p.noteRows({60, 64, 67, 71, 74, 77, 81, 84}, w, 2);
  REQUIRE(one.size() == 1u);
  CHECK(one[0] == "C4 E G B D5 F A C6");
  CHECK(p.noteRows({61, 63, 66}, w, 2)[0] == "C#4 D# F#");
  // Too wide for one line: two lines (the second starts with its octave),
  // or `+n` when only one line is allowed.
  const std::vector<int> wide{13, 27, 42, 56, 70, 85, 99, 114};
  auto two = p.noteRows(wide, w, 2);
  REQUIRE(two.size() == 2u);
  for (const auto& l : two) CHECK(fonts().width(ui::Face::Mono, ui::theme::kTiny, l) <= w);
  CHECK(two[0].rfind("C#0 D#1", 0) == 0);
  CHECK(two[1].find_first_of("0123456789") < 4);  // e.g. "C#6 D#7 F#8"
  auto cut = p.noteRows(wide, w, 1);
  REQUIRE(cut.size() == 1u);
  CHECK(fonts().width(ui::Face::Mono, ui::theme::kTiny, cut[0]) <= w);
  CHECK(cut[0].find(" +") != std::string::npos);
  CHECK(p.noteRows({}, w, 2).empty());
}

TEST(ui, play_arp_box_eight_notes_inside) {
  for (bool step : {false, true}) {
    Rig r;
    r.tap(Key::K5);  // ARP
    r.tap(Key::K6);  // LATCH
    for (int n : {13, 27, 42, 56, 70, 85, 99, 114}) r.synth.noteOn(n, 0.8f);
    if (step) r.synth.setArpField(ArpParamId::Pattern, static_cast<float>(ArpPattern::Step));
    r.synth.setArpField(ArpParamId::Swing, 100.0f);  // SW +50
    run(r.engine, 300.0);
    r.tap(Key::Tab);
    r.tap(Key::Tab, {Key::Shift});
    REQUIRE(r.app.tab() == ui::Tab::Play);
    int outside = 0;
    for (int y = ui::kHeaderH + 1; y < ui::kSoftTop; ++y)
      for (int x = 313; x < ui::kScreenW - 2; ++x) outside += orange(r.canvas.at(x, y)) ? 1 : 0;
    for (int y = 132; y < ui::kSoftTop; ++y)
      for (int x = 191; x < 313; ++x) outside += orange(r.canvas.at(x, y)) ? 1 : 0;
    CHECK_EQ(outside, 0);
  }
}

TEST(ui, step_slot_files_one_to_eight) {
  const std::string dir = tmpDir("v0942_slots");
  // Written by v0.94 / v0.94.1: format 2, slot files 0..7.
  writeFile(dir + "/settings.json", R"({"format": 2, "pattern": {"slot": 3}})");
  writeFile(dir + "/Patterns/0.json", R"({"format": 1, "length": 5})");
  writeFile(dir + "/Patterns/3.json", R"({"format": 1, "length": 9})");
  {
    Engine e;
    e.prepare(kSr);
    ui::Synth s(e);
    s.setSettingsDir(dir);
    CHECK(!std::filesystem::exists(dir + "/Patterns/0.json"));
    CHECK(std::filesystem::exists(dir + "/Patterns/1.json"));
    CHECK(std::filesystem::exists(dir + "/Patterns/4.json"));
    CHECK_EQ(s.patternSlot(), 3);  // STEP 4 on the screen, its pattern kept
    CHECK_EQ(s.stepPattern().length, 9);
    Settings back;
    REQUIRE(loadSettingsFile(dir + "/settings.json", back).ok);
    CHECK_EQ(back.format, kSettingsFormat);
  }
  // Once only: a new-format folder is left as it is.
  {
    Engine e;
    e.prepare(kSr);
    ui::Synth s(e);
    s.setSettingsDir(dir);
    CHECK(std::filesystem::exists(dir + "/Patterns/1.json"));
    CHECK(std::filesystem::exists(dir + "/Patterns/4.json"));
    CHECK(!std::filesystem::exists(dir + "/Patterns/5.json"));
    CHECK_EQ(s.stepPattern().length, 9);
  }
}

TEST(ui, fx_bypass_keys_on_every_screen) {
  Rig r;
  for (ui::Tab t : {ui::Tab::Play, ui::Tab::A, ui::Tab::Mod, ui::Tab::Perf, ui::Tab::Fx, ui::Tab::Img, ui::Tab::Set}) {
    while (r.app.tab() != t) r.tap(Key::Tab);
    const bool before = r.synth.fxBypassed(2);
    r.tap(Key::K3, {Key::Fn});
    CHECK_EQ(r.synth.fxBypassed(2), !before);
  }
  // Not while typing lyrics (fn + keys belong to the text there).
  r.synth.setChannelMode(0, true, SynthMode::Voice);
  while (r.app.tab() != ui::Tab::A) r.tap(Key::Tab);
  r.tap(Key::C);
  r.tap(Key::K4);  // LYRICS: the text entry
  REQUIRE(r.app.channelScreen().textActive());
  const bool before = r.synth.fxBypassed(2);
  r.tap(Key::K3, {Key::Fn});
  CHECK_EQ(r.synth.fxBypassed(2), before);
}
