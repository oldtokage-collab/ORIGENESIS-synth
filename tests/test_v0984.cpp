// v0.98.4: scale lock and chord mode (SPEC 10.4): the scale tables, SNAP,
// MAP, the DIATONIC chords of every scale and degree, the voicings, VOICE
// LEADING, the voice limit; through the engine (keys, MIDI, scores, STRUM,
// ARP, VOICE, LATCH), the patch's perf.key, the card, and the screens
// (PERF > KEY, fn + K / fn + L, LEARN, MIDI Learn).
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "app.h"
#include "core/display_tap.h"
#include "core/engine.h"
#include "core/patch.h"
#include "core/scales.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "key_router.h"
#include "patch_card.h"
#include "patch_json.h"
#include "perform/key_chord.h"
#include "settings.h"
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

std::vector<int> sounding(Engine& e) {
  std::vector<int> out;
  for (int n = 0; n < 128; ++n)
    if (e.display().noteSounding(n)) out.push_back(n);
  return out;
}

std::vector<int> chain(const KeySettings& s, int note, uint8_t source = kNoteFromScore, int voices = 16, int transpose = 0) {
  int out[kChordMaxNotes];
  const int n = keyChain(s, note, source, false, transpose, voices, out, nullptr, nullptr);
  return std::vector<int>(out, out + n);
}

std::string name(int root, const std::vector<int>& notes) {
  char buf[24];
  chordName(root, notes.data(), static_cast<int>(notes.size()), buf, sizeof buf);
  return buf;
}

// A plain patch: channel A (VA), 8 voices, a short envelope.
Patch plainPatch(const KeySettings& k = {}, int voices = 8) {
  Patch p = makeInitPatch();
  p.voice.voices = voices;
  p.key = k;
  sanitize(p);
  return p;
}

struct EngineRig {
  Engine e;
  explicit EngineRig(const Patch& p) {
    e.prepare(kSr, 128);
    e.setPatch(p);
    run(e, 10.0);
  }
  void on(int note, uint8_t source = kNoteFromScore, int transpose = 0) {
    Event ev = Event::noteOn(note, 0.8f);
    ev.data = source;
    ev.transpose = static_cast<int8_t>(transpose);
    e.postEvent(ev);
    run(e, 20.0);
  }
  void off(int note) {
    e.postEvent(Event::noteOff(note));
    run(e, 400.0);  // past the release
  }
};

std::string freshDir(const char* name) {
  const std::string d = std::string(OG_TEST_TMP_DIR) + "/" + name;
  std::filesystem::remove_all(d);
  std::filesystem::create_directories(d);
  return d;
}

struct UiRig {
  Engine engine;
  ui::Synth synth{engine};
  std::unique_ptr<ui::App> app;
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  explicit UiRig(const std::string& settings = "") {
    engine.prepare(kSr);
    synth.useInitPatch();
    if (!settings.empty()) synth.setSettingsDir(settings);
    app = std::make_unique<ui::App>(fonts(), &synth);
    run(engine, 20.0);
  }
  void act(Key k, int mode, std::vector<Key> mods = {}) {  // 0 tap, 1 down, 2 up
    std::vector<ui::KeyAction> acts;
    for (Key m : mods) in.keyDown(m, ms, acts);
    if (mode != 2) in.keyDown(k, ms, acts);
    if (mode != 1) in.keyUp(k, ms + 5.0, acts);
    for (Key m : mods) in.keyUp(m, ms + 6.0, acts);
    for (const auto& a : acts) app->handle(a, ms);
    app->publishKeys();
    run(engine, 30.0);
    ms += 30.0;
    app->draw(canvas, ms);
  }
  void tap(Key k, std::vector<Key> mods = {}) { act(k, 0, std::move(mods)); }
  void down(Key k) { act(k, 1); }
  void up(Key k) { act(k, 2); }
  void toTab(ui::Tab t) {
    while (app->tab() != t) tap(Key::Tab);
  }
};

}  // namespace

