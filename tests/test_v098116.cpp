// v0.98.11.6 (UI_SPEC 5.5): ESC held ends the program as M5's own apps do
// (the hint at 1 s, the end at 2.5 s, nothing when let go before), and what
// was unsaved (the patch's edits, the loop) is kept for recovery and offered
// back at the next start (SAVE into its file, or a new name for a factory
// patch or a file that is gone).
#include <chrono>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "patch_json.h"
#include "patch_meta.h"
#include "recovery.h"
#include "synth.h"
#include "test.h"

using namespace og;
using og::ui::Key;

namespace {

namespace fs = std::filesystem;
constexpr double kSr = 48000.0;

fs::path makeData(const char* name, bool factory) {
  const fs::path root = fs::path(OG_TEST_TMP_DIR) / name;
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root / "Patches");
  Patch p = makeInitPatch();
  p.setName("Mine");
  PatchMeta m;
  m.factory = factory;
  CHECK(savePatchFileWithMeta((root / "Patches/01_mine.json").string(), p, m));
  return root;
}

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
  explicit Rig(const std::string& data) {
    engine.prepare(kSr);
    synth.scanData(data);
    synth.selectPatch(0);
    step();
  }
  void step(int n = 1) {
    std::vector<float> l(128), r(128);
    for (int k = 0; k < n; ++k) {
      for (int i = 0; i < 6; ++i) engine.process(l.data(), r.data(), 128);
      ms += 30.0;
      app.draw(canvas, ms);
    }
  }
  void key(Key k, bool down) {
    std::vector<ui::KeyAction> acts;
    if (down)
      in.keyDown(k, ms, acts);
    else
      in.keyUp(k, ms, acts);
    for (const auto& a : acts) app.handle(a, ms);
  }
  void tap(Key k, int times = 1) {
    for (int t = 0; t < times; ++t) {
      key(k, true);
      key(k, false);
      step();
    }
  }
  void hold(Key k, double forMs) {
    key(k, true);
    step(static_cast<int>(forMs / 30.0));
  }
};

}  // namespace

TEST(recovery, save_read_restore_discard) {
  const fs::path root = makeData("v098116_files", false);
  const std::string dir = root.string();
  Patch p = makeInitPatch();
  p.setName("Kept");
  PatchMeta m;
  std::vector<float> l(48000, 0.25f), r(48000, -0.25f);
  RecoveryInfo info;
  REQUIRE(saveRecovery(dir, &p, &m, (root / "Patches/01_mine.json").string(), false, l, r, 48000.0, &info));
  CHECK(info.hasPatch);
  CHECK(info.hasLoop);
  RecoveryInfo got;
  Patch back;
  REQUIRE(readRecovery(dir, got, &back));
  CHECK(got.patchName == "Kept");
  CHECK(std::string(back.name.data()) == "Kept");
  CHECK(got.sourceFile == "01_mine.json");
  CHECK(!got.factory);
  CHECK(std::fabs(got.loopSeconds - 1.0) < 1e-6);
  std::string rel;
  REQUIRE(restoreRecoveryLoop(dir, &rel));
  CHECK(rel == "Samples/LOOP_AUTO_001.wav");
  CHECK(fs::exists(root / rel));
  // The next one takes the next number.
  REQUIRE(saveRecovery(dir, nullptr, nullptr, "", false, l, r, 48000.0));
  REQUIRE(restoreRecoveryLoop(dir, &rel));
  CHECK(rel == "Samples/LOOP_AUTO_002.wav");
  discardRecovery(dir);
  CHECK(!readRecovery(dir, got));
  // Nothing unsaved: nothing kept.
  REQUIRE(saveRecovery(dir, nullptr, nullptr, "", false, {}, {}, 48000.0));
  CHECK(!readRecovery(dir, got));
}

TEST(recovery, esc_hold_hint_end_and_let_go) {
  const fs::path root = makeData("v098116_esc", false);
  Rig r(root.string());
  r.hold(Key::Esc, 600.0);
  CHECK(!r.app.quitAsked());  // a short hold: nothing yet
  r.step(20);                 // past 1 s: the hint
  CHECK(r.app.quitAsked());
  CHECK(!r.app.quitting());
  r.key(Key::Esc, false);     // let go before 2.5 s: nothing happens
  r.step();
  CHECK(!r.app.quitAsked());
  CHECK(!r.app.takeQuitRequest());
  r.hold(Key::Esc, 2700.0);   // held past 2.5 s: the end
  CHECK(r.app.quitting());
  CHECK(r.app.takeQuitRequest());
  r.key(Key::Esc, false);
}

namespace {

// Edits the patch (CH A's MODE), ends with ESC held, starts again: the
// question; Enter restores. Returns the restored patch's index.
int editEndAndRestore(const fs::path& root, bool& edited, bool& asked) {
  {
    Rig r(root.string());
    r.tap(Key::Tab);
    r.tap(Key::C, 3);  // CH A: MODE VA -> WT (an edit)
    if (!r.synth.edited()) { CHECK(false); return -2; }
    r.tap(Key::Tab, 9);  // back round to PLAY
    r.hold(Key::Esc, 2700.0);
    if (!r.app.takeQuitRequest()) { CHECK(false); return -2; }
    CHECK(r.app.writeRecovery().find("Mine") != std::string::npos);
    r.key(Key::Esc, false);
  }
  Rig r(root.string());
  asked = r.app.recoverAsked();
  r.tap(Key::Enter);
  edited = r.synth.edited();
  CHECK(!r.app.recoverAsked());
  RecoveryInfo info;
  CHECK(!readRecovery(root.string(), info));  // taken
  return r.synth.patchIndex();
}

}  // namespace

TEST(recovery, restore_keeps_the_file_or_asks_a_new_name) {
  bool edited = false, asked = false;
  // A user patch still there: SAVE goes into it.
  CHECK_EQ(editEndAndRestore(makeData("v098116_user", false), edited, asked), 0);
  CHECK(asked);
  CHECK(edited);
  // A factory patch: a new patch (SAVE asks for a name).
  CHECK_EQ(editEndAndRestore(makeData("v098116_factory", true), edited, asked), -1);
  CHECK(asked);
  CHECK(edited);
  // The file gone meanwhile: a new patch too.
  const fs::path root = makeData("v098116_gone", false);
  {
    Rig r(root.string());
    r.tap(Key::Tab);
    r.tap(Key::C, 3);
    REQUIRE(r.synth.edited());
    CHECK(!r.app.writeRecovery().empty());
  }
  fs::rename(root / "Patches/01_mine.json", root / "Patches/02_other.json");
  Rig r(root.string());
  REQUIRE(r.app.recoverAsked());
  r.tap(Key::Enter);
  CHECK_EQ(r.synth.patchIndex(), -1);
  CHECK(r.synth.edited());
  // ESC at the question discards.
  {
    Rig e(root.string());
    e.tap(Key::Tab);
    e.tap(Key::C, 3);
    CHECK(!e.app.writeRecovery().empty());
  }
  Rig d(root.string());
  REQUIRE(d.app.recoverAsked());
  d.tap(Key::Esc);
  CHECK(!d.app.recoverAsked());
  RecoveryInfo info;
  CHECK(!readRecovery(root.string(), info));
}
