// v0.98.2 (SPEC 19 #109): the keys that make sound sent by the key thread
// (KeyRouter, Engine::postKeyEvent), the VOCODER's AUTO GATE and its new GATE
// default, the most voices a patch can have (Synth::maxVoices), the volume in
// the header.
#include <cmath>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

#include "core/engine.h"
#include "core/patch.h"
#include "core/prepared_patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "key_router.h"
#include "modes/mode.h"
#include "modes/vocoder.h"
#include "patch_json.h"
#include "settings.h"
#include "test.h"
#include "widgets.h"

using namespace og;
using og::ui::Key;
using og::ui::KeyRouter;

namespace {

constexpr double kSr = 48000.0;

struct Eng {
  Engine e;
  std::vector<float> l = std::vector<float>(128), r = std::vector<float>(128);
  Eng() {
    e.prepare(kSr, 128);
    Patch p = makeInitPatch();
    p.voice.voices = 8;
    e.setPatch(p);
    run(4);
  }
  void run(int blocks) {
    for (int i = 0; i < blocks; ++i) e.process(l.data(), r.data(), 128);
  }
  int voices() const { return e.stats().activeVoices; }
};

}  // namespace

TEST(engine_keys, key_events_sound_through_their_own_queue) {
  Eng g;
  Event on = Event::noteOn(60, 0.8f);
  CHECK(g.e.postKeyEvent(on));
  g.run(1);
  CHECK_EQ(g.voices(), 1);
  CHECK_EQ(g.e.stats().noteOns, 1u);
}

TEST(ui_keys, router_plays_on_play_and_hands_the_key_on) {
  Eng g;
  KeyRouter k;
  k.setEngine(&g.e);
  k.publish(KeyRouter::View::Play);
  const KeyRouter::Routed a = k.route(Key::A, true, 10.0);  // C4 on the piano layout
  CHECK(a.routed);
  CHECK_EQ(a.note, 60);
  g.run(1);
  CHECK_EQ(g.voices(), 1);
  const KeyRouter::Routed up = k.route(Key::A, false, 50.0);
  CHECK(up.routed);
  CHECK(up.seq > a.seq);
  g.run(400);  // the release
  CHECK_EQ(g.voices(), 0);
}

TEST(ui_keys, router_waits_for_the_app_after_a_key_it_did_not_take) {
  Eng g;
  KeyRouter k;
  k.setEngine(&g.e);
  k.publish(KeyRouter::View::Play);
  const KeyRouter::Routed tab = k.route(Key::Tab, true, 0.0);  // changes what the next key means
  CHECK(!tab.routed);
  CHECK(!k.route(Key::Tab, false, 1.0).routed);
  CHECK(!k.route(Key::S, true, 2.0).routed);  // the app has not handled the TAB yet
  k.route(Key::S, false, 3.0);
  // The app handled everything up to the S (it played it itself) and is still on PLAY.
  k.processed(k.route(Key::Shift, true, 4.0).seq);
  CHECK(!k.route(Key::D, true, 5.0).routed);  // shift held: the app's
  k.route(Key::D, false, 6.0);
  k.processed(k.route(Key::Shift, false, 7.0).seq);
  CHECK(k.route(Key::F, true, 8.0).routed);
  // Off (another tab, or text being typed): nothing is taken.
  k.publish(KeyRouter::View::Off);
  CHECK(!k.route(Key::G, true, 9.0).routed);
}

TEST(ui_keys, router_octave_transpose_and_the_keyboard_mode) {
  Eng g;
  KeyRouter k;
  k.setEngine(&g.e);
  k.publish(KeyRouter::View::Keys);
  CHECK(k.route(Key::M, true, 0.0).routed);  // octave up
  k.route(Key::M, false, 1.0);
  CHECK_EQ(k.octave(), 5);
  CHECK_EQ(k.route(Key::A, true, 2.0).note, 72);
  k.route(Key::A, false, 3.0);
  CHECK(k.route(Key::B, true, 4.0).routed);  // transpose +1
  k.route(Key::B, false, 5.0);
  CHECK_EQ(k.transpose(), 1);
  k.route(Key::N, true, 6.0);  // N held while M goes down: back to octave 4
  k.route(Key::M, true, 7.0);
  k.route(Key::M, false, 8.0);
  k.route(Key::N, false, 9.0);
  CHECK_EQ(k.octave(), 4);
  // v0.99.23: the edit screens' KEYS mode routes Z / X (bend) and Space
  // (sustain) just like PLAY.
  CHECK(k.route(Key::Z, true, 10.0).routed);
  CHECK(k.route(Key::Z, false, 10.5).routed);
  CHECK(k.route(Key::Space, true, 10.7).routed);
  CHECK(k.route(Key::Space, false, 10.9).routed);
  k.publish(KeyRouter::View::Play);
  k.processed(100);
  CHECK(k.route(Key::Z, true, 11.0).routed);  // PLAY: the bend
  CHECK(k.route(Key::Z, false, 12.0).routed);
}