// --- Scale lock --------------------------------------------------------------------

TEST(keychord, scale_tables_every_scale_and_root) {
  for (int sc = 0; sc < kScaleCount; ++sc) {
    const Scale& s = scaleAt(sc);
    for (int root = 0; root < 12; ++root) {
      for (int note = 36; note < 96; ++note) {
        const int pc = ((note - root) % 12 + 12) % 12;
        const bool in = std::find(s.steps, s.steps + s.count, static_cast<int8_t>(pc)) != s.steps + s.count;
        CHECK(inScale(sc, root, note) == in);
        // SNAP: a note of the scale, the nearest, a tie going down.
        const int snapped = scaleSnap(sc, root, note);
        CHECK(inScale(sc, root, snapped));
        const int d = std::abs(snapped - note);
        for (int k = 0; k < d; ++k) CHECK(!inScale(sc, root, note - k) && !inScale(sc, root, note + k));
        if (snapped > note) CHECK(!inScale(sc, root, note - d));  // a tie went down
        if (in) CHECK_EQ(snapped, note);
      }
      // MAP for MIDI: the white keys play the degrees upward; the black keys nothing.
      int last = -1;
      for (int note = 36; note < 96; ++note) {
        const int m = scaleMapMidi(sc, root, note);
        const int pc = note % 12;
        const bool black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
        if (black) {
          CHECK_EQ(m, -1);
          continue;
        }
        CHECK(m > last);
        CHECK(inScale(sc, root, m));
        last = m;
      }
      CHECK_EQ(scaleMapMidi(sc, root, 60), 60 + root);  // C4 = the root at octave 4
    }
  }
}

TEST(keychord, snap_examples) {
  CHECK_EQ(scaleSnap(1, 0, 61), 60);  // C# -> C (a tie goes down)
  CHECK_EQ(scaleSnap(1, 0, 66), 65);  // F# -> F
  CHECK_EQ(scaleSnap(14, 0, 65), 64); // Major Pentatonic: F -> E (1 below, 2 above)
  CHECK_EQ(scaleSnap(57, 0, 63), 61); // In (C C# F G G#): D# -> C# (tie with F? 2 and 2: down)
  CHECK_EQ(scaleSnap(57, 0, 62), 61); // D -> C#
}

TEST(keychord, map_rows_continue_and_octave) {
  // C major: A row degrees 0..8; Q row 9.. (CONTINUE) or the A row + 1 octave (OCTAVE).
  CHECK_EQ(scaleMapKeyDegree(1, KeyRows::Continue, false, 0), 0);
  CHECK_EQ(scaleMapKeyDegree(1, KeyRows::Continue, true, 0), 9);
  CHECK_EQ(scaleMapKeyDegree(1, KeyRows::Octave, true, 0), 7);
  CHECK_EQ(scaleMapKeyDegree(14, KeyRows::Octave, true, 2), 7);  // pentatonic: 5 notes an octave
  ui::KeyRouter k;
  k.setKeyboard(static_cast<int>(ScaleLock::Map), static_cast<int>(KeyRows::Continue), 1, 0);
  CHECK_EQ(k.noteFor(Key::A), 60);
  CHECK_EQ(k.noteFor(Key::L), 74);  // degree 8 = D5
  CHECK_EQ(k.noteFor(Key::Q), 76);  // degree 9 = E5
  CHECK_EQ(k.noteFor(Key::P), 91);  // degree 18 = G6
  k.setKeyboard(static_cast<int>(ScaleLock::Map), static_cast<int>(KeyRows::Octave), 1, 0);
  CHECK_EQ(k.noteFor(Key::Q), 72);  // C5 above C4
  CHECK_EQ(k.noteFor(Key::W), 74);  // D5 above D4
  // SNAP on the piano keys, then the transpose (it moves the key).
  k.setKeyboard(static_cast<int>(ScaleLock::Snap), 0, 1, 0);
  CHECK_EQ(k.noteFor(Key::W), 60);  // C# -> C
  k.pitchKey(Key::B, true);         // transpose +1
  k.pitchKey(Key::B, false);
  CHECK_EQ(k.noteFor(Key::W), 61);
  CHECK_EQ(k.noteFor(Key::A), 61);
  k.setKeyboard(0, 0, 1, 0);        // OFF: the piano
  CHECK_EQ(k.noteFor(Key::W), 62);
}

