// v0.98.11 (SPEC 16, 19; UI_SPEC 12): patch management — INIT (NEW),
// DUPLICATE, DELETE (to Trash/Patches/ with thumbnail & ★ cleanup),
// factory-patch protection, MENU + DEL UI, SAVE unsaved MODE message,
// and PLAY 9 / 0 from INIT.
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "fx/fx_params.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "i18n.h"
#include "input/input.h"
#include "patch_manage.h"
#include "patch_meta.h"
#include "settings.h"
#include "synth.h"
#include "test.h"
#include "thumbnail.h"

using namespace og;
using og::ui::Key;

namespace {

constexpr double kSr = 48000.0;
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

std::string langDir() { return std::string(OG_SOURCE_DIR) + "/lang"; }

void runAudio(Engine& e, double ms, float* outPeak = nullptr) {
  std::vector<float> l(128), r(128);
  float peak = 0.0f;
  for (int done = 0; done < static_cast<int>(ms * kSr / 1000.0); done += 128) {
    e.process(l.data(), r.data(), 128);
    for (int i = 0; i < 128; ++i) {
      peak = std::max(peak, std::max(std::fabs(l[static_cast<size_t>(i)]), std::fabs(r[static_cast<size_t>(i)])));
    }
  }
  if (outPeak) *outPeak = peak;
}

std::string tmpDir(const char* name) {
  const std::string d = std::string(OG_TEST_TMP_DIR) + "/" + name;
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d + "/Patches", ec);
  fs::create_directories(d + "/Cache/Thumbs", ec);
  fs::create_directories(d + "/Samples", ec);
  return d;
}

void writeText(const std::string& path, const std::string& text) {
  std::ofstream f(path, std::ios::binary);
  f << text;
}

struct Rig {
  Engine engine;
  ui::Synth synth{engine};
  ui::App app{fonts(), &synth};
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;

  explicit Rig(const std::string& data) {
    ui::setLanguage(langDir(), "en");
    engine.prepare(kSr);
    synth.setSettingsDir(data);
    if (synth.scanData(data) > 0) synth.selectPatch(0);
    else synth.useInitPatch();
    runAudio(engine, 20.0);
  }

  void tap(Key k, const std::vector<Key>& mods = {}) {
    std::vector<ui::KeyAction> acts;
    for (Key m : mods) in.keyDown(m, ms, acts);
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (Key m : mods) in.keyUp(m, ms + 6.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    ms += 30.0;
    app.draw(canvas, ms, true);
  }

  void toTab(ui::Tab want) {
    for (int i = 0; i < ui::kTabCount && app.tab() != want; ++i) tap(Key::Tab);
    REQUIRE(app.tab() == want);
  }
};

}  // namespace

TEST(patch_manage, init_contents_and_custom_init) {
  const Patch p0 = makeInitPatch();
  CHECK(std::string(p0.name.data()) == "INIT");

  const Patch p = makeNewPatch();
  CHECK(std::string(p.name.data()) == "INIT");
  CHECK(p.channels[0].enabled);
  CHECK(!p.channels[1].enabled);
  CHECK(!p.channels[2].enabled);
  CHECK(p.channels[0].mode == SynthMode::VA);
  CHECK(p.channels[0].slots[0].type == ProcType::Filter);
  CHECK(p.channels[0].slots[1].type == ProcType::Off);
  CHECK(std::fabs(p.channels[0].slots[0].params[0] - 4.0f) < 1e-4f);       // LP24
  CHECK(std::fabs(p.channels[0].slots[0].params[1] - 20000.0f) < 1e-2f);   // cutoff open
  CHECK(std::fabs(p.channels[0].slots[0].params[2] - 0.0f) < 1e-4f);       // reso 0
  for (const auto& m : p.matrix) CHECK(m.dest == ModDest::None);
  for (int u = 0; u < kFxCount; ++u) {
    const FxType t = static_cast<FxType>(u);
    CHECK(p.fx.units[static_cast<size_t>(u)].params[static_cast<size_t>(fxMixIndex(t))] == 0.0f);
  }
  for (const auto& s : p.samples) CHECK(s.empty());
  for (const auto& t : p.tables) CHECK(t.empty());
  for (const auto& im : p.images) CHECK(im.empty());
  for (const auto& w : p.waves) CHECK(w.empty());

  // Sound check: INIT produces clean audio (non-silent, <= 0 dBFS).
  Engine eng;
  eng.prepare(kSr);
  REQUIRE(eng.setPatch(p));
  Event on;
  on.type = EventType::NoteOn;
  on.note = 60;
  on.value = 0.8f;
  eng.postEvent(on);
  float peak = 0.0f;
  runAudio(eng, 200.0, &peak);
  CHECK(peak > 0.05f);
  CHECK(peak <= 1.0f);

  // Custom init.json override and fallback.
  const std::string d = tmpDir("v09811_custom_init");
  const Patch fallback = loadInitPatch(d);
  CHECK(fallback.channels[0].mode == SynthMode::VA);
  CHECK(fallback.channels[0].slots[0].type == ProcType::Filter);

  Patch custom = makeNewPatch();
  custom.setName("My Template");
  custom.channels[0].setMode(SynthMode::FM);
  REQUIRE(savePatchFileWithMeta(d + "/init.json", custom, PatchMeta{}));
  const Patch loaded = loadInitPatch(d);
  CHECK(std::string(loaded.name.data()) == "INIT");
  CHECK(loaded.channels[0].mode == SynthMode::FM);
}

