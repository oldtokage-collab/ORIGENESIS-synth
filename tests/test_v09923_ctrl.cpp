// v0.99.23: Ctrl Mod-Tap global PLAY shortcuts on every screen, edit-tab header
// notice overlay, and virtual PAD guidance on hardware without an IMU.
#include <chrono>
#include <cmath>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "fx/fx_params.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "gfx/theme.h"
#include "i18n.h"
#include "input/input.h"
#include "key_router.h"
#include "patch_json.h"
#include "synth.h"
#include "test.h"

using namespace og;
using og::ui::Key;

namespace {

constexpr double kSr = 48000.0;
namespace fs = std::filesystem;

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

std::string langDir() { return std::string(OG_SOURCE_DIR) + "/lang"; }

struct CtrlRig {
  Engine engine;
  ui::Synth synth;
  ui::App app;
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;

  explicit CtrlRig(const std::string& dataDir) : synth(engine), app(fonts(), &synth) {
    engine.prepare(kSr);
    synth.scanData(dataDir);
    if (synth.patchCount() > 0) synth.selectPatch(0);
    app.draw(canvas, ms, true);
  }

  void feed(const std::vector<ui::KeyAction>& actions) {
    for (const ui::KeyAction& a : actions) app.handle(a, ms);
    app.publishKeys();
    app.draw(canvas, ms, false);
  }

  void down(Key k) {
    std::vector<ui::KeyAction> a;
    in.keyDown(k, ms, a);
    feed(a);
  }

  void up(Key k) {
    std::vector<ui::KeyAction> a;
    in.keyUp(k, ms, a);
    feed(a);
  }

  void tap(Key k, std::initializer_list<Key> mods = {}) {
    for (Key m : mods) down(m);
    down(k);
    ms += 20.0;
    up(k);
    for (auto it = std::rbegin(mods); it != std::rend(mods); ++it) up(*it);
    ms += 10.0;
  }

  void advance(double dt) {
    ms += dt;
    app.draw(canvas, ms, false);
  }

  void waitDrawLoad() {
    for (int i = 0; i < 600 && synth.loading(); ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      advance(5.0);
    }
    advance(5.0);
  }
};

}  // namespace

TEST(ctrl_shortcuts, mod_tap_and_key_router) {
  // Input: Ctrl raises ModCtrl while held and emits Press / Release without auto-repeat.
  ui::Input in;
  std::vector<ui::KeyAction> a;
  in.keyDown(Key::Ctrl, 0.0, a);
  REQUIRE(a.size() == 1);
  CHECK(a[0].key == Key::Ctrl && a[0].type == ui::KeyAction::Press);
  CHECK((in.mods() & ui::ModCtrl) != 0);

  a.clear();
  in.tick(1000.0, a);
  CHECK(a.empty());  // Ctrl itself never auto-repeats

  in.keyDown(Key::C, 100.0, a);
  REQUIRE(a.size() == 1);
  CHECK(a[0].key == Key::C && a[0].ctrl());
  in.keyUp(Key::C, 120.0, a);
  in.keyUp(Key::Ctrl, 140.0, a);
  CHECK((in.mods() & ui::ModCtrl) == 0);

  // KeyRouter: suppresses direct note / pitch / bend routing while Ctrl is held,
  // and barriers on both press and release edges.
  Engine eng;
  eng.prepare(kSr);
  ui::KeyRouter router;
  router.setEngine(&eng);
  router.publish(ui::KeyRouter::View::Play);

  const auto ctrlDown = router.route(Key::Ctrl, true, 10.0);
  CHECK(!ctrlDown.routed);
  router.processed(ctrlDown.seq);
  const auto nWhileCtrl = router.route(Key::A, true, 20.0);
  CHECK(!nWhileCtrl.routed);
  const auto zWhileCtrl = router.route(Key::Z, true, 25.0);
  CHECK(!zWhileCtrl.routed);
  const auto ctrlUp = router.route(Key::Ctrl, false, 30.0);
  CHECK(!ctrlUp.routed);
  // Before processed(ctrlUp.seq), the barrier blocks early routing.
  const auto blocked = router.route(Key::A, true, 35.0);
  CHECK(!blocked.routed);
  router.processed(blocked.seq);
  const auto afterReady = router.route(Key::A, true, 40.0);
  CHECK(afterReady.routed);
  CHECK(afterReady.note == 60);
}

