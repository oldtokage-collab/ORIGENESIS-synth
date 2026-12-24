// v0.99.29 (pre-v1.0 audit): the user's data is not lost or written over.
// Every test here fails on v0.99.28 and uses only what v0.99.28 already had,
// so the same file shows the fault before the fix and its absence after.
//   R1  undo of a random patch, then SAVE, wrote into another patch's file
//   R2  undo threw unsaved edits away without asking; the history outlived a load
//   R3  a command the page was told had failed ("busy") ran later all the same
//   R4  the Web named patches only by their number in an old list
//   R6  an interrupted factory reset removed files it could not back up
//   R7  a value of the wrong type in a small JSON file threw
//   R8  PLAY had no value for the VOCODER (and read past its table)
//   R10 undo kept a drawn wave under the restored patch's file name
//   R11 a kept loop that could not be moved was thrown away
//   S1  the settings were written at every step of a knob
//   S2  a failed picture save removed the picture it was to replace
//   S3  unreadable settings were written over although no backup was made
//   S4  the hidden patch replaced unsaved edits for good
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "core/resources.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "i18n.h"
#include "input/input.h"
#include "modes/vocoder.h"
#include "paint_image.h"
#include "patch_json.h"
#include "patch_meta.h"
#include "recovery.h"
#include "reset.h"
#include "response_json.h"
#include "settings.h"
#include "synth.h"
#include "test.h"
#include "wav.h"
#include "web_security.h"
#include "web_server.h"

namespace {

namespace fs = std::filesystem;
using json = nlohmann::json;
using namespace og;
using og::ui::App;
using og::ui::Canvas;
using og::ui::ChannelScreen;
using og::ui::Key;
using og::ui::KeyAction;
using og::ui::Synth;
using og::ui::Tab;

ui::Fonts& testFonts() {
  static ui::Fonts f;
  static bool loaded = false;
  if (!loaded) {
    loaded = true;
    f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts");
  }
  return f;
}

std::string langDir() { return std::string(OG_SOURCE_DIR) + "/lang"; }

fs::path freshDir(const char* tag) {
  static int seq = 0;
  const fs::path p = fs::path(OG_TEST_TMP_DIR) / ("v09929_" + std::string(tag) + "_" + std::to_string(++seq));
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p, ec);
  return p;
}

void writeRaw(const fs::path& p, const std::string& text) {
  std::error_code ec;
  fs::create_directories(p.parent_path(), ec);
  std::ofstream f(p, std::ios::binary);
  f << text;
}

std::string readRaw(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  std::ostringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

std::string nameInFile(const fs::path& p) {
  Patch patch;
  PatchMeta m;
  return loadPatchFileWithMeta(p.string(), patch, m).ok ? std::string(patch.name.data()) : std::string("(unreadable)");
}

// A data folder with one user patch per name, all in Patches/.
struct Data {
  fs::path root;
  Engine engine;
  Synth synth{engine};
  explicit Data(const char* tag, const std::vector<std::string>& names) : root(freshDir(tag)) {
    for (const char* d : {"Patches", "Samples", "Tapes", "Tables", "Images", "Cards"}) fs::create_directories(root / d);
    engine.prepare(48000.0, 256);
    synth.setBackgroundEdits(false);
    synth.setSettingsDir(root.string());
    synth.scanData(root.string());
    for (const std::string& n : names) saveAs(n);
    if (!names.empty()) synth.selectPatch(0);
  }
  bool saveAs(const std::string& name) {
    synth.useInitPatch();
    return saveCurrentAs(name);
  }
  bool saveCurrentAs(const std::string& name) {
    Synth::SaveRequest r;
    r.name = name;
    std::string err;
    bool exists = false;
    return synth.savePatch(r, false, &err, &exists);
  }
  bool overwrite(const std::string& name) {
    Synth::SaveRequest r;
    r.name = name;
    r.overwrite = true;
    std::string err;
    bool exists = false;
    return synth.savePatch(r, false, &err, &exists);
  }
  int indexOf(const std::string& file) const {
    const auto& lib = synth.library();
    for (size_t i = 0; i < lib.size(); ++i)
      if (fs::path(lib[i].file).filename().string() == file) return static_cast<int>(i);
    return -1;
  }
  void edit() { synth.setPatchGainDb(synth.patch().gainDb > 0.0f ? -4.5f : 4.5f); }
};

void press(App& app, Key k, double ms, uint8_t mods = 0) {
  app.handle(KeyAction{KeyAction::Press, k, mods, ms}, ms);
  app.handle(KeyAction{KeyAction::Release, k, mods, ms + 10.0}, ms + 10.0);
}

struct AppRig {
  Data& d;
  App app;
  Canvas canvas;
  double t = 100.0;
  explicit AppRig(Data& data) : d(data), app(testFonts(), &data.synth) {
    ui::setLanguage(langDir(), "en");
    draw();
  }
  void draw() { app.draw(canvas, t += 20.0, true); }
  void tap(Key k, int times = 1, uint8_t mods = 0) {
    for (int i = 0; i < times; ++i) {
      press(app, k, t += 50.0, mods);
      draw();
    }
  }
  bool toTab(Tab target) {
    for (int i = 0; i < 16 && app.tab() != target; ++i) tap(Key::Tab);
    return app.tab() == target;
  }
};

}  // namespace