// --- Chords ------------------------------------------------------------------------

TEST(keychord, diatonic_every_scale_and_degree) {
  KeySettings s;
  s.chord = ChordMode::Diatonic;
  for (int sc = 0; sc < kScaleCount; ++sc) {
    s.scale = sc;
    for (int notes = 3; notes <= 5; ++notes) {
      s.notes = notes;
      for (int root = 0; root < 12; root += 5) {
        s.root = root;
        for (int d = 0; d < scaleAt(sc).count; ++d) {
          const int n = 60 + root + scaleDegreeOffset(sc, d);
          const std::vector<int> c = chain(s, n);
          REQUIRE(static_cast<int>(c.size()) == notes);
          for (int k = 0; k < notes; ++k) {
            CHECK(inScale(sc, root, c[static_cast<size_t>(k)]));
            CHECK_EQ(c[static_cast<size_t>(k)] - n, scaleDegreeOffset(sc, d + 2 * k) - scaleDegreeOffset(sc, d));
          }
        }
      }
    }
  }
  // C major: the triads and the sevenths by name.
  s.scale = 1;
  s.root = 0;
  const char* const triads[] = {"C", "Dm", "Em", "F", "G", "Am", "B°"};
  const char* const sevenths[] = {"CM7", "Dm7", "Em7", "FM7", "G7", "Am7", "Bø"};
  for (int d = 0; d < 7; ++d) {
    const int n = 60 + scaleDegreeOffset(1, d);
    s.notes = 3;
    CHECK(name(n, chain(s, n)) == triads[d]);
    s.notes = 4;
    CHECK(name(n, chain(s, n)) == sevenths[d]);
  }
  // A note outside the scale (lock OFF): the nearest degree's shape on it.
  s.notes = 3;
  CHECK(chain(s, 61) == (std::vector<int>{61, 65, 68}));  // C# with C's shape (major)
}

TEST(keychord, fixed_memory_and_voicings) {
  KeySettings s;
  s.chord = ChordMode::Fixed;
  s.type = ChordType::Min7;
  CHECK(chain(s, 62) == (std::vector<int>{62, 65, 69, 72}));
  s.type = ChordType::Power;
  CHECK(chain(s, 60) == (std::vector<int>{60, 67, 72}));
  s.chord = ChordMode::Memory;  // nothing learnt: the note alone
  CHECK(chain(s, 60) == (std::vector<int>{60}));
  s.memoryCount = 3;
  s.memory = {0, 5, 10};
  CHECK(chain(s, 50) == (std::vector<int>{50, 55, 60}));
  // Voicings of C E G (B).
  s.chord = ChordMode::Fixed;
  s.type = ChordType::Maj;
  s.voicing = Voicing::Open;
  CHECK(chain(s, 60) == (std::vector<int>{60, 67, 76}));  // C G E'
  s.voicing = Voicing::Spread;
  CHECK(chain(s, 60) == (std::vector<int>{48, 67, 76}));  // C, G E'
  s.type = ChordType::Maj7;
  s.voicing = Voicing::Drop2;
  CHECK(chain(s, 60) == (std::vector<int>{55, 60, 64, 71}));  // G, C E B
}

