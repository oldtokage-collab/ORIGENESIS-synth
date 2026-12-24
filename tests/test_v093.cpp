// v0.93: the screens as the design mockups. The soft key icons (SVG paths),
// the edited mark of the PLAY header, the Sampler zones on the screen, the
// FM operator keys, the tape heads of every sounding voice.
#include <cmath>
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "icons.h"
#include "input/input.h"
#include "modes/mode.h"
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
  explicit Rig(const std::string& data = "", int patch = -1) {
    engine.prepare(kSr);
    if (!data.empty() && synth.scanData(data) > patch && patch >= 0)
      synth.selectPatch(patch);
    else
      synth.useInitPatch();
    run(engine, 20.0);
  }
  void act(Key k, int mode) {  // 0 tap, 1 down
    std::vector<ui::KeyAction> acts;
    in.keyDown(k, ms, acts);
    if (mode == 0) in.keyUp(k, ms + 5.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    run(engine, 30.0);
    ms += 30.0;
    app.draw(canvas, ms);
  }
  void tap(Key k) { act(k, 0); }
  void down(Key k) { act(k, 1); }
  ui::ChannelScreen::Row row() {
    const auto rs = app.channelScreen().rows(0);
    return rs[static_cast<size_t>(app.channelScreen().state(0).row)];
  }
};

}  // namespace

TEST(ui, path_icons_draw) {
  ui::Canvas c;
  c.clear(0);
  for (const char* label : {"CUTOFF", "AGE", "LOOP", "GRAIN", "ROOT", "TEMPL", "WOW/FLT"}) {
    const char* p = ui::iconPathFor(label);
    REQUIRE(p != nullptr);
    c.clear(0);
    ui::drawPathIcon(c, p, 20, 20, 11, 0xFFFFFF);
    int lit = 0;
    for (int y = 10; y < 31; ++y)
      for (int x = 10; x < 31; ++x) lit += c.at(x, y) != 0;
    CHECK(lit > 4);  // something drawn ...
    for (int y = 0; y < 40; ++y) CHECK(c.at(40, y) == 0);  // ... inside the 11 px box only
  }
  CHECK(ui::iconPathFor("NO SUCH KEY") == nullptr);
}

TEST(ui, edited_mark) {
  Rig r(OG_TEST_DATA_DIR, 0);
  CHECK(!r.synth.edited());
  r.tap(Key::Tab);
  r.tap(Key::C);
  r.tap(Key::X);
  r.tap(Key::C);  // CONFIG: an edit
  CHECK(r.synth.edited());
  for (int i = 0; i < ui::kTabCount - 1; ++i) r.tap(Key::Tab);  // from A round to PLAY (v0.98.8: SMP)
  REQUIRE(r.app.tab() == ui::Tab::Play);
  r.tap(Key::K0);  // v0.95: edited, so the first press only warns (SPEC 19 #81)
  CHECK(r.synth.edited());
  r.tap(Key::K0);  // the second: the next patch, loaded, so not edited
  r.synth.waitLoad();  // v0.96.6: prepared in the background
  CHECK(!r.synth.edited());
}

TEST(ui, sampler_zones) {
  Rig r(OG_TEST_DATA_DIR, 7);  // 08 Sampler Soft Keys: three zones
  REQUIRE(r.synth.patch().channels[0].mode == SynthMode::Sampler);
  const auto& cs = r.app.channelScreen();
  REQUIRE(cs.zones(0).size() == 3);
  r.tap(Key::Tab);
  r.tap(Key::C);
  r.tap(Key::K4);  // ZONES: v0.98.8.1 the zone list
  CHECK(cs.zoneListOpen(0));
  const int z0 = cs.zone(0);
  r.tap(Key::X);  // the next zone
  CHECK(cs.zone(0) != z0);
  r.tap(Key::Esc);  // back to the rows, on ZONE
  CHECK(!cs.zoneListOpen(0));
  CHECK(r.row().kind == ui::ChannelScreen::Row::Zone && r.row().index == ui::ChannelScreen::ZoneSelect);
  r.tap(Key::K8);  // ROOT
  CHECK(r.row().index == ui::ChannelScreen::ZoneRoot);
  const int i = cs.zone(0);
  const int root = r.synth.patch().samples[static_cast<size_t>(i)].root;
  r.tap(Key::C);
  CHECK(r.synth.patch().samples[static_cast<size_t>(i)].root == root + 1);
  CHECK(r.synth.edited());
}

