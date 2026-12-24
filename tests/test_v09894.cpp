// v0.98.9.4: the page switches of PERF, MOD, PATCH, CH, SET and SMP wrap around
// (the rows still stop at their ends), and PERF > LOOP > TEMPO (row 2, under LENGTH).
#include <cmath>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "i18n.h"
#include "input/input.h"
#include "synth.h"
#include "test.h"

using namespace og;
using og::ui::Key;

namespace {

namespace fs = std::filesystem;

ui::Fonts& fonts() {
  static ui::Fonts f;
  static bool once = false;
  if (!once) {
    once = true;
    f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts");
    std::string err;
    ui::setLanguage(std::string(OG_SOURCE_DIR) + "/lang", "en", &err);
  }
  return f;
}

struct Rig {
  Engine engine;
  ui::Synth synth{engine};
  std::unique_ptr<ui::App> app;
  ui::Canvas canvas;
  ui::Input in;
  double ms = 0.0;
  explicit Rig(const std::string& dir) {
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    engine.prepare(48000.0);
    synth.setSettingsDir(dir);
    synth.scanData(dir);
    synth.useInitPatch();
    app = std::make_unique<ui::App>(fonts(), &synth);
    app->draw(canvas, ms, true);
  }
  void tap(Key k, std::vector<Key> mods = {}) {
    std::vector<ui::KeyAction> acts;
    for (Key mod : mods) in.keyDown(mod, ms, acts);
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (Key mod : mods) in.keyUp(mod, ms + 6.0, acts);
    for (const auto& a : acts) app->handle(a, ms);
    float l[256], r[256];
    engine.process(l, r, 256);
    ms += 25.0;
    app->draw(canvas, ms);
  }
  void toTab(ui::Tab t) {
    for (int guard = 0; guard < 20 && app->tab() != t; ++guard) tap(Key::Tab);
  }
};

}  // namespace

TEST(pagewrap, six_page_switches_wrap) {
  Rig rig((fs::path(OG_TEST_TMP_DIR) / "v09894_wrap").string());
  // PERF: ARP <-> LOOP over the ends (Z / F back, C / X forward).
  rig.toTab(ui::Tab::Perf);
  rig.tap(Key::Esc);
  REQUIRE(rig.app->perfScreen().state().page == 0);
  rig.tap(Key::Z);
  CHECK_EQ(rig.app->perfScreen().state().page, 5);
  rig.tap(Key::C);
  CHECK_EQ(rig.app->perfScreen().state().page, 0);
  rig.tap(Key::F);
  CHECK_EQ(rig.app->perfScreen().state().page, 5);
  // MOD: ENV -> MATRIX backwards, MATRIX -> ENV forwards.
  rig.toTab(ui::Tab::Mod);
  REQUIRE(rig.app->modScreen().state().page == 0);
  rig.tap(Key::Z);
  CHECK_EQ(rig.app->modScreen().state().page, 2);
  rig.tap(Key::C);
  CHECK_EQ(rig.app->modScreen().state().page, 0);
  // CH (A): SOURCE -> AMP upwards, AMP -> SOURCE downwards.
  rig.toTab(ui::Tab::A);
  REQUIRE(rig.app->channelScreen().state(0).page == 0);
  rig.tap(Key::F);
  CHECK_EQ(rig.app->channelScreen().state(0).page, 3);
  rig.tap(Key::X);
  CHECK_EQ(rig.app->channelScreen().state(0).page, 0);
  // SMP: FILES -> MISSING (v0.99.8: the last page) upwards, MISSING -> FILES downwards.
  rig.toTab(ui::Tab::Smp);
  REQUIRE(rig.app->smpScreen().page() == ui::SmpScreen::Files);
  rig.tap(Key::F);
  CHECK(rig.app->smpScreen().page() == ui::SmpScreen::Missing);
  rig.tap(Key::X);
  CHECK(rig.app->smpScreen().page() == ui::SmpScreen::Files);
  // SET: MIDI -> INFO upwards, INFO -> MIDI downwards.
  rig.toTab(ui::Tab::Set);
  REQUIRE(rig.app->setScreen().state().page == 0);
  rig.tap(Key::F);
  CHECK_EQ(rig.app->setScreen().state().page, static_cast<int>(ui::SetScreen::Info));
  rig.tap(Key::X);
  CHECK_EQ(rig.app->setScreen().state().page, 0);
  // PATCH: from the page buttons (ESC in the list), LIST -> WAVES leftwards, back rightwards.
  rig.toTab(ui::Tab::Patch);
  rig.tap(Key::Esc);
  REQUIRE(rig.app->patchScreen().state().page == ui::PatchScreen::Page::List);
  rig.tap(Key::Z);
  CHECK(rig.app->patchScreen().state().page == ui::PatchScreen::Page::Waves);
  rig.tap(Key::C);
  CHECK(rig.app->patchScreen().state().page == ui::PatchScreen::Page::List);
}

TEST(pagewrap, rows_still_stop_at_the_ends) {
  Rig rig((fs::path(OG_TEST_TMP_DIR) / "v09894_rows").string());
  rig.toTab(ui::Tab::Perf);
  rig.tap(Key::Esc);
  rig.tap(Key::Z);  // LOOP
  rig.tap(Key::Enter);
  REQUIRE(rig.app->perfScreen().state().page == 5);
  rig.tap(Key::F);  // the first row: up stays there
  CHECK_EQ(rig.app->perfScreen().state().loopRow, 0);
  for (int i = 0; i < 15; ++i) rig.tap(Key::X);
  CHECK_EQ(rig.app->perfScreen().state().loopRow, ui::PerfScreen::kLoopRows - 1);
}

TEST(pagewrap, loop_tempo_row) {
  Rig rig((fs::path(OG_TEST_TMP_DIR) / "v09894_tempo").string());
  rig.toTab(ui::Tab::Perf);
  rig.tap(Key::Esc);
  rig.tap(Key::Z);  // LOOP
  rig.tap(Key::Enter);
  rig.tap(Key::X);
  rig.tap(Key::X);  // row 2: TEMPO, under LENGTH
  REQUIRE(rig.app->perfScreen().state().loopRow == 2);
  const double t0 = rig.synth.tempo();
  rig.tap(Key::C);
  CHECK(std::fabs(rig.synth.tempo() - (std::round(t0) + 1.0)) < 1e-6);  // the same tempo as ARP > TEMPO
  rig.tap(Key::Z, {Key::Shift});
  CHECK(std::fabs(rig.synth.tempo() - (std::round(t0) - 9.0)) < 1e-6);
  // The rows after it keep working: QUANTIZE is row 3 now.
  const LooperQuantize q0 = rig.synth.looperSettings().quantize;
  rig.tap(Key::X);
  rig.tap(Key::Z);
  CHECK(rig.synth.looperSettings().quantize != q0);
}
