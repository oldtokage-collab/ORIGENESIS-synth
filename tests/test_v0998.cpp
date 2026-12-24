// v0.99.8 folders in Samples / Tapes / Tables (devdocs/v0.99.8/PROPOSAL_SUBFOLDERS.md):
// - nothing gets out: "../", absolute paths, hidden names, other folders and
//   links leading out are refused by the loader, the listing, the search and
//   the Web path check; a link whose real place stays inside is read
// - one folder listed at a time, 4 levels at most, an index per folder
// - folders made / removed, a file moved (patches rewritten), the search by name
// - 127-byte paths in patches (a longer one is left empty with a warning)
// - the playing patch's missing files: listed, found by name, fixed one by
//   one and the rest of their folder at once (Synth and SMP > MISSING)
// - the picker and FILES walk the folders; Tapes in folders keep TAPESET
//   (LOAD / MOVE / CLEAR), AUTO and the zones working (Q5)
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "material.h"
#include "material_path.h"
#include "patch_json.h"
#include "patch_meta.h"
#include "resource_loader.h"
#include "sample_edit.h"
#include "synth.h"
#include "tapeset.h"
#include "test.h"
#include "wav.h"
#include "web_security.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

using namespace og;
using og::ui::Key;
namespace fs = std::filesystem;

namespace {

constexpr double kSr = 48000.0;

void tone(const fs::path& path, double hz, int frames = 12000) {
  fs::create_directories(path.parent_path());
  AudioData a;
  a.channels = 1;
  a.sampleRate = kSr;
  a.samples.resize(1);
  a.samples[0].resize(static_cast<size_t>(frames));
  for (size_t i = 0; i < a.samples[0].size(); ++i)
    a.samples[0][i] = 0.3f * std::sin(2.0f * 3.14159265f * static_cast<float>(hz) * static_cast<float>(i) / 48000.0f);
  REQUIRE(saveSampleWav(path.string(), a));
}

fs::path freshRoot(const char* name) {
  const fs::path root = fs::path(OG_TEST_TMP_DIR) / name;
  std::error_code ec;
  fs::remove_all(root, ec);
  for (const char* d : {"Samples", "Tapes", "Tables", "Images", "Patches"}) fs::create_directories(root / d);
  forgetMaterialIndex();
  return root;
}

// A link to a folder. On Windows without the right to make symbolic links, a
// junction (which needs none); false when neither can be made.
bool dirLink(const fs::path& target, const fs::path& link) {
  std::error_code ec;
  fs::create_directory_symlink(target, link, ec);
  if (!ec) return true;
#ifdef _WIN32
  const std::string cmd = "cmd /c mklink /J \"" + fs::path(link).make_preferred().string() + "\" \"" +
                          fs::path(target).make_preferred().string() + "\" >nul 2>nul";
  if (std::system(cmd.c_str()) == 0 && fs::exists(link, ec)) return true;
#endif
  return false;
}

bool fileLink(const fs::path& target, const fs::path& link) {
  std::error_code ec;
  fs::create_symlink(target, link, ec);
  return !ec;
}

// The links a test made, removed when it ends (the links only, never what
// they point to): MinGW's remove_all does not see a junction as a link and
// would go through it when the test folder is removed.
struct LinkCleanup {
  std::vector<fs::path> links;
  ~LinkCleanup() {
    for (const fs::path& l : links) {
#ifdef _WIN32
      RemoveDirectoryW(l.wstring().c_str());  // a junction or a folder link: the link itself
#endif
      std::error_code ec;
      fs::remove(l, ec);
    }
  }
};

// Samples/a.wav, Samples/Maker/Pack/Drums/{kick,snare}.wav, Samples/Maker/Pack/Drums/Deep/x.wav
// (the 4th level), outside/secret.wav next to the data folder.
fs::path makeTree(const char* name) {
  const fs::path root = freshRoot(name);
  tone(root / "Samples/a.wav", 220.0);
  tone(root / "Samples/Maker/Pack/Drums/kick.wav", 60.0);
  tone(root / "Samples/Maker/Pack/Drums/snare.wav", 200.0);
  tone(root / "Samples/Maker/Pack/Drums/Deep/x.wav", 300.0);
  tone(root / "Samples/Maker/Pack/Keys/kick.wav", 70.0);  // the same name elsewhere
  tone(root.parent_path() / (std::string(name) + "_outside") / "secret.wav", 440.0);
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
  explicit Rig(const std::string& data, int patch = 0) {
    engine.prepare(kSr);
    synth.scanData(data);
    synth.selectPatch(patch);
    for (int i = 0; i < 400 && synth.loading(); ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      step();
    }
    step();
  }
  void step() {
    std::vector<float> l(128), r(128);
    for (int i = 0; i < 6; ++i) engine.process(l.data(), r.data(), 128);
    ms += 30.0;
    app.draw(canvas, ms);
  }
  void tap(Key k, bool shift = false, int times = 1) {
    for (int t = 0; t < times; ++t) {
      std::vector<ui::KeyAction> acts;
      if (shift) in.keyDown(Key::Shift, ms, acts);
      in.keyDown(k, ms, acts);
      in.keyUp(k, ms + 5.0, acts);
      if (shift) in.keyUp(Key::Shift, ms + 6.0, acts);
      for (const auto& a : acts) app.handle(a, ms);
      step();
    }
  }
  void toTab(ui::Tab t) {
    for (int guard = 0; guard < 20 && app.tab() != t; ++guard) tap(Key::Tab);
  }
  ui::ChannelScreen& cs() { return app.channelScreen(); }
  ui::SmpScreen& smp() { return app.smpScreen(); }
  // The picker's lists are made on a thread: wait for them.
  ui::MaterialPicker* picker() {
    ui::MaterialPicker* p = cs().picker();
    if (p) p->waitJobs();
    step();
    return p;
  }
  void waitSmp() {
    smp().waitJobs();
    step();
  }
  // The picker's row showing `name` (a folder row or a file), -1 if none.
  int pickerRow(const std::string& name) {
    ui::MaterialPicker* p = picker();
    for (int i = 0; i < p->count(); ++i)
      if (p->name(i) == name) return i;
    return -1;
  }
  bool pickerTo(const std::string& name) {
    const int i = pickerRow(name);
    if (i < 0) return false;
    cs().picker()->setRow(i);
    return true;
  }
  const Patch& p() const { return synth.patch(); }
};

std::string src(const SampleSlot& s) { return s.source.data(); }

Patch samplerPatch(const std::vector<std::string>& sources) {
  Patch p = makeInitPatch();
  p.setName("Missing Test");
  p.channels[0].enabled = true;
  p.channels[0].mode = SynthMode::Sampler;
  for (int i = 0; i < modeOps(SynthMode::Sampler).layout->count; ++i)
    p.channels[0].params[static_cast<size_t>(i)] = modeOps(SynthMode::Sampler).layout->params[i].def;
  for (size_t i = 0; i < sources.size(); ++i) {
    SampleSlot& s = p.samples[i];
    CHECK(s.set(sources[i].c_str()));
    s.root = 60;
    s.lowKey = 0;
    s.highKey = 127;
    s.group = 0;
  }
  return p;
}

}  // namespace

