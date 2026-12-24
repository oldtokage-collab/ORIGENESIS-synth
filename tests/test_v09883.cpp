// v0.98.8.3 (SPEC 6.7, SPEC 19 #127): tape sets. The note in a file name,
// the ranges split by the roots, the set file (JSON, save / load / list),
// AUTO's folders, the groups' names in the patch (left out of cards), and
// the Tape's screens: TAPESET, EDIT, AUTO, SAVE, MOVE, DEL, LOAD.
#include <chrono>
#include <cmath>
#include <filesystem>
#include <thread>
#include <memory>
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "patch_card.h"
#include "patch_json.h"
#include "patch_meta.h"
#include "sample_edit.h"
#include "synth.h"
#include "tapeset.h"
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
  a.samples[0].resize(24000);
  for (size_t i = 0; i < a.samples[0].size(); ++i)
    a.samples[0][i] = 0.3f * std::sin(2.0f * 3.14159265f * static_cast<float>(hz) * static_cast<float>(i) / 48000.0f);
  REQUIRE(saveSampleWav(path.string(), a));
}

// A data folder: Tapes/flute_C4 / E4 / G4, Tapes/Strings/C3 / C4, a WAV
// without a note, a patch with a Tape on A.
fs::path makeData(const char* name) {
  const fs::path root = fs::path(OG_TEST_TMP_DIR) / name;
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root / "Tapes" / "Strings");
  fs::create_directories(root / "Samples");
  fs::create_directories(root / "Patches");
  tone(root / "Tapes/flute_C4.wav", 261.6);
  tone(root / "Tapes/flute_E4.wav", 329.6);
  tone(root / "Tapes/flute_G4.wav", 392.0);
  tone(root / "Tapes/Strings/C3.wav", 130.8);
  tone(root / "Tapes/Strings/C4.wav", 261.6);
  tone(root / "Tapes/odd.wav", 200.0);
  tone(root / "Samples/REC_001.wav", 220.0);
  Patch p = makeInitPatch();
  p.setName("Tape Test");
  p.channels[0].enabled = true;
  p.channels[0].mode = SynthMode::Tape;
  for (int i = 0; i < modeOps(SynthMode::Tape).layout->count; ++i)
    p.channels[0].params[static_cast<size_t>(i)] = modeOps(SynthMode::Tape).layout->params[i].def;
  CHECK(savePatchFileWithMeta((root / "Patches/01_tape.json").string(), p, PatchMeta{}));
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
    // v0.98.8.6: AUTO looks at the octave on a worker thread first.
    for (int i = 0; i < 2000 && app.channelScreen().octaveChecking(); ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      ms += 5.0;
      app.draw(canvas, ms);
    }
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
  std::vector<int> roots() {
    std::vector<int> r;
    for (int i : cs().zones(0)) r.push_back(synth.patch().samples[static_cast<size_t>(i)].root);
    return r;
  }
};

}  // namespace

TEST(material, tape_note_names) {
  CHECK_EQ(noteFromName("C4"), 60);
  CHECK_EQ(noteFromName("c#4"), 61);
  CHECK_EQ(noteFromName("Db3"), 49);
  CHECK_EQ(noteFromName("cs2"), 37);
  CHECK_EQ(noteFromName("b3"), 59);
  CHECK_EQ(noteFromName("Bb-1"), 10);
  CHECK_EQ(noteFromName("flute_043"), 43);
  CHECK_EQ(noteFromName("flute_C#4"), 61);
  CHECK_EQ(noteFromName("strings-c3"), 48);
  CHECK_EQ(noteFromName("60"), 60);
  CHECK_EQ(noteFromName("REC_001"), -1);  // not note 1
  CHECK_EQ(noteFromName("voice_phrase"), -1);
  CHECK_EQ(noteFromName("H4"), -1);
  std::vector<TapeEntry> t(4);
  t[0].root = 60;
  t[1].root = 48;
  t[2].root = 72;
  t[3].root = 60;  // a second tape on C4 shares its range
  splitTapeRanges(t);
  CHECK_EQ(t[1].low, 0);
  CHECK_EQ(t[1].high, 54);
  CHECK_EQ(t[0].low, 55);
  CHECK_EQ(t[0].high, 66);
  CHECK_EQ(t[3].low, 55);
  CHECK_EQ(t[2].low, 67);
  CHECK_EQ(t[2].high, 127);
}

