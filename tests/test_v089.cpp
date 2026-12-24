// v0.89: editing while the sound plays (EventType::ParamSet / VoiceLimit),
// the screen information of the parameters (label, unit, step), and the CH
// screens (MODE with per-mode memory, VA, FM and its operator page).
#include <cmath>
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "modes/fm.h"
#include "modes/mode.h"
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

// Renders `ms`; returns the RMS and the RMS of the first difference (a
// brightness measure) of the second half.
void run(Engine& e, double ms, double* rms = nullptr, double* diff = nullptr, double* minBlockRms = nullptr) {
  const int frames = static_cast<int>(ms * kSr / 1000.0);
  std::vector<float> l(128), r(128);
  double s = 0.0, d = 0.0, mn = 1e9;
  int count = 0;
  float prev = 0.0f;
  for (int done = 0; done < frames; done += 128) {
    e.process(l.data(), r.data(), 128);
    double b = 0.0;
    for (int i = 0; i < 128; ++i) b += static_cast<double>(l[static_cast<size_t>(i)]) * l[static_cast<size_t>(i)];
    mn = std::min(mn, std::sqrt(b / 128.0));
    if (done >= frames / 2) {
      for (int i = 0; i < 128; ++i) {
        const float x = l[static_cast<size_t>(i)];
        s += static_cast<double>(x) * x;
        d += static_cast<double>(x - prev) * (x - prev);
        prev = x;
      }
      count += 128;
    } else {
      prev = l[127];
    }
  }
  if (rms) *rms = count ? std::sqrt(s / count) : 0.0;
  if (diff) *diff = count ? std::sqrt(d / count) : 0.0;
  if (minBlockRms) *minBlockRms = mn;
}

Event paramSet(int ch, int index, float v) {
  Event e;
  e.type = EventType::ParamSet;
  e.data = paramSetTarget(ch, -1);
  e.note = static_cast<uint8_t>(index);
  e.value = v;
  return e;
}

int vaParam(const char* key) { return modeOps(SynthMode::VA).layout->find(key); }
int fmParam(const char* key) { return modeOps(SynthMode::FM).layout->find(key); }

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
  void act(Key k, int mode, std::initializer_list<Key> mods = {}) {  // 0 tap, 1 down, 2 up
    std::vector<ui::KeyAction> acts;
    for (Key m : mods) in.keyDown(m, ms, acts);
    if (mode != 2) in.keyDown(k, ms, acts);
    if (mode != 1) in.keyUp(k, ms + 5.0, acts);
    for (Key m : mods) in.keyUp(m, ms + 5.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    run(engine, 30.0);
    ms += 30.0;
    app.draw(canvas, ms);
  }
  void tap(Key k, std::initializer_list<Key> mods = {}) { act(k, 0, mods); }
  void down(Key k) { act(k, 1); }
  void up(Key k) { act(k, 2); }
  const ChannelPatch& played(int ch) { return engine.currentPatch()->patch.channels[static_cast<size_t>(ch)]; }
};

}  // namespace

TEST(engine, param_set_changes_the_sounding_voice_without_a_fade) {
  Engine e;
  e.prepare(kSr);
  e.setPatch(makeInitPatch());  // VA saw
  run(e, 10.0);
  e.postEvent(Event::noteOn(57, 0.8f));
  double rmsSaw, diffSaw;
  run(e, 200.0, &rmsSaw, &diffSaw);
  e.postEvent(paramSet(0, vaParam("main_wave"), 3.0f));  // sine
  double rmsSine, diffSine, minRms;
  run(e, 200.0, &rmsSine, &diffSine, &minRms);
  CHECK(diffSine / rmsSine < 0.5 * diffSaw / rmsSaw);  // the held note became a sine
  CHECK(minRms > 0.3 * rmsSaw);                        // no fade-out on the way
  CHECK(e.currentPatch()->patch.channels[0].params[static_cast<size_t>(vaParam("main_wave"))] == 3.0f);
  // Clamped to the parameter's range.
  e.postEvent(paramSet(0, vaParam("mod_level"), 5.0f));
  run(e, 10.0);
  CHECK(e.currentPatch()->patch.channels[0].params[static_cast<size_t>(vaParam("mod_level"))] == 1.0f);
}

TEST(engine, param_set_during_a_patch_change_applies_to_the_new_patch) {
  Engine e;
  e.prepare(kSr);
  e.setPatch(makeInitPatch());
  run(e, 10.0);
  e.postEvent(Event::noteOn(60, 0.8f));
  run(e, 50.0);
  e.setPatch(makeInitPatch());  // fades out first
  run(e, 1.0);
  e.postEvent(paramSet(0, vaParam("unison_spread"), 0.25f));
  run(e, 100.0);
  CHECK(e.currentPatch()->patch.channels[0].params[static_cast<size_t>(vaParam("unison_spread"))] == 0.25f);
  // Voice limit.
  Event v = Event::make(EventType::VoiceLimit, 3.0f);
  e.postEvent(v);
  run(e, 5.0);
  CHECK_EQ(e.currentPatch()->voiceCount, 3);
}

