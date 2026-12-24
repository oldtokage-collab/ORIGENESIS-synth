// v0.99.34: the help screen (fn + H, UI_SPEC 15) and what came with it.
//   help.*      the key table against the running screens, the sentences in
//               every language, the keys while it is open, the manual's list
//   wrap_text.* where a line may break
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "app.h"
#include "camera.h"
#include "core/engine.h"
#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "help.h"
#include "help_export.h"
#include "help_table.h"
#include "i18n.h"
#include "input/input.h"
#include "material_lists.h"
#include "patch_json.h"
#include "synth.h"
#include "test.h"

using namespace og;
using ui::Key;
using ui::Tab;

namespace {

namespace fs = std::filesystem;

const std::vector<std::string> kLangs = {"ja", "en", "zh-Hans", "zh-Hant"};

ui::Fonts& fonts() {
  static ui::Fonts f;
  static bool once = false;
  if (!once) {
    once = true;
    f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts");
  }
  return f;
}

void useLang(const std::string& code) {
  std::string err;
  CHECK(ui::setLanguage(std::string(OG_SOURCE_DIR) + "/lang", code, &err));
  fonts().setCjkFirst(ui::languageFont());
}

struct Rig {
  Engine engine;
  ui::Synth synth{engine};
  ui::App app{fonts(), &synth};
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  explicit Rig(const std::string& data = "") {
    ui::MaterialLists::setInline(true);
    engine.prepare(48000.0);
    if (data.empty() || synth.scanData(data) <= 0) synth.useInitPatch();
    frame();
  }
  bool frame() {
    ms += 30.0;
    return app.draw(canvas, ms);
  }
  void send(std::vector<ui::KeyAction>& acts) {
    for (const auto& a : acts) app.handle(a, ms);
    acts.clear();
  }
  void down(Key k) {
    std::vector<ui::KeyAction> acts;
    in.keyDown(k, ms, acts);
    send(acts);
  }
  void up(Key k) {
    std::vector<ui::KeyAction> acts;
    in.keyUp(k, ms, acts);
    send(acts);
  }
  void tap(Key k, Key mod = Key::None) {
    if (mod != Key::None) down(mod);
    down(k);
    up(k);
    if (mod != Key::None) up(mod);
    frame();
  }
  void taps(std::initializer_list<Key> ks) {
    for (const Key k : ks) tap(k);
  }
  void to(Tab t) {
    for (int i = 0; i < 2 * ui::kTabCount && app.tab() != t; ++i) tap(Key::Tab);
    CHECK(app.tab() == t);
  }
  void help() { tap(Key::H, Key::Fn); }
  std::string scene() const {
    int n = 0;
    const ui::HelpScene* all = ui::helpScenes(&n);
    const ui::HelpState s = app.helpStateNow();
    return s.scene >= 0 && s.scene < n ? all[s.scene].id : "";
  }
  // The sounding notes the keys started.
  int voices() {
    std::vector<float> l(512), r(512);
    engine.process(l.data(), r.data(), 512);
    return engine.activeVoices();
  }
};

void report(const std::vector<std::string>& bad, const std::string& where) {
  for (const std::string& b : bad) ogtest::fail(__FILE__, __LINE__, where + ": " + b);
}

// Every page of the help for `s`, drawn; says what is cut or missing.
void drawAll(ui::HelpState s, const std::string& where) {
  static ui::Canvas c;
  for (int p = 0; p < ui::helpPages(s); ++p) {
    std::vector<std::string> bad;
    ui::drawHelp(c, fonts(), s, p, &bad);
    report(bad, where + " page " + std::to_string(p + 1));
  }
}

std::string mask(const std::string& s, const std::string& what) {
  return s.find(what) == std::string::npos ? "" : what;
}

}  // namespace