// --- R1 ---------------------------------------------------------------------------

TEST(v09929, r1_undo_then_overwrite_goes_into_the_patchs_own_file) {
  Data d("r1", {"Bravo", "Delta"});
  d.synth.selectPatch(d.indexOf("delta.json"));
  CHECK(d.synth.patchName() == "Delta");
  d.synth.generateRandomPatch(11);
  // The random patch is saved under a name that sorts first: every number of
  // the list moves by one.
  REQUIRE(d.saveCurrentAs("Alpha"));
  REQUIRE(d.synth.undoRandomPatch());
  CHECK(d.synth.patchName() == "Delta");
  CHECK(fs::path(d.synth.patchFile()).filename().string() == "delta.json");
  d.edit();
  REQUIRE(d.overwrite("Delta"));
  CHECK(nameInFile(d.root / "Patches/bravo.json") == "Bravo");
  CHECK(nameInFile(d.root / "Patches/delta.json") == "Delta");
}

TEST(v09929, r1_undo_to_a_patch_whose_file_is_gone_is_a_new_patch) {
  Data d("r1_gone", {"Bravo", "Delta"});
  d.synth.selectPatch(d.indexOf("delta.json"));
  d.synth.generateRandomPatch(12);
  bool factory = false;
  std::string err;
  REQUIRE(d.synth.deletePatch(d.indexOf("delta.json"), &factory, &err));
  REQUIRE(d.synth.undoRandomPatch());
  CHECK(d.synth.patchName() == "Delta");
  CHECK_EQ(d.synth.patchIndex(), -1);  // SAVE asks for a name
  CHECK(d.synth.edited());             // it is in no file
  CHECK(nameInFile(d.root / "Patches/bravo.json") == "Bravo");
}

TEST(v09929, r1_undo_after_the_file_was_saved_again) {
  // CH RANDOM, SAVE into the same file, undo: the file no longer holds what
  // is shown, so it is unsaved.
  Data d("r1_resaved", {"Bravo"});
  REQUIRE(d.synth.randomizeChannel(1, false, 5).ok);
  REQUIRE(d.overwrite("Bravo"));
  CHECK(!d.synth.edited());
  REQUIRE(d.synth.undoRandomPatch());
  CHECK_EQ(d.synth.patchIndex(), 0);
  CHECK(d.synth.edited());
}

// --- R2 ---------------------------------------------------------------------------

TEST(v09929, r2_loading_another_patch_ends_the_history) {
  Data d("r2", {"Alpha", "Bravo"});
  d.synth.generateRandomPatch(21);
  CHECK_EQ(d.synth.randomHistoryCount(), 1);
  d.synth.selectPatch(1);
  CHECK_EQ(d.synth.randomHistoryCount(), 0);
  d.synth.generateRandomPatch(22);
  REQUIRE(d.synth.requestPatch(0));
  d.synth.waitLoad();
  CHECK(d.synth.patchName() == "Alpha");
  CHECK_EQ(d.synth.randomHistoryCount(), 0);
  d.synth.generateRandomPatch(23);
  d.synth.newPatch();
  CHECK_EQ(d.synth.randomHistoryCount(), 0);
  d.synth.generateRandomPatch(24);
  d.synth.setPatchFromCard(makeInitPatch(), PatchMeta{});
  CHECK_EQ(d.synth.randomHistoryCount(), 0);
  // Saving the random patch does not end it.
  d.synth.selectPatch(0);
  d.synth.generateRandomPatch(25);
  REQUIRE(d.saveCurrentAs("Zulu"));
  CHECK_EQ(d.synth.randomHistoryCount(), 1);
}

TEST(v09929, r2_patch_menu_asks_before_undo_drops_edits) {
  Data d("r2_menu", {"Alpha"});
  AppRig r(d);
  REQUIRE(r.toTab(Tab::Patch));
  d.synth.generateRandomPatch(31);
  const std::string rand = d.synth.patchName();
  d.edit();
  auto menuUndo = [&] {
    r.tap(Key::K7);     // MENU
    r.tap(Key::X, 4);   // PREV RAND
    r.tap(Key::Enter);
  };
  menuUndo();
  CHECK(r.app.patchScreen().confirming());
  CHECK(d.synth.patchName() == rand);
  r.tap(Key::Esc);  // no
  CHECK(d.synth.patchName() == rand);
  CHECK(d.synth.edited());
  CHECK_EQ(d.synth.randomHistoryCount(), 1);
  menuUndo();
  r.tap(Key::Enter);  // yes
  CHECK(!r.app.patchScreen().confirming());
  CHECK(d.synth.patchName() == "Alpha");
  // Nothing unsaved: no question.
  d.synth.generateRandomPatch(32);
  menuUndo();
  CHECK(!r.app.patchScreen().confirming());
  CHECK(d.synth.patchName() == "Alpha");
}

