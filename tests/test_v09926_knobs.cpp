// v0.99.26 (V1_CHECKLIST A8): rotary knob meters in value tables, active big
// knob overlay (1.5 s auto-hide, toast suppression, non-covering VA strip
// placement), and SET > DISPLAY > BIG KNOB setting + 4-language help.
#include "test.h"

#include <cmath>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "core/params.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "gfx/theme.h"
#include "i18n.h"
#include "input/input.h"
#include "knob.h"
#include "settings.h"
#include "synth.h"

namespace {

namespace fs = std::filesystem;
using namespace og;
using namespace og::ui;

Fonts& knobTestFonts() {
  static Fonts f;
  static bool loaded = false;
  if (!loaded) {
    loaded = true;
    f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts");
  }
  return f;
}

std::string langDir() { return (fs::path(OG_SOURCE_DIR) / "lang").string(); }

std::string freshDir(const char* tag) {
  const fs::path p = fs::path(OG_TEST_TMP_BASE) / (std::string("v09926_") + tag);
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p, ec);
  return p.string();
}

struct ThemeGuard {
  ~ThemeGuard() { theme::apply(UiTheme::Glow); }
};

bool rectPixelsEqual(const Canvas& a, const Canvas& b, const Rect& r) {
  const int x0 = std::max(0, r.x);
  const int y0 = std::max(0, r.y);
  const int x1 = std::min(kScreenW, r.right());
  const int y1 = std::min(kScreenH, r.bottom());
  for (int y = y0; y < y1; ++y) {
    const uint32_t* pa = a.pixels().data() + y * kScreenW + x0;
    const uint32_t* pb = b.pixels().data() + y * kScreenW + x0;
    if (std::memcmp(pa, pb, static_cast<size_t>(x1 - x0) * sizeof(uint32_t)) != 0) return false;
  }
  return true;
}

TEST(ui_knobs, knob_mapping_and_overlay_timing) {
  // Unipolar linear.
  const KnobSpec u0 = knobLinear(0.0f, 0.0f, 100.0f);
  const KnobSpec u50 = knobLinear(50.0f, 0.0f, 100.0f);
  const KnobSpec u100 = knobLinear(100.0f, 0.0f, 100.0f);
  CHECK(u0.shown && !u0.bipolar);
  CHECK(std::fabs(u0.norm - 0.0f) < 1e-4f);
  CHECK(std::fabs(u50.norm - 0.5f) < 1e-4f);
  CHECK(std::fabs(u100.norm - 1.0f) < 1e-4f);

  // Asymmetric bipolar keeps 0 exactly at 0.5 (12 o'clock).
  const KnobSpec bMin = knobLinear(-48.0f, -48.0f, 24.0f, true);
  const KnobSpec bZero = knobLinear(0.0f, -48.0f, 24.0f, true);
  const KnobSpec bMax = knobLinear(24.0f, -48.0f, 24.0f, true);
  CHECK(bZero.bipolar);
  CHECK(std::fabs(bMin.norm - 0.0f) < 1e-4f);
  CHECK(std::fabs(bZero.norm - 0.5f) < 1e-4f);
  CHECK(std::fabs(bMax.norm - 1.0f) < 1e-4f);

  // Log Hz mapping: geometric mean sqrt(20 * 20000) ~= 632.455 Hz maps to 0.5.
  const KnobSpec lMid = knobLog(std::sqrt(20.0f * 20000.0f), 20.0f, 20000.0f);
  CHECK(std::fabs(lMid.norm - 0.5f) < 1e-3f);

  // Choice & bool.
  CHECK(std::fabs(knobChoice(0, 4).norm - 0.0f) < 1e-4f);
  CHECK(std::fabs(knobChoice(3, 4).norm - 1.0f) < 1e-4f);
  CHECK(std::fabs(knobBool(false).norm - 0.0f) < 1e-4f);
  CHECK(std::fabs(knobBool(true).norm - 1.0f) < 1e-4f);

  // Overlay 1.5 s hold and single expiry notification.
  KnobOverlay ov;
  CHECK(!ov.visible(0.0));
  ov.trigger("CUTOFF", "1.2 kHz", lMid, theme::accent, 1000.0);
  CHECK(ov.visible(1000.0));
  CHECK(ov.visible(1000.0 + KnobOverlay::kHoldMs - 1.0));
  CHECK(!ov.update(1000.0 + KnobOverlay::kHoldMs - 1.0));
  CHECK(!ov.visible(1000.0 + KnobOverlay::kHoldMs));
  CHECK(ov.update(1000.0 + KnobOverlay::kHoldMs));
  CHECK(!ov.update(1000.0 + KnobOverlay::kHoldMs + 50.0));
}