TEST(patch_manage, duplicate_naming_meta_and_thumb) {
  const std::string d = tmpDir("v09811_dup");
  const std::string pdir = d + "/Patches";

  Patch src = makeNewPatch();
  src.setName("My Pad");
  src.samples[0].set("Samples/keep.wav");
  PatchMeta m;
  m.id = "aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee";
  m.category = "PAD";
  m.tags = {"warm", "analog"};
  m.author = "ORIGENESIS";
  m.appVersion = "0.95";
  m.factory = true;
  const std::string srcFile = pdir + "/01_my_pad.json";
  REQUIRE(savePatchFileWithMeta(srcFile, src, m));
  writeText(thumbnailPath(d, srcFile), "PNG_THUMB_DATA");

  // First duplicate: "My Pad 2", factory cleared, new id, meta & material kept, thumb copied.
  const DuplicatePatchResult r1 = duplicatePatchFile(d, pdir, srcFile);
  REQUIRE(r1.ok);
  CHECK(r1.name == "My Pad 2");
  CHECK(fs::path(r1.file).filename().string() == "my_pad_2.json");
  CHECK(!r1.meta.id.empty());
  CHECK(r1.meta.id != m.id);
  CHECK(!r1.meta.factory);
  CHECK(r1.meta.category == "PAD");
  CHECK(r1.meta.tags == m.tags);
  CHECK(r1.meta.author == "ORIGENESIS");
  CHECK(r1.thumbCopied);
  CHECK(fs::exists(thumbnailPath(d, r1.file)));

  Patch back;
  PatchMeta backMeta;
  REQUIRE(loadPatchFileWithMeta(r1.file, back, backMeta).ok);
  CHECK(std::string(back.name.data()) == "My Pad 2");
  CHECK(std::string(back.samples[0].source.data()) == "Samples/keep.wav");
  CHECK(!backMeta.factory);
  CHECK(backMeta.id == r1.meta.id);

  // Duplicating original again -> "My Pad 3".
  const DuplicatePatchResult r2 = duplicatePatchFile(d, pdir, srcFile);
  REQUIRE(r2.ok);
  CHECK(r2.name == "My Pad 3");
  CHECK(fs::path(r2.file).filename().string() == "my_pad_3.json");

  // Duplicating "My Pad 2" -> increments past existing 3 -> "My Pad 4" (never "My Pad 2 2").
  const DuplicatePatchResult r3 = duplicatePatchFile(d, pdir, r1.file);
  REQUIRE(r3.ok);
  CHECK(r3.name == "My Pad 4");
  CHECK(fs::path(r3.file).filename().string() == "my_pad_4.json");
}

