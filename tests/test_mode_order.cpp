// The order the modes are shown in (core/mode_order.h): one table, followed by
// MODE's left / right and knob, the filter of the patch list and the Web Editor
// (web_panel.modes_in_the_order_shown); the numbers in the patches stay.
#include <algorithm>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "core/mode_order.h"
#include "core/patch.h"
#include "file_util.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "knob.h"
#include "modes/mode.h"
#include "patch_json.h"
#include "patch_meta.h"
#include "synth.h"
#include "test.h"

using namespace og;
using ui::Key;

namespace {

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

struct Rig {
  Engine engine;
  ui::Synth synth{engine};
  ui::App app{fonts(), &synth};
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  explicit Rig(const std::string& data = "") {
    engine.prepare(48000.0);
    if (data.empty() || synth.scanData(data) <= 0) synth.useInitPatch();
  }
  void tap(Key k, bool shift = false) {
    std::vector<ui::KeyAction> acts;
    if (shift) in.keyDown(Key::Shift, ms, acts);
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    if (shift) in.keyUp(Key::Shift, ms + 6.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    ms += 30.0;
    app.draw(canvas, ms);
  }
  void toModeRow() {
    while (app.tab() != ui::Tab::A) tap(Key::Tab);
    if (app.channelScreen().state(0).focus != ui::ChannelScreen::Focus::Body) tap(Key::C);
  }
  const ChannelPatch& a() const { return synth.patch().channels[0]; }
  float knob() { return app.channelScreen().rowKnob(0, app.channelScreen().rows(0)[0]).norm; }
};

}  // namespace

TEST(mode_order, every_mode_once_in_the_decided_order) {
  // The author's order (2026-12-24). A new mode: put it into kModeOrder and here.
  const std::vector<std::string> want = {"VA",    "FM",    "WT",      "ADD",  "VEC",  "WEST", "MODAL",
                                         "GRAND", "VOICE", "VOCODER", "SAMP", "TAPE", "GRAN", "IMG"};
  std::vector<std::string> got;
  std::set<int> numbers;
  for (const SynthMode m : kModeOrder) {
    CHECK(isValidSynthMode(static_cast<int>(m)));
    CHECK_EQ(modePlace(m), static_cast<int>(got.size()));
    got.push_back(ui::modeShortName(m));
    numbers.insert(static_cast<int>(m));
  }
  CHECK(got == want);
  CHECK_EQ(static_cast<int>(numbers.size()), kSynthModeCount);  // none forgotten, none twice
  CHECK_EQ(modePlace(static_cast<SynthMode>(kSynthModeCount)), kSynthModeCount);
  // The stored numbers and names are what they were.
  const char* const stored[] = {"va",    "fm",     "wavetable", "additive", "granular", "sampler", "tape",
                                "imagesynth", "voice", "vector",    "west",     "modal",    "vocoder", "grand"};
  REQUIRE(sizeof(stored) / sizeof(stored[0]) == static_cast<size_t>(kSynthModeCount));
  for (int m = 0; m < kSynthModeCount; ++m) CHECK(std::string(synthModeName(static_cast<SynthMode>(m))) == stored[m]);
}

TEST(mode_order, left_right_and_the_knob_follow_it) {
  Rig r;
  r.toModeRow();
  REQUIRE(r.a().enabled && r.a().mode == SynthMode::VA);
  const std::string before = patchToJson(r.synth.patch());
  const float n = static_cast<float>(kSynthModeCount);
  for (int i = 0; i < kSynthModeCount; ++i) {
    CHECK(r.a().enabled && r.a().mode == kModeOrder[static_cast<size_t>(i)]);
    CHECK_NEAR(r.knob(), static_cast<float>(i + 1) / n, 1e-5);
    r.tap(Key::C);
  }
  CHECK(r.a().mode == kModeOrder.back());  // the end stops
  for (int i = kSynthModeCount - 2; i >= 0; --i) {
    r.tap(Key::Z);
    CHECK(r.a().enabled && r.a().mode == kModeOrder[static_cast<size_t>(i)]);
  }
  // All the way there and back, past GRAND's amp and the tilt routes: nothing is left behind.
  CHECK(patchToJson(r.synth.patch()) == before);
  r.tap(Key::Z);
  CHECK(!r.a().enabled);  // OFF is before the first
  CHECK_NEAR(r.knob(), 0.0, 1e-6);
  r.tap(Key::Z);
  CHECK(!r.a().enabled);
  r.tap(Key::C);
  CHECK(r.a().enabled && r.a().mode == kModeOrder.front());
}

TEST(mode_order, the_way_to_a_mode_does_not_matter) {
  // Stepping to a mode past the others gives what choosing it at once gives.
  for (const SynthMode m : kModeOrder) {
    Rig steps, once;
    steps.toModeRow();
    while (steps.a().mode != m) steps.tap(Key::C);
    once.synth.setChannelMode(0, true, m);
    const ChannelPatch &a = steps.a(), &b = once.a();
    CHECK(a.params == b.params);
    CHECK_EQ(a.amp.velSens, b.amp.velSens);
    CHECK_EQ(a.amp.env.numPoints, b.amp.env.numPoints);
    CHECK_EQ(a.amp.env.points[1].time, b.amp.env.points[1].time);
  }
}

TEST(mode_order, the_patch_filter_follows_it) {
  const fs::path d = fs::path(OG_TEST_TMP_DIR) / "mode_order_filter";
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d / "Patches");
  // One patch per mode but one (GRANULAR), in files sorted another way.
  for (int m = 0; m < kSynthModeCount; ++m) {
    if (static_cast<SynthMode>(m) == SynthMode::Granular) continue;
    Patch p = makeInitPatch();
    p.setName(synthModeName(static_cast<SynthMode>(m)));
    p.channels[0].setMode(static_cast<SynthMode>(m));
    PatchMeta meta;
    meta.id = "mode-order-" + std::to_string(m);
    CHECK(savePatchFileWithMeta((d / "Patches" / (std::to_string(m) + ".json")).string(), p, meta));
  }
  Rig r(d.string());
  while (r.app.tab() != ui::Tab::Patch) r.tap(Key::Tab);
  r.tap(Key::K4);  // FILTER: the chips, MODE first
  const ui::PatchScreen& ps = r.app.patchScreen();
  CHECK_EQ(ps.state().filters.mode, -1);
  for (const SynthMode m : kModeOrder) {
    if (m == SynthMode::Granular) continue;  // no patch has it: not offered
    r.tap(Key::Enter);
    CHECK_EQ(ps.state().filters.mode, static_cast<int>(m));
    CHECK_EQ(static_cast<int>(ps.visible().size()), 1);
  }
  r.tap(Key::Enter);  // round to "any"
  CHECK_EQ(ps.state().filters.mode, -1);
  r.tap(Key::Enter, true);  // Shift: backwards
  CHECK_EQ(ps.state().filters.mode, static_cast<int>(SynthMode::ImageSynth));
}