TEST(ctrl_shortcuts, mod_tap_vs_shortcut_on_edit_screen) {
  ui::setLanguage(langDir(), "en");
  CtrlRig r(OG_TEST_DATA_DIR);
  r.tap(Key::Tab);  // Tab::A
  REQUIRE(r.app.tab() == ui::Tab::A);
  CHECK(!r.app.keysMode());

  // Plain Ctrl tap toggles keyboard mode on release.
  r.down(Key::Ctrl);
  CHECK(!r.app.keysMode());  // not yet toggled on press
  r.up(Key::Ctrl);
  CHECK(r.app.keysMode());

  // Holding Ctrl and pressing C toggles portamento without toggling keysMode_.
  CHECK(!r.synth.portamento());
  r.down(Key::Ctrl);
  r.down(Key::C);
  r.up(Key::C);
  r.up(Key::Ctrl);
  CHECK(r.synth.portamento());
  CHECK(r.app.keysMode());  // unchanged
  CHECK(r.app.status().notice.find("PORTA ON") != std::string::npos);

  // Plain Ctrl tap again turns keysMode_ off.
  r.tap(Key::Ctrl);
  CHECK(!r.app.keysMode());
}

TEST(ctrl_shortcuts, global_play_shortcuts_and_header_notice) {
  ui::setLanguage(langDir(), "en");
  CtrlRig r(OG_TEST_DATA_DIR);
  r.tap(Key::Tab);  // Tab::A
  REQUIRE(r.app.tab() == ui::Tab::A);

  // 1. Ctrl+N / Ctrl+M (octave, pair resets to 4)
  CHECK(r.app.playScreen().octave() == 4);
  r.tap(Key::M, {Key::Ctrl});
  CHECK(r.app.playScreen().octave() == 5);
  CHECK(r.app.status().notice == "OCT 5");
  r.down(Key::Ctrl);
  r.down(Key::N);
  r.down(Key::M);  // pair together -> reset to 4
  r.up(Key::M);
  r.up(Key::N);
  r.up(Key::Ctrl);
  CHECK(r.app.playScreen().octave() == 4);
  CHECK(r.app.status().notice == "OCT 4");

  // 2. Ctrl+V / Ctrl+B (transpose, pair resets to 0)
  r.tap(Key::B, {Key::Ctrl});
  CHECK(r.app.playScreen().transpose() == 1);
  CHECK(r.app.status().notice == "TRN +1");
  r.down(Key::Ctrl);
  r.down(Key::V);
  r.down(Key::B);  // pair together -> reset to 0
  r.up(Key::B);
  r.up(Key::V);
  r.up(Key::Ctrl);
  CHECK(r.app.playScreen().transpose() == 0);
  CHECK(r.app.status().notice == "TRN 0");

  // 3. Ctrl+Z / Ctrl+X (pitch bend while held)
  r.down(Key::Ctrl);
  r.down(Key::Z);
  CHECK(r.app.status().notice == "BEND −");
  r.up(Key::Ctrl);  // releasing Ctrl first does not cancel bend until Z is released
  r.up(Key::Z);
  r.advance(20.0);
  CHECK(r.app.status().notice != "BEND −");

  // 4. Ctrl+Space (sustain while held)
  r.down(Key::Ctrl);
  r.down(Key::Space);
  CHECK(r.app.status().notice == "SUSTAIN");
  r.up(Key::Space);
  r.up(Key::Ctrl);
  r.advance(20.0);
  CHECK(r.app.status().notice != "SUSTAIN");

  // 5. Ctrl+Enter (tap tempo)
  r.tap(Key::Enter, {Key::Ctrl});
  CHECK(r.app.status().notice == "TAP…");
  r.ms += 470.0;  // ~500 ms interval -> ~120 BPM
  r.tap(Key::Enter, {Key::Ctrl});
  CHECK(r.app.status().notice.find("BPM ") == 0);

  // 6. Ctrl+Del (Panic / All Sound Off)
  r.synth.noteOn(60, 0.8f);
  run(r.engine, 20.0);
  CHECK(r.engine.activeVoices() > 0);
  r.tap(Key::Del, {Key::Ctrl});
  run(r.engine, 20.0);
  CHECK(r.engine.activeVoices() == 0);
  CHECK(r.app.status().notice == "ALL SOUND OFF");

  // 7. Ctrl+1/2/3 (channel mute)
  CHECK(!r.app.playScreen().muted(0));
  r.tap(Key::K1, {Key::Ctrl});
  CHECK(r.app.playScreen().muted(0));
  CHECK(r.app.status().notice == "CH A MUTE");
  r.tap(Key::K1, {Key::Ctrl});
  CHECK(!r.app.playScreen().muted(0));

  // 8. Tab clears temporary header notice right away so the tab strip returns.
  r.tap(Key::M, {Key::Ctrl});
  CHECK(!r.app.status().notice.empty());
  r.tap(Key::Tab);
  CHECK(r.app.status().notice.empty());
}