TEST(material, tape_set_files_and_auto) {
  const fs::path root = makeData("v09883_files");
  TapeSet s;
  s.name = "Flute";
  s.tapes.push_back({"Tapes/flute_C4.wav", 60, 0, 62, 0.0f, 0.0f});
  s.tapes.push_back({"Tapes/flute_E4.wav", 64, 63, 127, -3.0f, 1.5f});
  std::string rel;
  REQUIRE(saveTapeSet(root.string(), s, &rel));
  CHECK(rel == "Tapes/Flute.json");
  TapeSet b;
  REQUIRE(loadTapeSet(root.string(), rel, b));
  CHECK(b.name == "Flute");
  REQUIRE(b.tapes.size() == 2u);
  CHECK(b.tapes[1].source == "Tapes/flute_E4.wav");
  CHECK_EQ(b.tapes[1].root, 64);
  CHECK_EQ(b.tapes[1].low, 63);
  CHECK_NEAR(b.tapes[1].fine, -3.0, 1e-6);
  CHECK_NEAR(b.tapes[1].gainDb, 1.5, 1e-6);
  CHECK(!saveTapeSet(root.string(), TapeSet{"bad name", {}}));
  TapeSet newer;
  CHECK(!tapeSetFromJson(R"({"format": 99, "tapes": []})", newer));
  const auto sets = listTapeSets(root.string());
  REQUIRE(sets.size() == 1u);
  CHECK(sets[0].name == "Flute");
  CHECK_EQ(sets[0].count, 2);
  // AUTO: flute_* (3) and Strings/ (2); odd.wav and Samples/ are left out.
  const auto f = autoTapeFolders(root.string());
  REQUIRE(f.size() == 2u);
  CHECK(f[0].label == "Tapes/Strings/");
  CHECK(f[0].name == "Strings");
  CHECK_EQ(f[0].tapes[0].root, 48);
  CHECK(f[1].label == "Tapes/flute_*");
  CHECK(f[1].name == "flute");
  REQUIRE(f[1].tapes.size() == 3u);
  CHECK_EQ(f[1].tapes[0].root, 60);
  CHECK_EQ(f[1].tapes[0].high, 62);
  CHECK_EQ(f[1].tapes[2].low, 66);
}

TEST(material, group_names_in_patch_not_in_card) {
  Patch p = makeInitPatch();
  CHECK(patchToJson(p).find("sample_groups") == std::string::npos);  // no name: as before
  p.setGroupName(1, "Flute");
  const std::string js = patchToJson(p);
  CHECK(js.find("sample_groups") != std::string::npos);
  Patch b;
  REQUIRE(patchFromJson(js, b).ok);
  CHECK(b.groupName(1) == "Flute");
  CHECK(patchToCompactJson(p).find("Flute") == std::string::npos);  // cards leave it out
}

