// v0.97.1.4: patch morph (SPEC 19 #101): values move from the sound playing
// to the target patch over a time; stepped values switch at the start;
// channels of another mode fade out with the old patch; a new morph starts
// from where the sound is; edits win; old patches are kept while voices use
// them; nothing allocates on the audio thread. Program change: FOLDER /
// TABLE, unsaved edits as 9 / 0.
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "alloc_guard.h"
#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "core/prepared_patch.h"
#include "gfx/font.h"
#include "modes/mode.h"
#include "settings.h"
#include "synth.h"
#include "test.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;
namespace fs = std::filesystem;

void run(Engine& e, double ms) {
  std::vector<float> l(128), r(128);
  for (int done = 0; done < static_cast<int>(ms * kSr / 1000.0); done += 128) e.process(l.data(), r.data(), 128);
}

double rms(Engine& e, double ms) {
  std::vector<float> l(128), r(128);
  double s = 0.0;
  long n = 0;
  for (int done = 0; done < static_cast<int>(ms * kSr / 1000.0); done += 128) {
    e.process(l.data(), r.data(), 128);
    for (int i = 0; i < 128; ++i) s += static_cast<double>(l[i]) * l[i];
    n += 128;
  }
  return std::sqrt(s / static_cast<double>(n));
}

Patch vaPatch(float pw, float level) {
  Patch p = makeInitPatch();
  p.channels[0].setParam("main_pw", pw);
  p.channels[0].level = level;
  return p;
}

void morphTo(Engine& e, const Patch& p, float ms) {
  auto* pp = new PreparedPatch();
  preparePatch(p, *pp, nullptr, kSr);
  pp->morphMs = ms;
  e.setPrepared(pp);
}

float pwOf(const Engine& e) { return e.currentPatch()->patch.channels[0].param("main_pw"); }

}  // namespace

TEST(morph, same_mode_values_move_and_the_note_goes_on) {
  Engine e;
  e.prepare(kSr);
  e.setPatch(vaPatch(0.2f, 0.5f));
  run(e, 10.0);
  e.postEvent(Event::noteOn(60, 0.8f));
  run(e, 100.0);
  REQUIRE(e.activeVoices() == 1);
  morphTo(e, vaPatch(0.8f, 0.9f), 1000.0f);
  run(e, 500.0);
  CHECK(e.morphProgress() > 0.45f && e.morphProgress() < 0.55f);
  CHECK_NEAR(pwOf(e), 0.5f, 0.02);  // half way
  CHECK_NEAR(e.currentPatch()->patch.channels[0].level, 0.7f, 0.02);
  CHECK_EQ(e.activeVoices(), 1);    // the note was never stopped
  run(e, 600.0);
  CHECK_NEAR(pwOf(e), 0.8f, 1e-6);  // exactly the target at the end
  CHECK(e.morphProgress() < 0.0f);
  CHECK_EQ(e.activeVoices(), 1);
  CHECK(e.stats().nonFiniteSamples == 0);
}

TEST(morph, stepped_values_switch_at_the_start) {
  Engine e;
  e.prepare(kSr);
  Patch a = vaPatch(0.3f, 0.6f);
  e.setPatch(a);
  run(e, 10.0);
  Patch b = vaPatch(0.7f, 0.6f);
  const ParamLayout& lay = *modeOps(SynthMode::VA).layout;
  const int wave = lay.find("main_wave");
  REQUIRE(wave >= 0);
  b.channels[0].params[static_cast<size_t>(wave)] = a.channels[0].params[static_cast<size_t>(wave)] + 1.0f;
  morphTo(e, b, 1000.0f);
  run(e, 10.0);
  CHECK_NEAR(e.currentPatch()->patch.channels[0].params[static_cast<size_t>(wave)], b.channels[0].params[static_cast<size_t>(wave)], 1e-6);
  CHECK(pwOf(e) < 0.32f);  // continuous: still near the start
}