TEST(ctrl_shortcuts, patch_switch_with_unsaved_guard_on_edit_screen) {
  ui::setLanguage(langDir(), "en");
  CtrlRig r(OG_TEST_DATA_DIR);
  r.tap(Key::Tab);  // Tab::A
  REQUIRE(r.app.tab() == ui::Tab::A);
  REQUIRE(r.synth.patchCount() >= 2);
  const int first = r.synth.patchIndex();

  // Edit the patch: first Ctrl+0 warns in the header without switching.
  r.synth.setFxParam(0, fxMixIndex(FxType::Drive), 0.42f);
  CHECK(r.synth.edited());
  r.tap(Key::K0, {Key::Ctrl});
  CHECK(r.synth.patchIndex() == first);
  CHECK(r.app.status().notice == ui::tr("play.unsaved_switch"));

  // Second Ctrl+0 within 2 s switches and displays the new patch name in the header.
  r.tap(Key::K0, {Key::Ctrl});
  r.synth.waitLoad();
  r.advance(20.0);
  CHECK(r.synth.patchIndex() != first);
  CHECK(r.app.status().notice == r.synth.patchName());

  // Notice clears automatically after 2 s.
  r.advance(2100.0);
  CHECK(r.app.status().notice.empty());

  // Clean patch: Ctrl+9 switches right away without needing a second press.
  r.tap(Key::K9, {Key::Ctrl});
  r.synth.waitLoad();
  r.advance(20.0);
  CHECK(r.synth.patchIndex() == first);
  CHECK(r.app.status().notice == r.synth.patchName());
}

TEST(ctrl_shortcuts, disabled_during_text_entry_and_draws_header_notice) {
  ui::setLanguage(langDir(), "en");
  CtrlRig r(OG_TEST_DATA_DIR);
  // Go to PATCH and type a letter to start browser search -> textActive() == true.
  while (r.app.tab() != ui::Tab::Patch) r.tap(Key::Tab);
  const int before = r.synth.patchIndex();
  r.tap(Key::A);
  REQUIRE(r.app.patchScreen().textActive());
  r.tap(Key::K0, {Key::Ctrl});
  CHECK(r.synth.patchIndex() == before);  // did not switch patch while typing
  r.tap(Key::Esc);

  // Edit-tab header notice replaces the tab strip on the left while preserving battery on the right.
  ui::Canvas cTabs, cNotice;
  ui::HeaderStatus st;
  st.battery = 80;
  ui::drawHeader(cTabs, fonts(), ui::Tab::A, st);
  st.notice = "04 Reed Wurlitzer";
  ui::drawHeader(cNotice, fonts(), ui::Tab::A, st);
  int leftDiff = 0, rightDiff = 0;
  for (int y = 0; y < ui::kHeaderH; ++y) {
    for (int x = 0; x < 160; ++x)
      if (cTabs.pixels()[static_cast<size_t>(y * ui::kScreenW + x)] !=
          cNotice.pixels()[static_cast<size_t>(y * ui::kScreenW + x)])
        ++leftDiff;
    for (int x = ui::kScreenW - 20; x < ui::kScreenW; ++x)
      if (cTabs.pixels()[static_cast<size_t>(y * ui::kScreenW + x)] !=
          cNotice.pixels()[static_cast<size_t>(y * ui::kScreenW + x)])
        ++rightDiff;
  }
  CHECK(leftDiff > 20);
  CHECK(rightDiff == 0);
}

TEST(ctrl_shortcuts, no_imu_virtual_pad_guidance_and_i18n) {
  // All 4 languages define the virtual PAD guidance strings.
  for (const char* lang : {"en", "ja", "zh-Hans", "zh-Hant"}) {
    std::string err;
    REQUIRE(ui::setLanguage(langDir(), lang, &err));
    CHECK(ui::tr("pad.no_imu_hint") != "pad.no_imu_hint");
    CHECK(ui::tr("set.pad_no_imu") != "set.pad_no_imu");
    CHECK(ui::tr("set.pad_keys") != "set.pad_keys");
  }
  ui::setLanguage(langDir(), "en");

  // Prepare a temp data dir with two tilt-using patches.
  const fs::path dir = fs::path(OG_TEST_TMP_DIR) / "v09923_no_imu";
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir / "Patches", ec);
  Patch tp = makeInitPatch();
  tp.setName("Tilt Test 1");
  tp.matrix[0].source = ModSource::ImuTiltX;
  tp.matrix[0].dest = ModDest::ChALevel;
  tp.matrix[0].amount = 0.5f;
  savePatchFile((dir / "Patches/01_tilt.json").string(), tp);
  tp.setName("Tilt Test 2");
  savePatchFile((dir / "Patches/02_tilt.json").string(), tp);

  CtrlRig r(dir.string());
  ui::PlatformInfo pi;
  pi.imu = false;
  r.app.setPlatform(pi);

  // First load of a tilt patch on no-IMU hardware shows a one-time virtual PAD hint toast.
  r.tap(Key::K0);
  r.waitDrawLoad();
  CHECK(r.app.toastText() == ui::tr("pad.no_imu_hint"));

  // After toast expires, loading another tilt patch does not repeat the hint.
  r.advance(4000.0);
  CHECK(r.app.toastText().empty());
  r.tap(Key::K9);
  r.waitDrawLoad();
  CHECK(r.app.toastText().empty());

  // SET > IMU/PAD renders cleanly without IMU.
  while (r.app.tab() != ui::Tab::Set) r.tap(Key::Tab);
  r.app.draw(r.canvas, r.ms, true);
}