// Every scene, every soft key and both settings, in the four languages: a
// sentence is there and is shown whole.
TEST(help, every_sentence_fits_in_every_language) {
  int n = 0;
  const ui::HelpScene* all = ui::helpScenes(&n);
  CHECK(n > 80);
  for (const std::string& lang : kLangs) {
    useLang(lang);
    for (int i = 0; i < n; ++i) {
      std::vector<std::string> labels;
      std::istringstream groups(all[i].softs);
      for (std::string g; groups >> g;) {
        const ui::HelpGroup* gr = ui::helpGroup(g);
        CHECK(gr != nullptr);
        for (int k = 0; gr && k < gr->count; ++k) labels.push_back(gr->softs[k].label);
      }
      ui::HelpState s;
      s.scene = i;
      s.channel = 'B';
      s.slot = 2;
      for (int way = 0; way < 4; ++way) {  // the page, its page column, KEYS, the TOGGLE settings
        s.pages = way == 1;
        s.keys = way == 2;
        s.glitchToggle = s.tapeToggle = way == 3;
        for (size_t at = 0; at == 0 || at < labels.size(); at += 5) {
          for (size_t k = 0; k < 5; ++k) s.softs[k] = at + k < labels.size() ? labels[at + k] : "";
          drawAll(s, lang + " " + all[i].id);
        }
      }
    }
  }
  useLang("en");
}

