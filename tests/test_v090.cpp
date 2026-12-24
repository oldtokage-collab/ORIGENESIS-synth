// v0.90: the screens of the remaining modes and VOICE. Engine: lyrics handed
// over by pointer without a fade, what a sounding voice shows
// (ModeOps::display). Parameters: units from the key / range. UI: the lyrics
// entry, the modes' soft keys, the graphs following the voice.
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "modes/mode.h"
#include "patch_json.h"
#include "resource_loader.h"
#include "synth.h"
#include "test.h"

using namespace og;
using og::ui::Key;

namespace {

constexpr double kSr = 48000.0;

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

Patch voicePatch(const char* lyrics) {
  Patch p = makeInitPatch();
  p.channels[0].setMode(SynthMode::Voice);
  p.voice.voices = 1;
  p.lyrics.setText(lyrics);
  sanitize(p);
  return p;
}

void tapNote(Engine& e, int note) {
  e.postEvent(Event::noteOn(note, 0.8f));
  run(e, 150.0);
  Event off;
  off.type = EventType::NoteOff;
  off.note = static_cast<uint8_t>(note);
  e.postEvent(off);
  run(e, 100.0);
}

struct Rig {
  Engine engine;
  ui::Synth synth{engine};
  ui::App app{fonts(), &synth};
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  explicit Rig(const std::string& dir = "", int patch = -1) {
    engine.prepare(kSr);
    if (!dir.empty() && synth.scanPatches(dir) > patch && patch >= 0)
      synth.selectPatch(patch);
    else
      synth.useInitPatch();
    run(engine, 20.0);
  }
  void act(Key k, int mode, std::initializer_list<Key> mods = {}) {  // 0 tap, 1 down, 2 up
    std::vector<ui::KeyAction> acts;
    for (Key m : mods) in.keyDown(m, ms, acts);
    if (mode != 2) in.keyDown(k, ms, acts);
    if (mode != 1) in.keyUp(k, ms + 5.0, acts);
    for (Key m : mods) in.keyUp(m, ms + 5.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    pass(30.0);
  }
  void pass(double dt) {
    run(engine, dt);
    ms += dt;
    app.draw(canvas, ms);
  }
  void tap(Key k, std::initializer_list<Key> mods = {}) { act(k, 0, mods); }
  void down(Key k) { act(k, 1); }
  void up(Key k) { act(k, 2); }
};

}  // namespace

TEST(engine, lyrics_handed_over_without_a_fade) {
  Engine e;
  e.prepare(kSr);
  e.setPatch(voicePatch("ka ki"));
  run(e, 20.0);
  tapNote(e, 60);
  CHECK_EQ(e.stats().lyricSyllable, 0);
  e.postEvent(Event::noteOn(62, 0.8f));  // a note sounds while the lyrics change
  run(e, 50.0);
  REQUIRE(e.setLyrics(voicePatch("sa shi su").lyrics));
  run(e, 20.0);
  CHECK(!e.patchChangePending());          // no patch change, no fade
  CHECK_EQ(e.stats().lyricSyllable, -1);   // the next note starts the new lyrics
  CHECK(e.activeVoices() == 1);            // the syllable being sung goes on
  e.collectGarbage();
  Event off;
  off.type = EventType::NoteOff;
  off.note = 62;
  e.postEvent(off);
  run(e, 100.0);
  // Three syllables now (the old lyrics had two): 0, 1, 2, then 0 again.
  for (int i = 0; i < 4; ++i) {
    tapNote(e, 60);
    CHECK_EQ(e.stats().lyricSyllable, i % 3);
  }
  // A patch change brings the patch's own lyrics back.
  e.setPatch(voicePatch("ma mi"));
  run(e, 50.0);
  for (int i = 0; i < 3; ++i) {
    tapNote(e, 60);
    CHECK_EQ(e.stats().lyricSyllable, i % 2);
  }
  e.collectGarbage();
}

TEST(engine, sounding_voice_for_the_screen) {
  Engine e;
  e.prepare(kSr);
  Patch p;
  REQUIRE(loadPatchFile(std::string(OG_SOURCE_DIR) + "/assets/patches/v0.3/02_sampler_loop_xfade.json", p).ok);
  FileResourceLoader loader(std::string(OG_SOURCE_DIR) + "/assets/patches/v0.3");
  e.setPatch(p, &loader);
  run(e, 20.0);
  ModeDisplay d;
  e.postEvent(Event::noteOn(60, 0.8f));
  run(e, 50.0);
  CHECK(!e.display().modeDisplay(0, d));  // nobody looks: not measured
  e.display().touch();
  run(e, 50.0);
  REQUIRE(e.display().modeDisplay(0, d));
  const float first = d.pos;
  CHECK(first > 0.0f && first < 1.0f);
  e.display().touch();
  run(e, 200.0);
  REQUIRE(e.display().modeDisplay(0, d));
  CHECK(d.pos > first);  // the play position moves on
}

TEST(engine, voice_shows_the_syllable_vowel) {
  Engine e;
  e.prepare(kSr);
  e.setPatch(voicePatch("ne n"));  // e, then the syllabic n
  run(e, 20.0);
  ModeDisplay d;
  e.postEvent(Event::noteOn(60, 0.8f));
  e.display().touch();
  run(e, 100.0);
  REQUIRE(e.display().modeDisplay(0, d));
  CHECK(d.value == 3.0f);  // e (VOWEL is 0 = a)
  Event off;
  off.type = EventType::NoteOff;
  off.note = 60;
  e.postEvent(off);
  run(e, 300.0);
  e.postEvent(Event::noteOn(60, 0.8f));
  e.display().touch();
  run(e, 100.0);
  REQUIRE(e.display().modeDisplay(0, d));
  CHECK(d.value < 0.0f);  // n: no vowel
  // Without lyrics: VOWEL.
  Patch p = voicePatch("");
  p.channels[0].params[static_cast<size_t>(modeOps(SynthMode::Voice).layout->find("vowel"))] = 2.0f;
  e.setPatch(p);
  run(e, 300.0);
  e.postEvent(Event::noteOn(64, 0.8f));
  e.display().touch();
  run(e, 100.0);
  REQUIRE(e.display().modeDisplay(0, d));
  CHECK(d.value == 2.0f);
}

TEST(params, units_from_the_key_and_range) {
  const ParamLayout& gr = *modeOps(SynthMode::Granular).layout;
  const ParamDesc& size = gr.params[gr.find("size_ms")];
  CHECK(paramLabel(size) == "SIZE");
  CHECK(formatParam(size, 80.0f) == "80 ms");
  CHECK(formatParam(gr.params[gr.find("pitch")], 7.0f) == "+7 st");
  CHECK(stepParam(gr.params[gr.find("pitch")], 0.0f, 1, false) == 1.0f);
  CHECK(stepParam(gr.params[gr.find("pitch")], 0.0f, 1, true) == 12.0f);
  const ParamLayout& tp = *modeOps(SynthMode::Tape).layout;
  CHECK(formatParam(tp.params[tp.find("wow")], 0.3f) == "30 %");
  const ParamLayout& vo = *modeOps(SynthMode::Voice).layout;
  CHECK(formatParam(vo.params[vo.find("vib_rate")], 5.5f) == "5.5 Hz");
  CHECK(formatParam(vo.params[vo.find("vib_delay")], 400.0f) == "400 ms");
  // Labelled parameters keep their own units (VA / FM, v0.89).
  const ParamLayout& va = *modeOps(SynthMode::VA).layout;
  CHECK(formatParam(va.params[va.find("mod_detune")], 5.0f) == "+5 ct");
}

TEST(ui, voice_lyrics_entry) {
  Rig r(std::string(OG_SOURCE_DIR) + "/assets/patches/v0.80", 0);  // 01 voice sing: "a i u e o"
  REQUIRE(r.synth.patch().channels[0].mode == SynthMode::Voice);
  r.tap(Key::Tab);
  r.tap(Key::C);
  r.tap(Key::K4);  // LYRICS
  CHECK(r.app.channelScreen().textActive());
  r.tap(Key::Space);
  r.tap(Key::K);
  r.tap(Key::A);
  r.tap(Key::K1);  // a digit types while entering (no mute)
  CHECK(!r.synth.muted(0));
  r.tap(Key::Del);
  r.tap(Key::Enter);
  CHECK(!r.app.channelScreen().textActive());
  CHECK(std::string(r.synth.patch().lyrics.text.data()) == "a i u e o ka");
  CHECK_EQ(r.synth.patch().lyrics.count, 6);
  CHECK_EQ(r.engine.stats().lyricSyllable, -1);  // the next note sings "a"
  // ESC leaves the lyrics as they were.
  r.tap(Key::K4);
  r.tap(Key::X);
  r.tap(Key::Esc);
  CHECK(std::string(r.synth.patch().lyrics.text.data()) == "a i u e o ka");
  // RESET and the END row.
  r.tap(Key::K8);
  const auto rows = r.app.channelScreen().rows(0);
  CHECK(rows.back().kind == ui::ChannelScreen::Row::End);
  for (int i = 0; i < 20; ++i) r.tap(Key::X);
  r.tap(Key::C);
  CHECK(r.synth.patch().lyrics.end == LyricsEnd::Stop);
}

namespace {
// Types `text` (lower case letters, digits, spaces).
void type(Rig& r, const std::string& text) {
  for (char ch : text)
    for (int k = 0; k < 128; ++k)
      if (ui::TextInput::charFor(static_cast<Key>(k), 0) == ch) {
        r.tap(static_cast<Key>(k));
        break;
      }
}
std::string lyricsOf(const Rig& r) { return r.synth.patch().lyrics.text.data(); }
}  // namespace

// ENGLISH: TAB, the reading into ROMAJI with ENTER, corrected, confirmed.
TEST(ui, voice_lyrics_english) {
  Rig r(std::string(OG_SOURCE_DIR) + "/assets/patches/v0.80", 0);  // "a i u e o"
  const ui::LyricsEntry& e = r.app.channelScreen().lyricsEntry();
  r.tap(Key::Tab);
  r.tap(Key::C);
  r.tap(Key::K4);
  REQUIRE(e.active());
  CHECK(!e.english());
  r.tap(Key::Tab);
  CHECK(e.english() && e.text().empty());
  r.tap(Key::Enter);  // nothing to read: stays
  CHECK(e.active() && e.english());
  type(r, "dance with me");
  CHECK(e.reading().romaji == "da n su wi zu mi");
  CHECK(lyricsOf(r) == "a i u e o");
  // TAB there and back: nothing is lost.
  r.tap(Key::Tab);
  CHECK(e.text() == "a i u e o");
  r.tap(Key::Tab);
  CHECK(e.text() == "dance with me");
  // ENTER: into ROMAJI, not in the patch yet. ESC: back to the English.
  r.tap(Key::Enter);
  CHECK(!e.english() && e.fromEnglish() && e.text() == "da n su wi zu mi");
  CHECK(lyricsOf(r) == "a i u e o");
  r.tap(Key::Esc);
  CHECK(e.active() && e.english() && e.text() == "dance with me");
  r.tap(Key::Tab);
  CHECK(e.text() == "a i u e o");  // the romaji before the conversion
  r.tap(Key::Tab);
  r.tap(Key::Enter);
  type(r, " yo");
  r.tap(Key::Enter);
  CHECK(!e.active());
  CHECK(lyricsOf(r) == "da n su wi zu mi yo");
  // Opened again: the English is still there for these lyrics.
  r.tap(Key::K4);
  r.tap(Key::Tab);
  CHECK(e.text() == "dance with me");
  r.tap(Key::Esc);
  CHECK(!e.active());
  CHECK(lyricsOf(r) == "da n su wi zu mi yo");
}

TEST(ui, voice_lyrics_undo) {
  Rig r(std::string(OG_SOURCE_DIR) + "/assets/patches/v0.80", 0);
  const ui::LyricsEntry& e = r.app.channelScreen().lyricsEntry();
  r.tap(Key::Tab);
  r.tap(Key::C);
  r.tap(Key::K4);
  CHECK(!e.canUndo());
  r.tap(Key::Del, {Key::Fn});  // nothing before: the text stays
  CHECK(e.text() == "a i u e o");
  type(r, " ka");
  r.tap(Key::Enter);
  r.tap(Key::K4);
  CHECK(e.canUndo());
  r.tap(Key::Del, {Key::Fn});
  CHECK(e.text() == "a i u e o");
  r.tap(Key::Del, {Key::Fn});  // again: forward
  CHECK(e.text() == "a i u e o ka");
  r.tap(Key::Del, {Key::Fn});
  CHECK(lyricsOf(r) == "a i u e o ka");  // until ENTER
  r.tap(Key::Enter);
  CHECK(lyricsOf(r) == "a i u e o");
  r.tap(Key::K4);
  r.tap(Key::Del, {Key::Fn});
  r.tap(Key::Enter);
  CHECK(lyricsOf(r) == "a i u e o ka");
  // Another patch's lyrics are never brought here.
  r.synth.setLyricsText("sa ku ra");
  r.tap(Key::K4);
  CHECK(!e.canUndo());
  r.tap(Key::Del, {Key::Fn});
  CHECK(e.text() == "sa ku ra");
  r.tap(Key::Esc);
}

TEST(ui, voice_lyrics_english_over_the_limit) {
  Rig r(std::string(OG_SOURCE_DIR) + "/assets/patches/v0.80", 0);
  const ui::LyricsEntry& e = r.app.channelScreen().lyricsEntry();
  r.tap(Key::Tab);
  r.tap(Key::C);
  r.tap(Key::K4);
  r.tap(Key::Tab);
  for (int i = 0; i < 22; ++i) type(r, "robot ");  // 66 syllables
  CHECK(e.reading().overSyllables);
  bool warn = false;
  e.note(&warn);
  CHECK(warn);
  r.tap(Key::Enter);  // tells only
  CHECK(e.english() && e.overAsked());
  r.tap(Key::Esc);  // back to typing
  CHECK(e.active() && !e.overAsked());
  r.tap(Key::Enter);
  type(r, "a");  // an edit takes the question back
  CHECK(!e.overAsked());
  r.tap(Key::Enter);
  r.tap(Key::Enter);  // the words that fit
  CHECK(!e.english() && e.fromEnglish());
  r.tap(Key::Enter);
  CHECK_EQ(r.synth.patch().lyrics.count, 63);
  // The field holds what a patch holds, whatever is typed.
  r.tap(Key::K4);
  r.tap(Key::Tab);
  for (int i = 0; i < 50; ++i) type(r, "strength ");
  CHECK(e.text().size() == static_cast<size_t>(kLyricsTextMax - 1));
  r.tap(Key::Esc);
}

TEST(ui, mode_soft_keys_jump_to_rows) {
  Rig r;
  r.tap(Key::Tab);
  r.tap(Key::C);
  for (int i = 0; i < kSynthModeCount && r.synth.patch().channels[0].mode != SynthMode::Tape; ++i) r.tap(Key::C);  // MODE: VA -> ... -> TAPE
  REQUIRE(r.synth.patch().channels[0].mode == SynthMode::Tape);
  r.tap(Key::K6);  // WOW/FLT (v0.93: the mockup's keys TAPESET AGE WOW/FLT TONE RELEASE)
  const auto rows = r.app.channelScreen().rows(0);
  const auto& row = rows[static_cast<size_t>(r.app.channelScreen().state(0).row)];
  CHECK(row.kind == ui::ChannelScreen::Row::Param);
  CHECK(row.index == modeOps(SynthMode::Tape).layout->find("wow"));
}

TEST(ui, channel_graph_follows_the_voice) {
  Rig r(std::string(OG_SOURCE_DIR) + "/assets/patches/v0.3", 1);  // 02 sampler loop
  r.down(Key::A);
  r.tap(Key::Tab);
  r.tap(Key::C);
  int moving = 0;
  for (int i = 0; i < 5; ++i) {
    run(r.engine, 40.0);
    if (r.app.channelScreen().update(0)) ++moving;
  }
  CHECK(moving >= 3);  // the play head moves: drawn again
  r.up(Key::A);
}
