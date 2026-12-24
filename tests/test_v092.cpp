// v0.92: the MOD tab. Engine: envelope points, LFOs and matrix amounts
// edited while sounding (EventType::EnvSet / LfoSet / MatrixSet), what the
// MOD pages show (DisplayTap::modView). UI: the destination names after the
// channel's mode, the ENV page (points, values, templates, the master
// ADSR), the LFO page, the MATRIX page; live edits do not hand the patch
// over (Engine::stats().patchSwaps), structural ones do.
#include <cmath>
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "core/mod_edit.h"
#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "mod.h"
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

void run(Engine& e, double ms, double* rms = nullptr) {
  const int frames = static_cast<int>(ms * kSr / 1000.0);
  std::vector<float> l(128), r(128);
  double acc = 0.0;
  int n = 0;
  for (int done = 0; done < frames; done += 128) {
    e.process(l.data(), r.data(), 128);
    if (done >= frames / 2)
      for (int i = 0; i < 128; ++i, ++n) acc += 0.5 * (l[static_cast<size_t>(i)] * l[static_cast<size_t>(i)] + r[static_cast<size_t>(i)] * r[static_cast<size_t>(i)]);
  }
  if (rms) *rms = n ? std::sqrt(acc / n) : 0.0;
}

Event ev(EventType t, int data, int note, float value) {
  Event e;
  e.type = t;
  e.data = static_cast<uint8_t>(data);
  e.note = static_cast<uint8_t>(note);
  e.value = value;
  return e;
}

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
  void tap(Key k, std::initializer_list<Key> mods = {}) {
    std::vector<ui::KeyAction> acts;
    for (Key m : mods) in.keyDown(m, ms, acts);
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (Key m : mods) in.keyUp(m, ms + 5.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    run(engine, 30.0);
    ms += 30.0;
    app.draw(canvas, ms);
  }
  uint32_t swaps() { return engine.stats().patchSwaps; }
  void toMod() {
    for (int i = 0; i < 4; ++i) tap(Key::Tab);
  }
};

}  // namespace

TEST(engine, mod_edits_while_sounding) {
  Engine e;
  e.prepare(kSr);
  Patch p = makeInitPatch();
  p.channels[0].amp.env = envAdsr(5.0f, 20.0f, 1.0f, 50.0f);
  // Mod wheel -> A level, amount -0.5.
  p.matrix[0].source = ModSource::ModWheel;
  p.matrix[0].dest = ModDest::ChALevel;
  p.matrix[0].amount = -0.5f;
  sanitize(p);
  e.setPatch(p);
  run(e, 20.0);
  const uint32_t swaps = e.stats().patchSwaps;
  e.postEvent(Event::noteOn(60, 1.0f));
  double full = 0.0, half = 0.0, back = 0.0;
  run(e, 200.0, &full);
  // The sustain level 1 -> 0.5 (point 2 of the ADSR): -6 dB, no hand-over.
  e.postEvent(ev(EventType::EnvSet, envSetData(kAmpEnvId, EnvField::Level), 2, 0.5f));
  run(e, 200.0, &half);
  CHECK(std::fabs(20.0 * std::log10(half / full) + 6.02) < 0.5);
  // The mod wheel turns A down (level 0.8 - 0.5); the amount back to 0
  // (a MatrixSet keeps the plan) brings it back.
  Event cc;
  cc.type = EventType::ControlChange;
  cc.data = 1;
  cc.value = 1.0f;
  e.postEvent(cc);
  double wheel = 0.0;
  run(e, 200.0, &wheel);
  CHECK(wheel < half * 0.6);
  e.postEvent(ev(EventType::MatrixSet, 0, 0, 0.0f));
  run(e, 200.0, &back);
  CHECK(std::fabs(20.0 * std::log10(back / half)) < 0.5);
  CHECK(e.stats().patchSwaps == swaps);
  CHECK(e.activeVoices() == 1);
}

