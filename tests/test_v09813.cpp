// v0.98.13 (SPEC 15, 16, 17, 19; UI_SPEC 14): settings reset, factory reset,
// Store-ready path resolution, power-loss recovery (.reset_in_progress),
// startup recovery of corrupt settings.json, --reset-settings CLI, and
// SET > INFO > RESET two-step UI confirmation.
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "file_util.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "i18n.h"
#include "input/input.h"
#include "patch_meta.h"
#include "paths.h"
#include "reset.h"
#include "session.h"
#include "settings.h"
#include "shot.h"
#include "synth.h"
#include "test.h"

using namespace og;
using og::ui::Key;

namespace {

namespace fs = std::filesystem;

void writeRaw(const fs::path& p, const std::string& data) {
  std::error_code ec;
  fs::create_directories(p.parent_path(), ec);
  std::ofstream f(p, std::ios::binary);
  CHECK(static_cast<bool>(f));
  f.write(data.data(), static_cast<std::streamsize>(data.size()));
}

std::string readRaw(const fs::path& p) {
  std::string out;
  CHECK(readTextFile(p.string(), out));
  return out;
}

fs::path freshDir(const char* name) {
  const fs::path root = fs::path(OG_TEST_TMP_DIR) / name;
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root, ec);
  return root;
}

// Builds a small, fast factory seed with all 6 folders for unit tests.
fs::path makeFakeFactory(const fs::path& root) {
  const fs::path fac = root / "factory_seed";
  for (const char* sub : kFactoryFolders) fs::create_directories(fac / sub);

  Patch p1 = makeInitPatch();
  p1.setName("01 Factory Pad");
  PatchMeta m1;
  m1.id = "fac-id-01";
  m1.factory = true;
  CHECK(savePatchFileWithMeta((fac / "Patches/01_Factory_Pad.json").string(), p1, m1));

  Patch p2 = makeInitPatch();
  p2.setName("02 Factory Bass");
  PatchMeta m2;
  m2.id = "fac-id-02";
  m2.factory = true;
  CHECK(savePatchFileWithMeta((fac / "Patches/02_Factory_Bass.json").string(), p2, m2));

  writeRaw(fac / "Samples/fac_piano.wav", "RIFF_FACTORY_SAMPLE_DATA");
  writeRaw(fac / "Tapes/fac_flute.wav", "RIFF_FACTORY_TAPE_DATA");
  writeRaw(fac / "Images/fac_bg.png", "PNG_FACTORY_IMAGE");
  writeRaw(fac / "Tables/fac_wt.wav", "RIFF_FACTORY_TABLE");
  writeRaw(fac / "Lang/en.json", "{\"language\":\"English\",\"font\":\"jp\",\"strings\":{\"reset.title\":\"Reset\"}}\n");
  writeRaw(fac / "Lang/ja.json", "{\"language\":\"日本語\",\"font\":\"jp\",\"strings\":{\"reset.title\":\"リセット\"}}\n");
  return fac;
}

void populateFactoryIntoData(const fs::path& fac, const fs::path& data) {
  std::error_code ec;
  for (const char* sub : kFactoryFolders) {
    fs::create_directories(data / sub, ec);
    CHECK(!ec);
    fs::copy(fac / sub, data / sub, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    CHECK(!ec);
  }
}

ui::Fonts& testFonts() {
  static ui::Fonts f;
  static bool loaded = false;
  if (!loaded) {
    std::string err;
    CHECK(f.load(ui::findFontDir("", ""), &err));
    loaded = true;
  }
  return f;
}

void tap(ui::App& app, ui::Input& in, Key k, double& ms, uint8_t mods = 0) {
  std::vector<ui::KeyAction> acts;
  if (mods & ui::ModFn) in.keyDown(Key::Fn, ms, acts);
  if (mods & ui::ModShift) in.keyDown(Key::Shift, ms, acts);
  in.keyDown(k, ms, acts);
  in.keyUp(k, ms + 10.0, acts);
  if (mods & ui::ModShift) in.keyUp(Key::Shift, ms + 10.0, acts);
  if (mods & ui::ModFn) in.keyUp(Key::Fn, ms + 10.0, acts);
  for (const auto& a : acts) app.handle(a, ms);
  ms += 40.0;
}

}  // namespace