TEST(keychord, voice_leading_and_voice_limit) {
  // C -> F -> G: the F and the G chords move to the inversions nearest the
  // chord before, the lowest note within an octave of the key.
  int prev[kChordMaxNotes] = {60, 64, 67};
  int f[3] = {65, 69, 72};
  leadVoices(f, 3, prev, 3, 65);
  CHECK(std::vector<int>(f, f + 3) == (std::vector<int>{60, 65, 69}));  // C F A
  int g[3] = {67, 71, 74};
  leadVoices(g, 3, f, 3, 67);
  CHECK(std::vector<int>(g, g + 3) == (std::vector<int>{59, 62, 67}));  // B D G
  // Through the chain: VOICE LEADING keeps the last chord.
  KeySettings s;
  s.chord = ChordMode::Diatonic;
  s.voiceLeading = true;
  int last[kChordMaxNotes];
  int lastCount = 0;
  int out[kChordMaxNotes];
  CHECK_EQ(keyChain(s, 60, kNoteFromScore, false, 0, 16, out, last, &lastCount), 3);
  CHECK_EQ(keyChain(s, 65, kNoteFromScore, false, 0, 16, out, last, &lastCount), 3);
  CHECK(std::vector<int>(out, out + 3) == (std::vector<int>{60, 65, 69}));
  s.voiceLeading = false;
  CHECK_EQ(keyChain(s, 65, kNoteFromScore, false, 0, 16, out, last, &lastCount), 3);
  CHECK(std::vector<int>(out, out + 3) == (std::vector<int>{65, 69, 72}));
  // The voice limit: the top extensions go first, the root stays.
  s.notes = 5;
  CHECK(chain(s, 60, kNoteFromScore, 3) == (std::vector<int>{60, 64, 67}));
  CHECK(chain(s, 60, kNoteFromScore, 1) == (std::vector<int>{60}));
  CHECK_EQ(chordSize(s), 5);
}

TEST(keychord, sources_and_transpose) {
  KeySettings s;
  s.lock = ScaleLock::Snap;
  CHECK(chain(s, 61) == (std::vector<int>{60}));
  CHECK(chain(s, 61, kNoteFromKeys) == (std::vector<int>{61}));  // the router locked it already
  CHECK(chain(s, 61, kNoteFromMidi) == (std::vector<int>{61}));  // APPLY TO MIDI IN off
  int out[kChordMaxNotes];
  CHECK_EQ(keyChain(s, 61, kNoteFromMidi, true, 0, 16, out, nullptr, nullptr), 1);
  CHECK_EQ(out[0], 60);
  s.lock = ScaleLock::Map;
  CHECK(chain(s, 61).empty());  // a black key under MAP
  // DIATONIC on a transposed key: built in the scale before the transpose.
  s.lock = ScaleLock::Off;
  s.chord = ChordMode::Diatonic;
  CHECK(chain(s, 64, kNoteFromKeys, 16, 2) == (std::vector<int>{64, 67, 71}));  // D (ii, minor) + 2 = Em
}

// --- Through the engine ------------------------------------------------------------

TEST(keychord, engine_chord_lock_and_release) {
  KeySettings k;
  k.chord = ChordMode::Diatonic;
  EngineRig r(plainPatch(k));
  r.on(62);
  CHECK(sounding(r.e) == (std::vector<int>{62, 65, 69}));  // Dm
  // A change while the key is down: the key keeps its notes, the release ends them.
  r.e.postEvent([] {
    Event ev = Event::make(EventType::KeySet, 0.0f, 0, static_cast<int>(KeyField::Chord));
    return ev;
  }());
  run(r.e, 20.0);
  CHECK(sounding(r.e) == (std::vector<int>{62, 65, 69}));
  r.off(62);
  CHECK(sounding(r.e).empty());
  r.on(62);  // the chord mode is off now
  CHECK(sounding(r.e) == (std::vector<int>{62}));
  r.off(62);
  // Two keys sharing a note: it sounds until both are up.
  k.chord = ChordMode::Fixed;
  EngineRig r2(plainPatch(k));
  r2.on(60);  // C E G
  r2.on(64);  // E G# B
  r2.off(60);
  CHECK(sounding(r2.e) == (std::vector<int>{64, 68, 71}));
  r2.off(64);
  CHECK(sounding(r2.e).empty());
  // The voice limit of the patch.
  k.chord = ChordMode::Diatonic;
  k.notes = 5;
  EngineRig r3(plainPatch(k, 3));
  r3.on(60);
  CHECK(sounding(r3.e) == (std::vector<int>{60, 64, 67}));
}