TEST(morph, another_mode_fades_out_and_the_next_note_plays_it) {
  Engine e;
  e.prepare(kSr);
  e.setPatch(vaPatch(0.5f, 0.8f));
  run(e, 10.0);
  e.postEvent(Event::noteOn(60, 0.8f));
  run(e, 100.0);
  REQUIRE(e.activeVoices() == 1);
  Patch fm = makeInitPatch();
  fm.channels[0].setMode(SynthMode::FM);
  morphTo(e, fm, 1000.0f);
  run(e, 5.0);
  const double during = rms(e, 5.0);  // still sounding (fading with the VA patch)
  run(e, 30.0);
  CHECK(during > 1e-4);
  CHECK_EQ(e.activeVoices(), 0);  // the channel faded out (about 15 ms) and the voice ended
  CHECK(e.currentPatch()->patch.channels[0].mode == SynthMode::FM);
  e.postEvent(Event::noteOff(60));
  e.postEvent(Event::noteOn(64, 0.8f));
  CHECK(rms(e, 50.0) > 1e-3);  // the next note: FM
  CHECK(e.stats().nonFiniteSamples == 0);
}

TEST(morph, a_new_morph_starts_from_the_sound_as_it_is) {
  Engine e;
  e.prepare(kSr);
  e.setPatch(vaPatch(0.2f, 0.5f));
  run(e, 10.0);
  e.postEvent(Event::noteOn(60, 0.8f));
  run(e, 20.0);
  morphTo(e, vaPatch(0.8f, 0.5f), 1000.0f);
  run(e, 500.0);
  const float mid = pwOf(e);
  CHECK_NEAR(mid, 0.5f, 0.02);
  morphTo(e, vaPatch(0.1f, 0.5f), 1000.0f);  // another pad mid-morph
  run(e, 3.0);
  CHECK_NEAR(pwOf(e), mid, 0.01);  // from the halfway sound, not from 0.8
  run(e, 500.0);
  CHECK_NEAR(pwOf(e), 0.5f * (mid + 0.1f), 0.02);
  run(e, 600.0);
  CHECK_NEAR(pwOf(e), 0.1f, 1e-6);
  CHECK_EQ(e.activeVoices(), 1);
}

TEST(morph, an_edit_wins_over_the_morph) {
  Engine e;
  e.prepare(kSr);
  e.setPatch(vaPatch(0.2f, 0.5f));
  run(e, 10.0);
  morphTo(e, vaPatch(0.8f, 0.5f), 1000.0f);
  run(e, 200.0);
  const int pw = modeOps(SynthMode::VA).layout->find("main_pw");
  Event ev;
  ev.type = EventType::ParamSet;
  ev.data = 0;  // channel A, the mode
  ev.note = static_cast<uint8_t>(pw);
  ev.value = 0.33f;
  e.postEvent(ev);
  run(e, 900.0);
  CHECK_NEAR(pwOf(e), 0.33f, 1e-6);
}

TEST(morph, old_patches_kept_while_voices_use_them) {
  Engine e;
  e.prepare(kSr);
  e.setPatch(vaPatch(0.2f, 0.5f));
  run(e, 10.0);
  e.postEvent(Event::noteOn(60, 0.8f));
  run(e, 20.0);
  morphTo(e, vaPatch(0.8f, 0.5f), 100.0f);
  run(e, 200.0);
  CHECK_EQ(e.retainedPatches(), 1);  // the note started with it
  e.postEvent(Event::noteOff(60));
  run(e, 2000.0);
  CHECK_EQ(e.activeVoices(), 0);
  CHECK_EQ(e.retainedPatches(), 0);  // gone to the garbage
  e.collectGarbage();
}

