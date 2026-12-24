// v0.94: the PERF and FX tabs. FX parameters edited while sounding (no patch
// hand-over), DRY, the engine's display data for PERF (ARP notes, GLITCH
// events, the limiter), the ARP / GLITCH settings and the STEP pattern saved
// as they change, RAND / CLEAR on a second press, every page drawing.
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "app.h"
#include "core/display_tap.h"
#include "core/engine.h"
#include "fx.h"
#include "i18n.h"
#include "fx/fx_params.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "gfx/theme.h"
#include "input/input.h"
#include "perf.h"
#include "settings.h"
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

double run(Engine& e, double ms) {  // returns the energy of the output
  std::vector<float> l(128), r(128);
  double sum = 0.0;
  for (int done = 0; done < static_cast<int>(ms * kSr / 1000.0); done += 128) {
    e.process(l.data(), r.data(), 128);
    for (int i = 0; i < 128; ++i) sum += static_cast<double>(l[i]) * l[i] + static_cast<double>(r[i]) * r[i];
  }
  return sum;
}

bool same(const StepPattern& a, const StepPattern& b) {
  for (size_t i = 0; i < a.steps.size(); ++i)
    if (a.steps[i].note != b.steps[i].note || a.steps[i].oct != b.steps[i].oct || a.steps[i].vel != b.steps[i].vel ||
        a.steps[i].gate != b.steps[i].gate)
      return false;
  return true;
}

std::string freshDir(const char* name) {
  const std::string d = std::string(OG_TEST_TMP_DIR) + "/" + name;
  std::error_code ec;
  std::filesystem::remove_all(d, ec);
  std::filesystem::create_directories(d, ec);
  return d;
}

struct Rig {
  Engine engine;
  ui::Synth synth{engine};
  ui::App app{fonts(), &synth};
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  explicit Rig(const std::string& settings = "") {
    engine.prepare(kSr);
    synth.useInitPatch();
    if (!settings.empty()) synth.setSettingsDir(settings);
    run(engine, 20.0);
  }
  void act(Key k, int mode, std::vector<Key> mods = {}) {  // 0 tap, 1 down, 2 up
    std::vector<ui::KeyAction> acts;
    for (Key m : mods) in.keyDown(m, ms, acts);
    if (mode != 2) in.keyDown(k, ms, acts);
    if (mode != 1) in.keyUp(k, ms + 5.0, acts);
    for (Key m : mods) in.keyUp(m, ms + 6.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    run(engine, 30.0);
    ms += 30.0;
    app.draw(canvas, ms);
  }
  void tap(Key k, std::vector<Key> mods = {}) { act(k, 0, std::move(mods)); }
  void down(Key k) { act(k, 1); }
  void up(Key k) { act(k, 2); }
  void toTab(ui::Tab t) {
    while (app.tab() != t) tap(Key::Tab);
  }
};

}  // namespace

TEST(engine, fx_set_live) {
  // A reverb turned up while a note sounds: heard at once, without a new
  // patch (the resources stay the same hand-over).
  auto tail = [](bool reverb) {
    Engine e;
    e.prepare(kSr);
    ui::Synth s(e);
    s.useInitPatch();
    run(e, 20.0);
    const PatchResources* before = s.resources();
    s.noteOn(60, 0.9f);
    run(e, 50.0);
    if (reverb) {
      const ParamLayout& lay = fxLayout(FxType::Reverb);
      s.setFxParam(static_cast<int>(FxType::Reverb), lay.find("mix"), 1.0f);
      s.setFxParam(static_cast<int>(FxType::Reverb), lay.find("size"), 0.9f);
    }
    run(e, 150.0);
    s.noteOff(60);
    run(e, 600.0);
    CHECK(s.resources() == before);
    return run(e, 200.0);
  };
  const double dry = tail(false), wet = tail(true);
  CHECK(wet > dry * 4.0 + 1e-6);
}

TEST(ui, fx_dry_restores_bypass) {
  Rig r;
  r.synth.setFxBypass(2, true);
  r.toTab(ui::Tab::Fx);
  r.down(Key::K6);  // DRY (the 3rd soft key)
  CHECK(r.synth.dry());
  for (int i = 0; i < kFxCount; ++i) CHECK(r.synth.fxBypassed(i));
  r.up(Key::K6);
  CHECK(!r.synth.dry());
  for (int i = 0; i < kFxCount; ++i) CHECK_EQ(r.synth.fxBypassed(i), i == 2);
  // Let go on another tab: still off.
  r.down(Key::K6);
  r.tap(Key::Tab);
  r.up(Key::K6);
  CHECK(!r.synth.dry());
  CHECK(!r.synth.fxBypassed(0));
}