TEST(reset, settings_keeps_fav_author_lang_and_backs_up) {
  const fs::path data = freshDir("reset_settings_basic");
  writeRaw(data / "Patches/my_patch.json", "{\"name\":\"Mine\"}");
  writeRaw(data / "Samples/REC_001.wav", "REC_BYTES");
  writeRaw(data / "Patterns/1.json", "{\"format\":1}");

  Settings s;
  s.tempo = 148.0;
  s.perform.bendRange = 12.0f;
  s.favorites = {"id-1", "id-2"};
  s.author = "MIKA";
  s.language = "ja";
  s.device.volumeSpeaker = -24;
  s.device.volumeHeadphones = -30;
  s.device.buffer = 512;
  s.device.periods = 4;
  s.device.midiChannel = 7;
  s.device.ble = true;
  s.device.screenOffSec = 300;
  s.device.cameraModOff = true;
  s.device.tiltCenterX = 15.0f;
  LearnEntry le;
  le.cc = 74;
  le.kind = LearnKind::PadX;
  s.device.learn.push_back(le);
  CHECK(saveSettingsFile((data / "settings.json").string(), s));
  const std::string origRaw = readRaw(data / "settings.json");

  SettingsResetOptions opt;
  opt.keepFavorites = true;
  opt.keepAuthor = true;
  opt.keepLanguage = true;
  opt.defaultBuffer = 128;
  opt.defaultPeriods = 3;
  opt.now = 1795940100;  // deterministic timestamp

  const SettingsResetResult res = resetSettingsFile(data.string(), opt);
  CHECK(res.ok);
  CHECK(res.hadPrevious);
  CHECK(!res.previousCorrupt);
  CHECK(fs::exists(res.backupPath));
  CHECK(readRaw(res.backupPath) == origRaw);

  Settings reloaded;
  CHECK(loadSettingsFile((data / "settings.json").string(), reloaded).ok);
  // Kept items:
  CHECK(reloaded.favorites == std::vector<std::string>({"id-1", "id-2"}));
  CHECK(reloaded.author == "MIKA");
  CHECK(reloaded.language == "ja");
  // Reset items:
  CHECK(reloaded.tempo == 120.0);
  CHECK(reloaded.perform.bendRange == 2.0f);
  CHECK(reloaded.device.volumeSpeaker == -6);
  CHECK(reloaded.device.volumeHeadphones == -13);
  CHECK(reloaded.device.buffer == 128);
  CHECK(reloaded.device.periods == 3);
  CHECK(reloaded.device.midiChannel == 0);
  CHECK(!reloaded.device.ble);
  CHECK(reloaded.device.screenOffSec == 60);
  CHECK(!reloaded.device.cameraModOff);
  CHECK(reloaded.device.tiltCenterX == 0.0f);
  CHECK(reloaded.device.learn.empty());

  // User data untouched:
  CHECK(fs::exists(data / "Patches/my_patch.json"));
  CHECK(fs::exists(data / "Samples/REC_001.wav"));
  CHECK(fs::exists(data / "Patterns/1.json"));

  // Second reset in the same minute gets _2 suffix without overwriting first backup:
  const SettingsResetResult res2 = resetSettingsFile(data.string(), opt);
  CHECK(res2.ok);
  CHECK(res2.backupPath != res.backupPath);
  CHECK(res2.backupRel.find("_2.json") != std::string::npos);
  CHECK(fs::exists(res.backupPath));
  CHECK(fs::exists(res2.backupPath));
}

