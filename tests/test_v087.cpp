// v0.87: the UI frame (UI_SPEC 16.3): drawing, text, key input, tab
// navigation, and drawing snapshots written as PNG for checking by eye.
#include <cstring>
#include <string>
#include <vector>

#include "app.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "gfx/theme.h"
#include "input/input.h"
#include "input/text_input.h"
#include "shot.h"
#include "test.h"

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

// Presses (and releases) keys on an app, with modifiers held around each.
struct Driver {
  explicit Driver(App& a) : app(a) {}
  App& app;
  Input in;
  double ms = 0.0;
  void tap(Key k, std::initializer_list<Key> mods = {}) {
    std::vector<KeyAction> acts;
    for (Key m : mods) in.keyDown(m, ms, acts);
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 10.0, acts);
    for (Key m : mods) in.keyUp(m, ms + 10.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    ms += 50.0;
  }
  void down(Key k) {
    std::vector<KeyAction> acts;
    in.keyDown(k, ms, acts);
    for (const auto& a : acts) app.handle(a, ms);
    ms += 50.0;
  }
  void up(Key k) {
    std::vector<KeyAction> acts;
    in.keyUp(k, ms, acts);
    for (const auto& a : acts) app.handle(a, ms);
    ms += 50.0;
  }
};

int countNot(const Canvas& c, const Rect& r, Color bg) {
  int n = 0;
  for (int y = r.y; y < r.y + r.h; ++y)
    for (int x = r.x; x < r.x + r.w; ++x)
      if (c.at(x, y) != bg) ++n;
  return n;
}

}  // namespace

TEST(ui, canvas_shapes_blend_and_clip) {
  Canvas c;
  CHECK_EQ(c.width(), 320);
  CHECK_EQ(c.height(), 170);
  c.clear(0x000000);
  c.fillRect({10, 10, 5, 5}, 0xFF0000);
  CHECK(c.at(10, 10) == 0xFF0000u);
  CHECK(c.at(15, 10) == 0x000000u);
  c.blend(0, 0, 0xFFFFFF, 0.5f);
  CHECK(c.at(0, 0) == 0x808080u);
  c.setClip({100, 100, 10, 10});
  c.fillRect({0, 0, 320, 170}, 0x00FF00);
  CHECK(c.at(100, 100) == 0x00FF00u);
  CHECK(c.at(99, 100) == 0x000000u);
  CHECK(c.at(110, 105) == 0x000000u);
  c.resetClip();
  // Rounded corner: the corner pixel is only partly covered.
  c.clear(0x000000);
  c.fillRound({20, 20, 20, 20}, 6, 0xFFFFFF);
  CHECK(c.at(30, 30) == 0xFFFFFFu);
  CHECK(c.at(20, 20) != 0xFFFFFFu);
  // 3x output is pixel-doubled.
  const std::vector<uint8_t> big = c.rgb(3);
  CHECK_EQ(big.size(), static_cast<size_t>(960 * 510 * 3));
}

TEST(ui, utf8_decoding) {
  const std::string s = "aあ\xE3\x81";  // 'a', U+3042, a truncated sequence
  size_t i = 0;
  CHECK(nextCodepoint(s, i) == 'a');
  CHECK(nextCodepoint(s, i) == 0x3042u);
  CHECK(nextCodepoint(s, i) == 0xFFFDu);
  CHECK_EQ(i, s.size());
}

TEST(ui, fonts_draw_latin_and_japanese) {
  Fonts& f = fonts();
  REQUIRE(f.loaded());
  Canvas c;
  c.clear(theme::bg);
  const int w = f.draw(c, Face::Mono, theme::kSmall, 4, 20, "CUTOFF 1200", theme::text);
  CHECK(w > 30 && w < 80);
  CHECK(countNot(c, {4, 10, w, 14}, theme::bg) > 20);
  // Kana in the mono face come from Noto Sans JP.
  c.clear(theme::bg);
  const int wj = f.draw(c, Face::Mono, theme::kBody, 4, 40, "こんにちわ", theme::text);
  CHECK(wj > 40);
  CHECK(countNot(c, {4, 28, wj, 16}, theme::bg) > 40);
  CHECK(f.width(Face::Mono, theme::kSmall, "AB") > f.width(Face::Mono, theme::kSmall, "A"));
}

TEST(ui, input_repeat_and_modifiers) {
  Input in;
  std::vector<KeyAction> a;
  in.keyDown(Key::Shift, 0.0, a);
  CHECK(a.empty());  // modifiers are state, not actions
  in.keyDown(Key::X, 0.0, a);
  REQUIRE(a.size() == 1);
  CHECK(a[0].type == KeyAction::Press && a[0].key == Key::X && a[0].shift());
  in.keyDown(Key::X, 5.0, a);  // the OS's own repeat: ignored
  CHECK_EQ(a.size(), static_cast<size_t>(1));
  a.clear();
  in.tick(399.0, a);
  CHECK(a.empty());
  in.tick(400.0, a);
  CHECK_EQ(a.size(), static_cast<size_t>(1));
  in.tick(460.0, a);  // 430, 460
  CHECK_EQ(a.size(), static_cast<size_t>(3));
  CHECK(a.back().type == KeyAction::Repeat);
  a.clear();
  in.keyUp(Key::X, 470.0, a);
  CHECK(a.size() == 1 && a[0].type == KeyAction::Release);
  a.clear();
  in.tick(2000.0, a);
  CHECK(a.empty());
  in.keyUp(Key::Shift, 480.0, a);
  CHECK_EQ(in.mods(), 0);
}