TEST(ui, fx_pages_and_delay_time) {
  Rig r;
  r.toTab(ui::Tab::Fx);
  CHECK_EQ(r.app.fxScreen().state().pad, 0);
  r.tap(Key::X);  // down: DELAY is the 2nd of the lower row
  r.tap(Key::C);  // right
  CHECK_EQ(r.app.fxScreen().state().pad, 5);
  r.tap(Key::Enter);
  CHECK(r.app.fxScreen().state().open);
  // TIME in ms without SYNC, a note value with it.
  const int u = static_cast<int>(FxType::Delay);
  const ParamLayout& lay = fxLayout(FxType::Delay);
  const float ms0 = r.synth.patch().fx.param(FxType::Delay, "time_ms");
  r.tap(Key::C);  // TIME up
  CHECK(r.synth.patch().fx.param(FxType::Delay, "time_ms") > ms0);
  r.synth.setFxParam(u, lay.find("sync"), 1.0f);
  r.synth.setFxParam(u, lay.find("beats"), 0.75f);
  CHECK(std::string(ui::FxScreen::beatsName(0.75f)) == "1/8D");
  r.tap(Key::C);
  CHECK_NEAR(r.synth.patch().fx.param(FxType::Delay, "beats"), 1.0f, 1e-4f);  // 1/8D -> 1/4
  CHECK_NEAR(ui::FxScreen::stepBeats(0.8f, -1), 0.75f, 1e-4f);
  // The STATE row toggles the bypass; ESC goes back to the pads.
  for (int i = 0; i < 10; ++i) r.tap(Key::X);
  r.tap(Key::C);
  CHECK(r.synth.fxBypassed(u));
  r.tap(Key::Esc);
  CHECK(!r.app.fxScreen().state().open);
  // fn + 6 toggles it back; the limiter cannot be bypassed.
  r.tap(Key::K6, {Key::Fn});
  CHECK(!r.synth.fxBypassed(u));
  r.tap(Key::C);
  r.tap(Key::C);
  CHECK_EQ(r.app.fxScreen().state().pad, 7);
  r.tap(Key::K4);  // BYPASS
  CHECK(!r.app.fxScreen().message().empty());
}

TEST(engine, perf_view_arp_and_glitch) {
  Engine e;
  e.prepare(kSr);
  ui::Synth s(e);
  s.useInitPatch();
  PerfView v;
  e.display().perfView(v);  // the UI looks: the engine measures
  s.setArp(true);
  s.noteOn(60, 0.9f);
  s.noteOn(64, 0.9f);
  s.noteOn(67, 0.9f);
  run(e, 1200.0);
  e.display().perfView(v);
  CHECK(v.arpCount >= 3);
  for (uint32_t k = 0; k < std::min<uint32_t>(v.arpCount, PerfView::kArpNotes); ++k) {
    const int n = v.arpNote[k];
    CHECK(n == 60 || n == 64 || n == 67);
  }
  CHECK(v.peakL > 0.0f && v.peakR > 0.0f);
  // GLITCH always on, stutter every time: seen running.
  s.setGlitchField(GlitchParamId::Buffer, static_cast<float>(GlitchBuffer::Stutter));
  s.setGlitchField(GlitchParamId::Prob, 100.0f);
  s.setGlitchField(GlitchParamId::On, 1.0f);
  bool seen = false;
  uint32_t count = 0;
  for (int i = 0; i < 60 && !seen; ++i) {
    run(e, 20.0);
    e.display().perfView(v);
    seen = v.glitchKind == 1;
    count = v.glitchCount;
  }
  CHECK(seen);
  CHECK(count > 0);
  // The limiter's gain is 1 or less.
  CHECK(v.limiterGain <= 1.0f && v.limiterGain > 0.0f);
}

TEST(ui, perf_settings_saved) {
  const std::string dir = freshDir("v094_settings");
  {
    Rig r(dir);
    r.synth.setGlitchField(GlitchParamId::Amount, 77.0f);
    r.synth.setArpField(ArpParamId::Octave, 3.0f);
    r.synth.setStepField(4, ArpStepField::Note, 5.0f);
    r.synth.setStepField(4, ArpStepField::Oct, -1.0f);
    CHECK(std::filesystem::exists(dir + "/settings.json"));
    CHECK(std::filesystem::exists(dir + "/" + patternSlotPath(0)));
    r.synth.loadPatternSlot(2);  // an empty slot: the default pattern
    CHECK_EQ(r.synth.patternSlot(), 2);
    CHECK_EQ(static_cast<int>(r.synth.stepPattern().steps[4].oct), 0);
    r.synth.loadPatternSlot(0);
    CHECK_EQ(static_cast<int>(r.synth.stepPattern().steps[4].note), 5);
  }
  Rig r(dir);
  CHECK_EQ(r.synth.glitchSettings().amount, 77);
  CHECK_EQ(r.synth.arpSettings().octave, 3);
  CHECK_EQ(static_cast<int>(r.synth.stepPattern().steps[4].note), 5);
  CHECK_EQ(static_cast<int>(r.synth.stepPattern().steps[4].oct), -1);
  // Without a settings folder nothing is written (tests, og_uishot).
  Rig none;
  none.synth.setGlitchField(GlitchParamId::Amount, 10.0f);
  CHECK(none.synth.settingsDir().empty());
}