TEST(reset, factory_restores_seed_and_preserves_all_user_data) {
  const fs::path root = freshDir("reset_factory_full");
  const fs::path fac = makeFakeFactory(root);
  const fs::path data = root / "data";
  populateFactoryIntoData(fac, data);

  // Modify factory patch 01 and delete factory patch 02:
  writeRaw(data / "Patches/01_Factory_Pad.json", "{\"modified\":true}\n");
  fs::remove(data / "Patches/02_Factory_Bass.json");

  // Add user files across every folder:
  writeRaw(data / "Patches/My_Custom.json", "{\"name\":\"My Custom\"}");
  writeRaw(data / "Samples/REC_001.wav", "USER_MIC_REC");
  writeRaw(data / "Tapes/UserLib/Note_C4.wav", "USER_TAPE_WAV");
  writeRaw(data / "Tapes/MySet.json", "{\"tapes\":[]}");
  writeRaw(data / "Images/Camera/CAM_001.jpg", "USER_PHOTO_JPG");
  writeRaw(data / "Images/my_art.png", "USER_PNG");
  writeRaw(data / "Tables/my_table.wav", "USER_TABLE_WAV");
  writeRaw(data / "Lang/custom.json", "{\"language\":\"Custom\"}");
  writeRaw(data / "Patterns/1.json", "{\"slot\":1}");
  writeRaw(data / "DevelopPresets/Warm.json", "{\"warm\":1}");
  writeRaw(data / "Trash/Patches/deleted.json", "{\"deleted\":1}");
  writeRaw(data / "Screenshots/og_01.png", "SHOT_PNG");
  writeRaw(data / "init.json", "{\"name\":\"INIT_CUSTOM\"}");
  writeRaw(data / "Cache/recovery/patch.json", "{\"recovered\":1}");
  writeRaw(data / "Cache/Thumbs/old.png", "THUMB_CACHE");
  writeRaw(data / "Cache/material_index.tsv", "1\n");
  writeRaw(data / "Backup/existing_note.txt", "KEEP_EXISTING_BACKUP");

  Settings s;
  s.favorites = {"fac-id-01", "file:My_Custom.json"};
  s.author = "Alice";
  s.language = "ja";
  s.device.volumeSpeaker = -30;
  s.device.buffer = 512;
  CHECK(saveSettingsFile((data / "settings.json").string(), s));

  AppPaths paths{data.string(), fac.string(), ""};
  FactoryResetOptions opt;
  opt.keepLanguage = true;
  opt.defaultBuffer = 128;
  opt.defaultPeriods = 3;
  opt.now = 1795940100;

  int progressCalls = 0;
  const FactoryResetResult res = runFactoryReset(paths, opt, [&](const ResetProgress&) { ++progressCalls; });
  CHECK(res.ok);
  CHECK(progressCalls > 0);
  // 5 factory data folders (2 patches + 4 materials); Lang/ is read from the
  // program's factory copy and not copied into the data folder (v0.99.12).
  CHECK(res.restoredFiles == 6);

  // All factory data files restored byte-for-byte; Lang/ is not recreated:
  CHECK(readRaw(data / "Patches/01_Factory_Pad.json") == readRaw(fac / "Patches/01_Factory_Pad.json"));
  CHECK(readRaw(data / "Patches/02_Factory_Bass.json") == readRaw(fac / "Patches/02_Factory_Bass.json"));
  CHECK(readRaw(data / "Samples/fac_piano.wav") == "RIFF_FACTORY_SAMPLE_DATA");
  CHECK(readRaw(data / "Tapes/fac_flute.wav") == "RIFF_FACTORY_TAPE_DATA");
  CHECK(readRaw(data / "Images/fac_bg.png") == "PNG_FACTORY_IMAGE");
  CHECK(readRaw(data / "Tables/fac_wt.wav") == "RIFF_FACTORY_TABLE");
  CHECK(!fs::exists(data / "Lang"));

  // Live folders are clean (user files moved out):
  CHECK(!fs::exists(data / "Patches/My_Custom.json"));
  CHECK(!fs::exists(data / "Samples/REC_001.wav"));
  CHECK(!fs::exists(data / "Tapes/UserLib"));
  CHECK(!fs::exists(data / "Images/Camera"));
  CHECK(!fs::exists(data / "Patterns"));
  CHECK(!fs::exists(data / "DevelopPresets"));
  CHECK(!fs::exists(data / "Trash"));
  CHECK(!fs::exists(data / "Screenshots"));
  CHECK(!fs::exists(data / "init.json"));
  CHECK(!fs::exists(data / "Cache/Thumbs"));
  CHECK(!fs::exists(data / "Cache/material_index.tsv"));
  CHECK(!fs::exists(data / "Cache/recovery"));
  CHECK(!fs::exists(data / ".factory_stage"));
  CHECK(!fs::exists(data / ".reset_in_progress"));

  // Every single user file preserved intact inside Backup/reset_.../:
  const fs::path bak(res.backupPath);
  CHECK(readRaw(bak / "Patches/01_Factory_Pad.json") == "{\"modified\":true}\n");
  CHECK(readRaw(bak / "Patches/My_Custom.json") == "{\"name\":\"My Custom\"}");
  CHECK(readRaw(bak / "Samples/REC_001.wav") == "USER_MIC_REC");
  CHECK(readRaw(bak / "Tapes/UserLib/Note_C4.wav") == "USER_TAPE_WAV");
  CHECK(readRaw(bak / "Tapes/MySet.json") == "{\"tapes\":[]}");
  CHECK(readRaw(bak / "Images/Camera/CAM_001.jpg") == "USER_PHOTO_JPG");
  CHECK(readRaw(bak / "Images/my_art.png") == "USER_PNG");
  CHECK(readRaw(bak / "Tables/my_table.wav") == "USER_TABLE_WAV");
  CHECK(readRaw(bak / "Lang/custom.json") == "{\"language\":\"Custom\"}");
  CHECK(readRaw(bak / "Patterns/1.json") == "{\"slot\":1}");
  CHECK(readRaw(bak / "DevelopPresets/Warm.json") == "{\"warm\":1}");
  CHECK(readRaw(bak / "Trash/Patches/deleted.json") == "{\"deleted\":1}");
  CHECK(readRaw(bak / "Screenshots/og_01.png") == "SHOT_PNG");
  CHECK(readRaw(bak / "init.json") == "{\"name\":\"INIT_CUSTOM\"}");
  CHECK(readRaw(bak / "recovery/patch.json") == "{\"recovered\":1}");
  CHECK(fs::exists(bak / "settings.json"));
  // Untouched factory file was not duplicated into backup (including Lang/):
  CHECK(!fs::exists(bak / "Samples/fac_piano.wav"));
  CHECK(!fs::exists(bak / "Lang/en.json"));
  // Existing Backup/ file stayed untouched and not nested:
  CHECK(readRaw(data / "Backup/existing_note.txt") == "KEEP_EXISTING_BACKUP");
  CHECK(!fs::exists(bak / "Backup"));

  // Resulting settings.json: favorites & author cleared, language kept, defaults applied:
  Settings after;
  CHECK(loadSettingsFile((data / "settings.json").string(), after).ok);
  CHECK(after.favorites.empty());
  CHECK(after.author.empty());
  CHECK(after.language == "ja");
  CHECK(after.device.buffer == 128);
  CHECK(after.device.periods == 3);
  CHECK(after.device.volumeSpeaker == -6);
}