TEST(ui_keys, router_note_matches_the_play_screen) {
  // The scale layout: the A row from the root, in the scale's steps.
  KeyRouter k;
  k.setKeyboard(static_cast<int>(og::ScaleLock::Map), 0, 1, 2);  // MAP, Major, D
  CHECK_EQ(k.noteFor(Key::A), 62);
  CHECK_EQ(k.noteFor(Key::S), 64);
  CHECK_EQ(k.noteFor(Key::Z), -1);
}

namespace {

// 19 Vocoder Mic Talk's shape: a VOCODER channel on the microphone, one note,
// INPUT GAIN 0, the room's noise and syllables as the microphone.
double vocoderOpenShare(float gate, bool autoGate, double noiseDb, bool quietPart) {
  Engine e;
  e.prepare(kSr, 128);
  Patch p = makeInitPatch();
  ChannelPatch& c = p.channels[0];
  c.setMode(SynthMode::Vocoder);
  c.params[static_cast<size_t>(vocoder::gateParam())] = gate;
  c.params[static_cast<size_t>(vocoder::gateAutoParam())] = autoGate ? 1.0f : 0.0f;
  sanitize(p);
  e.setPatch(p);
  std::vector<float> l(128), r(128), in(128);
  for (int i = 0; i < 10; ++i) e.process(l.data(), r.data(), 128);
  e.postEvent(Event::noteOn(48, 0.8f));
  std::mt19937 rng(7);
  std::normal_distribution<float> nd(0.0f, static_cast<float>(std::pow(10.0, noiseDb / 20.0)));
  // 4 s of the room alone, then 4 s of syllables (-20 dBFS) over it, 3 s of the room again.
  const int total = static_cast<int>(11.0 * kSr / 128);
  int open = 0, counted = 0;
  for (int b = 0; b < total; ++b) {
    const double t = b * 128 / kSr;
    const bool voice = t >= 4.0 && t < 8.0 && std::fmod(t, 0.5) < 0.3;
    for (int i = 0; i < 128; ++i) {
      const double ts = t + i / kSr;
      in[static_cast<size_t>(i)] = nd(rng) + (voice ? static_cast<float>(0.14 * std::sin(6.283185307 * 180.0 * ts)) : 0.0f);
    }
    e.process(l.data(), r.data(), 128, in.data());
    double s = 0.0;
    for (float v : l) s += v * v;
    const bool sounds = 10.0 * std::log10(s / 128.0 + 1e-20) > -70.0 + kModeTrimDb[static_cast<int>(SynthMode::Vocoder)];  // v0.98.11.8
    const bool inQuiet = (t > 1.0 && t < 4.0) || t > 8.5;
    if (quietPart ? inQuiet : voice) {
      ++counted;
      open += sounds ? 1 : 0;
    }
  }
  return counted ? static_cast<double>(open) / counted : 0.0;
}

}  // namespace

TEST(vocoder_auto, gate_default_and_auto_gate_follows_the_room) {
  const ParamLayout& lay = *modeOps(SynthMode::Vocoder).layout;
  CHECK_NEAR(lay.params[vocoder::gateParam()].def, 0.55f, 1e-6f);  // v0.98.2 (format 2)
  CHECK_NEAR(lay.params[vocoder::gateAutoParam()].def, 1.0f, 1e-6f);  // on for a new VOCODER (author)
  // A quiet room (-62 dBFS): both stay shut in the quiet and open for the voice.
  CHECK(vocoderOpenShare(0.55f, false, -62.0, true) < 0.1);
  CHECK(vocoderOpenShare(0.55f, true, -62.0, true) < 0.1);
  CHECK(vocoderOpenShare(0.55f, true, -62.0, false) > 0.9);
  // A loud room (-46 dBFS, over the fixed threshold of -42.5 dBFS once the
  // follower's peaks count): the fixed GATE opens in the quiet, AUTO does not.
  CHECK(vocoderOpenShare(0.55f, false, -46.0, true) > 0.5);
  CHECK(vocoderOpenShare(0.55f, true, -46.0, true) < 0.15);
  CHECK(vocoderOpenShare(0.55f, true, -46.0, false) > 0.9);
}

