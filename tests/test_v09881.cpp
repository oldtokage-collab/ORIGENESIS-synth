// v0.98.8.1 (SPEC 19 #125): choosing material (the picker), the Sampler's
// zone list (ADD one or several, DEL, SPLIT, PITCH), a Granular's SAMPLE and
// a WT's TABLE from the picker (to a free slot when another channel plays
// the slot), and SMP > REC's settings in settings.json.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "modes/mode.h"
#include "patch_meta.h"
#include "pitch.h"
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

struct Rig {
  Engine engine;
  ui::Synth synth{engine};
  ui::App app{fonts(), &synth};
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  explicit Rig(int patch) {
    engine.prepare(kSr);
    synth.scanData(OG_TEST_DATA_DIR);
    synth.selectPatch(patch);
    step();
  }
  void step() {
    std::vector<float> l(128), r(128);
    for (int i = 0; i < 12; ++i) engine.process(l.data(), r.data(), 128);
    ms += 30.0;
    app.draw(canvas, ms);
  }
  void tap(Key k, bool shift = false) {
    std::vector<ui::KeyAction> acts;
    if (shift) in.keyDown(Key::Shift, ms, acts);
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    if (shift) in.keyUp(Key::Shift, ms + 6.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    step();
  }
  ui::ChannelScreen& cs() { return app.channelScreen(); }
  const SampleSlot& slot(int i) { return synth.patch().samples[static_cast<size_t>(i)]; }
  // Down the rows of channel `ch` to the parameter `key`.
  bool toParam(int ch, const char* key) {
    const ChannelPatch& cp = synth.patch().channels[static_cast<size_t>(ch)];
    const int want = modeOps(cp.mode).layout->find(key);
    for (int i = 0; i < 30; ++i) {
      const auto rs = cs().rows(ch);
      const auto& r = rs[static_cast<size_t>(cs().state(ch).row)];
      if (r.kind == ui::ChannelScreen::Row::Param && r.index == want) return true;
      tap(Key::X);
    }
    return false;
  }
};

std::string src(const SampleSlot& s) { return s.source.data(); }

}  // namespace

TEST(material, settings_keep_rec) {
  Settings s;
  s.device.recSource = 1;
  s.device.recMicStart = 0;
  s.device.recResampleStart = 2;
  s.device.recThresholdDb = -42;
  s.device.recBars = 2;
  Settings b;
  REQUIRE(settingsFromJson(settingsToJson(s), b).ok);
  CHECK(b.device == s.device);
  Settings odd;
  REQUIRE(settingsFromJson(R"({"rec": {"bars": 3, "threshold": -90, "source": "resample"}})", odd).ok);
  CHECK(odd.device.recBars == 2 || odd.device.recBars == 4);
  CHECK_EQ(odd.device.recThresholdDb, -60);
  CHECK_EQ(odd.device.recSource, 1);
}

TEST(material, zone_list_add_one) {
  Rig r(7);  // 08 Sampler Soft Keys: three zones (epiano C3 / C4 / C5)
  REQUIRE(r.synth.patch().channels[0].mode == SynthMode::Sampler);
  r.tap(Key::Tab);
  r.tap(Key::C);   // into the rows
  r.tap(Key::K4);  // ZONES: the list
  REQUIRE(r.cs().zoneListOpen(0));
  r.tap(Key::K4);  // ADD: the picker
  REQUIRE(r.cs().pickerOpen());
  const ui::MaterialPicker* pk = r.cs().picker();
  REQUIRE(pk->count() == 4);  // Samples/: epiano_c3, _c4, _c5, voice_phrase
  CHECK(pk->source(3) == "Samples/voice_phrase.wav");
  for (int i = 0; i < 3; ++i) r.tap(Key::X);
  r.tap(Key::Enter);
  CHECK(!r.cs().pickerOpen());
  REQUIRE(r.cs().zones(0).size() == 4u);
  const int added = r.cs().zone(0);  // the new zone is selected
  CHECK(src(r.slot(added)) == "Samples/voice_phrase.wav");
  CHECK_EQ(r.slot(added).lowKey, 0);
  CHECK_EQ(r.slot(added).highKey, 127);
  CHECK_EQ(r.slot(added).group, 0);
  const PitchResult p = detectPitchOfFile(std::string(OG_TEST_DATA_DIR) + "/Samples/voice_phrase.wav");
  CHECK_EQ(r.slot(added).root, p.ok ? p.note : 60);
  CHECK(r.synth.edited());
}