TEST(ui, fm_operator_keys) {
  Rig r(OG_TEST_DATA_DIR, 2);  // 03 FM Electric Piano
  REQUIRE(r.synth.patch().channels[0].mode == SynthMode::FM);
  r.tap(Key::Tab);
  r.tap(Key::C);
  r.tap(Key::K6);  // OP ▶: the first operator row
  CHECK(r.row().kind == ui::ChannelScreen::Row::Op && r.row().index == 1);
  r.tap(Key::K5);  // ◀ OP: round to OP6
  CHECK(r.row().index == 6);
  r.tap(Key::K4);  // ALGO
  CHECK(r.row().kind == ui::ChannelScreen::Row::Param);
  r.tap(Key::K6);
  r.tap(Key::K8);  // ENV of OP1: its envelope on the MOD tab
  const int env = static_cast<int>(r.synth.param(0, 9));
  if (env > 0) {
    CHECK(r.app.tab() == ui::Tab::Mod);
    CHECK(ui::ModScreen::envId(r.app.modScreen().state().envIndex) == env - 1);
  } else {
    CHECK(r.app.channelScreen().state(0).op == 1);
  }
}

TEST(engine, tape_heads_per_voice) {
  Engine e;
  e.prepare(kSr);
  ui::Synth s(e);
  REQUIRE(s.scanData(OG_TEST_DATA_DIR) > 8);
  REQUIRE(s.selectPatch(8));  // 09 Tape Strings
  run(e, 100.0);
  s.noteOn(60, 0.8f);
  run(e, 300.0);
  s.noteOn(64, 0.8f);
  e.display().touch();
  run(e, 200.0);
  ModeDisplay d;
  REQUIRE(e.display().modeDisplay(0, d));
  REQUIRE(d.heads == 2);
  // The note held longer is further along its tape.
  const int a = d.headNote[0] == 60 ? 0 : 1;
  CHECK(d.headNote[static_cast<size_t>(1 - a)] == 64);
  CHECK(d.headPos[static_cast<size_t>(a)] > d.headPos[static_cast<size_t>(1 - a)]);
}

TEST(ui, every_screen_draws) {
  // Every mode's SOURCE page and every slot type (v0.93: a Shaper slot sized
  // its picture for the old panel and crashed), with a note sounding.
  Rig r;
  r.down(Key::A);
  r.tap(Key::Tab);  // A, the page column
  for (int m = 0; m < kSynthModeCount; ++m) {
    r.synth.setChannelMode(0, true, static_cast<SynthMode>(m));
    run(r.engine, 60.0);
    r.ms += 60.0;
    CHECK(r.app.draw(r.canvas, r.ms, true));
  }
  r.synth.setChannelMode(0, true, SynthMode::VA);
  r.tap(Key::X);  // SLOT 1
  for (int t = 0; t < kProcTypeCount; ++t) {
    r.synth.setSlotType(0, 0, static_cast<ProcType>(t));
    run(r.engine, 60.0);
    r.ms += 60.0;
    CHECK(r.app.draw(r.canvas, r.ms, true));
  }
  r.tap(Key::X);
  r.tap(Key::X);  // AMP
  CHECK(r.app.draw(r.canvas, r.ms, true));
  for (int i = 0; i < 4; ++i) r.tap(Key::Tab);  // MOD: ENV, LFO, MATRIX
  for (int p = 0; p < 3; ++p) {
    CHECK(r.app.draw(r.canvas, r.ms, true));
    r.tap(Key::C);
  }
}