TEST(v09929, r2_channel_undo_asks_and_says_the_whole_patch) {
  Data d("r2_ch", {"Alpha"});
  AppRig r(d);
  REQUIRE(r.toTab(Tab::A));
  r.tap(Key::F);  // up from SOURCE: AMP
  REQUIRE(r.app.channelScreen().state(0).page == 3);
  r.tap(Key::Enter);
  const auto rows = r.app.channelScreen().rows(0);
  const auto it = std::find_if(rows.begin(), rows.end(), [](const ChannelScreen::Row& x) { return x.kind == ChannelScreen::Row::Random; });
  REQUIRE(it != rows.end());
  r.tap(Key::X, static_cast<int>(it - rows.begin()));
  r.tap(Key::Enter);  // SAME MODE
  CHECK_EQ(d.synth.randomHistoryCount(), 1);
  CHECK(d.synth.edited());
  d.synth.setAmpParam(1, 0, 0.25f);  // another channel is edited since
  r.tap(Key::C, 2);  // UNDO
  CHECK_EQ(r.app.channelScreen().state(0).randChoice, 2);
  r.tap(Key::Enter);
  CHECK(r.app.channelScreen().questionOpen());
  CHECK_EQ(d.synth.randomHistoryCount(), 1);
  r.tap(Key::Esc);
  CHECK(!r.app.channelScreen().questionOpen());
  CHECK_EQ(d.synth.randomHistoryCount(), 1);
  r.tap(Key::Enter);
  r.tap(Key::Enter);
  CHECK_EQ(d.synth.randomHistoryCount(), 0);
  CHECK(!d.synth.edited());
  // Every language says that the whole patch comes back.
  const std::pair<const char*, const char*> word[] = {
      {"en", "whole patch"}, {"ja", "パッチ全体"}, {"zh-Hans", "整个音色"}, {"zh-Hant", "整個音色"}};
  for (const auto& w : word) {
    ui::setLanguage(langDir(), w.first);
    CHECK(ui::tr("ch.undo_confirm").find(w.second) != std::string::npos);
    CHECK(ui::tr("ch.rand_undone").find(w.second) != std::string::npos);
  }
  ui::setLanguage(langDir(), "en");
}

// --- S4 ---------------------------------------------------------------------------

TEST(v09929, s4_hidden_patch_keeps_unsaved_edits_in_the_history) {
  Data d("s4", {"Alpha"});
  AppRig r(d);
  d.edit();
  const float gain = d.synth.patch().gainDb;
  r.tap(Key::Tab, 1, ui::ModShift);
  REQUIRE(r.app.tab() == Tab::Set);
  r.tap(Key::F);  // INFO
  r.tap(Key::Enter);
  for (Key k : {Key::F, Key::F, Key::X, Key::X, Key::Z, Key::C, Key::Z, Key::C, Key::B, Key::A}) r.tap(k);
  REQUIRE(d.synth.patchName() != "Alpha");
  CHECK_EQ(d.synth.randomHistoryCount(), 1);
  REQUIRE(d.synth.undoRandomPatch());
  CHECK(d.synth.patchName() == "Alpha");
  CHECK(d.synth.edited());
  CHECK_NEAR(d.synth.patch().gainDb, gain, 1e-6);
  CHECK_EQ(d.synth.patchIndex(), 0);
}

// --- R10 --------------------------------------------------------------------------

namespace {

std::vector<float> saw() {
  std::vector<float> v(2048);
  for (size_t i = 0; i < v.size(); ++i) v[i] = static_cast<float>(i) / 1024.0f - 1.0f;
  return v;
}

std::shared_ptr<MipWave> pulseWave() {
  std::vector<float> v(2048);
  for (size_t i = 0; i < v.size(); ++i) v[i] = i < 40 ? 1.0f : -0.02f;
  auto w = std::make_shared<MipWave>();
  w->build(v.data());
  return w;
}

}  // namespace

TEST(v09929, r10_undo_brings_the_waves_file_back) {
  Data d("r10", {"Alpha"});
  REQUIRE(writeWavMono((d.root / "Tables/a.wav").string(), saw(), 48000, WavFormat::Pcm24));
  std::vector<float> l(256), r(256);
  auto run = [&](int n) {
    for (int i = 0; i < n; ++i) d.engine.process(l.data(), r.data(), 256);
    d.synth.collect();
  };
  d.synth.setWaveSlot(0, "Tables/a.wav");
  run(40);
  REQUIRE(d.synth.resources()->waves[0] != nullptr);
  const float ref = d.synth.resources()->waves[0]->level(0)[100];
  REQUIRE(d.synth.randomizeChannel(1, true, 77).ok);
  run(40);
  d.synth.setWaveSlotMemory(0, "Tables/web_wave_1.wav", pulseWave());
  run(4);
  CHECK(std::abs(d.synth.resources()->waves[0]->level(0)[100] - ref) > 0.1f);  // the drawn one sounds
  REQUIRE(d.synth.undoRandomPatch());
  run(60);
  CHECK(std::string(d.synth.patch().waves[0].source.data()) == "Tables/a.wav");
  REQUIRE(d.synth.resources()->waves[0] != nullptr);
  CHECK_NEAR(d.synth.resources()->waves[0]->level(0)[100], ref, 1e-6);
}