TEST(material, zone_list_del_add_several_split_pitch) {
  Rig r(7);
  r.tap(Key::Tab);
  r.tap(Key::C);
  r.tap(Key::K4);  // the list
  // SPLIT the factory zones by their roots (C3 48, C4 60, C5 72).
  r.tap(Key::K7);
  {
    const auto z = r.cs().zones(0);
    REQUIRE(z.size() == 3u);
    CHECK_EQ(r.slot(z[0]).lowKey, 0);
    CHECK_EQ(r.slot(z[0]).highKey, 54);
    CHECK_EQ(r.slot(z[1]).lowKey, 55);
    CHECK_EQ(r.slot(z[1]).highKey, 66);
    CHECK_EQ(r.slot(z[2]).lowKey, 67);
    CHECK_EQ(r.slot(z[2]).highKey, 127);
  }
  // PITCH: a wrong ROOT back to the sound's (epiano C4 = 60).
  r.tap(Key::X);  // zone 2
  const int c4 = r.cs().zone(0);
  SampleSlot s = r.slot(c4);
  s.root = 50;
  r.synth.setSampleSlot(c4, s);
  r.tap(Key::K8);
  CHECK_EQ(r.slot(c4).root, 60);
  // DEL twice removes a zone; all three.
  for (int k = 0; k < 3; ++k) {
    r.tap(Key::K5);
    REQUIRE(r.cs().zones(0).size() == static_cast<size_t>(3 - k));  // once: asks
    r.tap(Key::K5);
  }
  REQUIRE(r.cs().zones(0).empty());
  // ADD three marked with Shift + ENTER: added and split.
  r.tap(Key::K4);
  REQUIRE(r.cs().pickerOpen());
  r.tap(Key::Enter, true);  // c3 (the row moves down)
  r.tap(Key::Enter, true);  // c4
  r.tap(Key::Enter, true);  // c5
  r.tap(Key::Enter);
  const auto z = r.cs().zones(0);
  REQUIRE(z.size() == 3u);
  int lo[3], hi[3], root[3];
  for (int k = 0; k < 3; ++k) {
    lo[k] = r.slot(z[static_cast<size_t>(k)]).lowKey;
    hi[k] = r.slot(z[static_cast<size_t>(k)]).highKey;
    root[k] = r.slot(z[static_cast<size_t>(k)]).root;
  }
  CHECK_EQ(root[0], 48);
  CHECK_EQ(root[1], 60);
  CHECK_EQ(root[2], 72);
  CHECK_EQ(lo[0], 0);
  CHECK_EQ(hi[0], 54);
  CHECK_EQ(lo[1], 55);
  CHECK_EQ(hi[2], 127);
}

TEST(material, granular_sample_from_the_picker) {
  Rig r(6);  // 07 Granular Voice Cloud: SAMPLE 1 = voice_phrase
  REQUIRE(r.synth.patch().channels[0].mode == SynthMode::Granular);
  r.tap(Key::Tab);
  r.tap(Key::C);
  REQUIRE(r.toParam(0, "sample"));
  r.tap(Key::Enter);
  REQUIRE(r.cs().pickerOpen());
  CHECK_EQ(r.cs().picker()->row(), 3);  // the file in use is selected
  r.tap(Key::F);  // epiano_c5
  r.tap(Key::Enter);
  // No other channel plays slot 1: the choice goes there.
  CHECK(src(r.slot(0)) == "Samples/epiano_c5.wav");
  CHECK_EQ(std::lround(r.synth.patch().channels[0].param("sample")), 1);
}

