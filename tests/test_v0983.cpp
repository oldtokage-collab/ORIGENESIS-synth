// v0.98.3: ESC held asks to end the program (Enter ends, ESC goes back; not
// while typing), SET > DISPLAY SCREEN OFF in settings.json.
#include <string>
#include <vector>

#include "app.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "settings.h"
#include "test.h"

using namespace og;
using namespace og::ui;

namespace {

Fonts& fonts() {
  static Fonts f;
  static bool once = false;
  if (!once) {
    once = true;
    f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts");
  }
  return f;
}

struct Keys {
  explicit Keys(App& a) : app(a) {}
  App& app;
  Input in;
  Canvas canvas;
  double ms = 0.0;
  void send(Key k, bool down) {
    std::vector<KeyAction> acts;
    if (down)
      in.keyDown(k, ms, acts);
    else
      in.keyUp(k, ms, acts);
    for (const auto& a : acts) app.handle(a, ms);
  }
  // Frames of 33 ms for `forMs` (the repeats of a held key, the app's draw).
  void wait(double forMs) {
    for (const double end = ms + forMs; ms < end;) {
      ms += 33.0;
      std::vector<KeyAction> acts;
      in.tick(ms, acts);
      for (const auto& a : acts) app.handle(a, ms);
      app.draw(canvas, ms);
    }
  }
  void hold(Key k, double forMs) {
    send(k, true);
    wait(forMs);
    send(k, false);
    wait(100.0);
  }
};

}  // namespace

// v0.98.11.6: ESC held shows the hint at 1 s and ends at 2.5 s (UI_SPEC 5.5);
// let go before: nothing (v0.98.3's Enter question is gone).
TEST(launcher, esc_held_asks_to_end) {
  App app(fonts());
  Keys k(app);
  k.wait(100.0);
  // A short ESC does nothing.
  k.hold(Key::Esc, 300.0);
  CHECK(!app.quitAsked());
  // Held 1.5 s and let go: the hint came and went, no end.
  k.send(Key::Esc, true);
  k.wait(1500.0);
  CHECK(app.quitAsked());
  k.hold(Key::Q, 50.0);  // other keys do nothing meanwhile
  CHECK(app.quitAsked());
  k.send(Key::Esc, false);
  k.wait(100.0);
  CHECK(!app.quitAsked());
  CHECK(!app.takeQuitRequest());
  // Held past 2.5 s: the request (taken once).
  k.hold(Key::Esc, App::kQuitHoldMs + 100.0);
  CHECK(app.takeQuitRequest());
  CHECK(!app.takeQuitRequest());
}

TEST(launcher, esc_held_while_typing_does_not_ask) {
  App app(fonts());
  Keys k(app);
  // SET > LANGUAGE > AUTHOR (the row under the languages): typing.
  k.hold(Key::Tab, 10.0);
  while (app.tab() != Tab::Set) k.hold(Key::Tab, 10.0);
  for (int i = 0; i < SetScreen::Language; ++i) k.hold(Key::X, 10.0);
  k.hold(Key::Enter, 10.0);
  for (int i = 0; i < 10; ++i) k.hold(Key::X, 10.0);
  k.hold(Key::Enter, 10.0);
  CHECK(app.setScreen().textActive());
  k.hold(Key::Esc, App::kQuitHoldMs + 300.0);  // ends the typing, asks nothing
  CHECK(!app.setScreen().textActive());
  CHECK(!app.quitAsked());
}

TEST(launcher, screen_off_setting) {
  DeviceSettings d;
  CHECK_EQ(d.screenOffSec, 60);  // 1m by default
  Settings s;
  s.device.screenOffSec = 300;
  Settings back;
  CHECK(settingsFromJson(settingsToJson(s), back).ok);
  CHECK_EQ(back.device.screenOffSec, 300);
  // Not one of the steps: the nearest.
  s.device.screenOffSec = 45;
  sanitize(s.device);
  CHECK(s.device.screenOffSec == 30 || s.device.screenOffSec == 60);
  s.device.screenOffSec = 0;
  CHECK(settingsFromJson(settingsToJson(s), back).ok);
  CHECK_EQ(back.device.screenOffSec, 0);  // OFF
}