TEST(params, labels_units_and_steps) {
  const ParamLayout& va = *modeOps(SynthMode::VA).layout;
  const ParamDesc& pw = va.params[vaParam("main_pw")];
  CHECK(paramLabel(pw) == "OSC1 SHAPE");  // v0.96: PW became SHAPE
  CHECK(formatParam(pw, 0.5f) == "50 %");
  CHECK_NEAR(stepParam(pw, 0.5f, 1, false), 0.51, 1e-5);
  CHECK_NEAR(stepParam(pw, 0.5f, -1, true), 0.4, 1e-5);
  const ParamDesc& freq = va.params[vaParam("mod_freq")];
  CHECK(formatParam(freq, 440.0f) == "440 Hz");
  CHECK(formatParam(freq, 1200.0f) == "1.20 kHz");
  CHECK_NEAR(stepParam(freq, 440.0f, 1, false), 466.164, 0.01);  // a semitone
  CHECK_NEAR(stepParam(freq, 440.0f, -1, true), 311.127, 0.01);  // half an octave
  const ParamDesc& det = va.params[vaParam("mod_detune")];
  CHECK(formatParam(det, -12.0f) == "-12 ct");
  CHECK(stepParam(det, 99.5f, 1, true) == 100.0f);  // clamped
  const ParamDesc& wave = va.params[vaParam("main_wave")];
  CHECK(formatParam(wave, 5.0f) == "NOISE PINK");
  CHECK(stepParam(wave, 0.0f, -1, false) == 0.0f);
  CHECK(formatParam(va.params[vaParam("sync")], 1.0f) == "ON");
  const ParamLayout& fm = *modeOps(SynthMode::FM).layout;
  CHECK(formatParam(fm.params[fmParam("op1_env")], 0.0f) == "--");
  CHECK(formatParam(fm.params[fmParam("op1_env")], 3.0f) == "ENV 3");
  CHECK_NEAR(stepParam(fm.params[fmParam("op2_ratio")], 1.0f, 1, false), 1.01, 1e-5);
  CHECK_NEAR(stepParam(fm.params[fmParam("op2_ratio")], 1.0f, 1, true), 1.5, 1e-5);
  CHECK(formatParam(fm.params[fmParam("pitch_env_depth")], 7.0f) == "+7 st");
  // A parameter without a label: the key in capitals.
  const ParamLayout& wt = *modeOps(SynthMode::Wavetable).layout;
  const std::string l = paramLabel(wt.params[0]);
  CHECK(!l.empty() && l.find('_') == std::string::npos && std::toupper(static_cast<unsigned char>(l[0])) == l[0]);
}

TEST(params, fm_algorithms_for_the_screen) {
  CHECK_EQ(fmAlgoCount(), 16);
  const FmAlgoInfo a = fmAlgo(0);  // 4>3>2>1
  CHECK(a.carriers == 1u);
  CHECK(a.mods[0] == 2u && a.mods[1] == 4u && a.mods[2] == 8u);
  CHECK(a.active() == 0x0Fu);
  CHECK(fmAlgo(7).carriers == 0x0Fu);  // 1+2+3+4
  CHECK(fmAlgo(14).active() == 0x3Fu);  // a 6-operator algorithm
}

TEST(ui, channel_mode_switch_remembers_each_mode) {
  Rig r;
  r.tap(Key::Tab);  // A
  CHECK(r.app.tab() == ui::Tab::A);
  r.tap(Key::C);  // page column -> body (SOURCE)
  CHECK(r.app.channelScreen().state(0).focus == ui::ChannelScreen::Focus::Body);
  // UNISON: jump with the soft key, then 1 -> 3.
  r.tap(Key::K7);  // v0.93: CONFIG MAIN MOD UNISON SYNC
  r.tap(Key::C);
  r.tap(Key::C);
  CHECK(r.synth.param(0, vaParam("unison")) == 3.0f);
  CHECK(r.played(0).params[static_cast<size_t>(vaParam("unison"))] == 3.0f);
  // MODE (first row): VA -> FM.
  for (int i = 0; i < 20; ++i) r.tap(Key::F);
  CHECK_EQ(r.app.channelScreen().state(0).row, 0);
  r.tap(Key::C);
  CHECK(r.synth.patch().channels[0].mode == SynthMode::FM);
  r.tap(Key::X);  // ALGO
  r.tap(Key::C);
  CHECK(r.synth.param(0, fmParam("algorithm")) == 1.0f);
  // Back to VA: unison 3 again; back to FM: algorithm 2 again.
  r.tap(Key::F);
  r.tap(Key::Z);
  CHECK(r.synth.patch().channels[0].mode == SynthMode::VA);
  CHECK(r.synth.param(0, vaParam("unison")) == 3.0f);
  r.tap(Key::C);
  CHECK(r.synth.param(0, fmParam("algorithm")) == 1.0f);
  // Channel B: OFF -> VA switches it on; ESC goes back to the page column.
  r.tap(Key::Tab);
  r.tap(Key::C);
  CHECK(!r.synth.patch().channels[1].enabled);
  r.tap(Key::C);
  CHECK(r.synth.patch().channels[1].enabled);
  CHECK(r.synth.patch().channels[1].mode == SynthMode::VA);
}