TEST(keychord, engine_sources_snap_map_midi) {
  KeySettings k;
  k.lock = ScaleLock::Snap;
  EngineRig r(plainPatch(k));
  r.on(61);
  CHECK(sounding(r.e) == (std::vector<int>{60}));
  r.off(61);
  r.on(61, kNoteFromMidi);  // MIDI: not unless APPLY TO MIDI IN
  CHECK(sounding(r.e) == (std::vector<int>{61}));
  r.off(61);
  r.e.postEvent(Event::make(EventType::KeyMidiIn, 1.0f));
  r.on(61, kNoteFromMidi);
  CHECK(sounding(r.e) == (std::vector<int>{60}));
  r.off(61);
  k.lock = ScaleLock::Map;
  k.root = 2;  // D major
  EngineRig m(plainPatch(k));
  m.on(60);
  CHECK(sounding(m.e) == (std::vector<int>{62}));
  m.off(60);
  m.on(61);  // a black key: nothing
  CHECK(sounding(m.e).empty());
}

TEST(keychord, engine_strum_up_down_and_early_release) {
  KeySettings k;
  k.chord = ChordMode::Fixed;
  k.strumMs = 90;
  Engine e;
  e.prepare(kSr, 128);
  e.setPatch(plainPatch(k));
  run(e, 10.0);
  e.postEvent(Event::noteOn(60, 0.8f));
  run(e, 5.0);
  CHECK(sounding(e) == (std::vector<int>{60}));  // UP: the lowest first
  run(e, 50.0);
  CHECK(sounding(e) == (std::vector<int>{60, 64}));
  run(e, 50.0);
  CHECK(sounding(e) == (std::vector<int>{60, 64, 67}));
  e.postEvent(Event::noteOff(60));
  run(e, 400.0);
  CHECK(sounding(e).empty());
  // DOWN, released before the last note: it never starts.
  e.postEvent(Event::make(EventType::KeySet, 1.0f, 0, static_cast<int>(KeyField::StrumDir)));
  e.postEvent(Event::noteOn(60, 0.8f));
  run(e, 5.0);
  CHECK(sounding(e) == (std::vector<int>{67}));
  run(e, 50.0);
  e.postEvent(Event::noteOff(60));
  run(e, 400.0);
  CHECK(sounding(e).empty());
}

TEST(keychord, engine_chord_into_the_arp) {
  KeySettings k;
  k.chord = ChordMode::Diatonic;
  Engine e;
  e.prepare(kSr, 128);
  e.setPatch(plainPatch(k));
  ArpSettings a;
  a.on = true;
  e.setArpSettings(a);
  run(e, 10.0);
  e.postEvent(Event::noteOn(60, 0.8f));  // one key: the arpeggio of C E G
  std::set<int> heard;
  for (int i = 0; i < 100; ++i) {
    run(e, 10.0);
    for (int n : sounding(e)) heard.insert(n);
  }
  CHECK(heard == (std::set<int>{60, 64, 67}));
  e.postEvent(Event::noteOff(60));
  run(e, 500.0);
  CHECK(sounding(e).empty());
}

TEST(keychord, engine_voice_sings_one_syllable_per_chord) {
  // VOICE: the chord of one key is one syllable, even strummed beyond the
  // chord window (60 ms).
  Patch p = plainPatch();
  p.channels[0].setMode(SynthMode::Voice);
  p.lyrics.setText("a i u e o");
  p.key.chord = ChordMode::Diatonic;
  p.key.strumMs = 100;
  sanitize(p);
  Engine e;
  e.prepare(kSr, 128);
  e.setPatch(p);
  run(e, 10.0);
  e.postEvent(Event::noteOn(60, 0.8f));
  run(e, 200.0);
  CHECK_EQ(e.stats().lyricAdvances, 1u);
  e.postEvent(Event::noteOff(60));
  run(e, 100.0);
  e.postEvent(Event::noteOn(62, 0.8f));
  run(e, 200.0);
  CHECK_EQ(e.stats().lyricAdvances, 2u);
}

