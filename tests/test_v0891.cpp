// v0.89.1: the PLAY layout of the chosen design (UI_SPEC 6.1, SPEC 19 #71)
// and sounding notes on the edit screens: Space plays the last chord,
// Shift + Space keeps it sounding, ctrl switches the keyboard mode.
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "gfx/theme.h"
#include "input/input.h"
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
  void act(Key k, int mode, std::initializer_list<Key> mods = {}) {  // 0 tap, 1 down, 2 up
    std::vector<ui::KeyAction> acts;
    for (Key m : mods) in.keyDown(m, ms, acts);
    if (mode != 2) in.keyDown(k, ms, acts);
    if (mode != 1) in.keyUp(k, ms + 5.0, acts);
    for (Key m : mods) in.keyUp(m, ms + 5.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    run(engine, 30.0);
    ms += 30.0;
    app.draw(canvas, ms);
  }
  void tap(Key k, std::initializer_list<Key> mods = {}) { act(k, 0, mods); }
  void down(Key k) { act(k, 1); }
  void up(Key k) { act(k, 2); }
  bool sounding(int n) { return engine.display().noteSounding(n); }
};

}  // namespace

TEST(ui, ctrl_is_a_key_of_its_own) {
  ui::Input in;
  std::vector<ui::KeyAction> a;
  in.keyDown(Key::Ctrl, 0.0, a);
  REQUIRE(a.size() == 1);
  CHECK(a[0].key == Key::Ctrl && a[0].type == ui::KeyAction::Press);
}

TEST(ui, space_plays_the_last_chord_on_edit_screens) {
  Rig r;
  r.tap(Key::Tab);  // A, nothing played yet: C4
  r.down(Key::Space);
  CHECK(r.sounding(60));
  r.up(Key::Space);
  CHECK(!r.sounding(60));
  r.tap(Key::Tab, {Key::Shift});  // PLAY: a chord D4 + F#4 ... (keys S, D? piano: S = D4, D = E4)
  r.down(Key::S);
  r.down(Key::G);
  r.up(Key::S);
  r.up(Key::G);
  r.down(Key::H);  // a new chord: A4 alone
  r.up(Key::H);
  r.down(Key::A);  // and the last one: C4 + E4
  r.down(Key::D);
  r.up(Key::D);
  r.up(Key::A);
  r.tap(Key::Tab);
  r.down(Key::Space);
  CHECK(r.sounding(60) && r.sounding(64) && !r.sounding(69));
  r.up(Key::Space);
  CHECK(!r.sounding(60) && !r.sounding(64));
}

TEST(ui, shift_space_keeps_the_audition) {
  Rig r;
  r.tap(Key::Tab);
  r.tap(Key::Space, {Key::Shift});
  CHECK(r.app.auditionHeld());
  CHECK(r.sounding(60));
  r.tap(Key::Tab);  // another tab: it keeps sounding
  CHECK(r.sounding(60));
  r.tap(Key::Space);  // Space stops it
  CHECK(!r.app.auditionHeld());
  CHECK(!r.sounding(60));
  r.tap(Key::Space, {Key::Shift});
  r.tap(Key::Space, {Key::Shift});  // Shift + Space again stops it
  CHECK(!r.sounding(60));
  r.tap(Key::Space, {Key::Shift});
  CHECK(r.sounding(60));
  r.tap(Key::Tab, {Key::Shift});
  r.tap(Key::Tab, {Key::Shift});  // back on PLAY: stopped
  CHECK(r.app.tab() == ui::Tab::Play);
  CHECK(!r.sounding(60));
}

TEST(ui, keyboard_mode_on_edit_screens) {
  Rig r;
  r.tap(Key::Tab);  // A
  r.tap(Key::C);    // into SOURCE
  CHECK_EQ(r.app.channelScreen().state(0).row, 0);
  r.tap(Key::Ctrl);
  CHECK(r.app.keysMode());
  r.down(Key::F);  // F plays (F4 = 65), the row does not move
  CHECK(r.sounding(65));
  CHECK_EQ(r.app.channelScreen().state(0).row, 0);
  r.up(Key::F);
  CHECK(!r.sounding(65));
  r.tap(Key::X, {Key::Fn});  // fn + X is the arrow
  CHECK_EQ(r.app.channelScreen().state(0).row, 1);
  const float wave = r.synth.param(0, 0);
  r.tap(Key::C);  // plain C: nothing (not an arrow in the keyboard mode)
  CHECK(r.synth.param(0, 0) == wave);
  r.tap(Key::M);  // octave up: A plays C5
  r.down(Key::A);
  CHECK(r.sounding(72));
  r.up(Key::A);
  r.tap(Key::Tab);  // the mode stays across tabs
  CHECK(r.app.keysMode());
  r.tap(Key::Ctrl);
  CHECK(!r.app.keysMode());
}

TEST(ui, play_layout_of_the_design) {
  Rig r;
  r.down(Key::A);
  r.down(Key::G);
  for (int i = 0; i < 10; ++i) r.tap(Key::K9, {Key::Fn});  // time passes (fn + 9 does nothing)
  r.app.draw(r.canvas, r.ms, true);
  const ui::Canvas& c = r.canvas;
  // Header: no tab row; v0.93: no logo, the patch name (white) from the left.
  int whitePx = 0, accentPx = 0;
  for (int y = 3; y < 14; ++y)
    for (int x = 4; x < 60; ++x) {
      const uint32_t p = c.at(x, y);
      if (((p >> 16) & 255) > 0xA0 && ((p >> 8) & 255) > 0xA0 && (p & 255) > 0xA0) ++whitePx;
      if (((p >> 16) & 255) > 0xC0 && ((p >> 8) & 255) < 0x80) ++accentPx;
    }
  CHECK(whitePx > 10);
  CHECK(accentPx == 0);
  // The view x = 8, y = 21, 176 x 110 (bottom 131; 192 wide before v0.94.2); the line above the soft keys at 135.
  CHECK(c.at(100, 21) == ui::theme::accentLine);
  CHECK(c.at(100, 130) == ui::theme::accentLine);
  CHECK(c.at(100, 133) == ui::theme::bg);
  CHECK(c.at(100, 135) == ui::theme::line);
  // Right column (x = 191 from v0.94.2): two voices lit (accent), the others dark; A's dot lit.
  CHECK(c.at(193, 60) == ui::theme::accent);
  CHECK(c.at(199, 60) == ui::theme::accent);
  CHECK(c.at(205, 60) == ui::Color(0x161B24));
  // Soft key 4 carries the view's name.
  CHECK(r.app.playScreen().softKeys()[0].label == "SCOPE");
  r.tap(Key::K4);
  CHECK(r.app.playScreen().softKeys()[0].label == "STEREO");
  // LATCH on is drawn in the ARP colour.
  r.tap(Key::K6);
  CHECK(r.app.playScreen().softKeys()[2].on);
  CHECK(r.app.playScreen().softKeys()[2].color == ui::theme::arp);
  r.up(Key::A);
  r.up(Key::G);
}
