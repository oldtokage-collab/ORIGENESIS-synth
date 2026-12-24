// v0.95 (SPEC 19 #81): languages (files, fallback, the CJK face order,
// romaji lyrics), patch meta (read, write, the factory set), saving and ★
// through the Synth, the PATCH list (search, filters, the unsaved-load
// confirmation, SPACE), PLAY's two-press patch switch, thumbnails.
#include <chrono>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "app.h"
#include "core/engine.h"
#include "core/lyrics.h"
#include "fx/fx_params.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "gfx/theme.h"
#include "i18n.h"
#include "input/input.h"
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

void run(Engine& e, double ms) {
  std::vector<float> l(128), r(128);
  for (int done = 0; done < static_cast<int>(ms * kSr / 1000.0); done += 128) e.process(l.data(), r.data(), 128);
}

std::string tmpDir(const char* name) {
  const std::string d = std::string(OG_TEST_TMP_DIR) + "/" + name;
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d + "/Patches", ec);
  return d;
}

void writeFile(const std::string& path, const std::string& text) {
  std::ofstream f(path, std::ios::binary);
  f << text;
}

std::string langDir() { return std::string(OG_SOURCE_DIR) + "/lang"; }

struct Rig {
  Engine engine;
  ui::Synth synth{engine};
  ui::App app{fonts(), &synth};
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  explicit Rig(const std::string& data = "") {
    engine.prepare(kSr);
    if (!data.empty() && synth.scanData(data) > 0) {
      synth.setSettingsDir(data);
      synth.selectPatch(0);
    } else {
      synth.useInitPatch();
    }
    run(engine, 20.0);
  }
  void act(Key k, int mode, const std::vector<Key>& mods = {}) {  // 0 tap, 1 down, 2 up
    std::vector<ui::KeyAction> acts;
    for (Key m : mods) in.keyDown(m, ms, acts);
    if (mode != 2) in.keyDown(k, ms, acts);
    if (mode != 1) in.keyUp(k, ms + 5.0, acts);
    for (Key m : mods) in.keyUp(m, ms + 6.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    run(engine, 30.0);
    ms += 30.0;
    app.draw(canvas, ms);
  }
  void tap(Key k, const std::vector<Key>& mods = {}) { act(k, 0, mods); }
  void toTab(ui::Tab t) {
    while (app.tab() != t) tap(Key::Tab);
  }
};

// A data folder with two factory patches.
std::string dataWithPatches(const char* name) {
  const std::string d = tmpDir(name);
  for (const char* f : {"04_FM_Glass_Bells.json", "02_VA_Acid_Bass.json"})
    fs::copy_file(std::string(OG_SOURCE_DIR) + "/tests/fixtures/factory_v0.98/" + f, d + "/Patches/" + f);
  return d;
}

}  // namespace

TEST(i18n, files_fallback_and_args) {
  const std::string d = tmpDir("v095_lang");
  writeFile(d + "/en.json", R"({"language": "English", "strings": {"a": "A", "b": "B {0} {1} {0}"}})");
  writeFile(d + "/xx.json", R"({"language": "Test", "font": "tc", "strings": {"a": "X"}})");
  const auto langs = ui::listLanguages(d);
  REQUIRE(langs.size() == 2u);
  CHECK(langs[1].code == "xx" && langs[1].name == "Test" && langs[1].font == "tc");
  REQUIRE(ui::setLanguage(d, "xx"));
  CHECK(ui::tr("a") == "X");
  CHECK(ui::tr("b") == "B {0} {1} {0}");  // missing in xx: English
  CHECK(ui::trf("b", {"1", "2"}) == "B 1 2 1");
  CHECK(ui::tr("no.such.id") == "no.such.id");
  CHECK(ui::languageFont() == "tc");
  // A missing language: English.
  std::string err;
  ui::setLanguage(d, "zz", &err);
  CHECK(ui::languageCode() == "en");
  CHECK(!err.empty());
  ui::setLanguage(langDir(), "en");
}