TEST(vocoder_auto, patches_from_before_keep_the_fixed_gate) {
  // A stored patch without "gate_auto" (written before v0.98.2) keeps the
  // fixed GATE; one that says it gets it; a new VOCODER channel has AUTO.
  Patch p;
  CHECK(patchFromJson(R"({"format":3,"name":"x","channels":[{"mode":"vocoder","params":{"gate":0.4}}]})", p).ok);
  CHECK_EQ(p.channels[0].params[static_cast<size_t>(vocoder::gateAutoParam())], 0.0f);
  CHECK(patchFromJson(R"({"format":3,"name":"x","channels":[{"mode":"vocoder","params":{"gate_auto":1}}]})", p).ok);
  CHECK_EQ(p.channels[0].params[static_cast<size_t>(vocoder::gateAutoParam())], 1.0f);
  ChannelPatch c;
  c.setMode(SynthMode::Vocoder);
  CHECK_EQ(c.params[static_cast<size_t>(vocoder::gateAutoParam())], 1.0f);
}

TEST(ui_header, volume_shown_only_with_a_volume_of_the_platform) {
  ui::Canvas c;
  static ui::Fonts f;
  f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts");
  ui::VolumeStatus v;
  CHECK_EQ(ui::drawVolume(c, f, 300, 11, v), 300);  // the simulator: nothing
  v.shown = true;
  v.db = -13;
  CHECK(ui::drawVolume(c, f, 300, 11, v) < 300 - 6);
}