TEST(reset, factory_low_space_changes_nothing) {
  const fs::path root = freshDir("reset_low_space");
  const fs::path fac = makeFakeFactory(root);
  const fs::path data = root / "data";
  populateFactoryIntoData(fac, data);
  writeRaw(data / "Patches/User_Keep.json", "{\"keep\":1}");
  Settings s;
  s.author = "KeepMe";
  CHECK(saveSettingsFile((data / "settings.json").string(), s));

  AppPaths paths{data.string(), fac.string(), ""};
  FactoryResetOptions opt;
  opt.overrideAvailableBytes = 4ULL * 1024ULL * 1024ULL;  // 4 MB < 16 MB margin

  const FactoryResetPlan plan = planFactoryReset(paths, opt);
  CHECK(plan.factoryValid);
  CHECK(!plan.enoughSpace);
  CHECK(!plan.ok);

  const FactoryResetResult res = runFactoryReset(paths, opt);
  CHECK(!res.ok);
  CHECK(res.lowSpace);
  CHECK(fs::exists(data / "Patches/User_Keep.json"));
  CHECK(!fs::exists(data / "Backup"));
  CHECK(!fs::exists(data / ".factory_stage"));
  Settings check;
  CHECK(loadSettingsFile((data / "settings.json").string(), check).ok);
  CHECK(check.author == "KeepMe");
}