TEST(v09929, r10_undo_brings_the_pictures_file_back) {
  Data d("r10_img", {"Alpha"});
  auto grid = [](float v) {
    ImageData img;
    img.width = img.height = 8;
    img.channels = 3;
    img.pixels.assign(8 * 8 * 3, v);
    auto g = std::make_shared<ImageGrid>();
    g->build(img);
    return std::shared_ptr<const ImageGrid>(g);
  };
  std::vector<float> l(256), r(256);
  auto run = [&](int n) {
    for (int i = 0; i < n; ++i) d.engine.process(l.data(), r.data(), 256);
    d.synth.collect();
  };
  // Slot 1 has a file that does not exist: nothing to sound. What is painted
  // after CH RANDOM must not come back under that name.
  ImageSlot slot;
  slot.set("Images/none.png");
  d.synth.setImageSlot(0, slot);
  run(20);
  CHECK(d.synth.slotImage(0, false) == nullptr);
  REQUIRE(d.synth.randomizeChannel(1, true, 78).ok);
  run(20);
  d.synth.setImageSlotMemory(0, grid(0.9f), grid(0.9f), DevelopSettings{}, {8, 8});
  d.synth.commitImageSlot(0, "Images/paint_001.png");
  run(4);
  CHECK(d.synth.slotImage(0, false) != nullptr);
  REQUIRE(d.synth.undoRandomPatch());
  run(40);
  CHECK(std::string(d.synth.patch().images[0].source.data()) == "Images/none.png");
  CHECK(d.synth.slotImage(0, false) == nullptr);
}

// --- R6 ---------------------------------------------------------------------------

namespace {

// A factory reset cut off by a power loss while Patches/ was still to be
// swapped; `blocked`: the backup folder cannot take Patches/ (a file is in its place).
fs::path interruptedReset(const char* tag, bool blocked) {
  const fs::path data = freshDir(tag);
  writeRaw(data / "Patches/01_fac.json", "{\"factory\":1}");
  writeRaw(data / "Patches/MyBest.json", "{\"mine\":1}");
  writeRaw(data / "Patterns/1.json", "{\"pattern\":1}");
  writeRaw(data / ".factory_stage/Patches/01_fac.json", "{\"factory\":1}");
  writeRaw(data / ".reset_in_progress", "{\"format\":1,\"backup\":\"Backup/reset_20261205_1200/\"}\n");
  fs::create_directories(data / "Backup/reset_20261205_1200");
  if (blocked) writeRaw(data / "Backup/reset_20261205_1200/Patches", "in the way");
  return data;
}

int copiesOf(const fs::path& data, const std::string& name) {
  int n = 0;
  for (const auto& e : fs::recursive_directory_iterator(data))
    if (e.is_regular_file() && e.path().filename().string() == name) ++n;
  return n;
}

}  // namespace

TEST(v09929, r6_what_cannot_be_backed_up_stays_and_is_tried_again) {
  const fs::path data = interruptedReset("r6", true);
  const InterruptedResetResult first = recoverInterruptedReset(data.string());
  CHECK(!first.recovered);
  CHECK_EQ(copiesOf(data, "MyBest.json"), 1);
  CHECK(readRaw(data / "Patches/MyBest.json") == "{\"mine\":1}");
  CHECK(readRaw(data / "Patches/01_fac.json") == "{\"factory\":1}");
  CHECK(fs::exists(data / ".reset_in_progress"));  // the next start tries again
  CHECK(fs::exists(data / ".factory_stage/Patches/01_fac.json"));
  // The way is free again: finished now.
  fs::remove(data / "Backup/reset_20261205_1200/Patches");
  const InterruptedResetResult second = recoverInterruptedReset(data.string());
  CHECK(second.recovered);
  CHECK(readRaw(data / "Backup/reset_20261205_1200/Patches/MyBest.json") == "{\"mine\":1}");
  CHECK(!fs::exists(data / "Patches/MyBest.json"));
  CHECK(fs::exists(data / "Patches/01_fac.json"));
  CHECK(!fs::exists(data / ".reset_in_progress"));
  CHECK(!fs::exists(data / ".factory_stage"));
}

TEST(v09929, r6_settings_made_since_are_kept) {
  // The first try ended after settings.json had gone to the backup; the
  // settings the program wrote since are not thrown away by the next one.
  const fs::path data = interruptedReset("r6_settings", false);
  writeRaw(data / ".factory_stage/settings.json", settingsToJson(Settings{}));
  writeRaw(data / "Backup/reset_20261205_1200/settings.json", "{\"old\":1}");
  writeRaw(data / "settings.json", "{\"since\":1}");
  CHECK(recoverInterruptedReset(data.string()).recovered);
  bool kept = false;
  for (const auto& e : fs::directory_iterator(data / "Backup/reset_20261205_1200"))
    if (e.is_regular_file() && readRaw(e.path()) == "{\"since\":1}") kept = true;
  CHECK(kept);
}