TEST(ui_header, fixed_status_slots_do_not_shift_left_items) {
  static ui::Fonts f;
  CHECK(f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts"));
  ui::Canvas cLo, cHi;

  // 1) drawVolume keeps the same left edge across 1/2/3-digit levels (and dB).
  ui::VolumeStatus vLo{true, false, false, false, -58, false};  // "3"
  ui::VolumeStatus vHi{true, false, false, false, 0, false};    // "100"
  CHECK_EQ(ui::drawVolume(cLo, f, 280, 11, vLo), ui::drawVolume(cHi, f, 280, 11, vHi));
  vLo.inDb = vHi.inDb = true;
  vLo.db = 0;    // "0"
  vHi.db = -60;  // "-60"
  CHECK_EQ(ui::drawVolume(cLo, f, 280, 11, vLo), ui::drawVolume(cHi, f, 280, 11, vHi));

  auto colLit = [](const ui::Canvas& cv, int x) {
    for (int y = 2; y <= 13; ++y) {
      if (cv.at(x, y) != ui::theme::bg) return true;
    }
    return false;
  };
  auto firstLit = [&](const ui::Canvas& cv, int x0, int x1) {
    for (int x = x0; x <= x1; ++x)
      if (colLit(cv, x)) return x;
    return -1;
  };
  auto lastLit = [&](const ui::Canvas& cv, int x0, int x1) {
    for (int x = x1; x >= x0; --x)
      if (colLit(cv, x)) return x;
    return -1;
  };

  // 2) PLAY header: low digits vs high digits keep every label/icon aligned.
  ui::HeaderStatus lo;
  lo.patchName = "01 VA Warm Pad";
  lo.bpm = 90.0;
  lo.voices = 0;
  lo.maxVoices = 8;
  lo.cpuPercent = 1;
  lo.battery = 9;
  lo.volume = ui::VolumeStatus{true, false, false, false, -58, false};

  ui::HeaderStatus hi = lo;
  hi.bpm = 120.0;
  hi.voices = 12;
  hi.maxVoices = 16;
  hi.cpuPercent = 100;
  hi.battery = 100;
  hi.volume = ui::VolumeStatus{true, false, false, false, 0, false};

  ui::drawHeader(cLo, f, ui::Tab::Play, lo);
  ui::drawHeader(cHi, f, ui::Tab::Play, hi);
  // Note symbol "♩" starts right after the patch name area (>100): must be identical.
  CHECK_EQ(firstLit(cLo, 110, 165), firstLit(cHi, 110, 165));
  CHECK(firstLit(cLo, 110, 165) > 110);
  // Right edge of BPM, VOICE, CPU, Volume, Battery must stay aligned across digit counts.
  CHECK_EQ(lastLit(cLo, 145, 168), lastLit(cHi, 145, 168));
  CHECK_EQ(firstLit(cLo, 168, 185), firstLit(cHi, 168, 185));  // "VOICE" label
  CHECK_EQ(firstLit(cLo, 218, 232), firstLit(cHi, 218, 232));  // "CPU" label
  CHECK_EQ(lastLit(cLo, 235, 256), lastLit(cHi, 235, 256));    // CPU "%"
  CHECK_EQ(firstLit(cLo, 256, 266), firstLit(cHi, 256, 266));  // speaker icon

  // 3) Edit tab header: CPU 1%..100%, BPM 80..120, Vol 3..100, Bat 9%..100% stay aligned and visible.
  ui::Canvas eLo, eHi;
  ui::drawHeader(eLo, f, ui::Tab::A, lo);
  ui::drawHeader(eHi, f, ui::Tab::A, hi);
  // CPU must still fit on edit tabs even at 100%, right-aligned to the same "%" column.
  const int cpuRightLo = lastLit(eLo, 222, 242);
  const int cpuRightHi = lastLit(eHi, 222, 242);
  CHECK(cpuRightLo > 222);
  CHECK_EQ(cpuRightLo, cpuRightHi);
  // BPM right edge and speaker icon left edge must not move.
  CHECK_EQ(lastLit(eLo, 243, 258), lastLit(eHi, 243, 258));
  CHECK_EQ(firstLit(eLo, 258, 268), firstLit(eHi, 258, 268));
}

// v0.98.2.1: SET > AUDIO VOLUME DISPLAY (UI_SPEC 3.1 / 14).
TEST(ui_header, volume_display_0_to_100_follows_the_db) {
  CHECK_EQ(ui::volumeLevel(0), 100);
  CHECK_EQ(ui::volumeLevel(-60), 0);
  CHECK_EQ(ui::volumeLevel(-30), 50);
  CHECK_EQ(ui::volumeLevel(-13), 78);  // the speaker's default
  CHECK_EQ(ui::volumeLevel(-12), 80);  // the speaker's limit with a microphone patch before v0.98.11.9
  CHECK_EQ(ui::volumeLevel(-18), 70);  // v0.98.11.9: the limit now
  // Every press of a volume key (2 dB) moves the number by 3 or 4.
  for (int db = -60; db < 0; db += 2) {
    const int step = ui::volumeLevel(db + 2) - ui::volumeLevel(db);
    CHECK(step == 3 || step == 4);
  }
  CHECK(ui::volumeText(-13, false, true) == "78");
  CHECK(ui::volumeText(-13, true, true) == "-13 dB");
  CHECK(ui::volumeText(-13, true, false) == "-13");
}

TEST(settings_volume, volume_display_round_trip) {
  Settings s;
  CHECK(!s.device.volumeInDb);  // 0-100 by default
  s.device.volumeInDb = true;
  Settings t;
  CHECK(settingsFromJson(settingsToJson(s), t).ok);
  CHECK(t.device.volumeInDb);
  CHECK(settingsToJson(s).find("\"volume_display\": \"db\"") != std::string::npos);
}

// v0.98.2.1 (SPEC 19 #110): the pages of a patch's material read before the
// handover. Reading only: nothing changes, empty slots are skipped.
TEST(engine_touch, touch_resources_reads_without_changing) {
  std::vector<float> v(10000, 0.25f);
  touchPages(v.data(), v.size());
  touchPages(nullptr, 0);
  CHECK_EQ(v[0], 0.25f);
  CHECK_EQ(v[9999], 0.25f);
  PatchResources none;
  touchResources(none);  // no material: nothing to read
  Engine e;
  e.prepare(48000.0, 128);
  e.setPatch(makeInitPatch());  // goes through setPrepared() and its touch
  std::vector<float> l(128), r(128);
  e.process(l.data(), r.data(), 128);
  CHECK(e.stats().patchSwaps >= 1u);
}
