// v0.99.38: the start screen on a slow device: a wait skips none of the
// drawing, and the Web Editor's start does not hold it up.
#include <chrono>
#include <filesystem>
#include <string>
#include <thread>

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
  // The server's own folder: it writes nothing into the sources.
  const std::filesystem::path data = std::filesystem::temp_directory_path() / "og_test_v09938";
  std::filesystem::create_directories(data);
  o.data = data.string();
  return o;
}

int ink(const Canvas& c, int x0, int x1) {
  int n = 0;
  for (int y = 40; y < 100; ++y)
    for (int x = x0; x < x1; ++x) n += c.at(x, y) != Splash::kGround;
  return n;
}

void web(platform::Session& s, bool on) {
  DeviceSettings d = s.synth().device();
  d.webEnabled = on;
  s.synth().setDevice(d);
}

struct Rig {
  platform::Session s;
  double ms = 0.0;
  explicit Rig(const platform::Options& o) : s("test", o) { REQUIRE(s.init("")); }
  void frame(double step = 16.0) {
    s.handleKeys(ms);
    s.draw(ms);
    ms += step;
  }
  // Frames until the server is there (its start has a thread of its own).
  bool webComes() {
    for (int i = 0; i < 500 && !s.webServer(); ++i) {
      frame();
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return s.webServer() != nullptr;
  }
};

}  // namespace

TEST(v09938, a_wait_skips_none_of_the_logo) {
  Rig r(options());
  r.frame(1500.0);  // the first frame took 1.5 s
  r.frame();
  REQUIRE(r.s.splashOn());
  CHECK(ink(r.s.canvas(), 0, 45) < 60);          // the zero has just begun
  CHECK_EQ(ink(r.s.canvas(), 50, 320), 0);       // no letter yet
  for (int i = 0; i < 40; ++i) r.frame();        // 0.05 + 0.64 s
  CHECK(ink(r.s.canvas(), 0, 45) > 200);
  const int letters = ink(r.s.canvas(), 50, 320);
  CHECK(letters > 0);
  CHECK_EQ(ink(r.s.canvas(), 120, 320), 0);      // the letters come one after another
  r.frame(3000.0);                               // a wait in the middle
  r.frame();
  CHECK(ink(r.s.canvas(), 50, 320) >= letters);
  CHECK_EQ(ink(r.s.canvas(), 160, 320), 0);
  for (int i = 0; i < 90; ++i) r.frame();
  CHECK(ink(r.s.canvas(), 215, 320) > 200);      // all of them
}

TEST(v09938, the_web_editor_starts_beside_the_logo) {
  platform::Options o = options();
  o.webPort = 18938;
  Rig r(o);
  web(r.s, true);
  r.frame();
  CHECK(r.s.splashOn());
  REQUIRE(r.webComes());
  r.frame();
  CHECK(r.s.platformInfo().webRunning);
  CHECK_EQ(r.s.platformInfo().webPort, 18938);
  web(r.s, false);
  r.frame();
  CHECK(!r.s.webServer());
  CHECK(!r.s.platformInfo().webRunning);
}

TEST(v09938, the_web_editor_put_off_or_moved_while_it_starts) {
  platform::Options o = options();
  o.webPort = 18939;
  {
    Rig r(o);
    web(r.s, true);
    r.frame();
    web(r.s, false);  // at once: waited for, then given up
    r.frame();
    CHECK(!r.s.webServer());
    r.frame();
    CHECK(!r.s.webServer());
    CHECK(!r.s.platformInfo().webRunning);
    web(r.s, true);  // and on again, on the same port
    REQUIRE(r.webComes());
  }
  {
    Rig r(o);
    web(r.s, true);
    r.frame();
    r.s.finish();  // the program ends while it starts
    CHECK(!r.s.webServer());
  }
  {
    Rig r(o);
    web(r.s, true);
    r.frame();  // gone without finish()
  }
  o.webPort = 0;
  Rig r(o);
  DeviceSettings d = r.s.synth().device();
  d.webPort = 18940;
  d.webEnabled = true;
  r.s.synth().setDevice(d);
  r.frame();
  d.webPort = 18941;
  r.s.synth().setDevice(d);
  REQUIRE(r.webComes());
  r.frame();
  CHECK_EQ(r.s.platformInfo().webPort, 18941);
}

TEST(v09938, a_port_in_use_is_said_once) {
  platform::Options o = options();
  o.webPort = 18942;
  Rig a(o);
  web(a.s, true);
  REQUIRE(a.webComes());
  Rig b(o);
  web(b.s, true);
  for (int i = 0; i < 300 && b.s.platformInfo().webError.empty(); ++i) {
    b.frame();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  CHECK(!b.s.platformInfo().webError.empty());
  CHECK(!b.s.webServer());
  CHECK_EQ(b.s.platformInfo().webPort, 18942);
}

TEST(v09938, without_the_start_screen_the_web_editor_is_there_at_once) {
  platform::Options o = options();
  o.splash = 0;
  o.webPort = 18943;
  Rig r(o);
  web(r.s, true);
  r.frame();
  CHECK(r.s.webServer() != nullptr);
}