// --- Nothing gets out -----------------------------------------------------------

TEST(subfolders, escapes_refused) {
  const fs::path root = makeTree("v0998_escape");
  const std::string data = root.string();
  std::string err;
  for (const char* bad : {"../v0998_escape_outside/secret.wav", "Samples/../../v0998_escape_outside/secret.wav",
                          "Samples/../settings.json", "Samples/./a.wav", "Samples//a.wav", "Samples/.hidden/a.wav",
                          "Samples/Maker/../a.wav", "/etc/passwd", "C:/Windows/win.ini", "Samples\\a.wav",
                          "Patches/01.json", "Samples", "", "Samples/a.wav/", "Samples/a\tb.wav"}) {
    err.clear();
    CHECK(confinedMaterialPath(data, bad, &err).empty());
    CHECK(!err.empty());
  }
  CHECK(!confinedMaterialPath(data, "Samples/Maker/Pack/Drums/kick.wav", &err).empty());

  // The file outside is there (an unconfined loader, as og_render's, reads it) ...
  FileResourceLoader loose(data), boxed(data, true);
  AudioData a;
  CHECK(loose.loadAudio("../v0998_escape_outside/secret.wav", a, err));
  // ... but the app's own loader does not, by any spelling.
  err.clear();
  CHECK(!boxed.loadAudio("../v0998_escape_outside/secret.wav", a, err));
  CHECK(err.find("leaves its folder") != std::string::npos);  // the ".." segment
  err.clear();
  CHECK(!boxed.loadAudio("Samples/../../v0998_escape_outside/secret.wav", a, err));
  CHECK(!err.empty());
  CHECK(!boxed.loadAudio((root.parent_path() / "v0998_escape_outside/secret.wav").string(), a, err));
  // Folders 3 deep are read.
  CHECK(boxed.loadAudio("Samples/Maker/Pack/Drums/kick.wav", a, err));
  CHECK_EQ(static_cast<int>(a.samples[0].size()), 12000);

  // The Web path check: the same refusals.
  AppPaths paths;
  paths.dataDir = data;
  CHECK(!validateWebPath(paths, "Samples/../../v0998_escape_outside/secret.wav", WebAccess::Read).ok);
  CHECK(!validateWebPath(paths, "Samples/.hidden/a.wav", WebAccess::Read).ok);
  CHECK(validateWebPath(paths, "Samples/Maker/Pack/Drums/kick.wav", WebAccess::Read).ok);
  CHECK(validateWebPath(paths, "Samples/Maker/Pack/Drums/Deep/x.wav", WebAccess::Read).ok);  // 4 levels
  CHECK(!validateWebPath(paths, "Samples/A/B/C/D/E/x.wav", WebAccess::Write).ok);           // 5
}