// The running screens: every scene of the table is one they show, and every
// soft key they show there has its sentence.
TEST(help, every_screen_has_its_help) {
  useLang("en");
  std::set<std::string> seen;
  std::map<std::string, std::set<std::string>> softs;
  auto look = [&](Rig& r, const std::string& want) {
    const std::string id = r.scene();
    if (id != want) ogtest::fail(__FILE__, __LINE__, "the scene is " + id + ", not " + want);
    seen.insert(id);
    const ui::HelpState s = r.app.helpStateNow();
    for (const std::string& l : s.softs)
      if (!l.empty()) softs[id].insert(l);
    drawAll(s, "screen " + id);
    // And it opens there.
    r.help();
    if (!r.app.helpOpen()) ogtest::fail(__FILE__, __LINE__, "no help on " + id);
    r.help();
    CHECK(!r.app.helpOpen());
    if (r.scene() != want) ogtest::fail(__FILE__, __LINE__, "the help changed the screen of " + want);
  };
  const std::string data = OG_TEST_DATA_DIR;
  {
    Rig r;
    look(r, "play");
    r.to(Tab::A);
    r.synth.setChannelMode(0, false, SynthMode::VA);
    r.frame();
    look(r, "src.off");
  }
  static const std::pair<SynthMode, const char*> kModes[] = {
      {SynthMode::VA, "src.va"},           {SynthMode::FM, "src.fm"},         {SynthMode::Wavetable, "src.wt"},
      {SynthMode::Additive, "src.add"},    {SynthMode::Granular, "src.gran"}, {SynthMode::Sampler, "src.samp"},
      {SynthMode::Tape, "src.tape"},       {SynthMode::ImageSynth, "src.img"}, {SynthMode::Voice, "src.voice"},
      {SynthMode::Vector, "src.vector"},   {SynthMode::West, "src.west"},     {SynthMode::Modal, "src.modal"},
      {SynthMode::Vocoder, "src.vocoder"}, {SynthMode::Grand, "src.grand"}};
  CHECK_EQ(static_cast<int>(sizeof kModes / sizeof kModes[0]), kSynthModeCount);
  for (const auto& m : kModes) {
    Rig r(data);
    r.synth.setChannelMode(0, true, m.first);
    r.to(Tab::A);
    r.frame();
    look(r, m.second);
    r.tap(Key::C);  // into the page
    CHECK(!r.app.helpStateNow().pages);
    look(r, m.second);
    if (m.first == SynthMode::FM) {
      r.taps({Key::K6, Key::Enter});  // OP ▶, into it
      look(r, "src.fmop");
    } else if (m.first == SynthMode::Vector) {
      r.tap(Key::K7);  // PATH
      look(r, "src.vpath");
    } else if (m.first == SynthMode::Sampler) {
      r.tap(Key::K4);  // ZONES
      look(r, "src.zones");
      r.tap(Key::K4);  // ADD
      look(r, "pick");
    } else if (m.first == SynthMode::Tape) {
      r.tap(Key::K4);  // TAPESET
      look(r, "src.tapeset");
      r.tap(Key::C);  // the saved sets
      look(r, "src.tapeset");
      r.tap(Key::Z);
      r.tap(Key::K4);  // EDIT
      look(r, "src.tapelist");
      r.tap(Key::K7);  // AUTO
      look(r, "src.tapeauto");
    }
  }
  {
    Rig r(data);
    static const char* const k[kProcTypeCount] = {"slot.off",  "slot.filter", "slot.comb",  "slot.formant",
                                                  "slot.ring", "slot.shaper", "slot.imgflt"};
    r.to(Tab::A);
    r.tap(Key::X);  // SLOT 1
    for (int t = 0; t < kProcTypeCount; ++t) {
      for (int i = 0; i < kProcTypeCount && r.scene() != k[t]; ++i) r.tap(Key::K4);  // TYPE
      look(r, k[t]);
    }
    r.tap(Key::K5);  // IMAGE (IMG FLT)
    for (int i = 0; i < 40 && r.scene() != "slot.curve"; ++i) {
      const auto& rows = r.app.channelScreen().rows(0);
      const int row = r.app.channelScreen().state(0).row;
      if (rows[static_cast<size_t>(row)].kind == ui::ChannelScreen::Row::SlotParam && rows[static_cast<size_t>(row)].index == kImgFltSourceParam)
        r.tap(Key::C);
      else
        r.tap(r.app.channelScreen().state(0).focus == ui::ChannelScreen::Focus::Pages ? Key::C : i < 20 ? Key::X : Key::F);
    }
    look(r, "slot.curve");
    r.tap(Key::K6);  // EDIT
    look(r, "slot.curveedit");
  }
  {
    Rig r(data);
    r.to(Tab::A);
    r.taps({Key::X, Key::X, Key::X});
    look(r, "amp");
    r.tap(Key::C);
    look(r, "amp");
    r.to(Tab::Mod);
    for (const char* id : {"mod.env", "mod.lfo", "mod.matrix"}) {
      look(r, id);
      r.tap(Key::Enter);
      look(r, id);
      r.taps({Key::Esc, Key::Esc, Key::C});
    }
    r.to(Tab::Perf);
    for (const char* id : {"perf.arp", "perf.step", "perf.glitch", "perf.key", "perf.tape", "perf.loop"}) {
      look(r, id);
      r.tap(Key::Enter);
      look(r, id);
      r.taps({Key::Esc, Key::C});
    }
    r.to(Tab::Fx);
    look(r, "fx.list");
    for (const char* id : {"fx.drive", "fx.crush", "fx.chorus", "fx.tape", "fx.comb", "fx.delay", "fx.reverb", "fx.limiter"}) {
      r.tap(Key::Enter);
      look(r, id);
      r.tap(Key::Esc);
      const int pad = r.app.fxScreen().state().pad;
      r.tap(Key::C);
      if (r.app.fxScreen().state().pad == pad) r.taps({Key::X, Key::Z, Key::Z, Key::Z});
    }
  }
  {
    Rig r(data);
    ui::StillCamera cam(std::string(OG_SOURCE_DIR) + "/assets/images/landscape.png");
    r.app.setCamera(&cam);
    r.to(Tab::Img);
    look(r, "img.list");
    r.tap(Key::K5);  // FILE
    look(r, "img.files");
    r.tap(Key::Esc);
    r.tap(Key::K4);  // CAMERA
    look(r, "img.camera");
    r.tap(Key::K5);  // TIMER 3s
    look(r, "img.camera");
    r.tap(Key::Esc);
    for (int i = 0; i < 19 && r.synth.patch().images[0].empty(); ++i) {  // a patch with a picture
      r.synth.selectPatch(i);
      for (int k = 0; k < 200 && r.synth.loading(); ++k) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        r.frame();
      }
    }
    REQUIRE(!r.synth.patch().images[0].empty());
    r.app.imgScreen().openDevelop(0);
    r.frame();
    look(r, "img.develop");
    r.tap(Key::K5);  // PANEL ▶
    look(r, "img.curve");
    r.tap(Key::Esc);
    r.tap(Key::Z);
    look(r, "img.develop");
    CHECK(r.app.helpStateNow().pages);
    r.tap(Key::K7);  // PRESET
    look(r, "img.presets");
    seen.insert("img.shot");  // a picture just taken: needs the camera's file; its keys are checked above
  }
  {
    Rig r(data);
    r.to(Tab::Smp);
    for (const char* id : {"smp.files", "smp.rec", "smp.empty", "smp.empty", "smp.missing"}) {
      look(r, id);
      r.tap(Key::X);
    }
    r.app.smpScreen().openEdit("Samples/Factory/none.wav", r.ms);
    for (const auto& e : fs::recursive_directory_iterator(fs::path(data) / "Samples"))
      if (e.path().extension() == ".wav") {
        r.app.smpScreen().openEdit(fs::relative(e.path(), data).generic_string(), r.ms);
        break;
      }
    for (int i = 0; i < 100 && !r.app.smpScreen().editWork(); ++i) r.frame();
    r.frame();
    look(r, "smp.edit");
    r.tap(Key::K4);  // S
    look(r, "smp.edit");
    r.tap(Key::K4);  // E
    look(r, "smp.edit");
    r.taps({Key::Esc, Key::X});
    look(r, "smp.table");
    seen.insert("smp.take");  // the end of a recording: test_v0988 drives it; its keys are checked above
  }
  {
    Rig r(data);
    r.to(Tab::Patch);
    look(r, "patch.list");
    r.tap(Key::Z);
    look(r, "patch.cats");
    r.tap(Key::C);
    r.tap(Key::K4);  // FILTER
    look(r, "patch.filter");
    r.taps({Key::X, Key::K7});  // MENU
    look(r, "patch.menu");
    r.taps({Key::Esc, Key::Esc});
    CHECK(r.app.helpStateNow().pages);
    look(r, "patch.list");
    r.tap(Key::C);
    look(r, "patch.save");
    r.tap(Key::C);
    look(r, "patch.card");
    r.app.patchScreen().openWaves(0);
    r.frame();
    look(r, "patch.waves");
    r.tap(Key::K4);  // WAV
    look(r, "patch.files");
    r.tap(Key::Esc);
    r.tap(Key::Enter);
    look(r, "patch.waverow");
  }
  {
    Rig r(data);
    r.to(Tab::Set);
    for (const char* id : {"set.midi", "set.keyboard", "set.pad", "set.audio", "set.language", "set.display", "set.camera", "set.info"}) {
      look(r, id);
      if (std::string(id) != "set.info") r.tap(Key::X);
    }
    r.tap(Key::K4);  // LICENSE
    look(r, "set.license");
    r.taps({Key::Esc, Key::K5});  // WEB
    look(r, "set.web");
    r.taps({Key::Esc, Key::K8});  // RESET
    look(r, "set.reset");
    r.tap(Key::Esc);
    while (r.app.setScreen().state().page != ui::SetScreen::Midi) r.tap(Key::F);
    r.tap(Key::K7);  // OUT
    look(r, "set.midiout");
    r.taps({Key::K7, Key::K8});  // BLE
    look(r, "set.ble");
    seen.insert("set.patch");  // LOAD PATCH's list (a MIDI Learn row): no soft keys of its own
  }
  int n = 0;
  const ui::HelpScene* all = ui::helpScenes(&n);
  for (int i = 0; i < n; ++i)
    if (!seen.count(all[i].id)) ogtest::fail(__FILE__, __LINE__, std::string("never shown: ") + all[i].id);
}