TEST(ctrl_shortcuts, keys_mode_matches_play_controls) {
  ui::setLanguage(langDir(), "en");
  CtrlRig r(OG_TEST_DATA_DIR);
  r.tap(Key::Tab);  // Tab::A
  REQUIRE(r.app.tab() == ui::Tab::A);
  REQUIRE(r.synth.patchCount() >= 2);
  const int first = r.synth.patchIndex();

  // Tap Ctrl to enter KEYS mode.
  r.tap(Key::Ctrl);
  REQUIRE(r.app.keysMode());

  // 1. Plain 9 / 0 switch patches with the same 2-press unsaved guard & header notice.
  r.synth.setFxParam(0, fxMixIndex(FxType::Drive), 0.35f);
  CHECK(r.synth.edited());
  r.tap(Key::K0);
  CHECK(r.synth.patchIndex() == first);
  CHECK(r.app.status().notice == ui::tr("play.unsaved_switch"));
  r.tap(Key::K0);
  r.waitDrawLoad();
  CHECK(r.synth.patchIndex() != first);
  CHECK(r.app.status().notice == r.synth.patchName());
  r.tap(Key::K9);
  r.waitDrawLoad();
  CHECK(r.synth.patchIndex() == first);

  // 2. Plain C toggles portamento.
  CHECK(!r.synth.portamento());
  r.tap(Key::C);
  CHECK(r.synth.portamento());
  CHECK(r.app.status().notice.find("PORTA ON") != std::string::npos);
  r.tap(Key::C);
  CHECK(!r.synth.portamento());

  // 3. Plain Z / X bend while held; plain Space sustains while held.
  r.down(Key::Z);
  CHECK(r.app.status().notice == "BEND −");
  r.up(Key::Z);
  r.advance(20.0);
  CHECK(r.app.status().notice != "BEND −");

  r.down(Key::Space);
  CHECK(r.app.status().notice == "SUSTAIN");
  CHECK(!r.app.auditionHeld());
  r.up(Key::Space);
  r.advance(20.0);
  CHECK(r.app.status().notice != "SUSTAIN");

  // 4. Plain N / M (octave) and V / B (transpose) update header notice.
  r.tap(Key::M);
  CHECK(r.app.playScreen().octave() == 5);
  CHECK(r.app.status().notice == "OCT 5");
  r.down(Key::N);
  r.down(Key::M);
  r.up(Key::M);
  r.up(Key::N);
  CHECK(r.app.playScreen().octave() == 4);

  r.tap(Key::B);
  CHECK(r.app.playScreen().transpose() == 1);
  CHECK(r.app.status().notice == "TRN +1");
  r.down(Key::V);
  r.down(Key::B);
  r.up(Key::B);
  r.up(Key::V);
  CHECK(r.app.playScreen().transpose() == 0);

  // 5. Plain Del runs Panic (All Sound Off).
  r.synth.noteOn(60, 0.8f);
  run(r.engine, 20.0);
  CHECK(r.engine.activeVoices() > 0);
  r.tap(Key::Del);
  run(r.engine, 20.0);
  CHECK(r.engine.activeVoices() == 0);
  CHECK(r.app.status().notice == "ALL SOUND OFF");

  // 6. Shift+Enter runs tap tempo.
  r.tap(Key::Enter, {Key::Shift});
  CHECK(r.app.status().notice == "TAP…");
  r.ms += 470.0;
  r.tap(Key::Enter, {Key::Shift});
  CHECK(r.app.status().notice.find("BPM ") == 0);

  // 7. Plain 1/2/3 mute channels; Tab still switches tabs while keeping KEYS mode.
  r.tap(Key::K1);
  CHECK(r.app.playScreen().muted(0));
  r.tap(Key::K1);
  CHECK(!r.app.playScreen().muted(0));

  while (r.app.tab() != ui::Tab::Patch) r.tap(Key::Tab);
  CHECK(r.app.keysMode());
  // Unassigned piano-row letters (Q/R/I) must not open PATCH search in KEYS mode.
  r.tap(Key::Q);
  CHECK(!r.app.patchScreen().textActive());

  // Tap Ctrl again to leave KEYS mode.
  r.tap(Key::Ctrl);
  CHECK(!r.app.keysMode());
}