TEST(subfolders, links_stay_inside) {
  const fs::path root = makeTree("v0998_links");
  const std::string data = root.string();
  const fs::path outside = root.parent_path() / "v0998_links_outside";
  LinkCleanup cleanup;
  cleanup.links = {root / "Samples/out", root / "Samples/in", root / "Samples/peek.wav", root / "Tapes/Away"};
  if (!dirLink(outside, root / "Samples/out")) {
    std::printf("  (no links can be made here: link checks skipped)\n");
    return;
  }
  const bool inLink = dirLink(root / "Samples/Maker/Pack", root / "Samples/in");
  std::string err;
  FileResourceLoader boxed(data, true);
  AudioData a;
  // A link leading out: not read, not listed, not found, not served.
  CHECK(confinedMaterialPath(data, "Samples/out/secret.wav", &err).empty());
  CHECK(err.find("leaves the Samples folder") != std::string::npos);
  CHECK(!boxed.loadAudio("Samples/out/secret.wav", a, err));
  const MaterialDir top = listMaterialDir(data, MaterialFolder::Samples, "");
  REQUIRE(top.ok);
  CHECK(std::find(top.folders.begin(), top.folders.end(), "out") == top.folders.end());
  CHECK(!listMaterialDir(data, MaterialFolder::Samples, "out").ok);
  CHECK(findMaterialByName(data, "Samples", "secret.wav").rels.empty());
  AppPaths paths;
  paths.dataDir = data;
  CHECK(!validateWebPath(paths, "Samples/out/secret.wav", WebAccess::Read).ok);
  CHECK(!validateWebPath(paths, "Samples/out/new.wav", WebAccess::Write).ok);
  // A file link leading out (where they can be made).
  if (fileLink(outside / "secret.wav", root / "Samples/peek.wav")) {
    CHECK(!boxed.loadAudio("Samples/peek.wav", a, err));
    const MaterialDir again = listMaterialDir(data, MaterialFolder::Samples, "");
    bool listed = false;
    for (const MaterialFile& f : again.files) listed = listed || f.name == "peek.wav";
    CHECK(!listed);
  }
  // A link whose real place is inside Samples/: listed, read, served; not written through.
  if (inLink) {
    CHECK(boxed.loadAudio("Samples/in/Drums/kick.wav", a, err));
    const MaterialDir t2 = listMaterialDir(data, MaterialFolder::Samples, "");
    CHECK(std::find(t2.folders.begin(), t2.folders.end(), "in") != t2.folders.end());
    CHECK(validateWebPath(paths, "Samples/in/Drums/kick.wav", WebAccess::Read).ok);
    CHECK(!validateWebPath(paths, "Samples/in/Drums/kick.wav", WebAccess::Write).ok);
  }
  // Tapes: AUTO does not follow a link leading out.
  tone(outside / "Flute/fl_C4.wav", 261.6);
  tone(outside / "Flute/fl_E4.wav", 329.6);
  if (dirLink(outside / "Flute", root / "Tapes/Away")) {
    for (const TapeFolder& f : autoTapeFolders(data)) CHECK(f.label.find("Away") == std::string::npos);
  }
}

// --- Listing, folders, moving, the search ---------------------------------------------

