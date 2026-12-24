// v0.96 (SPEC 19 #84): PLAY's transpose keys V / B and the pairs (V + B,
// N + M) that reset, also in the edit screens' keyboard mode; the CARD page
// without a QR key.
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "synth.h"
#include "test.h"

using namespace og;
using og::ui::Key;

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
  Rig() {
    engine.prepare(48000.0);
    synth.useInitPatch();
  }
  void send(std::vector<ui::KeyAction>& acts) {
    for (const auto& a : acts) app.handle(a, ms);
    acts.clear();
    ms += 20.0;
    app.draw(canvas, ms);
  }
  void tap(Key k) {
    std::vector<ui::KeyAction> acts;
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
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
};

}  // namespace

TEST(ui, transpose_keys) {
  Rig r;
  const ui::PlayScreen& p = r.app.playScreen();
  r.tap(Key::B);
  r.tap(Key::B);
  r.tap(Key::B);
  CHECK_EQ(p.transpose(), 3);
  r.tap(Key::V);
  CHECK_EQ(p.transpose(), 2);
  for (int i = 0; i < 20; ++i) r.tap(Key::V);
  CHECK_EQ(p.transpose(), -12);  // the range
  // V + B together: back to 0 (V held, B goes down).
  r.down(Key::V);
  r.down(Key::B);
  r.up(Key::B);
  r.up(Key::V);
  CHECK_EQ(p.transpose(), 0);
  // N / M the octave, N + M back to 4; Shift + N no longer transposes.
  r.tap(Key::M);
  r.tap(Key::M);
  CHECK_EQ(p.octave(), 6);
  r.down(Key::M);
  r.down(Key::N);
  r.up(Key::N);
  r.up(Key::M);
  CHECK_EQ(p.octave(), 4);
  CHECK_EQ(p.transpose(), 0);
  // The A key plays C4 + the transpose.
  r.tap(Key::B);
  r.tap(Key::B);
  CHECK_EQ(p.noteFor(Key::A), 62);
  // The edit screens' keyboard mode (ctrl): the same keys.
  r.tap(Key::Tab);  // A
  r.tap(Key::Ctrl);
  REQUIRE(r.app.keysMode());
  r.tap(Key::V);
  CHECK_EQ(p.transpose(), 1);
  r.down(Key::B);
  r.down(Key::V);
  r.up(Key::V);
  r.up(Key::B);
  CHECK_EQ(p.transpose(), 0);
  r.tap(Key::N);
  CHECK_EQ(p.octave(), 3);
}

TEST(ui, card_has_no_qr_key) {
  Rig r;
  while (r.app.tab() != ui::Tab::Patch) r.tap(Key::Tab);
  r.tap(Key::Esc);
  r.tap(Key::C);
  r.tap(Key::C);
  r.tap(Key::Enter);
  REQUIRE(r.app.patchScreen().state().page == ui::PatchScreen::Page::Card);
  const ui::SoftKeys k = r.app.patchScreen().softKeys();
  CHECK(k[0].label == "EXPORT" && k[1].label == "IMPORT" && k[2].label.empty());
}
