// v0.98.11.3 (UI_SPEC 7.8): TAPESET's left column, this patch's groups:
// MOVE reorders the groups (tapes, names and every channel's GROUP follow,
// so the sound stays), CLEAR empties a group (the tape files stay; asked
// first when a channel plays it). The right column's DEL is unchanged.
#include <chrono>
#include <cmath>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "modes/mode.h"
#include "patch_json.h"
#include "patch_meta.h"
#include "sample_edit.h"
#include "synth.h"
#include "test.h"
#include "wav.h"

using namespace og;
using og::ui::Key;

namespace {

constexpr double kSr = 48000.0;
namespace fs = std::filesystem;

void tone(const fs::path& path, double hz) {
  AudioData a;
  a.channels = 1;
  a.sampleRate = kSr;
  a.samples.resize(1);
  a.samples[0].resize(12000);
  for (size_t i = 0; i < a.samples[0].size(); ++i)
    a.samples[0][i] = 0.3f * std::sin(2.0f * 3.14159265f * static_cast<float>(hz) * static_cast<float>(i) / 48000.0f);
  REQUIRE(saveSampleWav(path.string(), a));
}

void setMode(ChannelPatch& c, SynthMode m) {
  c.enabled = true;
  c.mode = m;
  const ParamLayout* l = modeOps(m).layout;
  for (int i = 0; i < l->count; ++i) c.params[static_cast<size_t>(i)] = l->params[i].def;
}

void setP(ChannelPatch& c, const char* key, float v) {
  const ParamLayout* l = modeOps(c.mode).layout;
  for (int i = 0; i < l->count; ++i)
    if (std::string(l->params[i].key) == key) c.params[static_cast<size_t>(i)] = v;
}

void slot(Patch& p, int i, const char* src, int root, int group) {
  SampleSlot& s = p.samples[static_cast<size_t>(i)];
  s.set(src);
  s.root = static_cast<uint8_t>(root);
  s.group = static_cast<uint8_t>(group);
}

// Group 1 "flute" (A plays it), 2 "str" (B), 3 "odd" (nobody), 4 "bell"
// (C, Granular with SOURCE sample, SAMPLE = its slot 5).
fs::path makeData(const char* name) {
  const fs::path root = fs::path(OG_TEST_TMP_DIR) / name;
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root / "Tapes");
  fs::create_directories(root / "Patches");
  for (const char* f : {"flute_C4", "flute_E4", "str_C3", "odd", "bell_C5"}) tone(root / "Tapes" / (std::string(f) + ".wav"), 220.0);
  Patch p = makeInitPatch();
  p.setName("Groups");
  setMode(p.channels[0], SynthMode::Tape);
  setP(p.channels[0], "group", 0.0f);
  setMode(p.channels[1], SynthMode::Tape);
  setP(p.channels[1], "group", 1.0f);
  setMode(p.channels[2], SynthMode::Granular);
  setP(p.channels[2], "source", 0.0f);
  setP(p.channels[2], "sample", 5.0f);
  slot(p, 0, "Tapes/flute_C4.wav", 60, 0);
  slot(p, 1, "Tapes/flute_E4.wav", 64, 0);
  slot(p, 2, "Tapes/str_C3.wav", 48, 1);
  slot(p, 3, "Tapes/odd.wav", 60, 2);
  slot(p, 4, "Tapes/bell_C5.wav", 72, 3);
  p.setGroupName(0, "flute");
  p.setGroupName(1, "str");
  p.setGroupName(2, "odd");
  p.setGroupName(3, "bell");
  CHECK(savePatchFileWithMeta((root / "Patches/01_groups.json").string(), p, PatchMeta{}));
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
  void step() {
    std::vector<float> l(128), r(128);
    for (int i = 0; i < 6; ++i) engine.process(l.data(), r.data(), 128);
    ms += 30.0;
    app.draw(canvas, ms);
  }
  void tap(Key k, int times = 1) {
    for (int t = 0; t < times; ++t) {
      std::vector<ui::KeyAction> acts;
      in.keyDown(k, ms, acts);
      in.keyUp(k, ms + 5.0, acts);
      for (const auto& a : acts) app.handle(a, ms);
      step();
    }
  }
  ui::ChannelScreen& cs() { return app.channelScreen(); }
  const Patch& p() { return synth.patch(); }
  int group(int ch) { return static_cast<int>(std::lround(p().channels[static_cast<size_t>(ch)].param("group"))); }
  int slotGroup(int i) { return p().samples[static_cast<size_t>(i)].group; }
  bool slotEmpty(int i) { return p().samples[static_cast<size_t>(i)].empty(); }
  void openChooser() {
    tap(Key::Tab);
    tap(Key::C);
    tap(Key::K4);  // TAPESET
    REQUIRE(cs().tapeChooserOpen(0));
  }
};

}  // namespace