TEST(morph, the_audio_thread_does_not_allocate) {
  Engine e;
  e.prepare(kSr);
  e.setPatch(vaPatch(0.2f, 0.5f));
  run(e, 10.0);
  for (int n = 0; n < 6; ++n) e.postEvent(Event::noteOn(60 + n, 0.8f));
  run(e, 20.0);
  Patch fm = vaPatch(0.9f, 0.7f);
  fm.channels[1].enabled = true;
  fm.channels[1].setMode(SynthMode::FM);
  auto* pp = new PreparedPatch();
  preparePatch(fm, *pp, nullptr, kSr);
  pp->morphMs = 300.0f;
  e.setPrepared(pp);
  std::vector<float> l(128), r(128);
  ogtest::AllocGuard guard;
  for (int i = 0; i < 200; ++i) e.process(l.data(), r.data(), 128);  // the start, the steps, the end
  CHECK_EQ(guard.count(), 0u);
}

TEST(settings, morph_and_pc_round_trip) {
  Settings s;
  s.device.pcTable = true;
  s.device.pcMorphMs = 1500.0f;
  LearnEntry e;
  e.cc = 5;
  e.pc = true;
  e.kind = LearnKind::Switch;
  e.sw = LearnSwitch::LoadPatch;
  e.patch = "abc";
  e.morphMs = 800.0f;
  s.device.learn = {e};
  const std::string text = settingsToJson(s);
  CHECK(text.find("\"pc\": 5") != std::string::npos);
  CHECK(text.find("\"pc_mode\": \"table\"") != std::string::npos);
  Settings r;
  REQUIRE(settingsFromJson(text, r).ok);
  CHECK(r.device == s.device);
}

namespace {

ui::Fonts& fonts() {
  static ui::Fonts f;
  static bool once = false;
  if (!once) {
    once = true;
    f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts");
  }
  return f;
}

std::string dataDir(const char* name) {
  const std::string d = std::string(OG_TEST_TMP_DIR) + "/" + name;
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d + "/Patches", ec);
  for (const char* f : {"01_VA_Warm_Pad.json", "02_VA_Acid_Bass.json", "03_FM_Electric_Piano.json"})
    fs::copy_file(std::string(OG_SOURCE_DIR) + "/tests/fixtures/factory_v0.98/" + f, d + "/Patches/" + f);
  return d;
}

}  // namespace

TEST(ui, program_change_folder_and_table) {
  const std::string data = dataDir("pc_modes");
  Engine e;
  e.prepare(kSr);
  ui::Synth s(e);
  REQUIRE(s.scanData(data) == 3);
  s.setSettingsDir(data);
  s.selectPatch(0);
  ui::App app(fonts(), &s);
  double ms = 100.0;
  auto pc = [&](int n) {
    app.midi(0xC0, static_cast<uint8_t>(n), 0, ms);
    s.waitLoad();
    run(e, 20.0);
    ms += 50.0;
  };
  // FOLDER: the folder's order (from 0), with the PC MORPH time.
  DeviceSettings d = s.device();
  d.pcMorphMs = 500.0f;
  s.setDevice(d);
  pc(1);
  CHECK_EQ(s.patchIndex(), 1);
  // Unsaved edits: the same PC twice within 2 s (the bug of v0.97.1.3: lost at once).
  s.setAmpParam(0, 0, 0.33f);  // LEVEL of A: an edit
  REQUIRE(s.edited());
  pc(2);
  CHECK_EQ(s.patchIndex(), 1);
  pc(2);
  CHECK_EQ(s.patchIndex(), 2);
  // TABLE: only the PC rows.
  d = s.device();
  d.pcTable = true;
  LearnEntry row;
  row.pc = true;
  row.cc = 9;
  row.kind = LearnKind::Switch;
  row.sw = LearnSwitch::LoadPatch;
  row.patch = s.patchKey(0);
  row.morphMs = 300.0f;
  d.learn = {row};
  s.setDevice(d);
  pc(1);  // not in the table: nothing
  CHECK_EQ(s.patchIndex(), 2);
  pc(9);
  CHECK_EQ(s.patchIndex(), 0);
  // LEARN on a switch row takes a program change.
  app.setScreen();  // (the screen is reached through the app)
}