TEST(subfolders, one_folder_at_a_time_depth_and_index) {
  const fs::path root = makeTree("v0998_list");
  const std::string data = root.string();
  MaterialListStats st;
  const MaterialDir top = listMaterialDir(data, MaterialFolder::Samples, "", &st);
  REQUIRE(top.ok);
  CHECK((top.folders == std::vector<std::string>{"Maker"}));
  REQUIRE(top.files.size() == 1u);
  CHECK(top.files[0].rel == "Samples/a.wav");
  CHECK_EQ(st.headersRead, 1);  // only this folder's file was read
  const MaterialDir drums = listMaterialDir(data, MaterialFolder::Samples, "Maker/Pack/Drums", &st);
  REQUIRE(drums.ok);
  CHECK((drums.folders == std::vector<std::string>{"Deep"}));
  REQUIRE(drums.files.size() == 2u);
  CHECK(drums.files[0].rel == "Samples/Maker/Pack/Drums/kick.wav");
  CHECK_EQ(drums.files[0].frames, 12000);
  // The 4th level lists its files, never a 5th level's folders.
  fs::create_directories(root / "Samples/Maker/Pack/Drums/Deep/Fifth");
  const MaterialDir deep = listMaterialDir(data, MaterialFolder::Samples, "Maker/Pack/Drums/Deep");
  REQUIRE(deep.ok);
  CHECK(deep.folders.empty());
  CHECK_EQ(deep.files.size(), 1u);
  CHECK(!materialSubOk("Maker/Pack/Drums/Deep/Fifth"));
  CHECK(!listMaterialDir(data, MaterialFolder::Samples, "Maker/Pack/Drums/Deep/Fifth").ok);
  CHECK(!listMaterialDir(data, MaterialFolder::Samples, "Nope").ok);
  // One index per folder; read again: no header.
  CHECK(fs::is_regular_file(materialIndexPath(data, "Samples")));
  CHECK(fs::is_regular_file(materialIndexPath(data, "Samples/Maker/Pack/Drums")));
  forgetMaterialIndex();
  listMaterialDir(data, MaterialFolder::Samples, "Maker/Pack/Drums", &st);
  CHECK_EQ(st.headersRead, 0);
  CHECK(st.indexRead);
  // A file whose path a patch cannot hold is listed, marked.
  const std::string longName = std::string(110, 'L') + ".wav";
  tone(root / "Samples/Maker" / longName, 100.0, 480);
  const MaterialDir mk = listMaterialDir(data, MaterialFolder::Samples, "Maker");
  REQUIRE(mk.files.size() == 1u);
  CHECK(mk.files[0].tooLong);
  CHECK(!drums.files[0].tooLong);
  // The compatible list of Tapes: its files, and each folder's directly inside.
  tone(root / "Tapes/t_C4.wav", 261.6, 480);
  tone(root / "Tapes/MK2 Flute/f_C4.wav", 261.6, 480);
  const auto tapes = listMaterial(data, MaterialFolder::Tapes);
  CHECK_EQ(tapes.size(), 2u);
}

