// v0.99.36: the start screen (LOGO_SPLASH_SPEC): what is drawn when, the key
// that ends it, and that it holds nothing back.
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "config.h"
#include "core/engine.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "gfx/theme.h"
#include "session.h"
#include "splash.h"
#include "test.h"

using namespace og;
using og::ui::Canvas;
using og::ui::Key;
using og::ui::Splash;

namespace {

platform::Options options() {
  platform::Options o;
  o.patches = std::string(OG_SOURCE_DIR) + "/patches/factory";
  o.fonts = std::string(OG_SOURCE_DIR) + "/assets/fonts";
  o.lang = "en";
  o.audio = false;
  return o;
}

// Pixels that are not the ground in a box.
int ink(const Canvas& c, int x0, int y0, int x1, int y1) {
  int n = 0;
  for (int y = y0; y < y1; ++y)
    for (int x = x0; x < x1; ++x) n += c.at(x, y) != Splash::kGround;
  return n;
}
int reddish(const Canvas& c, int x0, int y0, int x1, int y1) {
  int n = 0;
  for (int y = y0; y < y1; ++y)
    for (int x = x0; x < x1; ++x) {
      const int r = static_cast<int>(c.at(x, y) >> 16 & 255), g = static_cast<int>(c.at(x, y) >> 8 & 255);
      n += r > 120 && r > 2 * g;
    }
  return n;
}
constexpr int kZeroEnd = 45, kLogoBottom = 100;

float loudest(og::Engine& e, int blocks = 60) {
  float l[128], r[128], top = 0.0f;
  for (int i = 0; i < blocks; ++i) {
    e.process(l, r, 128);
    for (int k = 0; k < 128; ++k) top = std::max(top, std::fabs(l[k]));
  }
  return top;
}

struct Rig {
  platform::Session s;
  double ms = 0.0;
  explicit Rig(const platform::Options& o = options()) : s("test", o) { REQUIRE(s.init("")); }
  void frame(double step = 16.0) {
    s.handleKeys(ms);
    s.draw(ms);
    ms += step;
  }
  void until(double at) {
    while (ms < at) frame();
  }
};

}  // namespace

