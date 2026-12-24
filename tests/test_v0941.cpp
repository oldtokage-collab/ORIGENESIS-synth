// v0.94.1: the FX screen takes the arrows with fn (the device's arrows, the
// PC arrows in og_sim); MIX 0 pads say MIX 0; the PLAY ARP box keeps its
// text inside (the swing moves to the note line) and shows the STEP slot.
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "fx/fx_params.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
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
  void act(Key k, int mode, const std::vector<Key>& mods) {  // 0 tap, 1 down
    std::vector<ui::KeyAction> acts;
    for (Key m : mods) in.keyDown(m, ms, acts);
    in.keyDown(k, ms, acts);
    if (mode == 0) in.keyUp(k, ms + 5.0, acts);
    for (Key m : mods) in.keyUp(m, ms + 6.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    run(engine, 30.0);
    ms += 30.0;
    app.draw(canvas, ms);
  }
  void tap(Key k, const std::vector<Key>& mods = {}) { act(k, 0, mods); }
  void down(Key k) { act(k, 1, {}); }
  void toTab(ui::Tab t) {
    while (app.tab() != t) tap(Key::Tab);
  }
};

bool orange(ui::Color c) {  // the `arp` colour family, also anti-aliased
  const int r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
  return r > 0x60 && g > 0x30 && b < r / 2;
}

}  // namespace

TEST(ui, fx_arrows_with_fn) {
  Rig r;
  r.toTab(ui::Tab::Fx);
  r.tap(Key::X, {Key::Fn});  // the PC arrows: fn + F / Z / X / C
  r.tap(Key::C, {Key::Fn});
  CHECK_EQ(r.app.fxScreen().state().pad, 5);
  r.tap(Key::Enter);
  CHECK(r.app.fxScreen().state().open);
  r.tap(Key::X, {Key::Fn});
  r.tap(Key::X, {Key::Fn});
  CHECK_EQ(r.app.fxScreen().state().row[5], 2);  // FEEDBACK
  const float fb = r.synth.patch().fx.param(FxType::Delay, "feedback");
  r.tap(Key::C, {Key::Fn});
  CHECK(r.synth.patch().fx.param(FxType::Delay, "feedback") > fb);
  // fn + digits still bypass.
  r.tap(Key::K6, {Key::Fn});
  CHECK(r.synth.fxBypassed(5));
  r.tap(Key::Esc);
  r.tap(Key::Z, {Key::Fn});
  CHECK_EQ(r.app.fxScreen().state().pad, 4);
}

TEST(ui, play_arp_box_keeps_its_text_inside) {
  Rig r;
  r.tap(Key::K5);  // ARP
  r.tap(Key::K6);  // LATCH
  r.down(Key::A);
  r.down(Key::D);
  r.down(Key::G);
  r.synth.setArpField(ArpParamId::Pattern, static_cast<float>(ArpPattern::Step));
  r.synth.setArpField(ArpParamId::Swing, 70.0f);  // SW +20
  r.synth.loadPatternSlot(2);
  run(r.engine, 300.0);
  r.tap(Key::Tab);
  r.tap(Key::Tab, {Key::Shift});  // back on PLAY: drawn again
  REQUIRE(r.app.tab() == ui::Tab::Play);
  // Nothing of the box's colour right of the box (x 313 ..).
  int outside = 0;
  for (int y = ui::kHeaderH + 1; y < ui::kSoftTop; ++y)
    for (int x = 313; x < ui::kScreenW - 2; ++x) outside += orange(r.canvas.at(x, y)) ? 1 : 0;
  CHECK_EQ(outside, 0);
}