TEST(ui_knobs, big_knob_setting_persistence_and_set_display) {
  ThemeGuard guard;
  const std::string dir = freshDir("big_knob_set");

  // Default is ON, roundtrips both true and false, and missing key stays true.
  Settings def;
  CHECK(def.device.bigKnob);
  def.device.bigKnob = false;
  Settings back;
  CHECK(settingsFromJson(settingsToJson(def), back).ok);
  CHECK(!back.device.bigKnob);

  Settings legacy;
  CHECK(settingsFromJson(R"({"format":4,"display":{"screen_off":60,"theme":"glow"}})", legacy).ok);
  CHECK(legacy.device.bigKnob);

  // 4-language help note exists.
  for (const char* lang : {"en", "ja", "zh-Hans", "zh-Hant"}) {
    std::string err;
    REQUIRE(setLanguage(langDir(), lang, &err));
    CHECK(tr("set.big_knob_note") != "set.big_knob_note");
  }
  setLanguage(langDir(), "en");

  // Toggle SET > DISPLAY row 2 (BIG KNOB) and verify persistence on reload.
  Engine engine;
  engine.prepare(48000.0, 256);
  Synth synth(engine);
  synth.setSettingsDir(dir);
  synth.useInitPatch();

  App app(knobTestFonts(), &synth);
  Canvas canvas;
  auto press = [&](Key k) {
    Input in;
    std::vector<KeyAction> acts;
    in.keyDown(k, 100.0, acts);
    in.keyUp(k, 110.0, acts);
    for (const auto& a : acts) app.handle(a, 110.0);
    app.draw(canvas, 120.0);
  };
  while (app.tab() != Tab::Set) press(Key::Tab);
  for (int i = 0; i < SetScreen::kPages; ++i) press(Key::F);
  for (int i = 0; i < SetScreen::Display; ++i) press(Key::X);
  press(Key::C);  // enter DISPLAY body (row 0 = THEME)
  press(Key::X);  // row 1 = SCREEN OFF
  press(Key::X);  // row 2 = BIG KNOB
  CHECK(synth.device().bigKnob);
  press(Key::Enter);  // toggle ON -> OFF
  CHECK(!synth.device().bigKnob);
  press(Key::C);  // Right -> ON
  CHECK(synth.device().bigKnob);
  press(Key::Z);  // Left -> OFF
  CHECK(!synth.device().bigKnob);

  Engine engine2;
  engine2.prepare(48000.0, 256);
  Synth synth2(engine2);
  synth2.setSettingsDir(dir);
  CHECK(!synth2.device().bigKnob);
}

TEST(ui_knobs, va_overlay_timeout_toggle_toast_and_non_covering_rows) {
  ThemeGuard guard;
  Engine engine;
  engine.prepare(48000.0, 256);
  Synth synth(engine);
  synth.useInitPatch();  // Ch A defaults to VA

  App app(knobTestFonts(), &synth);
  double t = 100.0;
  auto press = [&](Key k) {
    Input in;
    std::vector<KeyAction> acts;
    in.keyDown(k, t, acts);
    in.keyUp(k, t + 10.0, acts);
    t += 20.0;
    for (const auto& a : acts) app.handle(a, t);
  };

  // Navigate to CH A > SOURCE (VA) > OSC1 SHAPE and edit it.
  press(Key::Tab);    // PLAY -> A
  press(Key::Enter);  // enter body
  press(Key::X);      // CONFIG -> MODE
  press(Key::X);      // -> OSC1 WAVE
  press(Key::X);      // -> OSC1 SHAPE
  press(Key::C);      // edit OSC1 SHAPE -> triggers big knob overlay

  Canvas withOverlay;
  app.draw(withOverlay, t, true);

  // Advance past 1.5 s auto-hide; overlay must vanish.
  t += KnobOverlay::kHoldMs + 50.0;
  Canvas afterTimeout;
  app.draw(afterTimeout, t, true);

  // Waveform strip of MAIN panel (y = 34..65) must differ while overlay is active.
  const Rect mainWaveStrip{68, 34, 120, 31};
  CHECK(!rectPixelsEqual(withOverlay, afterTimeout, mainWaveStrip));

  // Value rows in BOTH MAIN (y = 66..108) and MOD (y = 66..108) must be 100% untouched!
  const Rect mainRowsRect{70, 66, 116, 42};
  const Rect modRowsRect{194, 66, 117, 42};
  const Rect unisonChipsRect{68, 114, 245, 11};
  CHECK(rectPixelsEqual(withOverlay, afterTimeout, mainRowsRect));
  CHECK(rectPixelsEqual(withOverlay, afterTimeout, modRowsRect));
  CHECK(rectPixelsEqual(withOverlay, afterTimeout, unisonChipsRect));

  // Turning BIG KNOB OFF suppresses the overlay immediately on edit.
  DeviceSettings d = synth.device();
  d.bigKnob = false;
  synth.setDevice(d);
  press(Key::C);  // edit OSC1 SHAPE again
  Canvas bigKnobOff;
  app.draw(bigKnobOff, t, true);
  // Advance past timeout; with BIG KNOB OFF, waveform strip must already match post-timeout.
  t += KnobOverlay::kHoldMs + 50.0;
  Canvas bigKnobOffLater;
  app.draw(bigKnobOffLater, t, true);
  CHECK(rectPixelsEqual(bigKnobOff, bigKnobOffLater, mainWaveStrip));

  // Turning BIG KNOB back ON and triggering an App toast (fn+R) suppresses the overlay.
  d.bigKnob = true;
  synth.setDevice(d);
  press(Key::C);  // triggers overlay
  {
    Input in;
    std::vector<KeyAction> acts;
    in.keyDown(Key::Fn, t, acts);
    in.keyDown(Key::R, t + 5.0, acts);
    in.keyUp(Key::R, t + 10.0, acts);
    in.keyUp(Key::Fn, t + 15.0, acts);
    t += 20.0;
    for (const auto& a : acts) app.handle(a, t);
  }
  Canvas withToast;
  app.draw(withToast, t, true);
  // MAIN waveform strip (y = 34..65) is well above the bottom toast; after both
  // the toast (2.5 s) and overlay (1.5 s) expire, the strip must match `withToast`.
  t += 3000.0;
  Canvas afterToast;
  app.draw(afterToast, t, true);
  CHECK(rectPixelsEqual(withToast, afterToast, mainWaveStrip));
}

}  // namespace