TEST(v09936, the_logo_is_drawn_from_left_to_right) {
  og::ui::Fonts f;
  std::string err;
  REQUIRE(f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts", &err));
  Splash s;
  Canvas c;
  s.draw(c, 1.0);  // nothing prepared: the ground
  CHECK_EQ(ink(c, 0, 0, ui::kScreenW, ui::kScreenH), 0);
  s.prepareText(f, "v0.99.36");
  s.prepareLogo();
  int before = 0;
  for (int i = 0; i <= 19; ++i) {  // it only grows (the light of the N's peaks aside: 1.6 .. 2.05 s)
    s.draw(c, 0.1 * i);
    const int now = ink(c, 0, 0, 218, kLogoBottom) - (i >= 16 ? ink(c, 158, 0, 218, kLogoBottom) : 0);
    if (i < 16) CHECK(now >= before);
    before = now;
  }
  s.draw(c, 0.5);
  CHECK(ink(c, 0, 0, kZeroEnd, kLogoBottom) > 200);
  CHECK_EQ(ink(c, kZeroEnd, 0, ui::kScreenW, ui::kScreenH), 0);  // the zero alone
  s.draw(c, 1.0);
  CHECK(ink(c, 50, 0, 120, kLogoBottom) > 200);
  CHECK_EQ(ink(c, 215, 0, ui::kScreenW, ui::kScreenH), 0);
  s.draw(c, 1.62);
  CHECK(reddish(c, 160, 40, 196, kLogoBottom) > 20);  // the N flashes
  s.draw(c, 2.6);
  CHECK_EQ(reddish(c, kZeroEnd, 0, ui::kScreenW, kLogoBottom), 0);
  CHECK(reddish(c, 0, 0, kZeroEnd, kLogoBottom) > 80);
  CHECK(reddish(c, 40, 110, 280, 130) > 150);  // the wave
  CHECK(ink(c, 130, 146, 190, 170) > 40);      // the version
  CHECK(ink(c, 270, 150, 320, 170) > 20);      // ANY KEY
  // Nothing touches the edge of the screen.
  CHECK_EQ(ink(c, 0, 0, 4, ui::kScreenH) + ink(c, ui::kScreenW - 4, 0, ui::kScreenW, ui::kScreenH), 0);
}

TEST(v09936, shown_for_five_seconds_then_the_screen_in_every_theme) {
  for (const UiTheme t : {UiTheme::Glow, UiTheme::OffWhite, UiTheme::Cud, UiTheme::HighContrast}) {
    Rig r;
    DeviceSettings d = r.s.synth().device();
    d.uiTheme = t;
    r.s.synth().setDevice(d);
    ui::theme::apply(t);
    r.frame();
    CHECK(r.s.splashOn());
    r.until(4300.0);
    CHECK_EQ(r.s.canvas().at(2, 2), Splash::kGround);  // the same colours in every theme
    r.until(4700.0);
    CHECK(r.s.splashOn());  // fading
    CHECK(r.s.canvas().at(2, 60) != Splash::kGround);
    r.until(5100.0);
    CHECK(!r.s.splashOn());
    Rig plain([] {
      platform::Options o = options();
      o.splash = 0;
      return o;
    }());
    plain.s.synth().setDevice(d);
    ui::theme::apply(t);
    CHECK(!plain.s.splashOn());
    plain.until(5100.0);
    CHECK(r.s.canvas().pixels() == plain.s.canvas().pixels());
  }
  ui::theme::apply(UiTheme::Glow);
}

TEST(v09936, any_key_ends_it_and_does_nothing_else) {
  for (const Key k : {Key::A, Key::Space, Key::Tab, Key::Esc, Key::Enter, Key::F}) {
    Rig r;
    r.until(700.0);
    REQUIRE(r.s.splashOn());
    const int tab = static_cast<int>(r.s.app().tab());
    r.s.keyEvent(k, true, r.ms);
    CHECK(!r.s.splashOn());
    r.frame();
    r.until(r.ms + 300.0);
    r.s.keyEvent(k, false, r.ms);
    r.frame();
    CHECK(loudest(r.s.engine()) < 1e-6f);
    CHECK_EQ(static_cast<int>(r.s.app().tab()), tab);
    CHECK(!r.s.quitRequested());
    // The next press plays.
    r.s.keyEvent(Key::A, true, r.ms);
    r.frame();
    CHECK(loudest(r.s.engine()) > 1e-4f);
    r.s.keyEvent(Key::A, false, r.ms);
  }
}

TEST(v09936, the_sound_does_not_wait_for_it) {
  Rig r;
  r.until(200.0);
  REQUIRE(r.s.splashOn());
  CHECK(loudest(r.s.engine()) < 1e-6f);  // no sound of its own
  r.s.midi(0x90, 60, 100, r.ms);         // an instrument plays at once
  r.frame();
  CHECK(loudest(r.s.engine()) > 1e-4f);
  CHECK(r.s.splashOn());
}

TEST(v09936, a_script_starts_without_it_and_notices_wait) {
  platform::Options o = options();
  o.script = "a wait:100";
  {
    Rig r(o);
    CHECK(!r.s.splashOn());
  }
  o.splash = 1;
  {
    Rig r(o);
    CHECK(r.s.splashOn());
  }
  Rig r;
  r.s.app().showNotice("WAITS", 0.0, 1000.0);
  Rig plain([] {
    platform::Options p = options();
    p.splash = 0;
    return p;
  }());
  r.until(5100.0);
  plain.until(5100.0);
  CHECK(!r.s.splashOn());
  CHECK(r.s.canvas().pixels() != plain.s.canvas().pixels());  // still to be read
  r.until(6300.0);
  plain.until(6300.0);
  CHECK(r.s.canvas().pixels() == plain.s.canvas().pixels());
}