TEST(material, tape_screens_auto_save_move_del_load) {
  const fs::path root = makeData("v09883_ui");
  Rig r(root.string());
  REQUIRE(r.synth.patch().channels[0].mode == SynthMode::Tape);
  r.tap(Key::Tab);
  r.tap(Key::C);
  r.tap(Key::K4);  // TAPESET: the chooser
  REQUIRE(r.cs().tapeChooserOpen(0));
  r.tap(Key::K4);  // EDIT: group 1's list (empty)
  REQUIRE(r.cs().zoneListOpen(0));
  CHECK(r.cs().zones(0).empty());
  r.tap(Key::K7);  // AUTO
  REQUIRE(r.cs().autoListOpen(0));
  r.tap(Key::X);   // Tapes/flute_*
  r.tap(Key::Enter);
  CHECK(!r.cs().autoListOpen(0));
  CHECK((r.roots() == std::vector<int>{60, 64, 67}));
  CHECK(r.synth.patch().groupName(0) == "flute");
  {
    const auto z = r.cs().zones(0);
    CHECK_EQ(r.synth.patch().samples[static_cast<size_t>(z[0])].highKey, 62);
    CHECK_EQ(r.synth.patch().samples[static_cast<size_t>(z[2])].lowKey, 66);
  }
  // SAVE: the name (the group's) and ENTER.
  r.tap(Key::K8);
  REQUIRE(r.cs().textActive());
  r.tap(Key::Enter);
  CHECK(fs::exists(root / "Tapes/flute.json"));
  // ←→: a tape's ROOT, the ranges follow.
  r.tap(Key::C);  // tape 1: C4 -> C#4
  CHECK((r.roots() == std::vector<int>{61, 64, 67}));
  // MOVE: tape 1 changes places with tape 2.
  r.tap(Key::K6);
  r.tap(Key::X);
  r.tap(Key::K6);  // MOVE off
  CHECK((r.roots() == std::vector<int>{64, 61, 67}));
  // DEL twice.
  r.tap(Key::K5);
  r.tap(Key::K5);
  CHECK_EQ(r.roots().size(), 2u);
  // Back, TAPESET, the saved set (right column), LOAD.
  r.tap(Key::Esc);
  REQUIRE(!r.cs().zoneListOpen(0));
  r.tap(Key::K4);
  REQUIRE(r.cs().tapeChooserOpen(0));
  REQUIRE(r.cs().tapeSets().size() == 1u);
  r.tap(Key::C);   // the saved sets
  r.tap(Key::K8);  // LOAD
  CHECK(!r.cs().tapeChooserOpen(0));
  CHECK((r.roots() == std::vector<int>{60, 64, 67}));  // as saved
  CHECK(r.synth.edited());
  // The patch, saved and read again, keeps the set and its name.
  Patch back;
  REQUIRE(patchFromJson(patchToJson(r.synth.patch()), back).ok);
  CHECK(back.groupName(0) == "flute");
}

// --- v0.98.8.3.1 (SPEC 19 #128) ---------------------------------------------------

TEST(material, auto_folder_names_with_a_prefix) {
  const fs::path root = makeData("v098831_folder");
  fs::create_directories(root / "Tapes" / "MK2 Flute");
  tone(root / "Tapes/MK2 Flute/MK2Flute-C4.wav", 261.6);
  tone(root / "Tapes/MK2 Flute/MK2Flute-A#3.wav", 233.1);
  tone(root / "Tapes/MK2 Flute/MK2Flute-E4.wav", 329.6);
  tone(root / "Tapes/MK2 Flute/notes.wav", 100.0);  // no note: left out
  const auto f = autoTapeFolders(root.string());
  const TapeFolder* mk2 = nullptr;
  for (const TapeFolder& t : f)
    if (t.label == "Tapes/MK2 Flute/") mk2 = &t;
  REQUIRE(mk2 != nullptr);
  CHECK(mk2->name == "MK2_Flute");  // a name SAVE takes
  REQUIRE(mk2->tapes.size() == 3u);
  CHECK_EQ(mk2->tapes[0].root, 58);
  CHECK_EQ(mk2->tapes[2].root, 64);
}