TEST(patch_manage, delete_trash_cleanup_and_factory_guard) {
  const std::string d = tmpDir("v09811_del");
  const std::string pdir = d + "/Patches";

  // Factory patch: must be refused.
  Patch fp = makeNewPatch();
  fp.setName("01 Factory");
  PatchMeta fm;
  fm.id = "11111111-1111-4111-8111-111111111111";
  fm.factory = true;
  const std::string fpath = pdir + "/01_factory.json";
  REQUIRE(savePatchFileWithMeta(fpath, fp, fm));

  Settings st;
  st.favorites = {fm.id};
  const DeletePatchResult rf = deletePatchFile(d, fpath, &st, d + "/settings.json");
  CHECK(!rf.ok);
  CHECK(rf.isFactory);
  CHECK(fs::exists(fpath));
  CHECK(st.favorites.size() == 1u);

  // User patch with material, thumbnail, and ★.
  Patch up = makeNewPatch();
  up.setName("User Sound");
  up.samples[0].set("Samples/keep.wav");
  PatchMeta um;
  um.id = "22222222-2222-4222-8222-222222222222";
  um.factory = false;
  const std::string upath = pdir + "/user_sound.json";
  const std::string samplePath = d + "/Samples/keep.wav";
  REQUIRE(savePatchFileWithMeta(upath, up, um));
  writeText(thumbnailPath(d, upath), "THUMB1");
  writeText(samplePath, "KEEP_ME");
  st.favorites.push_back(um.id);
  REQUIRE(saveSettingsFile(d + "/settings.json", st));

  const DeletePatchResult ru1 = deletePatchFile(d, upath, &st, d + "/settings.json");
  REQUIRE(ru1.ok);
  CHECK(!ru1.isFactory);
  CHECK(!fs::exists(upath));
  CHECK(fs::exists(ru1.trashPath));
  CHECK(fs::path(ru1.trashPath).filename().string() == "user_sound.json");
  CHECK(ru1.thumbRemoved);
  CHECK(!fs::exists(thumbnailPath(d, upath)));
  CHECK(ru1.favoriteRemoved);
  CHECK(st.favorites.size() == 1u);
  CHECK(st.favorites[0] == fm.id);
  CHECK(fs::exists(samplePath));  // material preserved

  // Reload settings.json to verify atomic save.
  Settings stBack;
  REQUIRE(loadSettingsFile(d + "/settings.json", stBack).ok);
  CHECK(stBack.favorites.size() == 1u);
  CHECK(stBack.favorites[0] == fm.id);

  // Recreate same-name patch and delete again: Trash must NOT overwrite user_sound.json!
  REQUIRE(savePatchFileWithMeta(upath, up, um));
  const DeletePatchResult ru2 = deletePatchFile(d, upath, &st, d + "/settings.json");
  REQUIRE(ru2.ok);
  CHECK(fs::path(ru2.trashPath).filename().string() == "user_sound_2.json");
  CHECK(fs::exists(ru1.trashPath));
  CHECK(fs::exists(ru2.trashPath));
}