// While it is open the instrument goes on and nothing else changes.
TEST(help, only_the_instrument_goes_on_under_it) {
  useLang("en");
  Rig r;
  const std::string before = patchToJson(r.synth.patch());
  r.help();
  REQUIRE(r.app.helpOpen());
  CHECK_EQ(r.app.helpPage(), 0);
  r.down(Key::A);
  CHECK(r.voices() > 0);  // a note
  r.up(Key::A);
  r.down(Key::A);
  r.down(Key::Del);  // stop every sound
  r.up(Key::Del);
  r.up(Key::A);
  const int oct = r.app.playScreen().octave();
  r.tap(Key::M);
  CHECK_EQ(r.app.playScreen().octave(), oct + 1);
  r.tap(Key::N);
  // Soft keys, mutes, FX, patches, the tilt, tab: not now.
  const bool arp = r.synth.arpSettings().on;
  r.taps({Key::K4, Key::K5, Key::K6, Key::K7, Key::K8, Key::K1, Key::K9, Key::K0, Key::C, Key::Enter});
  r.tap(Key::K5, Key::Fn);
  r.tap(Key::T, Key::Fn);
  r.tap(Key::K, Key::Fn);
  r.tap(Key::K9, Key::Ctrl);
  r.tap(Key::Ctrl);
  CHECK(r.app.helpOpen());
  CHECK(!r.app.keysMode());
  CHECK_EQ(r.synth.arpSettings().on, arp);
  CHECK(patchToJson(r.synth.patch()) == before);
  CHECK(r.app.tab() == Tab::Play);
  // TAB: 1 2 3 1; Shift+TAB back.
  r.tap(Key::Tab);
  CHECK_EQ(r.app.helpPage(), 1);
  r.taps({Key::Tab, Key::Tab});
  CHECK_EQ(r.app.helpPage(), 0);
  r.tap(Key::Tab, Key::Shift);
  CHECK_EQ(r.app.helpPage(), 2);
  r.tap(Key::J, Key::Fn);
  CHECK(r.app.takeScreenshotRequest());
  CHECK(r.app.helpOpen());
  r.tap(Key::Esc);
  CHECK(!r.app.helpOpen());
  // A GLITCH held before it opened ends when it is let go.
  r.down(Key::K8);
  CHECK(r.synth.glitchHeld());
  r.down(Key::Fn);
  r.down(Key::H);
  r.up(Key::H);
  r.up(Key::Fn);
  CHECK(r.app.helpOpen());
  r.up(Key::K8);
  CHECK(!r.synth.glitchHeld());
}

