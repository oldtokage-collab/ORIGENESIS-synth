// v0.95.1 (SPEC 19 #82): the IME spellings of VOICE lyrics (thi dhi twu dwu
// swi zwi thu dhu), patch cards with TrueType text and meta, the CARD page
// (export, import), the WAVES page (built-in, image, clear, uses, audition),
// the USER WAVE rows of VA / FM.
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "app.h"
#include <stb/stb_image_write.h>
#include "card_text.h"
#include "core/engine.h"
#include "core/lyrics.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "i18n.h"
#include "input/input.h"
#include "modes/mode.h"
#include "patch_card.h"
#include "patch_meta.h"
#include "synth.h"
#include "test.h"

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

std::string dataDir(const char* name) {
  const std::string d = std::string(OG_TEST_TMP_DIR) + "/" + name;
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d + "/Patches", ec);
  for (const char* f : {"04_FM_Glass_Bells.json", "10_ImageSynth_Ruins.json"})
    fs::copy_file(std::string(OG_SOURCE_DIR) + "/tests/fixtures/factory_v0.98/" + f, d + "/Patches/" + f);
  fs::create_directories(d + "/Images", ec);
  fs::copy_file(std::string(OG_SOURCE_DIR) + "/assets/images/landscape.png", d + "/Images/landscape.png");
  return d;
}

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
  void tap(Key k, const std::vector<Key>& mods = {}) {
    std::vector<ui::KeyAction> acts;
    for (Key m : mods) in.keyDown(m, ms, acts);
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (Key m : mods) in.keyUp(m, ms + 6.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    run(engine, 30.0);
    ms += 30.0;
    app.draw(canvas, ms);
  }
  void toTab(ui::Tab t) {
    while (app.tab() != t) tap(Key::Tab);
  }
  void toPage(int page) {  // PATCH: LIST SAVE CARD WAVES
    toTab(ui::Tab::Patch);
    tap(Key::Esc);
    for (int i = 0; i < page; ++i) tap(Key::C);
    tap(Key::Enter);
  }
};

std::string kana(const char* text) {
  Lyrics l;
  l.setText(text);
  return lyricsKana(l);
}

std::string romaji(const char* text) {
  Lyrics l;
  l.setText(text);
  std::string out;
  for (int i = 0; i < l.count; ++i) out += (i ? " " : "") + syllableRomaji(l.syllables[static_cast<size_t>(i)]);
  return out;
}

}  // namespace

TEST(voice, ime_spellings) {
  CHECK(kana("thi dhi twu dwu swi zwi thu dhu") == "てぃ でぃ とぅ どぅ すぃ ずぃ てゅ でゅ");
  // The old spellings stay.
  CHECK(kana("ti di tu du si zi tyu") == "ち じ つ ず し じ ちゅ");
  // Loan words: デュエット, パーティー, っ before the new ones.
  CHECK(kana("dhuetto") == "でゅ え っと");
  CHECK(kana("pa-thi-") == "ぱ ー てぃ ー");
  CHECK(kana("tthi") == "ってぃ");
  // Romaji reads back to the same syllables.
  CHECK(romaji("thi dhi twu dwu swi zwi thu dhu") == "thi dhi twu dwu swi zwi thu dhu");
  CHECK(romaji("dhuetto") == "dhu e tto");
  CHECK(kana(romaji("dhuetto pa-thi- tthi chi tsu").c_str()) == kana("dhuetto pa-thi- tthi chi tsu"));
  // The sound: てゅ is a t with the y glide (like きゅ), てぃ a plain t.
  std::array<Syllable, kMaxSyllables> s{};
  REQUIRE(parseLyrics("thu thi", s) == 2);
  CHECK(s[0].consonant == Consonant::T && s[0].vowel == 2 && (s[0].flags & kPalatal));
  CHECK(s[1].consonant == Consonant::T && s[1].vowel == 1 && !(s[1].flags & kPalatal));
}

// ひゅ and ふゅ are two sounds (hyu was read as ふゅ, and fyu not at all).
TEST(voice, hyu_and_fyu) {
  CHECK(kana("hyu fyu hu fu") == "ひゅ ふゅ ふ ふ");
  CHECK(kana("hya hyo fya fyo") == "ひゃ ひょ ふゃ ふょ");
  CHECK(kana("fa fi fe fo") == "ふぁ ふぃ ふぇ ふぉ");
  CHECK(romaji("hyu fyu hu fu hya fyo") == "hyu fyu fu fu hya fyo");
  CHECK(kana(romaji("hhyu ffyu").c_str()) == "っひゅ っふゅ");
  std::array<Syllable, kMaxSyllables> s{};
  REQUIRE(parseLyrics("hyu fyu hu", s) == 3);
  CHECK(s[0].consonant == Consonant::H && (s[0].flags & kPalatal));
  CHECK(s[1].consonant == Consonant::F && (s[1].flags & kPalatal));
  CHECK(s[2].consonant == Consonant::F && !(s[2].flags & kPalatal));
}