TEST(ui, text_input_mode) {
  TextInput t;
  t.begin("ka");
  auto press = [&](Key k, uint8_t mods = 0) { return t.handle({KeyAction::Press, k, mods}); };
  press(Key::Space);
  press(Key::K, ModShift);
  press(Key::I);
  CHECK(t.text() == "ka Ki");
  press(Key::Del);
  CHECK(t.text() == "ka K");
  press(Key::Z, ModFn);  // cursor left
  press(Key::Z, ModFn);
  press(Key::K1, ModShift);
  CHECK(t.text() == "ka! K");
  press(Key::A, ModSym);
  CHECK(t.text() == "ka!; K");
  CHECK(press(Key::Enter) == TextInput::State::Done);
  CHECK(!t.active());
  t.begin("sa");
  press(Key::X);
  CHECK(press(Key::Esc) == TextInput::State::Cancelled);
  CHECK(t.text() == "sa");
}

TEST(ui, tab_navigation) {
  App app(fonts());
  Driver d(app);
  CHECK(app.tab() == Tab::Play);
  for (int i = 0; i < kTabCount; ++i) d.tap(Key::Tab);
  CHECK(app.tab() == Tab::Play);  // every tab (11 from v0.98.8, SMP): back to PLAY
  d.tap(Key::Tab, {Key::Shift});
  CHECK(app.tab() == Tab::Set);  // Shift+TAB wraps backwards
  d.tap(Key::Tab);
  // SET (its own screen from v0.97.1): X (down, no fn on edit screens) to
  // the last of the 8 pages (v0.98.3: DISPLAY; v0.98.4: SCALE went to PERF > KEY; v0.98.10.2: CAMERA).
  d.tap(Key::Tab, {Key::Shift});
  CHECK(app.tab() == Tab::Set);
  const SetScreen& set = app.setScreen();
  const int last = SetScreen::kPages - 1;
  for (int i = 0; i < last; ++i) d.tap(Key::X);  // to the last page
  CHECK_EQ(set.state().page, last);
  d.tap(Key::X);  // v0.98.9.4: the pages wrap around
  CHECK_EQ(set.state().page, 0);
  d.tap(Key::F);
  CHECK_EQ(set.state().page, last);
  d.tap(Key::F);
  CHECK_EQ(set.state().page, last - 1);
  // The page is remembered across tabs.
  d.tap(Key::Tab);
  d.tap(Key::Tab, {Key::Shift});
  CHECK(app.tab() == Tab::Set);
  CHECK_EQ(set.state().page, last - 1);
  // Enter goes into the page, ESC back to the column; ESC there does nothing.
  d.tap(Key::Enter);
  CHECK(set.state().body);
  d.tap(Key::Esc);
  CHECK(!set.state().body);
  d.tap(Key::Esc);
  CHECK(app.tab() == Tab::Set);
  // fn + J: screenshot request.
  d.tap(Key::J, {Key::Fn});
  CHECK(app.takeScreenshotRequest());
  CHECK(!app.takeScreenshotRequest());
}

TEST(ui, play_soft_keys) {
  App app(fonts());
  Driver d(app);
  d.tap(Key::K4);  // VIEW
  CHECK_EQ(app.play().view, 1);
  d.tap(Key::K5);  // ARP
  CHECK(app.play().arp);
  d.tap(Key::K5);
  CHECK(!app.play().arp);
  // v0.88 (SPEC 19 #69): HOLD is on / off with each press (v0.87: while
  // pressed); GLITCH is on while pressed by default (SPEC 10.3).
  d.tap(Key::K7);
  CHECK(app.play().hold);
  d.tap(Key::K7);
  CHECK(!app.play().hold);
  d.down(Key::K8);
  CHECK(app.play().glitch);
  d.up(Key::K8);
  CHECK(!app.play().glitch);
  d.tap(Key::K6, {Key::Fn});  // fn + 6 = F6, not a soft key
  CHECK(!app.play().latch);
}

TEST(ui, drawing_snapshots) {
  // Every tab drawn and written as PNG (build/tests/tmp/ui_*.png) for checking
  // by eye; the frame lines and the soft keys are where UI_SPEC 3 puts them.
  App app(fonts());
  Driver d(app);
  Canvas c;
  for (int t = 0; t < kTabCount; ++t) {
    CHECK(app.draw(c, d.ms + 1000.0, true));
    CHECK(c.at(5, kHeaderH) == theme::line);
    CHECK(c.at(5, kSoftTop) == theme::line);
    CHECK(countNot(c, {0, kHeaderH + 1, kScreenW, kSoftTop - kHeaderH - 1}, theme::bg) > 1000);
    std::string err;
    const std::string base = std::string(OG_TEST_TMP_DIR) + "/ui_" + tabLabel(static_cast<Tab>(t));
    CHECK(saveScreenshot(c, base, &err));
    if (t == 0) {
      // PLAY: five soft keys with their markers down to the bottom edge.
      for (int x : kSoftX) CHECK(c.at(x, kScreenH - 1) != theme::bg);
    }
    d.tap(Key::Tab);
  }
  // Nothing changed: no redraw.
  CHECK(app.draw(c, d.ms + 1000.0));
  CHECK(!app.draw(c, d.ms + 1100.0));
}