TEST(keychord, engine_latch_releases_the_chord) {
  KeySettings k;
  k.chord = ChordMode::Fixed;
  Engine e;
  e.prepare(kSr, 128);
  e.setPatch(plainPatch(k));
  ArpSettings a;
  a.latch = true;
  e.setArpSettings(a);
  run(e, 10.0);
  e.postEvent(Event::noteOn(60, 0.8f));
  run(e, 20.0);
  e.postEvent(Event::noteOff(60));
  run(e, 400.0);
  CHECK(sounding(e) == (std::vector<int>{60, 64, 67}));  // latched
  e.postEvent(Event::noteOn(62, 0.8f));                  // a new chord: the latched one goes
  run(e, 400.0);
  CHECK(sounding(e) == (std::vector<int>{62, 66, 69}));
  a.latch = false;
  e.setArpSettings(a);
  e.postEvent(Event::noteOff(62));
  run(e, 400.0);
  CHECK(sounding(e).empty());
}

// --- The patch and the card ---------------------------------------------------------

TEST(keychord, patch_json_and_card_round_trip) {
  Patch p = plainPatch();
  p.key.lock = ScaleLock::Map;
  p.key.rows = KeyRows::Octave;
  p.key.root = 9;
  p.key.scale = 57;  // In
  p.key.chord = ChordMode::Memory;
  p.key.memoryCount = 4;
  p.key.memory = {0, 3, 7, 10};
  p.key.voicing = Voicing::Drop2;
  p.key.voiceLeading = true;
  p.key.strumMs = 30;
  p.key.strumDir = StrumDir::Down;
  Patch back;
  REQUIRE(patchFromJson(patchToJson(p), back).ok);
  CHECK(back.key == p.key);
  // Before v0.98.4 (no perf): everything off.
  Patch old;
  REQUIRE(patchFromJson(R"({"format":1,"name":"old","channels":[{"enabled":true,"mode":0}]})", old).ok);
  CHECK(old.key == KeySettings{});
  // The card (only what differs from the defaults) keeps it.
  const std::string compact = patchToCompactJson(p);
  CHECK(compact.find("\"perf\"") != std::string::npos);
  Patch card;
  REQUIRE(patchFromCompactJson(compact, kCardFormat, card).ok);
  CHECK(card.key == p.key);
  CHECK(patchToCompactJson(plainPatch()).find("\"perf\"") == std::string::npos);  // all off: nothing on the card
}

// --- The screens -------------------------------------------------------------------

TEST(keychord, fn_k_and_fn_l_switch_and_mark_the_patch) {
  UiRig r;
  CHECK(!r.synth.edited());
  r.tap(Key::K, {Key::Fn});
  CHECK(r.synth.keySettings().lock == ScaleLock::Map);  // MAP at first
  CHECK(r.synth.edited());
  r.tap(Key::W);  // C# under C major MAP: the key plays D4
  r.tap(Key::K, {Key::Fn});
  CHECK(r.synth.keySettings().lock == ScaleLock::Off);
  r.tap(Key::L, {Key::Fn});
  CHECK(r.synth.keySettings().chord == ChordMode::Diatonic);
  r.down(Key::A);
  CHECK(sounding(r.engine) == (std::vector<int>{60, 64, 67}));
  r.up(Key::A);
  r.tap(Key::L, {Key::Fn});
  CHECK(r.synth.keySettings().chord == ChordMode::Off);
  // Back to the mode used last.
  og::KeySettings k = r.synth.keySettings();
  k.lock = ScaleLock::Snap;
  r.synth.setKeySettings(k);
  r.tap(Key::K, {Key::Fn});
  r.tap(Key::K, {Key::Fn});
  CHECK(r.synth.keySettings().lock == ScaleLock::Snap);
}