TEST(i18n, every_language_has_every_sentence) {
  // The four files of the repository: the same ids, nothing empty, every id
  // the code uses is in English.
  auto ids = [](const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    const nlohmann::json j = nlohmann::json::parse(in, nullptr, false, true);
    std::set<std::string> out;
    if (j.is_object() && j.contains("strings"))
      for (auto it = j["strings"].begin(); it != j["strings"].end(); ++it) {
        CHECK(it->is_string() && !it->get<std::string>().empty());
        out.insert(it.key());
      }
    return out;
  };
  const std::set<std::string> en = ids(langDir() + "/en.json");
  CHECK(en.size() > 60u);
  for (const char* l : {"ja", "zh-Hans", "zh-Hant"}) {
    const std::set<std::string> other = ids(langDir() + "/" + l + ".json");
    CHECK(other == en);
  }
  for (const char* id : {"header.typing", "play.unsaved_switch", "patch.unsaved_load", "save.saved", "perf.clear_confirm"})
    CHECK(en.count(id) == 1u);
}

TEST(i18n, cjk_face_order) {
  // The same character in the JP and the SC face: different shapes.
  ui::Fonts f;
  REQUIRE(f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts"));
  auto draw = [&](const char* font) {
    f.setCjkFirst(font);
    ui::Canvas c;
    c.clear(0);
    f.draw(c, ui::Face::Text, 20, 4, 40, "骨直", 0xFFFFFF);
    return c.pixels();
  };
  const auto jp = draw("jp"), sc = draw("sc"), tc = draw("tc"), jp2 = draw("jp");
  CHECK(jp != sc);
  CHECK(sc != tc);
  CHECK(jp == jp2);
  // A kana in the mono face falls back to the CJK faces (any language).
  f.setCjkFirst("sc");
  CHECK(f.width(ui::Face::Mono, 10, "あ") > 0);
}

TEST(i18n, romaji_lyrics) {
  std::array<Syllable, kMaxSyllables> s{};
  const int n = parseLyrics("konnichiwa kitte kyo fu matcha", s);
  std::string out;
  for (int i = 0; i < n; ++i) out += (i ? " " : "") + syllableRomaji(s[static_cast<size_t>(i)]);
  CHECK(out == "ko n ni chi wa ki tte kyo fu ma tcha");
}

TEST(library, meta_round_trip) {
  CHECK(patchFileStem("FM Glass Bells Dark!") == "fm_glass_bells_dark");
  CHECK(patchFileStem("ガラス") == "patch");
  CHECK(validTag("metal") && validTag("lo-fi") && !validTag("Metal") && !validTag("") && !validTag("a b"));
  const std::string id = newPatchId();
  CHECK(id.size() == 36u && id[14] == '4' && id != newPatchId());
  const std::string d = tmpDir("v095_meta");
  Patch p = makeInitPatch();
  p.setName("Meta Test");
  PatchMeta m;
  m.id = id;
  m.category = "BELL";
  m.tags = {"metal", "long"};
  m.author = "mika";
  m.appVersion = "0.95";
  REQUIRE(savePatchFileWithMeta(d + "/Patches/meta_test.json", p, m));
  Patch q;
  PatchMeta back;
  REQUIRE(loadPatchFileWithMeta(d + "/Patches/meta_test.json", q, back).ok);
  CHECK(back.id == id && back.category == "BELL" && back.tags == m.tags && back.author == "mika" && !back.factory);
  CHECK(std::string(q.name.data()) == "Meta Test");
  // The factory set: every patch has an id, a category and the factory mark.
  std::set<std::string> ids;
  for (const auto& e : fs::directory_iterator(std::string(OG_SOURCE_DIR) + "/patches/factory")) {
    Patch fp;
    PatchMeta fm;
    REQUIRE(loadPatchFileWithMeta(e.path().string(), fp, fm).ok);
    CHECK(!fm.id.empty() && patchCategoryIndex(fm.category) >= 0 && fm.factory && fm.author == "ORIGENESIS");
    ids.insert(fm.id);
  }
  CHECK(ids.size() == 64u);  // v0.99.19: the 64 of v1.0
}

TEST(library, facts) {
  const PatchFacts f = patchFacts(makeInitPatch());
  CHECK(f.enabled[0] && !f.enabled[1] && f.modes[0] == SynthMode::VA && !f.material && !f.imu);
  Patch s;
  REQUIRE(loadPatchFile(std::string(OG_SOURCE_DIR) + "/tests/fixtures/factory_v0.98/08_Sampler_Soft_Keys.json", s).ok);
  CHECK(patchFacts(s).material && !patchFacts(s).files.empty());
}

TEST(library, save_overwrite_and_favorites) {
  const std::string d = dataWithPatches("v095_save");
  {
    Rig r(d);
    REQUIRE(r.synth.library().size() == 2u);
    REQUIRE(r.synth.meta().factory);  // 02 VA Acid Bass (sorted first)
    r.synth.setFxParam(0, fxMixIndex(FxType::Drive), 0.37f);  // an edit
    REQUIRE(r.synth.edited());
    ui::Synth::SaveRequest q;
    q.name = "Acid Mine";
    q.category = "BASS";
    q.tags = {"acid"};
    q.author = "mika";
    q.overwrite = true;  // a factory patch: saved as a new file anyway
    q.favorite = 1;
    std::string err;
    bool exists = false;
    REQUIRE(r.synth.savePatch(q, false, &err, &exists));
    CHECK(fs::exists(d + "/Patches/acid_mine.json"));
    CHECK(r.synth.library().size() == 3u);
    CHECK(!r.synth.edited());
    CHECK(r.synth.patchName() == "Acid Mine");
    CHECK(!r.synth.meta().factory && !r.synth.meta().id.empty());
    CHECK(r.synth.favorite(r.synth.patchIndex()));
    // Saving as a new file over an existing one asks first.
    q.overwrite = false;
    CHECK(!r.synth.savePatch(q, false, &err, &exists));
    CHECK(exists);
    const std::string id = r.synth.meta().id;
    q.overwrite = true;  // now into its own file: the id stays
    REQUIRE(r.synth.savePatch(q, false, &err, &exists));
    CHECK(r.synth.meta().id == id);
  }
  // ★ and the author come back from settings.json.
  Rig r(d);
  int mine = -1;
  for (int i = 0; i < static_cast<int>(r.synth.library().size()); ++i)
    if (r.synth.library()[static_cast<size_t>(i)].name == "Acid Mine") mine = i;
  REQUIRE(mine >= 0);
  CHECK(r.synth.favorite(mine));
  CHECK(r.synth.author() == "mika");
  CHECK(r.synth.library()[static_cast<size_t>(mine)].meta.category == "BASS");
}

TEST(ui, patch_list_search_and_load) {
  const std::string d = dataWithPatches("v095_list");
  Rig r(d);
  r.toTab(ui::Tab::Patch);
  const ui::PatchScreen& ps = r.app.patchScreen();
  CHECK(ps.visible().size() == 2u);
  r.tap(Key::B);  // a letter starts the search
  r.tap(Key::E);
  r.tap(Key::L);
  CHECK(ps.textActive());
  CHECK(ps.state().query == "bel");
  REQUIRE(ps.visible().size() == 1u);
  r.tap(Key::Enter);  // the search stays, the list has the keys again
  CHECK(!ps.textActive());
  r.tap(Key::Esc);  // clears it
  CHECK(ps.state().query.empty());
  r.tap(Key::F);  // F is an arrow, not a search
  CHECK(!ps.textActive());
  r.tap(Key::X);
  r.tap(Key::N, {Key::Sym});  // "/" starts it too
  CHECK(ps.textActive() && ps.state().query.empty());
  r.tap(Key::Esc);
  // Loading with unsaved edits asks first.
  r.synth.setFxParam(0, fxMixIndex(FxType::Drive), 0.37f);  // an edit
  REQUIRE(r.synth.edited());
  const int before = r.synth.patchIndex();
  r.tap(Key::X);  // the second patch
  const int want = ps.selectedPatch();
  REQUIRE(want != before);
  r.tap(Key::Enter);
  CHECK(ps.confirming());
  CHECK(r.synth.patchIndex() == before);
  r.tap(Key::Esc);
  CHECK(!ps.confirming() && r.synth.edited());
  r.tap(Key::Enter);
  r.tap(Key::Enter);
  r.synth.waitLoad();  // v0.96.6: prepared in the background
  CHECK(r.synth.patchIndex() == want && !r.synth.edited());
  // SPACE: the selected patch while held.
  std::vector<ui::KeyAction> acts;
  r.in.keyDown(Key::Space, r.ms, acts);
  for (const auto& a : acts) r.app.handle(a, r.ms);
  CHECK(r.synth.auditioning());
  acts.clear();
  r.in.keyUp(Key::Space, r.ms + 50.0, acts);
  for (const auto& a : acts) r.app.handle(a, r.ms + 50.0);
  CHECK(!r.synth.auditioning());
  // Filters: MONO leaves none of these two (both poly), ★ only the starred.
  ui::PatchScreen::Filters f;
  (void)f;
  r.tap(Key::K4);  // FILTER: the chips
  r.tap(Key::C);   // POLY
  r.tap(Key::Enter);
  r.tap(Key::Enter);  // MONO
  CHECK(ps.state().filters.poly == 2);
  CHECK(ps.visible().size() == (r.synth.library()[0].facts.voices <= 1 ? 1u : 0u) + (r.synth.library()[1].facts.voices <= 1 ? 1u : 0u));
}

TEST(ui, patch_save_page) {
  const std::string d = dataWithPatches("v095_savepage");
  Rig r(d);
  r.toTab(ui::Tab::Patch);
  r.tap(Key::Esc);  // up to LIST SAVE CARD WAVES
  r.tap(Key::C);
  r.tap(Key::Enter);
  const ui::PatchScreen& ps = r.app.patchScreen();
  REQUIRE(ps.state().page == ui::PatchScreen::Page::Save);
  CHECK(ps.state().name == r.synth.patchName());
  CHECK(!ps.state().overwrite);  // a factory patch
  r.tap(Key::K8);  // NAME: typing
  CHECK(ps.textActive());
  for (int i = 0; i < 30; ++i) r.tap(Key::Del);
  for (Key k : {Key::M, Key::Y}) r.tap(k);
  r.tap(Key::Space);
  r.tap(Key::B, {Key::Shift});
  r.tap(Key::Enter);
  CHECK(ps.state().name == "my B");
  r.tap(Key::K7);  // TAG: a new one
  for (Key k : {Key::D, Key::A, Key::R, Key::K}) r.tap(k);
  r.tap(Key::Enter);
  CHECK(ps.state().tags.back() == "dark");
  r.tap(Key::K4);  // SAVE
  CHECK(fs::exists(d + "/Patches/my_b.json"));
  CHECK(ps.state().page == ui::PatchScreen::Page::List);
  CHECK(r.synth.patchName() == "my B");
  CHECK(r.synth.meta().tags.back() == "dark");
}

TEST(ui, play_unsaved_switch_needs_second_press) {
  const std::string d = dataWithPatches("v095_play");
  Rig r(d);
  r.synth.setFxParam(0, fxMixIndex(FxType::Drive), 0.37f);  // an edit
  const int before = r.synth.patchIndex();
  r.tap(Key::K0);
  CHECK(r.synth.patchIndex() == before);
  CHECK(r.app.playScreen().notice(r.ms) == ui::tr("play.unsaved_switch"));
  r.ms += 2500.0;  // too late: warns again
  r.tap(Key::K0);
  CHECK(r.synth.patchIndex() == before);
  r.tap(Key::K0);
  r.synth.waitLoad();  // v0.96.6: prepared in the background
  CHECK(r.synth.patchIndex() != before);
  CHECK(r.app.playScreen().notice(r.ms).empty());
  r.tap(Key::K9);  // not edited: at once
  r.synth.waitLoad();
  CHECK(r.synth.patchIndex() == before);
}

TEST(library, thumbnails) {
  ImageData img;
  REQUIRE(renderThumbnail(makeInitPatch(), nullptr, img));
  CHECK(img.width == 96 && img.height == 128);
  float sum = 0.0f;
  for (float v : img.pixels) sum += v;
  CHECK(sum > 1.0f);
  // A stop request ends a render.
  std::atomic<bool> stop{true};
  CHECK(!renderThumbnail(makeInitPatch(), nullptr, img, &stop));
  const std::string d = dataWithPatches("v095_thumb");
  const std::string f = d + "/Patches/02_VA_Acid_Bass.json";
  CHECK(thumbnailStale(d, f));
  REQUIRE(makeThumbnailFile(d, f));
  CHECK(!thumbnailStale(d, f));
  CHECK(fs::exists(d + "/Cache/Thumbs/02_VA_Acid_Bass.png"));
}

TEST(ui, every_screen_in_every_language) {
  for (const char* l : {"en", "ja", "zh-Hans", "zh-Hant"}) {
    ui::setLanguage(langDir(), l);
    fonts().setCjkFirst(ui::languageFont());
    Rig r(OG_TEST_DATA_DIR);
    for (int t = 0; t < ui::kTabCount; ++t) {
      r.tap(Key::Enter);
      r.tap(Key::X);
      r.tap(Key::Esc);
      r.tap(Key::Tab);
    }
    CHECK(r.app.tab() == ui::Tab::Play);
  }
  ui::setLanguage(langDir(), "en");
  fonts().setCjkFirst("jp");
}

TEST(ui, play_switch_shows_loading_in_the_header) {
  // v0.96.6: 9 / 0 prepares the patch in the background; the header says so
  // on every tab until it is handed over.
  Rig r(OG_TEST_DATA_DIR);
  REQUIRE(r.synth.selectPatch(7));  // 08 Sampler Soft Keys
  r.tap(Key::K0);                   // 09 Tape Flute: twelve tapes
  CHECK(r.synth.loading());
  CHECK(r.app.status().notice == ui::tr("header.loading"));
  for (int i = 0; i < 2000 && r.synth.loading(); ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    r.ms += 5.0;
    r.app.draw(r.canvas, r.ms);
  }
  CHECK(!r.synth.loading());
  CHECK(r.synth.patchName() == "09 Tape Flute");
  r.ms += 30.0;
  r.app.draw(r.canvas, r.ms);
  CHECK(r.app.status().notice.empty());
}

// --- v0.96.8: VOICE lyrics and chords played on the keyboard ---------------------

namespace {

// A data folder with one VOICE patch singing lyrics ("o ri je ne shi su").
std::string dataWithLyrics() {
  const std::string d = tmpDir("v0968_lyrics");
  fs::copy_file(std::string(OG_SOURCE_DIR) + "/assets/patches/v0.96.4/vocoder_voice_only.json", d + "/Patches/01_voice.json",
                fs::copy_options::overwrite_existing);
  return d;
}

struct KeyRig : Rig {
  using Rig::Rig;
  // Keys with their own times (Input -> App -> PLAY -> Synth -> Event::keyTime).
  void press(Key k, double keyMs) {
    std::vector<ui::KeyAction> acts;
    in.keyDown(k, keyMs, acts);
    for (const auto& a : acts) app.handle(a, ms);
  }
  void release(Key k, double keyMs) {
    std::vector<ui::KeyAction> acts;
    in.keyUp(k, keyMs, acts);
    for (const auto& a : acts) app.handle(a, ms);
  }
  void frame() {  // one screen frame of the simulator (about 30 per second)
    run(engine, 33.0);
    ms += 33.0;
    app.draw(canvas, ms);
  }
  uint32_t advances() { return engine.stats().lyricAdvances; }
};

}  // namespace

TEST(voice, staggered_chord_from_the_keyboard_sings_one_syllable) {
  KeyRig r(dataWithLyrics());
  REQUIRE(r.app.tab() == ui::Tab::Play);
  const uint32_t a0 = r.advances();
  // A, S, D pressed 0, 25 and 50 ms apart; each lands in a frame of its own,
  // so the engine sees them up to about 70 ms apart: one syllable.
  r.ms += 100.0;
  r.press(Key::A, r.ms);
  r.frame();
  r.press(Key::S, r.ms - 8.0);
  r.frame();
  r.press(Key::D, r.ms - 16.0);
  r.frame();
  CHECK_EQ(r.advances() - a0, 1u);
  for (Key k : {Key::A, Key::S, Key::D}) r.release(k, r.ms);
  r.frame();
  // The next chord: one more.
  r.press(Key::F, r.ms);
  r.press(Key::G, r.ms + 30.0);
  r.frame();
  CHECK_EQ(r.advances() - a0, 2u);
  for (Key k : {Key::F, Key::G}) r.release(k, r.ms);
  r.frame();
  // 70 ms apart (more than the 60 ms window): two syllables.
  r.press(Key::A, r.ms);
  r.frame();
  r.frame();
  r.press(Key::S, r.ms - 66.0 + 70.0);
  r.frame();
  CHECK_EQ(r.advances() - a0, 4u);
  for (Key k : {Key::A, Key::S}) r.release(k, r.ms);
  r.frame();
  // A fast trill (the earlier key released first): every note moves on.
  for (int i = 0; i < 4; ++i) {
    const Key k = i % 2 ? Key::S : Key::A;
    r.press(k, r.ms);
    r.frame();
    r.release(k, r.ms);
  }
  CHECK_EQ(r.advances() - a0, 8u);
  // A wider window from the settings: 100 ms joins the 70 ms pair.
  r.synth.setChordWindow(100.0f);
  r.frame();
  r.press(Key::A, r.ms);
  r.frame();
  r.frame();
  r.press(Key::S, r.ms - 66.0 + 70.0);
  r.frame();
  CHECK_EQ(r.advances() - a0, 9u);
}

TEST(voice, arp_notes_each_sing_a_syllable) {
  KeyRig r(dataWithLyrics());
  r.synth.setArp(true);
  r.frame();
  const uint32_t a0 = r.advances();
  const uint32_t n0 = r.engine.stats().arpNotes;
  r.press(Key::A, r.ms);
  r.press(Key::D, r.ms);
  r.press(Key::G, r.ms);
  for (int i = 0; i < 40; ++i) r.frame();  // 1.3 s of ARP
  const uint32_t notes = r.engine.stats().arpNotes - n0;
  std::printf("    ARP notes %u, syllables %u\n", notes, r.advances() - a0);
  CHECK(notes >= 3u);
  CHECK_EQ(r.advances() - a0, notes);
}

TEST(settings, chord_window_round_trip) {
  Settings s;
  CHECK(s.perform.chordWindowMs == 60.0f);
  s.perform.chordWindowMs = 95.0f;
  Settings back;
  REQUIRE(settingsFromJson(settingsToJson(s), back).ok);
  CHECK(back.perform.chordWindowMs == 95.0f);
  REQUIRE(settingsFromJson(R"({"perform":{"chord_window_ms":400}})", back).ok);
  CHECK(back.perform.chordWindowMs == 150.0f);
}


TEST(library, v09915_new_categories) {
  CHECK_EQ(kPatchCategoryCount, 14);
  for (const char* c : {"ORGAN", "STRINGS", "WIND", "DRUM"}) {
    CHECK(patchCategoryIndex(c) >= 10);
  }
  CHECK_EQ(patchCategoryIndex("SPLIT"), -1);
  CHECK(validTag("split"));

  const std::string d = tmpDir("v09915_cats");
  for (const char* c : {"ORGAN", "STRINGS", "WIND", "DRUM"}) {
    Patch p = makeInitPatch();
    p.setName((std::string("Test ") + c).c_str());
    PatchMeta m;
    m.id = newPatchId();
    m.category = c;
    m.tags = {"split"};
    const std::string pth = d + "/Patches/cat_" + std::string(c) + ".json";
    REQUIRE(savePatchFileWithMeta(pth, p, m));
    Patch q;
    PatchMeta back;
    REQUIRE(loadPatchFileWithMeta(pth, q, back).ok);
    CHECK(back.category == c);
    CHECK(back.tags.size() == 1u && back.tags[0] == "split");
  }
  // Device PatchScreen category filter reaches the 4 new categories.
  Rig r(d);
  r.toTab(ui::Tab::Patch);
  const ui::PatchScreen& ps = r.app.patchScreen();
  CHECK_EQ(ps.visible().size(), 4u);
  r.tap(Key::Z);  // focus Categories (left arrow from List)
  for (int i = 0; i < 12; ++i) r.tap(Key::X);  // ALL -> ★ -> 10 old -> ORGAN (index 12)
  CHECK_EQ(ps.state().category, 12);
  CHECK_EQ(ps.visible().size(), 1u);
  r.tap(Key::X);  // STRINGS
  CHECK_EQ(ps.visible().size(), 1u);
  r.tap(Key::X);  // WIND
  CHECK_EQ(ps.visible().size(), 1u);
  r.tap(Key::X);  // DRUM
  CHECK_EQ(ps.visible().size(), 1u);
  // SAVE screen draws cleanly with 14 categories across 3 rows.
  r.tap(Key::Esc);
  r.tap(Key::C);
  r.tap(Key::Enter);
  CHECK(ps.state().page == ui::PatchScreen::Page::Save);
}