// --- R7 ---------------------------------------------------------------------------

TEST(v09929, r7_wrong_types_in_recovery_json_are_no_recovery) {
  const fs::path data = freshDir("r7_rec");
  const json good = {{"format", kRecoveryFormat}, {"saved_at", 1700000000}, {"patch", true},       {"patch_name", "Kept"},
                     {"source_file", "a.json"},    {"factory", false},       {"loop", true},        {"loop_seconds", 1.5}};
  Patch p = makeInitPatch();
  p.setName("Kept");
  fs::create_directories(data / "Cache/recovery");
  REQUIRE(savePatchFileWithMeta((data / "Cache/recovery/patch.json").string(), p, PatchMeta{}));
  const json bad[] = {json("text"), json(1.5), json(true), json(nullptr), json::array({1}), json{{"a", 1}}, json(1e300)};
  int threw = 0;
  for (auto it = good.begin(); it != good.end(); ++it) {
    for (const json& b : bad) {
      json j = good;
      j[it.key()] = b;
      writeRaw(data / "Cache/recovery/recovery.json", j.dump());
      try {
        RecoveryInfo info;
        readRecovery(data.string(), info);
      } catch (...) {
        ++threw;
      }
    }
  }
  CHECK_EQ(threw, 0);
  // The right one still reads.
  writeRaw(data / "Cache/recovery/recovery.json", good.dump());
  RecoveryInfo info;
  CHECK(readRecovery(data.string(), info));
  CHECK(info.patchName == "Kept");
}

TEST(v09929, r7_wrong_types_in_web_sessions_are_skipped) {
  const fs::path data = freshDir("r7_web");
  const std::string file = (data / "web_sessions.json").string();
  const std::string hash(64, 'a');
  const json good = {{"id", "abc"}, {"token_hash", hash}, {"label", "Phone"}, {"created_at", 1700000000}, {"last_seen", 1700000000}};
  const json bad[] = {json(1), json(1.5), json(true), json(nullptr), json::array({1}), json{{"a", 1}}, json("text"), json(1e300)};
  int threw = 0, lost = 0;
  for (auto it = good.begin(); it != good.end(); ++it) {
    for (const json& b : bad) {
      json item = good;
      item[it.key()] = b;
      json other = good;
      other["id"] = "good";
      writeRaw(file, json{{"format", 1}, {"sessions", json::array({item, other})}}.dump());
      try {
        WebSessionStore st;
        st.load(file, 1700000100);
        bool found = false;
        for (const WebSessionInfo& s : st.list()) found = found || s.id == "good";
        if (!found) ++lost;  // a bad entry does not log the other browsers out
      } catch (...) {
        ++threw;
      }
    }
  }
  CHECK_EQ(threw, 0);
  CHECK_EQ(lost, 0);
}

// --- R8 ---------------------------------------------------------------------------

TEST(v09929, r8_play_shows_the_vocoders_bands) {
  Data d("r8", {});
  d.synth.useInitPatch();
  d.synth.setChannelMode(0, true, SynthMode::Vocoder);
  const ParamLayout& lay = *modeOps(SynthMode::Vocoder).layout;
  const int bands = lay.find("bands");
  REQUIRE(bands >= 0);
  AppRig r(d);
  auto shot = [&](float v) {
    d.synth.setParam(0, bands, v);
    r.draw();
    return r.canvas.pixels();
  };
  shot(1.0f);
  const auto a = shot(0.0f);  // 8 bands
  const auto b = shot(3.0f);  // 20 bands
  const auto a2 = shot(0.0f);
  CHECK(a == a2);  // nothing else moves on the screen
  CHECK(a != b);
}

// --- R11 --------------------------------------------------------------------------

TEST(v09929, r11_a_loop_that_cannot_be_moved_is_kept_and_asked_again) {
  Data d("r11", {"Alpha"});
  const std::string dir = d.root.string();
  std::vector<float> l(4800, 0.25f), r(4800, -0.25f);
  RecoveryInfo info;
  REQUIRE(saveRecovery(dir, nullptr, nullptr, "", false, l, r, 48000.0, &info));
  fs::remove_all(d.root / "Samples");
  writeRaw(d.root / "Samples", "a file where the folder should be");
  {
    AppRig a(d);
    REQUIRE(a.app.recoverAsked());
    a.tap(Key::Enter);
    CHECK(!a.app.recoverAsked());
    RecoveryInfo kept;
    CHECK(readRecovery(dir, kept));
    CHECK(kept.hasLoop);
    a.app.writeRecovery();  // the end, with nothing else unsaved
    CHECK(readRecovery(dir, kept));
    CHECK(kept.hasLoop);
  }
  fs::remove(d.root / "Samples");
  {
    AppRig a(d);
    CHECK(a.app.recoverAsked());  // asked again
    a.tap(Key::Enter);
    RecoveryInfo none;
    CHECK(!readRecovery(dir, none));
    CHECK(fs::exists(d.root / "Samples/LOOP_AUTO_001.wav"));
  }
}