TEST(patch_manage, ui_menu_new_duplicate_delete_and_guards) {
  const std::string d = tmpDir("v09811_ui");
  const std::string pdir = d + "/Patches";

  // 1 factory patch + 1 user patch.
  Patch fp = makeNewPatch();
  fp.setName("01 VA Warm Pad");
  PatchMeta fm;
  fm.id = "aaaa0000-0000-4000-8000-000000000001";
  fm.category = "PAD";
  fm.factory = true;
  REQUIRE(savePatchFileWithMeta(pdir + "/01_va_warm_pad.json", fp, fm));

  Patch up = makeNewPatch();
  up.setName("My Synth");
  PatchMeta um;
  um.id = "bbbb0000-0000-4000-8000-000000000002";
  um.category = "LEAD";
  um.factory = false;
  REQUIRE(savePatchFileWithMeta(pdir + "/my_synth.json", up, um));
  writeText(thumbnailPath(d, pdir + "/my_synth.json"), "THUMB");

  Rig r(d);
  r.synth.setFavorite(1, true);  // ★ on "My Synth"
  r.toTab(ui::Tab::Patch);
  const ui::PatchScreen& ps = r.app.patchScreen();

  // Softkey 3 (key K7) is MENU.
  CHECK(ps.softKeys()[3].label == "MENU");
  CHECK(ps.visible().size() == 2u);

  // Factory patch selected (row 0 = "01 VA Warm Pad"): DEL refuses with toast, no confirm.
  r.tap(Key::Del);
  CHECK(!ps.confirming());
  CHECK(ps.message().find("Factory") != std::string::npos);

  // MENU -> DUPLICATE on factory patch: creates "01 VA Warm Pad 2", selects it, does NOT load it.
  const int loadedBefore = r.synth.patchIndex();
  r.tap(Key::K7);
  CHECK(ps.menuOpen());
  r.tap(Key::X);      // down to DUPLICATE
  r.tap(Key::Enter);  // run DUPLICATE
  CHECK(!ps.menuOpen());
  CHECK(r.synth.patchIndex() == loadedBefore);  // not loaded
  CHECK(r.synth.patchCount() == 3);
  const int dupSel = ps.selectedPatch();
  REQUIRE(dupSel >= 0);
  CHECK(r.synth.library()[static_cast<size_t>(dupSel)].name == "01 VA Warm Pad 2");
  CHECK(!r.synth.library()[static_cast<size_t>(dupSel)].meta.factory);
  CHECK(!r.synth.favorite(dupSel));

  // Search typing guard: typing 'm' enters search; DEL and K7 must NOT delete or open MENU.
  r.tap(Key::M);
  CHECK(ps.textActive());
  r.tap(Key::K7);
  CHECK(!ps.menuOpen());
  r.tap(Key::Del);
  CHECK(!ps.confirming());
  r.tap(Key::Esc);  // cancel search
  CHECK(!ps.textActive());

  // Load "My Synth" and delete it: first test ESC cancel, then ENTER confirm.
  const int myIdx = r.synth.findPatch(um.id);
  REQUIRE(myIdx >= 0);
  REQUIRE(r.synth.selectPatch(myIdx));
  // Navigate to "My Synth" (last of 3 sorted by name: "01 VA Warm Pad", "01 VA Warm Pad 2", "My Synth").
  while (ps.selectedPatch() != myIdx) r.tap(Key::X);

  r.tap(Key::Del);
  CHECK(ps.confirming());
  r.tap(Key::Esc);  // cancel
  CHECK(!ps.confirming());
  CHECK(fs::exists(pdir + "/my_synth.json"));

  r.tap(Key::Del);
  CHECK(ps.confirming());
  r.tap(Key::Enter);  // confirm delete
  CHECK(!ps.confirming());
  CHECK(!fs::exists(pdir + "/my_synth.json"));
  CHECK(fs::exists(d + "/Trash/Patches/my_synth.json"));
  CHECK(!fs::exists(thumbnailPath(d, pdir + "/my_synth.json")));
  // Currently loaded patch kept playing as unsaved (*)!
  CHECK(r.synth.patchIndex() == -1);
  CHECK(r.synth.edited());
  CHECK(r.synth.patchName() == "My Synth");
  CHECK(!r.synth.meta().factory);

  // Calling NEW while edited() == true asks confirmation.
  r.tap(Key::K7);  // MENU (row 0 = NEW)
  CHECK(ps.menuOpen());
  r.tap(Key::Enter);
  CHECK(ps.confirming());
  r.tap(Key::Esc);  // cancel NEW
  CHECK(!ps.confirming());
  CHECK(r.synth.patchName() == "My Synth");

  r.tap(Key::K7);
  r.tap(Key::Enter);
  CHECK(ps.confirming());
  r.tap(Key::Enter);  // confirm NEW
  CHECK(!ps.confirming());
  CHECK(r.synth.patchIndex() == -1);
  CHECK(!r.synth.edited());
  CHECK(r.synth.patchName() == "INIT");
  CHECK(r.synth.patch().channels[0].slots[0].type == ProcType::Filter);

  // Q7a: SAVE > MODE on unsaved INIT shows save.unsaved (not save.factory).
  r.tap(Key::Esc);    // focus Pages
  r.tap(Key::C);      // SAVE
  r.tap(Key::Enter);  // open SAVE
  REQUIRE(ps.state().page == ui::PatchScreen::Page::Save);
  CHECK(ps.state().name.empty());
  CHECK(!ps.state().overwrite);
  // Move down to MODE (Name -> Category -> Tags -> Mode = 3 steps).
  r.tap(Key::X);
  r.tap(Key::X);
  r.tap(Key::X);
  r.tap(Key::C);  // right arrow on MODE
  CHECK(ps.message().find("Not saved") != std::string::npos);

  // Q7b: PLAY 9 / 0 from INIT (index -1): 9 goes to last patch, 0 goes to first.
  r.toTab(ui::Tab::Play);
  r.tap(Key::K9);
  r.synth.waitLoad();
  CHECK(r.synth.patchIndex() == r.synth.patchCount() - 1);

  r.synth.newPatch();
  CHECK(r.synth.patchIndex() == -1);
  r.tap(Key::K0);
  r.synth.waitLoad();
  CHECK(r.synth.patchIndex() == 0);
}

TEST(patch_manage, i18n_four_languages) {
  static const char* const kKeys[] = {
      "patch.menu_new",       "patch.menu_dup",       "patch.menu_del",          "patch.menu_del_factory",
      "patch.menu_keys",      "patch.unsaved_new",    "patch.confirm_new_keys",  "patch.new_loaded",
      "patch.duplicated",     "patch.dup_failed",     "patch.delete_ask",        "patch.delete_loaded",
      "patch.confirm_delete_keys", "patch.delete_factory", "patch.deleted",      "patch.delete_failed",
      "save.unsaved",
  };
  for (const char* code : {"en", "ja", "zh-Hans", "zh-Hant"}) {
    REQUIRE(ui::setLanguage(langDir(), code));
    for (const char* id : kKeys) {
      const std::string s = ui::tr(id);
      CHECK(!s.empty());
      CHECK(s != id);
    }
  }
  ui::setLanguage(langDir(), "en");
}