TEST(help, esc_closes_it_and_nothing_behind) {
  Rig r;
  r.to(Tab::A);
  r.tap(Key::C);
  REQUIRE(!r.app.helpStateNow().pages);
  r.help();
  r.tap(Key::Esc);
  CHECK(!r.app.helpOpen());
  CHECK(!r.app.helpStateNow().pages);  // still in the page
  // Held: the end, as on every screen.
  r.help();
  r.down(Key::Esc);
  CHECK(!r.app.helpOpen());
  r.ms += ui::App::kQuitHintMs + 100.0;
  r.frame();
  CHECK(r.app.quitAsked());
  r.up(Key::Esc);
  r.frame();
  CHECK(!r.app.quitAsked());
}

TEST(help, not_over_a_question_or_typing) {
  Rig r(OG_TEST_DATA_DIR);
  r.to(Tab::Patch);
  r.tap(Key::P);  // the search
  REQUIRE(r.app.patchScreen().textActive());
  r.help();
  CHECK(!r.app.helpOpen());
}

// The keyboard mode of the edit screens has its own list, and plays on.
TEST(help, keyboard_mode) {
  useLang("en");
  Rig r;
  r.to(Tab::A);
  r.tap(Key::Ctrl);
  REQUIRE(r.app.keysMode());
  CHECK(r.app.helpStateNow().keys);
  drawAll(r.app.helpStateNow(), "KEYS");
  r.help();
  r.down(Key::A);
  CHECK(r.voices() > 0);
  r.up(Key::A);
  r.tap(Key::Ctrl);
  CHECK(r.app.keysMode());
}