TEST(material, tapeset_move_groups_channels_follow) {
  const fs::path root = makeData("v098113_move");
  Rig r(root.string());
  r.openChooser();
  r.tap(Key::X);   // row 2: "str", B plays it
  r.tap(Key::K6);  // MOVE
  CHECK(r.cs().state(0).groupMove);
  r.tap(Key::X);   // 2 <-> 3
  CHECK_EQ(r.cs().state(0).chooserRow[0], 2);
  CHECK_EQ(r.slotGroup(2), 2);  // str's tape
  CHECK_EQ(r.slotGroup(3), 1);  // odd's tape
  CHECK(r.p().groupName(2) == "str");
  CHECK(r.p().groupName(1) == "odd");
  CHECK_EQ(r.group(1), 2);      // B follows
  CHECK_EQ(r.group(0), 0);      // A untouched
  r.tap(Key::Esc);                // ends MOVE, the chooser stays
  CHECK(!r.cs().state(0).groupMove);
  CHECK(r.cs().tapeChooserOpen(0));
  r.tap(Key::X);                  // no MOVE: only the row
  CHECK_EQ(r.slotGroup(2), 2);
  CHECK_EQ(r.cs().state(0).chooserRow[0], 3);

  // A's own group moves: row 1 down to 2, with A's GROUP; B's 3 stays.
  r.tap(Key::F, 3);               // up to row 1 (F: up)
  CHECK_EQ(r.cs().state(0).chooserRow[0], 0);
  r.tap(Key::K6);
  r.tap(Key::X);
  CHECK_EQ(r.group(0), 1);
  CHECK_EQ(r.slotGroup(0), 1);
  CHECK_EQ(r.slotGroup(1), 1);
  CHECK(r.p().groupName(1) == "flute");
  CHECK_EQ(r.slotGroup(3), 0);   // odd moved up
  CHECK(r.p().groupName(0) == "odd");
  CHECK_EQ(r.group(1), 2);
  r.tap(Key::Enter);              // ENTER also ends MOVE (does not play)
  CHECK(!r.cs().state(0).groupMove);
  CHECK(r.cs().tapeChooserOpen(0));
  // The Granular channel's slot number does not change (slots stay put).
  CHECK_EQ(static_cast<int>(std::lround(r.p().channels[2].param("sample"))), 5);
  CHECK_EQ(r.slotGroup(4), 3);

  // Saved and read back: the same order (the JSON format is unchanged).
  Patch b;
  REQUIRE(patchFromJson(patchToJson(r.p()), b).ok);
  CHECK(b.groupName(1) == "flute");
  CHECK_EQ(b.samples[0].group, 1);
  CHECK_EQ(static_cast<int>(std::lround(b.channels[0].param("group"))), 1);
}

TEST(material, tapeset_clear_group) {
  const fs::path root = makeData("v098113_clear");
  Rig r(root.string());
  r.openChooser();
  // Group 3 "odd": nobody plays it, so one press empties it.
  r.tap(Key::X, 2);
  r.tap(Key::K7);  // CLEAR
  CHECK(r.slotEmpty(3));
  CHECK(r.p().groupName(2).empty());
  CHECK(fs::exists(root / "Tapes/odd.wav"));  // the file stays
  CHECK(r.cs().message().find('3') != std::string::npos);

  // Group 2 "str": B plays it, so the first press asks.
  r.tap(Key::F);
  r.tap(Key::K7);
  CHECK(!r.slotEmpty(2));
  CHECK_EQ(r.cs().state(0).groupClear, 1);
  CHECK(r.cs().message().find('B') != std::string::npos);
  r.tap(Key::X);   // another key: asked no more
  CHECK_EQ(r.cs().state(0).groupClear, -1);
  r.tap(Key::F);
  r.tap(Key::Del);  // DEL on the left column is CLEAR
  CHECK(!r.slotEmpty(2));
  r.tap(Key::Del);
  CHECK(r.slotEmpty(2));
  CHECK(r.p().groupName(1).empty());
  CHECK_EQ(r.group(1), 1);         // B keeps its GROUP (now silent)
  CHECK(r.cs().message().find('B') != std::string::npos);
  CHECK(fs::exists(root / "Tapes/str_C3.wav"));

  // Group 4 "bell": the Granular channel C plays its slot.
  r.tap(Key::X, 2);
  r.tap(Key::K7);
  CHECK(!r.slotEmpty(4));
  CHECK(r.cs().message().find('C') != std::string::npos);
  r.tap(Key::K7);
  CHECK(r.slotEmpty(4));

  // An empty group: nothing to clear.
  r.tap(Key::K7);
  CHECK_EQ(r.cs().state(0).groupClear, -1);
  // A's group 1 untouched throughout.
  CHECK(!r.slotEmpty(0));
  CHECK(r.p().groupName(0) == "flute");
}

TEST(material, tapeset_soft_keys_by_column) {
  const fs::path root = makeData("v098113_keys");
  Rig r(root.string());
  r.openChooser();
  auto k = r.cs().softKeys(0);
  CHECK(k[2].label == "MOVE");
  CHECK(k[3].label == "CLEAR");
  r.tap(Key::C);  // right column: the saved sets, as before
  k = r.cs().softKeys(0);
  CHECK(k[2].label.empty());
  CHECK(k[3].label == "DEL");
  r.tap(Key::K6);  // no MOVE here
  CHECK(!r.cs().state(0).groupMove);
}