TEST(reset, interrupted_phase1_and_phase2_recovery) {
  // Phase 1 interruption: .factory_stage exists without .reset_in_progress -> cleaned, live untouched.
  {
    const fs::path root = freshDir("reset_interrupt_p1");
    const fs::path data = root / "data";
    writeRaw(data / "Patches/Live.json", "{\"live\":1}");
    writeRaw(data / ".factory_stage/Patches/Staged.json", "{\"staged\":1}");

    const InterruptedResetResult rec = recoverInterruptedReset(data.string());
    CHECK(!rec.recovered);
    CHECK(rec.cleanedStage);
    CHECK(!fs::exists(data / ".factory_stage"));
    CHECK(readRaw(data / "Patches/Live.json") == "{\"live\":1}");
  }

  // Phase 2 interruption: .reset_in_progress exists with remaining folders in .factory_stage.
  {
    const fs::path root = freshDir("reset_interrupt_p2");
    const fs::path fac = makeFakeFactory(root);
    const fs::path data = root / "data";
    populateFactoryIntoData(fac, data);
    writeRaw(data / "Tapes/User_Tape.wav", "SURVIVE_POWER_LOSS");
    writeRaw(data / "Screenshots/shot.png", "SHOT_SURVIVE");

    // Simulate power cut after Patches/ was already swapped, while Tapes/ and settings.json remain staged.
    const fs::path stage = data / ".factory_stage";
    fs::create_directories(stage / "Tapes");
    writeRaw(stage / "Tapes/fac_flute.wav", "RIFF_FACTORY_TAPE_DATA");
    Settings fresh;
    fresh.language = "ja";
    CHECK(saveSettingsFile((stage / "settings.json").string(), fresh));
    writeRaw(data / ".reset_in_progress", "{\"format\":1,\"backup\":\"Backup/reset_20261205_1200/\"}\n");

    const InterruptedResetResult rec = recoverInterruptedReset(data.string());
    CHECK(rec.recovered);
    CHECK(rec.backupRel == "Backup/reset_20261205_1200/");
    CHECK(!fs::exists(data / ".reset_in_progress"));
    CHECK(!fs::exists(data / ".factory_stage"));
    CHECK(readRaw(data / "Tapes/fac_flute.wav") == "RIFF_FACTORY_TAPE_DATA");
    CHECK(!fs::exists(data / "Tapes/User_Tape.wav"));
    CHECK(readRaw(data / "Backup/reset_20261205_1200/Tapes/User_Tape.wav") == "SURVIVE_POWER_LOSS");
    CHECK(readRaw(data / "Backup/reset_20261205_1200/Screenshots/shot.png") == "SHOT_SURVIVE");
    Settings after;
    CHECK(loadSettingsFile((data / "settings.json").string(), after).ok);
    CHECK(after.language == "ja");
  }
}

TEST(reset, corrupt_settings_startup_recovery) {
  const fs::path data = freshDir("reset_corrupt_settings");
  const std::string broken = "{ this is not valid json !!!";
  writeRaw(data / "settings.json", broken);

  Engine eng;
  eng.prepare(48000.0);
  ui::Synth synth(eng);
  synth.setPlatformDefaults(128, 3);
  synth.setSettingsDir(data.string());

  CHECK(!synth.corruptSettingsBackup().empty());
  CHECK(synth.corruptSettingsBackup().find("Backup/settings_broken_") == 0);
  CHECK(readRaw(data / synth.corruptSettingsBackup()) == broken);
  CHECK(synth.device().buffer == 128);
  CHECK(synth.device().periods == 3);

  Settings reloaded;
  CHECK(loadSettingsFile((data / "settings.json").string(), reloaded).ok);
  CHECK(reloaded.device.buffer == 128);
  CHECK(reloaded.device.periods == 3);
}

TEST(reset, cli_reset_settings) {
  const fs::path data = freshDir("reset_cli");
  Settings s;
  s.favorites = {"fav-a"};
  s.author = "CliUser";
  s.language = "ja";
  s.device.volumeSpeaker = -40;
  CHECK(saveSettingsFile((data / "settings.json").string(), s));

  platform::Options opt;
  opt.data = data.string();
  opt.freshBuffer = 128;
  opt.freshPeriods = 3;
  CHECK(platform::runResetSettingsCli("og_test", opt, "") == 0);

  Settings after;
  CHECK(loadSettingsFile((data / "settings.json").string(), after).ok);
  CHECK(after.favorites == std::vector<std::string>({"fav-a"}));
  CHECK(after.author == "CliUser");
  CHECK(after.language == "ja");
  CHECK(after.device.volumeSpeaker == -6);
  CHECK(after.device.buffer == 128);
}