TEST(ui, edit_while_a_note_sounds) {
  Rig r;
  r.down(Key::A);  // C4 in PLAY
  r.tap(Key::Tab);
  r.tap(Key::C);
  r.tap(Key::X);  // CONFIG (v0.93: the mockup's order)
  r.tap(Key::X);  // OSC1 WAVE
  r.tap(Key::C);  // saw -> pulse
  CHECK(r.played(0).params[static_cast<size_t>(vaParam("main_wave"))] == 1.0f);
  CHECK(r.engine.display().noteSounding(60));  // still the same note: no patch change
  CHECK(!r.engine.patchChangePending());
  // DEL: back to the default.
  r.tap(Key::Del);
  CHECK(r.played(0).params[static_cast<size_t>(vaParam("main_wave"))] == 0.0f);
  r.up(Key::A);
  CHECK(!r.engine.display().noteSounding(60));
  // Space: audition C4 while pressed.
  r.down(Key::Space);
  CHECK(r.engine.display().noteSounding(60));
  r.up(Key::Space);
  CHECK(!r.engine.display().noteSounding(60));
}

TEST(ui, voice_limit_follows_the_edit) {
  Rig r;
  r.tap(Key::Tab);
  r.tap(Key::C);
  r.tap(Key::K7);  // UNISON (v0.93: CONFIG MAIN MOD UNISON SYNC)
  for (int i = 0; i < 6; ++i) r.tap(Key::C);
  CHECK(r.synth.param(0, vaParam("unison")) == 7.0f);
  CHECK_EQ(r.engine.currentPatch()->voiceCount, r.synth.voiceCount());
  CHECK_EQ(r.synth.voiceCount(), estimateVoices(r.synth.patch(), kSr, nullptr).voices);
}

TEST(ui, fm_operator_page) {
  Rig r;
  REQUIRE(r.synth.scanPatches(std::string(OG_SOURCE_DIR) + "/tests/fixtures/factory_v0.98") >= 3);
  REQUIRE(r.synth.selectPatch(2));  // 03 FM Electric Piano
  run(r.engine, 50.0);
  REQUIRE(r.synth.patch().channels[0].mode == SynthMode::FM);
  r.tap(Key::Tab);
  r.tap(Key::C);
  r.tap(Key::K7);  // WAVE (v0.93: ALGO ◀OP OP▶ WAVE ENV): the page of operator 1
  CHECK_EQ(r.app.channelScreen().state(0).op, 1);
  r.tap(Key::K4);  // <OP
  CHECK_EQ(r.app.channelScreen().state(0).op, 6);
  r.tap(Key::K5);  // OP>
  r.tap(Key::K5);
  CHECK_EQ(r.app.channelScreen().state(0).op, 2);
  // RATIO of operator 2 (row 2): Shift + right = +0.5.
  r.tap(Key::X);
  r.tap(Key::X);
  const float before = r.synth.param(0, fmParam("op2_ratio"));
  r.tap(Key::C, {Key::Shift});
  CHECK_NEAR(r.synth.param(0, fmParam("op2_ratio")), std::min(32.0, before + 0.5), 1e-4);
  r.tap(Key::K8);  // LIST
  CHECK_EQ(r.app.channelScreen().state(0).op, 0);
  // Enter on an operator row opens it, ESC goes back to the list.
  const auto rows = r.app.channelScreen().rows(0);
  int opRow = -1;
  for (int i = 0; i < static_cast<int>(rows.size()); ++i)
    if (rows[static_cast<size_t>(i)].kind == ui::ChannelScreen::Row::Op && rows[static_cast<size_t>(i)].index == 3) opRow = i;
  REQUIRE(opRow > 0);
  for (int i = 0; i < 20; ++i) r.tap(Key::F);
  for (int i = 0; i < opRow; ++i) r.tap(Key::X);
  r.tap(Key::Enter);
  CHECK_EQ(r.app.channelScreen().state(0).op, 3);
  r.tap(Key::Esc);
  CHECK_EQ(r.app.channelScreen().state(0).op, 0);
  CHECK_EQ(r.app.channelScreen().state(0).row, opRow);
}