TEST(v09929, r11_a_kept_loop_survives_a_new_unsaved_patch) {
  Data d("r11_patch", {"Alpha"});
  const std::string dir = d.root.string();
  std::vector<float> l(4800, 0.25f), r(4800, -0.25f);
  RecoveryInfo info;
  Patch p = makeInitPatch();
  p.setName("First");
  PatchMeta m;
  REQUIRE(saveRecovery(dir, &p, &m, "", false, l, r, 48000.0, &info));
  fs::remove_all(d.root / "Samples");
  writeRaw(d.root / "Samples", "in the way");
  AppRig a(d);
  a.tap(Key::Enter);
  CHECK(d.synth.patchName() == "First");  // the patch came back
  d.synth.selectPatch(0);
  d.edit();
  a.app.writeRecovery();
  RecoveryInfo kept;
  Patch got;
  PatchMeta gm;
  REQUIRE(readRecovery(dir, kept, &got, &gm));
  CHECK(kept.hasPatch);
  CHECK(std::string(got.name.data()) == "Alpha");
  CHECK(kept.hasLoop);
}

// --- S1 (the settings in batches) -------------------------------------------------

TEST(v09929, s1_settings_are_not_written_at_every_step) {
  Data d("s1", {"Alpha"});
  d.synth.setBackgroundEdits(true);  // as the app runs
  const fs::path file = d.root / "settings.json";
  fs::remove(file);
  int writes = 0;
  for (int i = 0; i < 60; ++i) {
    d.synth.setTempo(100.0 + i);
    d.synth.pollLoad();
    std::error_code ec;
    if (fs::exists(file, ec)) {
      ++writes;
      fs::remove(file, ec);
    }
  }
  CHECK(writes <= 1);  // v0.99.28: 60
  // It is written soon after the last change, with the last value.
  Settings got;
  bool ok = false;
  for (int i = 0; i < 400 && !ok; ++i) {
    d.synth.pollLoad();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    ok = loadSettingsFile(file.string(), got).ok && got.tempo == 159.0;
  }
  CHECK(ok);
}

TEST(v09929, s1_an_edited_pattern_goes_into_its_own_slot) {
  Data d("s1_slot", {"Alpha"});
  d.synth.setBackgroundEdits(true);
  d.synth.loadPatternSlot(0);
  d.synth.setStepField(0, ArpStepField::Vel, 77.0f);
  d.synth.loadPatternSlot(1);  // at once: slot 1 of the screen keeps its edit
  d.synth.setStepField(0, ArpStepField::Vel, 33.0f);
  d.synth.loadPatternSlot(0);
  CHECK_EQ(d.synth.stepPattern().steps[0].vel, 77);
  d.synth.loadPatternSlot(1);
  CHECK_EQ(d.synth.stepPattern().steps[0].vel, 33);
}

// --- S2 ---------------------------------------------------------------------------

namespace {

PaintLayout smallLayout() {
  PaintLayout lay;
  lay.cols = 32;
  return lay;
}

}  // namespace

TEST(v09929, s2_a_failed_picture_save_does_not_remove_what_is_there) {
  const fs::path data = freshDir("s2");
  // What is to be replaced cannot be renamed over (an empty folder has the
  // name): v0.99.28 removed it first and tried again.
  const fs::path target = data / "Images/PAINT_001.png";
  fs::create_directories(target);
  const PaintLayout lay = smallLayout();
  std::vector<uint8_t> px(static_cast<size_t>(lay.cols * kPaintRows * 3), 40);
  std::string err;
  CHECK(!writePaintPng(target.string(), lay, px.data(), &err));
  CHECK(!err.empty());
  CHECK(fs::is_directory(target));
  CHECK(!fs::exists(target.string() + ".tmp"));
}

#ifdef __linux__
TEST(v09929, s2_a_full_disk_noticed_only_at_the_close) {
  const fs::path data = freshDir("s2_full");
  const fs::path target = data / "Images/PAINT_001.png";
  writeRaw(target, "the picture that is there");
  fs::create_symlink("/dev/full", target.string() + ".tmp");  // the temporary file: no space left
  const PaintLayout lay = smallLayout();
  std::vector<uint8_t> px(static_cast<size_t>(lay.cols * kPaintRows * 3), 40);
  std::string err;
  CHECK(!writePaintPng(target.string(), lay, px.data(), &err));
  CHECK(readRaw(target) == "the picture that is there");
}
#endif

// --- S3 ---------------------------------------------------------------------------