TEST(card, ttf_text_and_meta) {
  Patch p = makeInitPatch();
  p.setName("ガラスのベル");
  PatchMeta m;
  m.id = "must-not-travel";
  m.category = "BELL";
  m.tags = {"glass"};
  m.author = "mika";
  ui::FontCardText text(fonts());
  CardOptions opt;
  opt.text = &text;
  opt.meta = &m;
  PatchCard card;
  REQUIRE(makePatchCard(p, ImageData{}, opt, card));
  CHECK(card.displayName == "ガラスのベル");
  // The title row has the name drawn (not the dot font's "??????").
  int lit = 0;
  for (int y = 34; y < 80; ++y)
    for (int x = 24; x < 300; ++x) lit += card.rgb[(static_cast<size_t>(y) * kCardWidth + static_cast<size_t>(x)) * 3] > 150;
  CHECK(lit > 200);
  // The meta comes back from the chunk and from the QR code alone; never the id.
  for (bool chunk : {true, false}) {
    const CardReadResult r = readPatchCardBytes(encodePatchCardPng(card, chunk));
    REQUIRE(r.ok);
    CHECK(r.source == (chunk ? CardSource::Chunk : CardSource::Qr));
    CHECK(r.meta.category == "BELL" && r.meta.tags == m.tags && r.meta.author == "mika" && r.meta.id.empty());
    CHECK(std::string(r.patch.name.data()) == "ガラスのベル");
  }
  // Without a renderer the dot font draws, as before.
  CardOptions dots;
  PatchCard old;
  REQUIRE(makePatchCard(p, ImageData{}, dots, old));
  CHECK(old.displayName == "??????");
}

TEST(ui, card_export_and_import) {
  const std::string d = dataDir("v0951_card");
  Rig r(d);
  r.toPage(2);
  const ui::PatchScreen& ps = r.app.patchScreen();
  REQUIRE(ps.state().page == ui::PatchScreen::Page::Card);
  CHECK(ps.card().width == kCardWidth && ps.card().qrVersion > 0);
  r.tap(Key::K4);  // EXPORT: the sound on a thread, then the file
  for (int i = 0; i < 400 && (ps.exporting() || !fs::exists(d + "/Cards/04_fm_glass_bells.png")); ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    r.tap(Key::F);  // a frame
  }
  REQUIRE(fs::exists(d + "/Cards/04_fm_glass_bells.png"));
  // IMPORT: runs on a worker thread with "Loading...", then becomes the playing patch.
  auto waitImport = [&] {
    for (int i = 0; i < 400 && ps.importing(); ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      r.tap(Key::F);  // drives App::draw -> PatchScreen::update
    }
    REQUIRE(!ps.importing());
  };
  r.synth.selectPatch(1);
  r.tap(Key::K5);
  REQUIRE(ps.picking());
  r.tap(Key::Enter);
  CHECK(!ps.picking());
  waitImport();
  CHECK(r.synth.patchName() == "04 FM Glass Bells");
  CHECK(r.synth.edited() && r.synth.patchIndex() == -1);
  CHECK(r.synth.meta().category == "BELL" && r.synth.meta().id.empty() && !r.synth.meta().factory);
  // Japanese filename in Cards/ is listed and imported by PatchScreen (og_zero / og_sim).
  const std::string jpCard =
      d + "/Cards/\xE3\x82\xB9\xE3\x82\xAF\xE3\x83\xAA\xE3\x83\xBC\xE3\x83\xB3"
      "\xE3\x82\xB7\xE3\x83\xA7\xE3\x83\x83\xE3\x83\x88 (33).png";
  std::error_code rmEc;
  fs::rename(fs::path(d + "/Cards/04_fm_glass_bells.png"), fs::path(jpCard), rmEc);
  REQUIRE(!rmEc && fs::exists(fs::path(jpCard)));
  r.synth.selectPatch(1);
  r.tap(Key::K5);
  REQUIRE(ps.picking());
  r.tap(Key::Enter);
  CHECK(!ps.picking());
  waitImport();
  CHECK(r.synth.patchName() == "04 FM Glass Bells");
  // v0.99.21: JPEG card (.jpg) in Cards/ is also listed and imported via QR.
  fs::remove(fs::path(jpCard), rmEc);
  std::string jpgBytes;
  stbi_write_jpg_to_func(
      [](void* ctx, void* data, int size) {
        static_cast<std::string*>(ctx)->append(static_cast<const char*>(data), static_cast<size_t>(size));
      },
      &jpgBytes, ps.card().width, ps.card().height, 3, ps.card().rgb.data(), 85);
  REQUIRE(!jpgBytes.empty());
  {
    std::ofstream jf(fs::path(d + "/Cards/photo_card.jpg"), std::ios::binary);
    jf.write(jpgBytes.data(), static_cast<std::streamsize>(jpgBytes.size()));
  }
  r.synth.selectPatch(1);
  r.tap(Key::K5);
  REQUIRE(ps.picking());
  r.tap(Key::Enter);
  CHECK(!ps.picking());
  waitImport();
  CHECK(r.synth.patchName() == "04 FM Glass Bells");
  // QR: shown large, any key closes it.
  r.tap(Key::K6);
  r.tap(Key::X);
}