TEST(engine, mod_view_and_lfo_rate) {
  Engine e;
  e.prepare(kSr);
  Patch p = makeInitPatch();
  p.envelopes[0] = envAdsr(300.0f, 300.0f, 0.5f, 100.0f);
  p.lfos[1].poly = false;  // Mono: one clock
  p.lfos[1].rateHz = 2.0f;
  p.matrix[0].source = ModSource::Env1;
  p.matrix[0].dest = ModDest::ChAPan;
  p.matrix[0].amount = 0.2f;
  p.matrix[1].source = ModSource::Lfo2;
  p.matrix[1].dest = ModDest::ChAFine;
  p.matrix[1].amount = 0.2f;
  sanitize(p);
  e.setPatch(p);
  run(e, 20.0);
  e.postEvent(Event::noteOn(60, 1.0f));
  e.display().touch();
  run(e, 100.0);
  ModView v;
  REQUIRE(e.display().modView(v));
  CHECK(v.voice);
  CHECK(v.envSegment[0] == 1);  // ENV 1 in its attack
  CHECK(v.envSegment[1] == -1);  // ENV 2 is not used
  CHECK(v.envValue[0] > 0.1f && v.envValue[0] < 0.6f);
  CHECK(std::fabs(v.slotSource[0] - v.envValue[0]) < 0.05f);
  // The Mono LFO: its phase goes on across a rate change (no jump).
  const float ph0 = v.lfoPhase[1];
  CHECK(ph0 >= 0.0f);
  e.postEvent(ev(EventType::LfoSet, 1, static_cast<int>(LfoField::Rate), 4.0f));
  e.display().touch();
  run(e, 0.0);
  e.process(std::vector<float>(128).data(), std::vector<float>(128).data(), 128);
  REQUIRE(e.display().modView(v));
  double d = v.lfoPhase[1] - ph0;
  d -= std::floor(d);
  CHECK(d < 0.02);  // 128 samples at <= 4 Hz: < 0.011 cycles
  CHECK(v.lfoPhase[0] < 0.0f);  // LFO 1 (Poly, unused): no position
}

TEST(ui, mod_destination_names) {
  Patch p = makeInitPatch();
  p.channels[0].setMode(SynthMode::Voice);
  p.channels[0].enabled = true;
  p.channels[0].slots[0].setType(ProcType::Filter);
  CHECK(ui::modDestLabel(p, ModDest::AMode1) == "A VOWEL");
  CHECK(ui::modDestLabel(p, ModDest::ASlot1P1) == "A S1 CUTOFF");
  CHECK(ui::modDestLabel(p, ModDest::ChBLevel) == "B LEVEL");
  CHECK(ui::modDestLabel(p, ModDest::Lfo2Rate) == "LFO2 RATE");
  CHECK(ui::modDestLabel(p, ModDest::Pitch) == "PITCH");
  CHECK(ui::modDestLabel(p, ModDest::None) == "--");
  CHECK(ui::modSourceLabel(ModSource::MidiCC, 74) == "CC 74");
  CHECK(!ui::modSourceAvailable(ModSource::CameraHue) && ui::modSourceAvailable(ModSource::ImuTiltX));
  for (int d = 0; d < kModDestCount; ++d) CHECK(!ui::modDestLabel(p, static_cast<ModDest>(d)).empty());
  // v0.99.11: optional mode9 destinations stay hidden for non-Granular modes and appear for Granular.
  CHECK(!ui::modDestVisible(p, ModDest::AMode9));
  CHECK(!ui::modDestVisible(p, ModDest::BMode9));
  CHECK(!ui::modDestVisible(p, ModDest::CMode9));
  CHECK_EQ(static_cast<int>(ui::modDestOrder(p).size()), kModDestCount - 3);
  p.channels[0].setMode(SynthMode::Granular);
  CHECK(ui::modDestVisible(p, ModDest::AMode9));
  CHECK(ui::modDestLabel(p, ModDest::AMode9) == "A SPEED");
  CHECK(!ui::modDestVisible(p, ModDest::BMode9));
  CHECK_EQ(static_cast<int>(ui::modDestOrder(p).size()), kModDestCount - 2);
}