TEST(material, granular_shared_slot_goes_to_a_free_one) {
  Rig r(6);
  // A: a Sampler on group 0 with slot 1; B: a Granular on SAMPLE 1.
  Patch p = r.synth.patch();
  p.channels[1] = p.channels[0];  // the Granular to B
  p.channels[0].enabled = true;
  p.channels[0].mode = SynthMode::Sampler;
  p.channels[0].params = {};
  p.samples[0].set("Samples/epiano_c3.wav");
  p.samples[0].group = 0;
  r.synth.setPatchFromCard(p, PatchMeta{});
  r.step();
  REQUIRE(r.synth.patch().channels[1].mode == SynthMode::Granular);
  r.tap(Key::Tab);
  r.tap(Key::Tab);  // B
  r.tap(Key::C);
  REQUIRE(r.toParam(1, "sample"));
  r.tap(Key::Enter);
  REQUIRE(r.cs().pickerOpen());
  r.tap(Key::X);  // from epiano_c3 (in use) to epiano_c4
  r.tap(Key::Enter);
  CHECK(src(r.slot(0)) == "Samples/epiano_c3.wav");  // A's zone kept
  const int n = static_cast<int>(std::lround(r.synth.patch().channels[1].param("sample")));
  REQUIRE(n >= 2);
  CHECK(src(r.slot(n - 1)) == "Samples/epiano_c4.wav");
  CHECK(r.slot(n - 1).group != 0);  // never one of A's zones
}

TEST(material, wt_table_from_the_picker) {
  Rig r(4);  // 05 Wavetable Motion Pad: A and B both play TABLE 1 = builtin:harmonics
  REQUIRE(r.synth.patch().channels[0].mode == SynthMode::Wavetable);
  REQUIRE(r.synth.patch().channels[1].mode == SynthMode::Wavetable);
  r.tap(Key::Tab);
  r.tap(Key::C);
  REQUIRE(r.toParam(0, "table"));
  r.tap(Key::Enter);
  REQUIRE(r.cs().pickerOpen());
  CHECK(r.cs().picker()->kind() == ui::MaterialPicker::Kind::Table);
  CHECK(r.cs().picker()->source(r.cs().picker()->row()) == "builtin:harmonics");
  r.tap(Key::F);  // pwm
  r.tap(Key::Enter);
  // B plays TABLE 1 too: A's choice goes to the free TABLE 2, B keeps its sound.
  CHECK(std::string(r.synth.patch().tables[0].source.data()) == "builtin:harmonics");
  CHECK_EQ(std::lround(r.synth.patch().channels[0].param("table")), 2);
  CHECK(std::string(r.synth.patch().tables[1].source.data()) == "builtin:pwm");
  CHECK_EQ(std::lround(r.synth.patch().channels[1].param("table")), 1);
  // Again: TABLE 2 is A's alone now, so it is changed in place.
  r.tap(Key::Enter);
  REQUIRE(r.cs().pickerOpen());
  r.tap(Key::F);  // basic
  r.tap(Key::Enter);
  CHECK_EQ(std::lround(r.synth.patch().channels[0].param("table")), 2);
  CHECK(std::string(r.synth.patch().tables[1].source.data()) == "builtin:basic");
  // ESC closes it without a change.
  r.tap(Key::Enter);
  REQUIRE(r.cs().pickerOpen());
  r.tap(Key::X);
  r.tap(Key::Esc);
  CHECK(!r.cs().pickerOpen());
  CHECK(std::string(r.synth.patch().tables[1].source.data()) == "builtin:basic");
}

TEST(material, picker_rec_goes_to_smp) {
  Rig r(7);
  r.tap(Key::Tab);
  r.tap(Key::C);
  r.tap(Key::K4);
  r.tap(Key::K4);  // ADD
  REQUIRE(r.cs().pickerOpen());
  r.tap(Key::K7);  // REC
  CHECK(r.app.tab() == ui::Tab::Smp);
  CHECK(r.app.smpScreen().page() == ui::SmpScreen::Rec);
}