TEST(v09929, s3_broken_settings_without_a_backup_are_left_alone) {
  const fs::path data = freshDir("s3");
  const std::string broken = "{ \"tempo\": 140, ... half a file";
  writeRaw(data / "settings.json", broken);
  writeRaw(data / "Backup", "a file where the folder should be");  // no backup can be made
  Engine e;
  e.prepare(48000.0, 256);
  Synth s(e);
  s.setSettingsDir(data.string());
  CHECK(readRaw(data / "settings.json") == broken);
  s.setTempo(99.0);  // this run goes on with the defaults and writes nothing over it
  CHECK_NEAR(s.tempo(), 99.0, 1e-6);
  CHECK(readRaw(data / "settings.json") == broken);
}

TEST(v09929, s3_unreadable_settings_are_not_taken_for_broken) {
  const fs::path data = freshDir("s3_unread");
  // Cannot be read at all (here: a folder of that name).
  fs::create_directories(data / "settings.json");
  writeRaw(data / "settings.json/inside.txt", "x");
  Engine e;
  e.prepare(48000.0, 256);
  Synth s(e);
  s.setSettingsDir(data.string());
  CHECK(s.corruptSettingsBackup().empty());
  CHECK(!fs::exists(data / "Backup"));  // v0.99.28 looked for something to back up
  s.setTempo(99.0);
  CHECK(readRaw(data / "settings.json/inside.txt") == "x");
}

// --- The Web (R2, R3, R4) -----------------------------------------------------------

namespace {

#ifdef _WIN32
using Sock = SOCKET;
void closeSock(Sock s) { closesocket(s); }
#else
using Sock = int;
void closeSock(Sock s) { close(s); }
#endif

struct Resp {
  int status = 0;
  std::string body;
  std::string cookie;
};

Resp call(int port, const std::string& method, const std::string& path, const std::string& body = "",
          const std::string& cookie = "") {
  Resp r;
  Sock s = socket(AF_INET, SOCK_STREAM, 0);
  if (s == static_cast<Sock>(-1)) return r;
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(static_cast<uint16_t>(port));
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) {
    closeSock(s);
    return r;
  }
  std::string req = method + " " + path + " HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port) +
                    "\r\nConnection: close\r\nX-OG-Web: 1\r\n";
  if (!cookie.empty()) req += "Cookie: " + cookie + "\r\n";
  if (method == "POST") req += "Content-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) + "\r\n";
  req += "\r\n" + body;
  size_t off = 0;
  while (off < req.size()) {
    const int n = send(s, req.data() + off, static_cast<int>(req.size() - off), 0);
    if (n <= 0) break;
    off += static_cast<size_t>(n);
  }
  std::string raw;
  char buf[8192];
  for (;;) {
    const int n = recv(s, buf, sizeof buf, 0);
    if (n <= 0) break;
    raw.append(buf, static_cast<size_t>(n));
  }
  closeSock(s);
  const size_t sep = raw.find("\r\n\r\n");
  if (sep == std::string::npos) return r;
  const std::string hdr = raw.substr(0, sep);
  r.body = raw.substr(sep + 4);
  const size_t sp = hdr.find(' ');
  if (sp != std::string::npos) r.status = std::atoi(hdr.c_str() + sp + 1);
  const size_t ck = hdr.find("Set-Cookie: ");
  if (ck != std::string::npos) r.cookie = hdr.substr(ck + 12, std::min(hdr.find(';', ck), hdr.find("\r\n", ck)) - (ck + 12));
  return r;
}

// The Web server with the UI thread of a test: `hold()` keeps it from running
// the Web's commands (a device busy with something else).
struct WebRig {
  Data d;
  platform::WebServer server;
  std::mutex ui;  // the synth belongs to who holds it
  std::atomic<bool> run{true};
  std::thread thread;
  int port = 0;
  std::string cookie;
  WebRig(const char* tag, const std::vector<std::string>& names) : d(tag, names) {
    platform::WebServerConfig cfg;
    cfg.paths.dataDir = d.root.string();
    cfg.paths.factoryDir = (fs::path(OG_SOURCE_DIR) / "patches" / "factory").string();
    cfg.paths.webDir = (fs::path(OG_SOURCE_DIR) / "assets" / "web").string();
    cfg.langDir = langDir();
    cfg.port = 0;
    cfg.bindAddr = "127.0.0.1";
    cfg.fixedPinForTest = "246810";
    std::string err;
    if (!server.start(cfg, &err)) return;
    port = server.boundPort();
    server.pumpUi(d.synth, 100.0, 5, 0.0f, 0.0f);
    thread = std::thread([this] {
      double ms = 110.0;
      std::vector<float> l(256), r(256);
      while (run.load(std::memory_order_relaxed)) {
        {
          std::lock_guard<std::mutex> lk(ui);
          d.engine.process(l.data(), r.data(), 256);
          d.synth.pollLoad();
          server.pumpUi(d.synth, ms, 5, 0.0f, 0.0f);
        }
        ms += 10.0;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
    });
    cookie = call(port, "POST", "/api/auth/login", R"({"pin":"246810"})").cookie;
  }
  ~WebRig() {
    run.store(false);
    if (thread.joinable()) thread.join();
    server.stop();
  }
  bool has(const char* file) const { return fs::exists(d.root / "Patches" / file); }
};

}  // namespace