TEST(ui, perf_step_clear_needs_second_press) {
  Rig r(freshDir("v094_clear"));
  r.synth.setStepField(0, ArpStepField::Vel, 33.0f);
  r.toTab(ui::Tab::Perf);
  r.tap(Key::C);  // the STEP page
  CHECK_EQ(r.app.perfScreen().state().page, 1);
  r.tap(Key::K8);  // CLEAR: asks first
  CHECK_EQ(static_cast<int>(r.synth.stepPattern().steps[0].vel), 33);
  CHECK(r.app.perfScreen().message() == ui::tr("perf.clear_confirm"));  // v0.95: the language files
  r.ms += 2500.0;  // too late: asks again
  r.tap(Key::K8);
  CHECK_EQ(static_cast<int>(r.synth.stepPattern().steps[0].vel), 33);
  r.tap(Key::K8);  // within 2 s: done
  CHECK(static_cast<int>(r.synth.stepPattern().steps[0].vel) != 33);
  // RAND the same way over a pattern of one's own (v0.99.30: else at once);
  // another key in between cancels.
  r.synth.setStepField(0, ArpStepField::Vel, 33.0f);
  const StepPattern before = r.synth.stepPattern();
  r.tap(Key::K7);
  r.tap(Key::K5);  // ST >
  r.tap(Key::K7);
  CHECK(same(r.synth.stepPattern(), before));
  r.tap(Key::K7);
  CHECK(!same(r.synth.stepPattern(), before));
  // Arrows choose the step, Enter switches it.
  r.tap(Key::C);  // the rows already have the focus (STEP row)
  const int st = r.app.perfScreen().state().step;
  const bool wasOn = r.synth.stepPattern().steps[static_cast<size_t>(st)].note > 0;
  r.tap(Key::Enter);
  CHECK_EQ(r.synth.stepPattern().steps[static_cast<size_t>(st)].note > 0, !wasOn);
}

TEST(ui, perf_glitch_keys_and_edge_mark) {
  Rig r;
  r.toTab(ui::Tab::Perf);
  r.tap(Key::C);
  r.tap(Key::C);
  CHECK_EQ(r.app.perfScreen().state().page, 2);
  CHECK(!r.synth.glitchSettings().on);
  r.tap(Key::K8);  // GLITCH: always on
  CHECK(r.synth.glitchSettings().on);
  r.tap(Key::K6);  // CHAOS row, then the level up
  r.tap(Key::C);
  CHECK(r.synth.glitchSettings().chaos == GlitchChaos::Timbre);  // from the default Ratio
  // The mark at the right edge, on every tab.
  r.toTab(ui::Tab::Play);
  CHECK_EQ(r.canvas.at(ui::kScreenW - 1, 70), ui::theme::glitch);
  r.synth.setGlitchField(GlitchParamId::On, 0.0f);
  r.tap(Key::Tab);
  CHECK(r.canvas.at(ui::kScreenW - 1, 70) != ui::theme::glitch);
}

TEST(ui, perf_fx_every_page_draws) {
  Rig r;
  r.synth.noteOn(60, 0.8f);
  r.synth.noteOn(64, 0.8f);
  r.synth.setArp(true);
  r.toTab(ui::Tab::Perf);
  for (int page = 0; page < 3; ++page) {
    r.tap(Key::Enter);
    for (int i = 0; i < 12; ++i) {
      r.tap(Key::X);
      r.tap(Key::C);
      r.tap(Key::Z);
    }
    r.tap(Key::Esc);
    r.tap(Key::C);
  }
  r.toTab(ui::Tab::Fx);
  for (int pad = 0; pad < 8; ++pad) {
    r.tap(Key::Enter);
    for (int i = 0; i < 10; ++i) {
      r.tap(Key::X);
      r.tap(Key::C);
    }
    for (int k : {4, 5, 6, 7}) r.tap(static_cast<Key>(static_cast<int>(Key::K1) + k - 1));
    r.tap(Key::Esc);
    r.tap(pad == 3 ? Key::X : Key::C);
    if (pad == 3)
      for (int i = 0; i < 3; ++i) r.tap(Key::Z);
  }
  CHECK(r.app.tab() == ui::Tab::Fx);
}