TEST(reset, resolve_paths_store_and_bin_layout) {
  // Device manual layout: <exeDir>/factory
  {
    const fs::path root = freshDir("reset_paths_bin");
    const fs::path bin = root / "ORIGENESIS/bin";
    const fs::path fac = makeFakeFactory(root);
    fs::create_directories(bin);
    fs::rename(fac, bin / "factory");
    const AppPaths p = resolveAppPaths((root / "ORIGENESIS").string(), (bin / "og_zero").string());
    CHECK(isValidFactoryDir(p.factoryDir));
    CHECK(fs::equivalent(p.factoryDir, bin / "factory"));
  }
  // Store .deb layout: /usr/share/APPLaunch/bin/og_zero -> ../share/origenesis/factory
  {
    const fs::path root = freshDir("reset_paths_store");
    const fs::path bin = root / "APPLaunch/bin";
    const fs::path share = root / "APPLaunch/share/origenesis";
    const fs::path fac = makeFakeFactory(root);
    fs::create_directories(bin);
    fs::create_directories(share);
    fs::rename(fac, share / "factory");
    const AppPaths p = resolveAppPaths((root / "home/ORIGENESIS").string(), (bin / "og_zero").string());
    CHECK(isValidFactoryDir(p.factoryDir));
    CHECK(fs::equivalent(p.factoryDir, share / "factory"));
  }
}

TEST(reset, ui_two_step_confirm_cancel_and_keys_mode) {
  const fs::path root = freshDir("reset_ui_settings");
  const fs::path fac = makeFakeFactory(root);
  const fs::path data = root / "data";
  populateFactoryIntoData(fac, data);
  Settings s;
  s.author = "Tester";
  s.favorites = {"fac-id-01"};
  s.language = "en";
  s.device.volumeSpeaker = -32;
  CHECK(saveSettingsFile((data / "settings.json").string(), s));

  Engine eng;
  eng.prepare(48000.0);
  ui::Synth synth(eng);
  synth.setFactoryDir(fac.string());
  synth.setPlatformDefaults(128, 3);
  synth.scanData(data.string());
  synth.setSettingsDir(data.string());
  synth.selectPatch(0);

  ui::setProgramLangDir((fac / "Lang").string());
  std::string lerr;
  ui::setLanguage(ui::findLangDir(data.string()), "en", &lerr);
  ui::App app(testFonts(), &synth);
  ui::Canvas canvas;
  ui::Input in;
  double ms = 100.0;

  // Left column stays 8 pages (SET > INFO softkey opens RESET).
  CHECK(ui::SetScreen::kPages == 8);

  // Navigate to SET tab (Shift+Tab from PLAY wraps to SET) and page INFO (Up from MIDI wraps to INFO).
  tap(app, in, Key::Tab, ms, ui::ModShift);
  CHECK(app.tab() == ui::Tab::Set);
  tap(app, in, Key::F, ms);  // Up wraps MIDI -> INFO
  CHECK(app.setScreen().state().page == ui::SetScreen::Info);

  // Softkey 8 (key '8', index 4) opens RESET view.
  tap(app, in, Key::K8, ms);
  CHECK(app.setScreen().state().resetView);
  CHECK(app.setScreen().state().resetRow == 0);

  // Enter -> Step 1/2, ESC cancels.
  tap(app, in, Key::Enter, ms);
  CHECK(app.setScreen().state().resetStage == ui::SetScreen::ResetStage::Confirm1);
  tap(app, in, Key::Esc, ms);
  CHECK(app.setScreen().state().resetStage == ui::SetScreen::ResetStage::None);

  // Enter -> Step 1/2 -> Enter -> Step 2/2 -> Enter does NOT run (cancels!).
  tap(app, in, Key::Enter, ms);
  tap(app, in, Key::Enter, ms);
  CHECK(app.setScreen().state().resetStage == ui::SetScreen::ResetStage::Confirm2);
  tap(app, in, Key::Enter, ms);
  CHECK(app.setScreen().state().resetStage == ui::SetScreen::ResetStage::None);
  CHECK(synth.device().volumeSpeaker == -32);  // still unchanged

  // Enable keysMode (Ctrl on edit screens), then confirm with Y: executes reset and does NOT play a note.
  tap(app, in, Key::Ctrl, ms);
  CHECK(app.keysMode());
  tap(app, in, Key::Enter, ms);
  tap(app, in, Key::Enter, ms);
  CHECK(app.setScreen().modalActive());
  app.publishKeys();
  tap(app, in, Key::Y, ms);
  app.draw(canvas, ms, true);

  CHECK(app.setScreen().state().resetStage == ui::SetScreen::ResetStage::None);
  CHECK(eng.activeVoices() == 0);
  CHECK(synth.device().volumeSpeaker == -6);
  CHECK(synth.device().buffer == 128);
  CHECK(synth.author() == "Tester");
  CHECK(synth.favorite(0));
  ui::setProgramLangDir("");
  ui::setLanguage(ui::findLangDir(""), "en", &lerr);
}