// Drawn when something of it changes, not with every frame of the meters.
TEST(help, drawn_once) {
  Rig r(OG_TEST_DATA_DIR);
  r.down(Key::A);
  r.voices();
  r.help();
  REQUIRE(r.app.helpOpen());
  for (int i = 0; i < 40; ++i) r.frame();  // the key notices go
  int drawn = 0;
  for (int i = 0; i < 30; ++i) {
    std::vector<float> a(1440), b(1440);
    r.engine.process(a.data(), b.data(), 1440);
    if (r.frame()) ++drawn;
  }
  CHECK(drawn <= 3);  // the voices of the header
  // The picture under it does not come back when it closes.
  r.up(Key::A);
  r.help();
  ui::Canvas c;
  CHECK(r.app.draw(c, r.ms + 30.0, true));
}

TEST(help, the_list_for_the_manual) {
  for (const std::string& lang : kLangs) {
    useLang(lang);
    std::ifstream f(std::string(OG_SOURCE_DIR) + "/docs/keys/" + lang + ".md", std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    std::string have = ss.str();
    have.erase(std::remove(have.begin(), have.end(), '\r'), have.end());
    if (have != ui::helpMarkdown())
      ogtest::fail(__FILE__, __LINE__, "docs/keys/" + lang + ".md is old: run build/tools/og_help --out docs/keys");
    // Not in the manual, not in the help (UI_SPEC 15).
    for (const char* secret : {"lizard", "secret", "8-bit", "8bit", "トカゲ"}) CHECK(mask(have, secret).empty());
  }
  useLang("en");
}

// 、。） and the like never begin a line, （ never ends one, Latin words stay whole.
TEST(wrap_text, line_breaks) {
  for (const std::string& lang : kLangs) {
    useLang(lang);
    std::ifstream f(std::string(OG_SOURCE_DIR) + "/lang/" + lang + ".json", std::ios::binary);
    std::string line;
    int checked = 0;
    while (std::getline(f, line)) {
      const size_t a = line.find("\": \"");
      if (a == std::string::npos) continue;
      const std::string text = line.substr(a + 4, line.find_last_of('"') - a - 4);
      if (text.size() < 30 || text.find('\\') != std::string::npos) continue;
      for (const int w : {90, 151, 290}) {
        const auto lines = ui::wrapText(fonts(), ui::Face::Text, 9, text, w, 0);
        std::string joined;
        for (size_t i = 0; i < lines.size(); ++i) {
          for (const char* c : {"）", "。", "、", "・", "」", "，", "："})
            if (i > 0 && lines[i].rfind(c, 0) == 0) ogtest::fail(__FILE__, __LINE__, "a line begins with " + std::string(c) + ": " + text);
          for (const char* c : {"（", "「"}) {
            const std::string s = c;
            if (i + 1 < lines.size() && lines[i].size() >= s.size() && lines[i].compare(lines[i].size() - s.size(), s.size(), s) == 0)
              ogtest::fail(__FILE__, __LINE__, "a line ends with " + s + ": " + text);
          }
          CHECK(fonts().width(ui::Face::Text, 9, lines[i]) <= w);
          joined += lines[i];
        }
        std::string whole = text;
        whole.erase(std::remove(whole.begin(), whole.end(), ' '), whole.end());
        joined.erase(std::remove(joined.begin(), joined.end(), ' '), joined.end());
        CHECK(joined == whole);  // nothing is lost
        ++checked;
      }
    }
    CHECK(checked > 100);
  }
  useLang("ja");
  const auto even = ui::wrapEven(fonts(), ui::Face::Text, 9, "条件で絞り込む", 50, 3);
  REQUIRE(even.size() == 2);
  CHECK(even[0] == "条件で");
  CHECK(even[1] == "絞り込む");
  useLang("en");
}

// --- v0.99.34: what the manual's writing found, and the small conveniences -----------

// A's MAX VOICES said the weight's voices; PLAY shows (and the engine gives) fewer.
TEST(v09934, max_voices_is_what_sounds) {
  Rig r;
  r.synth.setChannelMode(0, true, SynthMode::Grand);
  r.frame();
  CHECK_EQ(r.app.status().maxVoices, r.synth.voiceCount());
  CHECK_EQ(r.synth.voiceCount(), 8);  // GRAND's own limit
}

// Shift + 4: the channels in their colours are drawn on SCOPE only; the title
// ("A B C") changed on the other pictures too.
TEST(v09934, shift_4_only_on_scope) {
  Rig r;
  auto picture = [&] {
    r.app.draw(r.canvas, r.ms, true);
    return r.canvas.pixels();
  };
  const auto scope = picture();
  r.tap(Key::K4, Key::Shift);
  for (int i = 0; i < 20; ++i) r.frame();
  CHECK(picture() != scope);
  r.tap(Key::K4, Key::Shift);
  r.taps({Key::K4, Key::K4});
  REQUIRE(r.app.play().view == 2);  // SPECTRUM
  for (int i = 0; i < 20; ++i) r.frame();
  const auto spectrum = picture();
  r.tap(Key::K4, Key::Shift);
  for (int i = 0; i < 20; ++i) r.frame();
  CHECK(picture() == spectrum);
  r.taps({Key::K4, Key::K4});
  for (int i = 0; i < 20; ++i) r.frame();
  CHECK(picture() == scope);  // nor later on SCOPE
}

// A STEP preset plays only with PATTERN = STEP: it is set, the ARP's ON / OFF is not.
TEST(v09934, a_step_preset_sets_the_pattern) {
  Rig r;
  for (const bool on : {false, true}) {
    r.synth.setArpPattern(ArpPattern::Up);
    r.synth.setArp(on);
    CHECK(r.synth.loadStepPreset(3));
    CHECK(r.synth.arpSettings().pattern == ArpPattern::Step);
    CHECK_EQ(r.synth.arpSettings().on, on);
    CHECK(!r.synth.loadStepPreset(4));  // it was STEP already
  }
}

// fn + 1 .. 7: said on every screen.
TEST(v09934, fx_bypass_is_said) {
  Rig r;
  for (const Tab t : {Tab::Play, Tab::A, Tab::Patch, Tab::Set}) {
    r.to(t);
    r.tap(Key::K6, Key::Fn);
    CHECK(r.app.status().notice.rfind("DELAY O", 0) == 0);
    const std::string one = r.app.status().notice;
    r.tap(Key::K6, Key::Fn);
    CHECK(r.app.status().notice.rfind("DELAY O", 0) == 0);
    CHECK(r.app.status().notice != one);
    for (int i = 0; i < 60; ++i) r.frame();
    CHECK(r.app.status().notice.empty());
  }
}

// SAVE of a random patch: its name is there to be kept.
TEST(v09934, save_offers_the_random_name) {
  Rig r(OG_TEST_DATA_DIR);
  r.synth.generateRandomPatch(7);
  r.frame();
  const std::string name = r.synth.patchName();
  REQUIRE(name.rfind("Rand ", 0) == 0);
  r.to(Tab::Patch);
  r.taps({Key::Esc, Key::Esc});
  REQUIRE(r.app.helpStateNow().pages);
  r.tap(Key::C);
  REQUIRE(r.app.patchScreen().state().page == ui::PatchScreen::Page::Save);
  r.tap(Key::Enter);
  if (r.app.patchScreen().state().name != name)
    ogtest::fail(__FILE__, __LINE__, "\"" + r.app.patchScreen().state().name + "\", not \"" + name + "\"");
}