// v0.93: the ENV page as Env_Edit (TEMPL ◀PT PT▶ +PT −PT; the title chooses
// the envelope; POINT and MASTER ADSR on the right).
TEST(ui, mod_env_page) {
  Rig r;
  const auto& ms = r.app.modScreen();
  r.toMod();
  REQUIRE(r.app.tab() == ui::Tab::Mod);
  CHECK(ms.state().focus == ui::ModScreen::Focus::Pages);
  r.tap(Key::Enter);  // into ENV: the title row (AMP A)
  CHECK(ms.state().focus == ui::ModScreen::Focus::Rows);
  CHECK(ms.state().envRow == static_cast<int>(ui::ModScreen::EnvRow::Title));
  CHECK(ui::ModScreen::envId(ms.state().envIndex) == kAmpEnvId);
  const int n = r.synth.patch().channels[0].amp.env.numPoints;
  r.tap(Key::K6);  // PT ▶: point 2 (and the rows below the title)
  CHECK(ms.state().point == 1);
  CHECK(ms.state().envRow == static_cast<int>(ui::ModScreen::EnvRow::Time));
  uint32_t s0 = r.swaps();
  r.tap(Key::C);  // TIME up a semitone, live
  r.tap(Key::X);  // VALUE
  const float l0 = r.synth.patch().channels[0].amp.env.points[1].level;
  r.tap(Key::Z);  // -0.01, live
  CHECK(std::fabs(r.synth.patch().channels[0].amp.env.points[1].level - (l0 - 0.01f)) < 1e-4f);
  CHECK(r.swaps() == s0);
  r.tap(Key::K7);  // + PT after point 2: handed over
  CHECK(r.synth.patch().channels[0].amp.env.numPoints == n + 1);
  CHECK(ms.state().point == 2);
  r.tap(Key::K8);  // − PT
  CHECK(r.synth.patch().channels[0].amp.env.numPoints == n);
  // CURVE: the curve type, live.
  r.tap(Key::X);  // CURVE
  CHECK(ms.state().envRow == static_cast<int>(ui::ModScreen::EnvRow::Curve));
  const uint32_t s1 = r.swaps();
  const CurveType c0 = r.synth.patch().channels[0].amp.env.points[1].curve;
  r.tap(Key::C);
  CHECK(r.synth.patch().channels[0].amp.env.points[1].curve != c0);
  CHECK(r.swaps() == s1);
  // MASTER ADSR: the A bar.
  while (ms.state().envRow < static_cast<int>(ui::ModScreen::EnvRow::AdsrA)) r.tap(Key::X);
  r.tap(Key::C);
  CHECK(std::fabs(r.synth.patch().masterAdsr.attack - 1.05f) < 1e-4f);
  // The title: ENV 1, then TEMPL twice: ADSR, PERC.
  while (ms.state().envRow > 0) r.tap(Key::F);
  for (int i = 0; i < 3; ++i) r.tap(Key::C);
  CHECK(ui::ModScreen::envId(ms.state().envIndex) == 0);
  r.tap(Key::K4);
  r.tap(Key::K4);
  CHECK(r.synth.patch().envelopes[0].numPoints == envPercussive(2.0f, 400.0f).numPoints);
  CHECK(ms.message().find("PERC") != std::string::npos);
  // ESC: up to the ENV / LFO / MATRIX buttons.
  r.tap(Key::Esc);
  CHECK(ms.state().focus == ui::ModScreen::Focus::Pages);
}

TEST(ui, mod_lfo_and_matrix_pages) {
  Rig r;
  const auto& ms = r.app.modScreen();
  r.toMod();
  r.tap(Key::C);  // the buttons: LFO
  CHECK(ms.state().page == 1);
  r.tap(Key::Enter);
  r.tap(Key::C);  // the title: LFO 2
  r.tap(Key::K5);  // RATE
  CHECK(ms.state().lfo == 1 && ms.state().lfoRow == 1 + static_cast<int>(LfoField::Rate));
  const float rate = r.synth.patch().lfos[1].rateHz;
  const uint32_t s0 = r.swaps();
  r.tap(Key::C);
  CHECK(r.synth.patch().lfos[1].rateHz > rate * 1.05f);
  r.tap(Key::K6);  // SYNC on
  r.tap(Key::C);
  CHECK(r.synth.patch().lfos[1].sync);
  CHECK(r.swaps() == s0);  // LFO edits are live
  // MATRIX: slot 1, source LFO 2 -> destination A level.
  r.tap(Key::Esc);
  r.tap(Key::C);  // MATRIX
  r.tap(Key::Enter);
  CHECK(ms.state().page == 2 && ms.state().focus == ui::ModScreen::Focus::Rows);
  r.tap(Key::K4);  // SRC
  for (int i = 0; i < static_cast<int>(ModSource::Lfo2); ++i) r.tap(Key::C);
  r.tap(Key::K5);  // DEST
  for (int i = 0; i < static_cast<int>(ModDest::ChALevel); ++i) r.tap(Key::C);
  const ModSlot& m = r.synth.patch().matrix[0];
  CHECK(m.source == ModSource::Lfo2 && m.dest == ModDest::ChALevel);
  CHECK(m.amount == 0.5f);  // a new route starts at +0.50
  CHECK(r.swaps() > s0);    // a new route: handed over
  const uint32_t s1 = r.swaps();
  r.tap(Key::K6);  // AMT
  r.tap(Key::Z, {Key::Shift});
  CHECK(std::fabs(r.synth.patch().matrix[0].amount - 0.4f) < 1e-4f);
  CHECK(r.swaps() == s1);  // the amount alone: live
  r.tap(Key::K8);  // CLEAR
  CHECK(r.synth.patch().matrix[0].source == ModSource::None);
  CHECK(!ms.message().empty());
}