TEST(reset, ui_factory_reset_and_low_space_modal) {
  const fs::path root = freshDir("reset_ui_factory");
  const fs::path fac = makeFakeFactory(root);
  const fs::path data = root / "data";
  populateFactoryIntoData(fac, data);
  writeRaw(data / "Patches/User_UI.json", "{\"name\":\"User UI\"}");
  Settings s;
  s.author = "WillClear";
  s.language = "en";
  CHECK(saveSettingsFile((data / "settings.json").string(), s));

  Engine eng;
  eng.prepare(48000.0);
  ui::Synth synth(eng);
  synth.setFactoryDir(fac.string());
  synth.setPlatformDefaults(128, 3);
  synth.scanData(data.string());
  synth.setSettingsDir(data.string());
  synth.selectPatch(0);

  ui::setProgramLangDir((fac / "Lang").string());
  std::string lerr;
  ui::setLanguage(ui::findLangDir(data.string()), "en", &lerr);
  ui::App app(testFonts(), &synth);
  ui::Canvas canvas;
  ui::Input in;
  double ms = 100.0;

  tap(app, in, Key::Tab, ms, ui::ModShift);
  tap(app, in, Key::F, ms);   // INFO
  tap(app, in, Key::K8, ms);  // RESET view
  tap(app, in, Key::X, ms);   // Down -> FACTORY RESET
  CHECK(app.setScreen().state().resetRow == 1);

  // Low space blocks proceeding and changes nothing.
  app.setScreen().setDiskSpaceOverrideForTest(1024ULL * 1024ULL);
  tap(app, in, Key::Enter, ms);
  CHECK(app.setScreen().state().resetStage == ui::SetScreen::ResetStage::LowSpace);
  app.draw(canvas, ms, true);
  tap(app, in, Key::Esc, ms);
  CHECK(app.setScreen().state().resetStage == ui::SetScreen::ResetStage::None);
  CHECK(fs::exists(data / "Patches/User_UI.json"));

  // Sufficient space -> Confirm1 -> Confirm2 -> Y runs factory reset worker and finishes cleanly.
  app.setScreen().setDiskSpaceOverrideForTest(std::numeric_limits<uint64_t>::max());
  tap(app, in, Key::Enter, ms);
  CHECK(app.setScreen().state().resetStage == ui::SetScreen::ResetStage::Confirm1);
  tap(app, in, Key::Enter, ms);
  CHECK(app.setScreen().state().resetStage == ui::SetScreen::ResetStage::Confirm2);
  tap(app, in, Key::Y, ms);
  app.draw(canvas, ms, true);  // starts background worker
  app.setScreen().waitReset();
  ms += 50.0;
  app.draw(canvas, ms, true);  // takes finished result and reloads patches

  CHECK(app.setScreen().state().resetStage == ui::SetScreen::ResetStage::None);
  CHECK(!fs::exists(data / "Patches/User_UI.json"));
  CHECK(!fs::exists(data / "Lang"));
  CHECK(synth.author().empty());
  CHECK(synth.patchCount() == 2);
  ui::setProgramLangDir("");
  ui::setLanguage(ui::findLangDir(""), "en", &lerr);
}