namespace {
// A patch holding kNumSampleSlots - 2 tapes in group 1 (2 sample slots free;
// v0.98.8.6: 46 of 48), Tape on A (and on B too when `bPlaysIt`).
constexpr int kFull = kNumSampleSlots - 2;
fs::path makeFull(const char* name, bool bPlaysIt) {
  const fs::path root = makeData(name);
  Patch p;
  PatchMeta meta;
  CHECK(loadPatchFileWithMeta((root / "Patches/01_tape.json").string(), p, meta).ok);
  for (int i = 0; i < kFull; ++i) {
    p.samples[static_cast<size_t>(i)].set("Tapes/flute_C4.wav");
    p.samples[static_cast<size_t>(i)].root = static_cast<uint8_t>(20 + i * 2);
    p.samples[static_cast<size_t>(i)].group = 0;
  }
  p.setGroupName(0, "Old");
  if (bPlaysIt) p.channels[1] = p.channels[0];
  CHECK(savePatchFileWithMeta((root / "Patches/01_tape.json").string(), p, PatchMeta{}));
  return root;
}
}  // namespace

TEST(material, auto_frees_a_group_no_channel_plays_after_asking) {
  const fs::path root = makeFull("v098831_idle", false);
  Rig r(root.string());
  REQUIRE(r.cs().zones(0).size() == static_cast<size_t>(kFull));
  r.tap(Key::Tab);
  r.tap(Key::C);
  r.tap(Key::K4);  // TAPESET
  r.tap(Key::K5);  // NEW: group 2 (group 1 stays, nobody plays it)
  REQUIRE(r.cs().zoneListOpen(0));
  CHECK_EQ(std::lround(r.synth.patch().channels[0].param("group")), 1);
  r.tap(Key::K7);  // AUTO
  r.tap(Key::X);   // Tapes/flute_* (3): only 2 slots free
  r.tap(Key::Enter);
  REQUIRE(r.cs().replaceAsked());  // asks before group 1 goes
  r.tap(Key::Z);   // another key: no
  CHECK(!r.cs().replaceAsked());
  CHECK(r.cs().zones(0).empty());
  r.tap(Key::Enter);  // AUTO's list is still open: ENTER again
  REQUIRE(r.cs().replaceAsked());
  r.tap(Key::Enter);  // yes
  CHECK(!r.cs().replaceAsked());
  CHECK((r.roots() == std::vector<int>{60, 64, 67}));
  int left = 0;
  for (const SampleSlot& s : r.synth.patch().samples) left += !s.empty() && s.group == 0 ? 1 : 0;
  CHECK_EQ(left, 0);  // group 1 freed
  CHECK(r.synth.patch().groupName(0).empty());
  CHECK(r.synth.patch().groupName(1) == "flute");
}

TEST(material, auto_never_frees_a_group_a_channel_plays) {
  const fs::path root = makeFull("v098831_played", true);  // B plays group 1
  Rig r(root.string());
  r.tap(Key::Tab);
  r.tap(Key::C);
  r.tap(Key::K4);
  r.tap(Key::K5);  // NEW
  r.tap(Key::K7);
  r.tap(Key::X);
  r.tap(Key::Enter);
  CHECK(!r.cs().replaceAsked());  // nothing to free: "does not fit"
  CHECK(r.cs().zones(0).empty());
  CHECK(!r.cs().message().empty());
}

TEST(material, space_plays_the_file_in_the_lists) {
  const fs::path root = makeData("v098831_space");
  Rig r(root.string());
  r.tap(Key::Tab);
  r.tap(Key::C);
  r.tap(Key::K4);
  r.tap(Key::K4);  // EDIT
  r.tap(Key::K7);  // AUTO
  REQUIRE(r.cs().autoListOpen(0));
  CHECK(r.cs().takesSpace(0));
  r.tap(Key::Space);  // the folder's tape nearest C4
  CHECK(r.engine.previewPlaying() != 0u);
  CHECK(r.app.auditionNotes().empty());  // not the audition
  r.tap(Key::X);  // another row: stopped
  CHECK_EQ(r.engine.previewPlaying(), 0u);
  r.tap(Key::Enter);  // flute_*
  r.tap(Key::Space);  // the tape selected in the list
  CHECK(r.engine.previewPlaying() != 0u);
  r.tap(Key::Space);  // again: stopped
  CHECK_EQ(r.engine.previewPlaying(), 0u);
}