TEST(ui, waves_page) {
  const std::string d = dataDir("v0951_waves");
  Rig r(d);
  r.synth.selectPatch(1);  // 10 Image Synth Ruins: a picture in slot 1
  REQUIRE(!r.synth.patch().images[0].empty());
  r.toPage(3);
  const ui::PatchScreen& ps = r.app.patchScreen();
  REQUIRE(ps.state().page == ui::PatchScreen::Page::Waves);
  r.tap(Key::K6);  // BUILT-IN: the first, then the next
  CHECK(std::string(r.synth.patch().waves[0].source.data()) == "builtin:sine");
  r.tap(Key::K6);
  CHECK(std::string(r.synth.patch().waves[0].source.data()) == "builtin:triangle");
  CHECK(r.synth.edited());
  run(r.engine, 50.0);
  REQUIRE(r.synth.resources() && r.synth.resources()->waves[0] != nullptr);
  r.tap(Key::C);  // wave 2: a row of the picture
  r.tap(Key::K5);
  CHECK(std::string(r.synth.patch().waves[1].source.data()) == "image:1?row=63");
  r.tap(Key::Enter);  // the rows: ROW
  r.tap(Key::X);
  r.tap(Key::C, {Key::Shift});
  CHECK(std::string(r.synth.patch().waves[1].source.data()) == "image:1?row=73");
  r.tap(Key::Esc);
  // Used by: OSC1 of A when its wave is USER and it points here.
  r.synth.setChannelMode(0, true, SynthMode::VA);
  const ParamLayout& lay = *modeOps(SynthMode::VA).layout;
  r.synth.setParam(0, lay.find("main_wave"), static_cast<float>(lay.params[lay.find("main_wave")].nameCount - 1));
  r.synth.setParam(0, lay.find("main_user"), 2.0f);
  const std::vector<std::string> uses = r.synth.waveUses(1);
  REQUIRE(uses.size() == 1u);
  CHECK(uses[0] == "A OSC1");
  // CLEAR: twice within 2 s.
  r.tap(Key::K8);
  CHECK(!r.synth.patch().waves[1].empty());
  CHECK(ps.message().find("A OSC1") != std::string::npos);
  r.tap(Key::K8);
  CHECK(r.synth.patch().waves[1].empty());
  // SPACE: the selected wave alone while held.
  r.tap(Key::Z);
  std::vector<ui::KeyAction> acts;
  r.in.keyDown(Key::Space, r.ms, acts);
  for (const auto& a : acts) r.app.handle(a, r.ms);
  CHECK(r.synth.auditioning());
  acts.clear();
  r.in.keyUp(Key::Space, r.ms + 50.0, acts);
  for (const auto& a : acts) r.app.handle(a, r.ms + 50.0);
  CHECK(!r.synth.auditioning());
}

TEST(ui, user_wave_rows) {
  Rig r;
  const ParamLayout& va = *modeOps(SynthMode::VA).layout;
  CHECK(std::string(va.params[va.find("main_user")].label) == "OSC1 USER WAVE");
  const ParamLayout& fm = *modeOps(SynthMode::FM).layout;
  CHECK(std::string(fm.params[fm.find("op2_wave")].label) == "USER WAVE");
  // VA: the row shows only while OSC1 WAVE is USER.
  auto hasRow = [&](int index) {
    for (const auto& row : r.app.channelScreen().rows(0))
      if (row.kind == ui::ChannelScreen::Row::Param && row.index == index) return true;
    return false;
  };
  r.toTab(ui::Tab::A);
  r.tap(Key::C);  // into the SOURCE rows
  CHECK(!hasRow(va.find("main_user")));
  r.synth.setParam(0, va.find("main_wave"), static_cast<float>(va.params[va.find("main_wave")].nameCount - 1));
  CHECK(hasRow(va.find("main_user")));
  // ENTER on it: PATCH > WAVES (no wave set: the first free one).
  const auto rows = r.app.channelScreen().rows(0);
  int at = 0;
  for (int i = 0; i < static_cast<int>(rows.size()); ++i)
    if (rows[static_cast<size_t>(i)].kind == ui::ChannelScreen::Row::Param && rows[static_cast<size_t>(i)].index == va.find("main_user"))
      at = i;
  while (r.app.channelScreen().state(0).row < at) r.tap(Key::X);
  r.tap(Key::Enter);
  CHECK(r.app.tab() == ui::Tab::Patch);
  CHECK(r.app.patchScreen().state().page == ui::PatchScreen::Page::Waves);
  CHECK(r.app.patchScreen().state().wave == 0);
}