TEST(subfolders, make_move_remove_and_find) {
  const fs::path root = makeTree("v0998_move");
  const std::string data = root.string();
  std::string sub, err;
  CHECK(makeMaterialFolder(data, MaterialFolder::Samples, "Maker/Pack", "Bass", &sub, &err));
  CHECK(sub == "Maker/Pack/Bass");
  CHECK(fs::is_directory(root / "Samples/Maker/Pack/Bass"));
  CHECK(!makeMaterialFolder(data, MaterialFolder::Samples, "Maker/Pack", "Bass", &sub, &err));
  CHECK(err == "exists");
  CHECK(!makeMaterialFolder(data, MaterialFolder::Samples, "Maker/Pack/Drums/Deep", "Fifth", &sub, &err));
  CHECK(err == "too deep");
  for (const char* bad : {"a/b", ".x", "..", "", "a\\b", "c:d"}) {
    CHECK(!makeMaterialFolder(data, MaterialFolder::Samples, "", bad, &sub, &err));
    CHECK(err == "invalid name");
  }
  CHECK(!makeMaterialFolder(data, MaterialFolder::Samples, "../..", "x", &sub, &err));
  CHECK(!makeMaterialFolder(data, MaterialFolder::Samples, "Nope", "x", &sub, &err));
  CHECK(err == "no such folder");

  // A patch uses Samples/a.wav: moving it rewrites the patch.
  Patch p = samplerPatch({"Samples/a.wav"});
  REQUIRE(savePatchFileWithMeta((root / "Patches/01_a.json").string(), p, PatchMeta{}));
  const MaterialUse use = scanMaterialUse((root / "Patches").string(), data);
  std::string newRel;
  std::vector<std::string> rewritten;
  CHECK(moveMaterial(data, "Samples/a.wav", "Maker/Pack/Bass", use, newRel, &rewritten, &err));
  CHECK(newRel == "Samples/Maker/Pack/Bass/a.wav");
  CHECK(fs::is_regular_file(root / newRel));
  CHECK(!fs::exists(root / "Samples/a.wav"));
  CHECK_EQ(rewritten.size(), 1u);
  {
    std::ifstream f(root / "Patches/01_a.json");
    const std::string js((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    CHECK(js.find("Samples/Maker/Pack/Bass/a.wav") != std::string::npos);
  }
  // Not out of its top folder, not onto a file there, not into a missing folder.
  CHECK(!moveMaterial(data, newRel, "../Tapes", use, newRel, nullptr, &err));
  CHECK(!moveMaterial(data, "Samples/Maker/Pack/Keys/kick.wav", "Maker/Pack/Drums", use, newRel, nullptr, &err));
  CHECK(err == "exists");
  CHECK(!moveMaterial(data, "Samples/Maker/Pack/Keys/kick.wav", "Gone", use, newRel, nullptr, &err));
  CHECK(err == "no such folder");
  CHECK(moveMaterial(data, "Samples/Maker/Pack/Keys/kick.wav", "", use, newRel, nullptr, &err));  // to the top
  CHECK(newRel == "Samples/kick.wav");

  // Removing: only an empty folder (hidden files aside).
  CHECK(!removeMaterialFolder(data, MaterialFolder::Samples, "Maker/Pack/Bass", &err));
  CHECK(err == "not empty");
  { std::ofstream(root / "Samples/Maker/Pack/Keys/.DS_Store") << "x"; }
  CHECK(removeMaterialFolder(data, MaterialFolder::Samples, "Maker/Pack/Keys", &err));
  CHECK(!fs::exists(root / "Samples/Maker/Pack/Keys"));
  CHECK(!removeMaterialFolder(data, MaterialFolder::Samples, "", &err));
  CHECK(!removeMaterialFolder(data, MaterialFolder::Samples, "../Tapes", &err));

  // The search: the same name anywhere in the top folder, letters' case aside.
  const MaterialFound f = findMaterialByName(data, "Samples", "KICK.WAV");
  CHECK((f.rels == std::vector<std::string>{"Samples/Maker/Pack/Drums/kick.wav", "Samples/kick.wav"}));  // by path
  CHECK(!f.partial);
  CHECK(findMaterialByName(data, "Tapes", "kick.wav").rels.empty());
  std::atomic<bool> stop{true};
  CHECK(findMaterialByName(data, "Samples", "kick.wav", &stop).partial);
  const MaterialFound few = findMaterialByName(data, "Samples", "kick.wav", nullptr, 2);
  CHECK(few.partial);
}

TEST(subfolders, long_paths_in_patches) {
  SampleSlot s;
  const std::string ok = "Samples/" + std::string(115, 'p') + ".wav";  // 127 bytes
  CHECK(s.set(ok.c_str()));
  CHECK(src(s) == ok);
  CHECK(!s.set((ok + "x").c_str()));  // 128: refused, left empty (never cut)
  CHECK(src(s).empty());
  Patch p = samplerPatch({ok});
  Patch back;
  REQUIRE(patchFromJson(patchToJson(p), back).ok);
  CHECK(src(back.samples[0]) == ok);
  std::string js = patchToJson(p);
  const size_t at = js.find(ok);
  REQUIRE(at != std::string::npos);
  js.insert(at + 8, "zz");  // 129 bytes
  const PatchIoResult r = patchFromJson(js, back);
  REQUIRE(r.ok);
  CHECK(src(back.samples[0]).empty());
  bool warned = false;
  for (const std::string& w : r.warnings) warned = warned || w.find("too long") != std::string::npos;
  CHECK(warned);
}

// --- Missing files ----------------------------------------------------------------------

TEST(missing, synth_lists_relinks_and_offers_the_rest) {
  const fs::path root = freshRoot("v0998_missing");
  for (const char* n : {"a", "b", "c"}) tone(root / "Samples/Pack" / (std::string(n) + ".wav"), 200.0);
  tone(root / "Samples/kept.wav", 200.0);
  Patch p = samplerPatch({"Samples/Old/a.wav", "Samples/Old/b.wav", "Samples/Old/c.wav", "Samples/kept.wav",
                          "Samples/../../outside.wav"});
  REQUIRE(savePatchFileWithMeta((root / "Patches/01_missing.json").string(), p, PatchMeta{}));
  Engine engine;
  engine.prepare(kSr);
  ui::Synth synth(engine);
  synth.scanData(root.string());
  REQUIRE(synth.confined());
  synth.selectPatch(0);
  for (int i = 0; i < 400 && synth.loading(); ++i) {
    std::vector<float> l(128), r(128);
    engine.process(l.data(), r.data(), 128);
    synth.pollLoad();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  const std::vector<std::string> miss = synth.missingFiles();
  CHECK((miss == std::vector<std::string>{"Samples/Old/a.wav", "Samples/Old/b.wav", "Samples/Old/c.wav",
                                          "Samples/../../outside.wav"}));
  CHECK(synth.materialExists("Samples/Pack/a.wav"));
  CHECK(!synth.materialExists("Samples/../../outside.wav"));
  CHECK(!synth.edited());
  CHECK_EQ(synth.relinkSources({{"Samples/Old/a.wav", "Samples/Pack/a.wav"}}), 1);
  CHECK(synth.edited());
  CHECK(src(synth.patch().samples[0]) == "Samples/Pack/a.wav");
  const auto more = synth.sameFolderMoves("Samples/Old/a.wav", "Samples/Pack/a.wav");
  CHECK((more == std::vector<std::pair<std::string, std::string>>{{"Samples/Old/b.wav", "Samples/Pack/b.wav"},
                                                                  {"Samples/Old/c.wav", "Samples/Pack/c.wav"}}));
  CHECK_EQ(synth.relinkSources(more), 2);
  CHECK((synth.missingFiles() == std::vector<std::string>{"Samples/../../outside.wav"}));
  // A file the patch does not use: nothing changes.
  CHECK_EQ(synth.relinkSources({{"Samples/none.wav", "Samples/Pack/a.wav"}}), 0);
}

TEST(missing, smp_page_finds_fixes_and_fixes_the_rest) {
  const fs::path root = freshRoot("v0998_smp_missing");
  for (const char* n : {"a", "b", "c"}) tone(root / "Samples/Maker/Pack" / (std::string(n) + ".wav"), 200.0);
  Patch p = samplerPatch({"Samples/Old/a.wav", "Samples/Old/b.wav", "Samples/Old/c.wav"});
  REQUIRE(savePatchFileWithMeta((root / "Patches/01_missing.json").string(), p, PatchMeta{}));
  Rig r(root.string());
  r.toTab(ui::Tab::Smp);
  REQUIRE(r.smp().page() == ui::SmpScreen::Files);
  r.tap(Key::F);  // up from FILES: MISSING (the last page)
  REQUIRE(r.smp().page() == ui::SmpScreen::Missing);
  r.step();
  CHECK_EQ(r.smp().missingShown().size(), 3u);
  r.tap(Key::Enter);  // into the page
  r.tap(Key::Enter);  // FIND for a.wav
  r.waitSmp();
  CHECK(!r.smp().missingSearching());
  r.tap(Key::Enter);  // FIX with the one found
  CHECK(src(r.p().samples[0]) == "Samples/Maker/Pack/a.wav");
  CHECK_EQ(r.smp().missingShown().size(), 2u);
  CHECK_EQ(r.smp().missingOffered(), 2u);  // b and c are there too
  CHECK(r.smp().message().find('2') != std::string::npos);
  r.tap(Key::Enter, true);  // SHIFT+ENTER: all
  CHECK(r.smp().missingShown().empty());
  CHECK(src(r.p().samples[2]) == "Samples/Maker/Pack/c.wav");
  CHECK(r.synth.edited());
}

// --- The picker and FILES walk the folders ------------------------------------------------

TEST(subfolders_ui, picker_enters_folders_goes_up_and_marks_a_folder) {
  const fs::path root = makeTree("v0998_picker");
  Patch p = samplerPatch({"Samples/a.wav"});
  REQUIRE(savePatchFileWithMeta((root / "Patches/01_s.json").string(), p, PatchMeta{}));
  Rig r(root.string());
  r.tap(Key::Tab);
  r.tap(Key::C);
  r.tap(Key::K4);  // ZONES
  REQUIRE(r.cs().zoneListOpen(0));
  r.tap(Key::K4);  // ADD
  REQUIRE(r.cs().pickerOpen());
  ui::MaterialPicker* pk = r.picker();
  CHECK(pk->folderShown().empty());
  REQUIRE(pk->count() == 2);  // the folder Maker, a.wav
  CHECK(pk->isFolderRow(0));
  CHECK(pk->name(0) == "Maker");
  pk->setRow(0);
  r.tap(Key::Enter);  // into Maker
  pk = r.picker();
  CHECK(pk->isUpRow(0));
  CHECK(pk->name(pk->row()) == "Pack");  // v0.99.9: the first entry, not the up row
  REQUIRE(r.pickerTo("Pack"));
  r.tap(Key::Enter);
  REQUIRE(r.pickerTo("Drums"));
  r.tap(Key::Enter);
  pk = r.picker();
  CHECK(pk->folderShown() == "Maker/Pack/Drums");
  CHECK(pk->isUpRow(0));
  REQUIRE(r.pickerTo("snare.wav"));
  r.tap(Key::Enter);
  CHECK(!r.cs().pickerOpen());
  const int added = r.cs().zone(0);
  CHECK(src(r.p().samples[static_cast<size_t>(added)]) == "Samples/Maker/Pack/Drums/snare.wav");
  // ADD again: opens where it was; DEL goes up (the folder left selected).
  r.tap(Key::K4);
  pk = r.picker();
  CHECK(pk->folderShown() == "Maker/Pack/Drums");
  r.tap(Key::Del);
  pk = r.picker();
  CHECK(pk->folderShown() == "Maker/Pack");
  CHECK(pk->name(pk->row()) == "Drums");
  // SHIFT+ENTER on a folder marks every file in it; ENTER adds them.
  const size_t before = r.cs().zones(0).size();
  r.tap(Key::Enter, true);
  r.picker();
  r.tap(Key::Enter);
  CHECK(!r.cs().pickerOpen());
  CHECK_EQ(r.cs().zones(0).size(), before + 2);
}

TEST(subfolders_ui, smp_files_walks_folders) {
  const fs::path root = makeTree("v0998_files");
  Rig r(root.string());
  r.toTab(ui::Tab::Smp);
  r.tap(Key::Enter);  // into FILES
  r.waitSmp();
  CHECK(r.smp().folderShown().empty());
  CHECK((r.smp().folders() == std::vector<std::string>{"Maker"}));
  CHECK_EQ(r.smp().files().size(), 1u);
  r.tap(Key::Enter);  // row 0: the folder
  r.waitSmp();
  CHECK(r.smp().folderShown() == "Maker");
  CHECK_EQ(r.smp().row(), 1);  // v0.99.9: Pack selected at once (row 0 is "up")
  REQUIRE(!r.smp().folders().empty());
  CHECK(r.smp().folders()[0] == "Pack");
  r.tap(Key::Enter);
  r.waitSmp();
  CHECK(r.smp().folderShown() == "Maker/Pack");
  r.tap(Key::Z);  // ← up
  r.waitSmp();
  CHECK(r.smp().folderShown() == "Maker");
}

// Q5: tapes in folders. AUTO sees a folder 2 deep as a set; a set of such
// tapes saved and LOADed, its group MOVEd and CLEARed; a zone added from a
// folder through the picker.
TEST(subfolders_ui, tapes_in_folders_tapeset_auto_load_move_clear_zones) {
  const fs::path root = freshRoot("v0998_tapes");
  tone(root / "Tapes/Maker/Flute/flute_C4.wav", 261.6);
  tone(root / "Tapes/Maker/Flute/flute_E4.wav", 329.6);
  tone(root / "Tapes/Maker/Flute/flute_G4.wav", 392.0);
  tone(root / "Tapes/Maker/Strings/str_C3.wav", 130.8);
  tone(root / "Tapes/Maker/Strings/str_C4.wav", 261.6);
  Patch p = makeInitPatch();
  p.setName("Tape Test");
  p.channels[0].enabled = true;
  p.channels[0].mode = SynthMode::Tape;
  for (int i = 0; i < modeOps(SynthMode::Tape).layout->count; ++i)
    p.channels[0].params[static_cast<size_t>(i)] = modeOps(SynthMode::Tape).layout->params[i].def;
  REQUIRE(savePatchFileWithMeta((root / "Patches/01_tape.json").string(), p, PatchMeta{}));

  // AUTO: each folder of tapes is a set, however deep (4 levels at most).
  const auto autos = autoTapeFolders(root.string());
  REQUIRE(autos.size() == 2u);
  CHECK(autos[0].label == "Tapes/Maker/Flute/");
  CHECK(autos[0].name == "Flute");
  REQUIRE(autos[0].tapes.size() == 3u);
  CHECK(autos[0].tapes[0].source == "Tapes/Maker/Flute/flute_C4.wav");
  CHECK(autos[1].label == "Tapes/Maker/Strings/");

  TapeSet set;
  set.name = "Flute";
  set.tapes = autos[0].tapes;
  REQUIRE(saveTapeSet(root.string(), set));
  CHECK(fs::is_regular_file(root / "Tapes/Flute.json"));  // sets stay in Tapes/

  Rig r(root.string());
  r.tap(Key::Tab);
  r.tap(Key::C);
  r.tap(Key::K4);  // TAPESET
  REQUIRE(r.cs().tapeChooserOpen(0));
  REQUIRE(r.cs().tapeSets().size() == 1u);
  r.tap(Key::C);   // the saved sets
  r.tap(Key::K8);  // LOAD into group 1
  CHECK(!r.cs().tapeChooserOpen(0));
  auto groupSources = [&r](int g) {
    std::vector<std::string> out;
    for (const SampleSlot& s : r.p().samples)
      if (!src(s).empty() && s.group == g) out.push_back(src(s));
    return out;
  };
  CHECK((groupSources(0) == std::vector<std::string>{"Tapes/Maker/Flute/flute_C4.wav", "Tapes/Maker/Flute/flute_E4.wav",
                                                     "Tapes/Maker/Flute/flute_G4.wav"}));
  CHECK(r.synth.missingFiles().empty());  // all read through the folders

  // MOVE: group 1 to row 2; A's GROUP follows; the paths stay.
  r.tap(Key::K4);
  REQUIRE(r.cs().tapeChooserOpen(0));
  r.tap(Key::K6);
  r.tap(Key::X);
  r.tap(Key::Esc);
  CHECK(groupSources(0).empty());
  CHECK_EQ(groupSources(1).size(), 3u);
  CHECK_EQ(std::lround(r.p().channels[0].param("group")), 1);
  CHECK(r.p().groupName(1) == "Flute");
  // CLEAR: A plays it, so the second press empties it; the files stay.
  r.tap(Key::K7);
  r.tap(Key::K7);
  CHECK(groupSources(1).empty());
  CHECK(fs::exists(root / "Tapes/Maker/Flute/flute_C4.wav"));

  // EDIT (the group's zones), ADD: TAPES, into Maker/Strings, a tape there.
  r.tap(Key::K4);  // EDIT
  REQUIRE(r.cs().zoneListOpen(0));
  r.tap(Key::K4);  // ADD
  REQUIRE(r.cs().pickerOpen());
  r.picker();
  r.tap(Key::C);  // chip: TAPES
  ui::MaterialPicker* pk = r.picker();
  REQUIRE(r.pickerTo("Maker"));
  r.tap(Key::Enter);
  REQUIRE(r.pickerTo("Strings"));
  r.tap(Key::Enter);
  pk = r.picker();
  CHECK(pk->folderShown() == "Maker/Strings");
  REQUIRE(r.pickerTo("str_C3.wav"));
  r.tap(Key::Enter);
  CHECK(!r.cs().pickerOpen());
  const int z = r.cs().zone(0);
  CHECK(src(r.p().samples[static_cast<size_t>(z)]) == "Tapes/Maker/Strings/str_C3.wav");
  CHECK_EQ(r.p().samples[static_cast<size_t>(z)].group, 1);
  CHECK(r.synth.missingFiles().empty());
}

// v0.99.9 (suite aiff): the device's picker in an AIFF folder. Entering the
// folder selects its first file; a compressed AIFF-C is listed but refused
// ("cannot read this format"); an AIFF with a sustain loop is added and the
// Sampler takes its loop.
namespace {

std::string be(uint32_t v, int n) {
  std::string b;
  for (int i = n - 1; i >= 0; --i) b += static_cast<char>((v >> (8 * i)) & 0xFF);
  return b;
}
std::string aiffChunk(const char* id, const std::string& body) {
  return std::string(id, 4) + be(static_cast<uint32_t>(body.size()), 4) + body + (body.size() & 1 ? std::string(1, '\0') : std::string());
}
// 44.1 kHz mono 16 bit; comp "" (AIFF) or an AIFF-C compression; a forward loop [ls, le) when le > 0.
std::string aiffFile(uint32_t frames, const std::string& comp, uint32_t ls, uint32_t le) {
  std::string comm = be(1, 2) + be(frames, 4) + be(16, 2) + be(16383 + 15, 2) + be(44100u << 16, 4) + be(0, 4);
  if (!comp.empty()) comm += comp + std::string("\x04none\0", 6);
  std::string data = be(0, 4) + be(0, 4);
  for (uint32_t i = 0; i < frames; ++i) data += be(static_cast<uint16_t>(static_cast<int16_t>(8000.0 * std::sin(i * 0.05))), 2);
  std::string body = comp.empty() ? "AIFF" : "AIFC";
  body += aiffChunk("COMM", comm) + aiffChunk("SSND", data);
  if (le > 0) {
    body += aiffChunk("MARK", be(2, 2) + be(1, 2) + be(ls, 4) + std::string("\x01" "a", 2) + be(2, 2) + be(le, 4) + std::string("\x01" "b", 2));
    body += aiffChunk("INST", std::string("\x3c\x00\x00\x7f\x01\x7f", 6) + be(0, 2) + be(1, 2) + be(1, 2) + be(2, 2) + be(0, 6));
  }
  return "FORM" + be(static_cast<uint32_t>(body.size()), 4) + body;
}
void putBytes(const fs::path& p, const std::string& b) {
  fs::create_directories(p.parent_path());
  std::ofstream f(p, std::ios::binary);
  f.write(b.data(), static_cast<std::streamsize>(b.size()));
}

}  // namespace

TEST(aiff, device_picker_refuses_unreadable_and_takes_the_loop) {
  const fs::path root = freshRoot("v0999_picker");
  putBytes(root / "Samples/AIFF/a_packed.aif", aiffFile(4410, "ima4", 0, 0));
  putBytes(root / "Samples/AIFF/b_pad.aif", aiffFile(4410, "", 441, 3969));
  Patch p = samplerPatch({});
  REQUIRE(savePatchFileWithMeta((root / "Patches/01_s.json").string(), p, PatchMeta{}));
  Rig r(root.string());
  r.tap(Key::Tab);
  r.tap(Key::C);
  r.tap(Key::K4);  // ZONES
  r.tap(Key::K4);  // ADD
  REQUIRE(r.cs().pickerOpen());
  REQUIRE(r.pickerTo("AIFF"));
  r.tap(Key::Enter);
  ui::MaterialPicker* pk = r.picker();
  CHECK(pk->folderShown() == "AIFF");
  CHECK(pk->name(pk->row()) == "a_packed.aif");  // the first file, listed
  r.tap(Key::Enter);  // refused: the picker stays open, nothing added
  CHECK(r.cs().pickerOpen());
  CHECK(r.cs().zones(0).empty());
  REQUIRE(r.pickerTo("b_pad.aif"));
  r.tap(Key::Enter);
  CHECK(!r.cs().pickerOpen());
  REQUIRE(r.cs().zones(0).size() == 1u);
  const og::ChannelPatch& cp = r.p().channels[0];
  const og::ParamLayout& lay = *modeOps(cp.mode).layout;
  CHECK_EQ(std::lround(cp.params[static_cast<size_t>(lay.find("play_mode"))]), 1);
  CHECK(std::fabs(cp.params[static_cast<size_t>(lay.find("loop_start"))] - 0.1f) < 1e-6f);
  CHECK(std::fabs(cp.params[static_cast<size_t>(lay.find("loop_end"))] - 0.9f) < 1e-6f);
}