TEST(v09929_web, r2_undo_of_unsaved_edits_is_asked_for) {
  WebRig w("web_r2", {"Alpha"});
  REQUIRE(!w.cookie.empty());
  {
    std::lock_guard<std::mutex> lk(w.ui);
    w.d.synth.generateRandomPatch(41);
    w.d.edit();
  }
  const Resp first = call(w.port, "POST", "/api/patches/random_undo", "{}", w.cookie);
  CHECK_EQ(first.status, 409);
  CHECK(RESPONSE_JSON(first.body).value("unsaved", false));
  {
    std::lock_guard<std::mutex> lk(w.ui);
    CHECK_EQ(w.d.synth.randomHistoryCount(), 1);
    CHECK(w.d.synth.edited());
  }
  const Resp second = call(w.port, "POST", "/api/patches/random_undo", R"({"force":true})", w.cookie);
  CHECK_EQ(second.status, 200);
  std::lock_guard<std::mutex> lk(w.ui);
  CHECK(w.d.synth.patchName() == "Alpha");
}

TEST(v09929_web, r3_a_command_answered_busy_is_not_run_later) {
  WebRig w("web_r3", {"Alpha", "Bravo", "Charlie", "Delta"});
  REQUIRE(!w.cookie.empty());
  Resp del;
  {
    std::lock_guard<std::mutex> lk(w.ui);  // the device's screen is busy
    del = call(w.port, "DELETE", "/api/patches/1?file=bravo.json", "", w.cookie);
  }
  CHECK_EQ(del.status, 503);
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  CHECK(w.has("alpha.json") && w.has("bravo.json") && w.has("charlie.json") && w.has("delta.json"));
  // The next one runs as always.
  CHECK_EQ(call(w.port, "DELETE", "/api/patches/1?file=bravo.json", "", w.cookie).status, 200);
  CHECK(!w.has("bravo.json"));
  CHECK(w.has("alpha.json") && w.has("charlie.json") && w.has("delta.json"));
}

TEST(v09929_web, r4_an_old_list_does_not_touch_another_patch) {
  WebRig w("web_r4", {"Bravo", "Charlie", "Delta"});
  REQUIRE(!w.cookie.empty());
  {
    std::lock_guard<std::mutex> lk(w.ui);
    REQUIRE(w.d.saveAs("Alpha"));  // made on the device: charlie is now 2, not 1
    w.d.synth.selectPatch(0);
  }
  // The page still shows charlie as number 1.
  const Resp del = call(w.port, "DELETE", "/api/patches/1?file=charlie.json", "", w.cookie);
  CHECK_EQ(del.status, 409);
  CHECK(RESPONSE_JSON(del.body).value("stale", false));
  CHECK(w.has("bravo.json") && w.has("charlie.json"));
  const std::string bravo = readRaw(w.d.root / "Patches/bravo.json");
  CHECK_EQ(call(w.port, "POST", "/api/patches/1/meta", R"({"name":"Wrong","category":"PAD","tags":[],"file":"charlie.json"})", w.cookie).status, 409);
  CHECK(readRaw(w.d.root / "Patches/bravo.json") == bravo);
  CHECK_EQ(call(w.port, "POST", "/api/patches/load", R"({"index":1,"file":"charlie.json"})", w.cookie).status, 409);
  CHECK_EQ(call(w.port, "POST", "/api/patches/1/favorite", R"({"favorite":true,"file":"charlie.json"})", w.cookie).status, 409);
  CHECK_EQ(call(w.port, "POST", "/api/patches/1/duplicate", R"({"file":"charlie.json"})", w.cookie).status, 409);
  CHECK_EQ(call(w.port, "POST", "/api/patches/1/audition", R"({"file":"charlie.json"})", w.cookie).status, 409);
  // SAVE (overwrite) from a page that shows another patch than the device plays.
  CHECK_EQ(call(w.port, "POST", "/api/patches/save", R"({"name":"Charlie","overwrite":true,"tags":[],"file":"charlie.json"})", w.cookie).status, 409);
  CHECK(nameInFile(w.d.root / "Patches/alpha.json") == "Alpha");
  // What can lose data is refused without the name.
  CHECK_EQ(call(w.port, "DELETE", "/api/patches/1", "", w.cookie).status, 400);
  CHECK_EQ(call(w.port, "POST", "/api/patches/1/meta", R"({"name":"Wrong","category":"PAD","tags":[]})", w.cookie).status, 400);
  CHECK(w.has("bravo.json"));
  // The right number and name.
  CHECK_EQ(call(w.port, "DELETE", "/api/patches/2?file=charlie.json", "", w.cookie).status, 200);
  CHECK(!w.has("charlie.json"));
  CHECK(w.has("alpha.json") && w.has("bravo.json") && w.has("delta.json"));
}