TEST(keychord, play_keys_follow_map_and_audition_plays_the_chord) {
  UiRig r;
  og::KeySettings k;
  k.lock = ScaleLock::Map;
  k.chord = ChordMode::Diatonic;
  r.synth.setKeySettings(k);
  r.app->publishKeys();
  r.down(Key::S);  // degree 1: D, Dm
  CHECK(sounding(r.engine) == (std::vector<int>{62, 65, 69}));
  r.up(Key::S);
  run(r.engine, 500.0);
  // Space on an edit screen plays the last chord again, as the chord mode makes it.
  r.toTab(ui::Tab::Perf);
  r.down(Key::Space);
  CHECK(sounding(r.engine) == (std::vector<int>{62, 65, 69}));
  r.up(Key::Space);
}

TEST(keychord, perf_key_page_and_learn) {
  UiRig r;
  r.toTab(ui::Tab::Perf);
  for (int i = 0; i < 3; ++i) r.tap(Key::C);  // the KEY button
  CHECK_EQ(r.app->perfScreen().state().page, 3);
  r.tap(Key::Enter);
  r.tap(Key::C);  // SCALE LOCK: SNAP
  CHECK(r.synth.keySettings().lock == ScaleLock::Snap);
  r.tap(Key::K7);  // CHORD soft key: the CHORD row
  r.tap(Key::C);
  CHECK(r.synth.keySettings().chord == ChordMode::Diatonic);
  // LEARN with MIDI: hold C Eb G Bb, release: the shape is kept, MEMORY chosen.
  r.tap(Key::K8);
  CHECK(r.app->perfScreen().learning());
  for (int n : {48, 51, 55, 58}) r.app->midi(0x90, static_cast<uint8_t>(n), 100, r.ms);
  r.tap(Key::F);  // a frame
  for (int n : {48, 51, 55, 58}) r.app->midi(0x80, static_cast<uint8_t>(n), 0, r.ms);
  r.tap(Key::F);
  r.tap(Key::F);
  CHECK(!r.app->perfScreen().learning());
  CHECK(r.synth.keySettings().chord == ChordMode::Memory);
  CHECK_EQ(r.synth.keySettings().memoryCount, 4);
  CHECK_EQ(r.synth.keySettings().memory[3], 10);
}

TEST(keychord, midi_learn_rows_and_apply_to_midi_in) {
  const std::string dir = freshDir("v0984_learn");
  {
    UiRig r(dir);
    og::DeviceSettings d = r.synth.device();
    og::LearnEntry e;
    e.cc = 20;
    e.kind = og::LearnKind::Key;
    e.key = og::LearnKey::Lock;
    d.learn.push_back(e);
    e.cc = 21;
    e.key = og::LearnKey::Scale;
    d.learn.push_back(e);
    r.synth.setDevice(d);
    r.app->midi(0xB0, 20, 127, r.ms);  // the top third: MAP
    CHECK(r.synth.keySettings().lock == ScaleLock::Map);
    r.app->midi(0xB0, 20, 0, r.ms);
    CHECK(r.synth.keySettings().lock == ScaleLock::Off);
    r.app->midi(0xB0, 21, 127, r.ms);
    CHECK_EQ(r.synth.keySettings().scale, kScaleCount - 1);
    r.synth.setKeyMidiIn(true);
  }
  UiRig r(dir);  // settings.json brings them back
  REQUIRE(r.synth.device().learn.size() == 2);
  CHECK(r.synth.device().learn[1].kind == og::LearnKind::Key);
  CHECK(r.synth.device().learn[1].key == og::LearnKey::Scale);
  CHECK(r.synth.keyMidiIn());
}
