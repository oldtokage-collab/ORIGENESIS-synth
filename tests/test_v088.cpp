// v0.88: the PLAY screen with sound. Engine: channel mutes, LATCH without
// the ARP, the display capture (MORPHASE's one-slot mailbox) and peaks.
// UI: the keyboard layouts, performance keys, HOLD / LATCH (SPEC 19 #69),
// patch switching, tap tempo, the views drawn from the live sound.
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "gfx/theme.h"
#include "input/input.h"
#include "play.h"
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

// Renders `ms` of sound; returns the RMS of the last half.
double run(Engine& e, double ms) {
  const int frames = static_cast<int>(ms * kSr / 1000.0);
  std::vector<float> l(128), r(128);
  double sum = 0.0;
  int count = 0;
  for (int done = 0; done < frames; done += 128) {
    e.process(l.data(), r.data(), 128);
    if (done >= frames / 2) {
      for (int i = 0; i < 128; ++i) sum += static_cast<double>(l[static_cast<size_t>(i)]) * l[static_cast<size_t>(i)];
      count += 128;
    }
  }
  return count ? std::sqrt(sum / count) : 0.0;
}

Event ev(EventType t, int note = 0, int data = 0, float value = 0.0f) {
  Event e;
  e.type = t;
  e.note = static_cast<uint8_t>(note);
  e.data = static_cast<uint8_t>(data);
  e.value = value;
  return e;
}

// An app with a real engine, driven by key taps; time passes with sound.
struct Rig {
  Engine engine;
  ui::Synth synth{engine};
  ui::App app{fonts(), &synth};
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  Rig() {
    engine.prepare(kSr);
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
  void tap(Key k, std::initializer_list<Key> mods = {}) { act(k, 0, mods); }
  void down(Key k) { act(k, 1); }
  void up(Key k) { act(k, 2); }
  void pass(double dt) {
    const double end = ms + dt;
    while (ms < end) {
      run(engine, 1000.0 / 30.0);
      ms += 1000.0 / 30.0;
      app.draw(canvas, ms);
    }
  }
  bool sounding(int note) { return engine.display().noteSounding(note); }
};

}  // namespace

TEST(engine, channel_mute_is_ramped_and_not_stored) {
  Engine e;
  e.prepare(kSr);
  Patch p = makeInitPatch();
  e.setPatch(p);
  run(e, 10.0);
  e.postEvent(Event::noteOn(60, 0.8f));
  const double on = run(e, 200.0);
  CHECK(on > 0.01);
  e.postEvent(ev(EventType::ChannelMute, 0, 0, 1.0f));
  CHECK(run(e, 100.0) < on * 1e-3);  // muted (after the 5 ms ramp)
  e.postEvent(ev(EventType::ChannelMute, 0, 0, 0.0f));
  CHECK(run(e, 100.0) > on * 0.5);
  // A muted channel stays muted across a patch change (performance state).
  e.postEvent(ev(EventType::ChannelMute, 0, 0, 1.0f));
  e.setPatch(p);
  e.postEvent(Event::noteOn(64, 0.8f));
  CHECK(run(e, 200.0) < on * 1e-3);
}

TEST(engine, latch_without_arp_replaces_the_chord) {
  Engine e;
  e.prepare(kSr);
  e.setPatch(makeInitPatch());
  ArpSettings a;
  a.latch = true;  // ARP off
  e.setArpSettings(a);
  run(e, 10.0);
  e.postEvent(Event::noteOn(60, 0.8f));
  e.postEvent(Event::noteOn(64, 0.8f));
  run(e, 20.0);
  e.postEvent(ev(EventType::NoteOff, 60));
  e.postEvent(ev(EventType::NoteOff, 64));
  run(e, 50.0);
  CHECK(e.display().noteSounding(60) && e.display().noteSounding(64));  // released keys keep sounding
  e.postEvent(Event::noteOn(67, 0.8f));  // a new chord
  run(e, 20.0);
  CHECK(!e.display().noteSounding(60) && !e.display().noteSounding(64));
  CHECK(e.display().noteSounding(67));
  e.postEvent(ev(EventType::NoteOff, 67));
  run(e, 20.0);
  CHECK(e.display().noteSounding(67));
  a.latch = false;  // LATCH off releases the latched notes
  e.setArpSettings(a);
  run(e, 20.0);
  CHECK(!e.display().noteSounding(67));
}

TEST(engine, display_capture_mailbox) {
  Engine e;
  e.prepare(kSr);
  e.setPatch(makeInitPatch());
  DisplayTap& t = e.display();
  CHECK(!t.ready());
  run(e, 20.0);
  CHECK(!t.ready());  // nothing asked for: nothing captured
  e.postEvent(Event::noteOn(57, 0.8f));
  run(e, 100.0);
  t.request(512, true);
  run(e, 50.0);
  REQUIRE(t.ready());
  CHECK_EQ(t.frames(), 512);
  // Triggered: the capture starts on a rising zero crossing of the mix.
  CHECK(0.5f * (t.left()[0] + t.right()[0]) > 0.0f);
  float peak = 0.0f;
  for (int i = 0; i < 512; ++i) peak = std::max(peak, std::fabs(t.left()[i]));
  CHECK(peak > 1e-3f);
  float chPeak = 0.0f;
  for (int i = 0; i < 512; ++i) chPeak = std::max(chPeak, std::fabs(t.channel(0)[i]));
  CHECK(chPeak > 1e-3f);  // channel A's mono mix
  // One slot: the next request waits until the UI has released this one.
  const float first = t.left()[100];
  t.request(256, false);
  run(e, 50.0);
  CHECK_EQ(t.frames(), 512);
  CHECK(t.left()[100] == first);
  t.release();
  t.request(256, false);
  run(e, 20.0);
  CHECK(t.ready() && t.frames() == 256);
  // Peaks since the last read, measured only while the UI reads them.
  t.release();
  run(e, 600.0);  // no reads for half a second: metering stops
  t.takeChannelPeak(0);
  t.takeOutputPeak();
  CHECK(t.takeOutputPeak() == 0.0f);
  run(e, 20.0);  // reading again: the next blocks are measured
  CHECK(t.takeChannelPeak(0) > 1e-3f);
  CHECK(t.takeChannelPeak(1) == 0.0f);
  CHECK(t.takeOutputPeak() > 1e-3f);
}

TEST(ui, keyboard_layouts) {
  ui::PlayScreen p(fonts(), nullptr);
  // Piano: A = C4 (60), W = C#4, K = C5, P = D#5.
  CHECK_EQ(p.noteFor(Key::A), 60);
  CHECK_EQ(p.noteFor(Key::W), 61);
  CHECK_EQ(p.noteFor(Key::K), 72);
  CHECK_EQ(p.noteFor(Key::P), 75);
  CHECK_EQ(p.noteFor(Key::Q), -1);  // free in the piano layout
  // Scale (v0.98.4: the patch's scale lock MAP): D major, A row first, then the Q row.
  p.router().setKeyboard(static_cast<int>(og::ScaleLock::Map), 0, 1, 2);
  CHECK_EQ(p.noteFor(Key::A), 62);  // D4
  CHECK_EQ(p.noteFor(Key::S), 64);  // E4
  CHECK_EQ(p.noteFor(Key::D), 66);  // F#4
  CHECK_EQ(p.noteFor(Key::Q), 62 + 12 + 4);  // degree 9 = E5
  CHECK(p.noteFor(Key::Z) == -1);
}

TEST(ui, play_keys_reach_the_engine) {
  Rig r;
  r.down(Key::A);
  CHECK(r.sounding(60));
  r.up(Key::A);
  CHECK(!r.sounding(60));
  // Octave (N / M) and transpose (V / B since v0.96; was Shift + N / M).
  r.tap(Key::M);
  r.down(Key::A);
  CHECK(r.sounding(72));
  r.up(Key::A);
  r.tap(Key::V);
  CHECK_EQ(r.app.playScreen().transpose(), -1);
  r.down(Key::A);
  CHECK(r.sounding(71));
  // A key held while the screen changes still ends its note (UI_SPEC 4).
  r.tap(Key::Tab);
  r.up(Key::A);
  CHECK(!r.sounding(71));
  r.tap(Key::Tab, {Key::Shift});
  CHECK(r.app.tab() == ui::Tab::Play);
  // Mutes (1 / 2 / 3), FX bypass (fn + 1 .. 7), portamento (C).
  r.tap(Key::K1);
  CHECK(r.synth.muted(0));
  r.tap(Key::K1);
  CHECK(!r.synth.muted(0));
  r.tap(Key::K6, {Key::Fn});
  CHECK(r.synth.fxBypassed(5));  // Delay
  r.tap(Key::C);
  CHECK(r.synth.portamento());
  // Panic (DEL).
  r.down(Key::S);
  r.tap(Key::Del);
  CHECK(!r.sounding(r.app.playScreen().noteFor(Key::S)));
  r.up(Key::S);
}

TEST(ui, hold_and_latch_soft_keys) {
  Rig r;
  r.tap(Key::K7);  // HOLD on: notes pile up like a held pedal
  CHECK(r.synth.hold());
  r.tap(Key::A);
  r.tap(Key::D);
  CHECK(r.sounding(60) && r.sounding(64));
  r.tap(Key::K7);  // HOLD off: they are released
  CHECK(!r.sounding(60) && !r.sounding(64));
  r.tap(Key::K6);  // LATCH on: the next chord replaces the last
  CHECK(r.synth.latch());
  r.down(Key::A);
  r.down(Key::D);
  r.up(Key::A);
  r.up(Key::D);
  CHECK(r.sounding(60) && r.sounding(64));
  r.tap(Key::G);
  CHECK(!r.sounding(60) && !r.sounding(64) && r.sounding(67));
  r.tap(Key::K6);  // LATCH off
  CHECK(!r.sounding(67));
  // Space: sustain while pressed.
  r.down(Key::Space);
  r.tap(Key::A);
  CHECK(r.sounding(60));
  r.up(Key::Space);
  CHECK(!r.sounding(60));
}

TEST(ui, tap_tempo_and_patches) {
  Rig r;
  // Shift + Enter four times about 500 ms apart: the average of the taps.
  double first = 0.0, last = 0.0;
  for (int i = 0; i < 4; ++i) {
    (i == 0 ? first : last) = r.ms;
    r.tap(Key::Enter, {Key::Shift});
    r.pass(430.0);
  }
  CHECK(std::fabs(r.synth.tempo() - 60000.0 * 3.0 / (last - first)) < 0.5);
  CHECK(r.synth.tempo() > 100.0 && r.synth.tempo() < 130.0);
  // Patches: 0 next, 9 previous, wrapping.
  REQUIRE(r.synth.scanPatches(std::string(OG_SOURCE_DIR) + "/tests/fixtures/factory_v0.98") >= 2);
  REQUIRE(r.synth.selectPatch(0));
  r.tap(Key::K0);
  r.synth.waitLoad();  // v0.96.6: prepared in the background
  CHECK_EQ(r.synth.patchIndex(), 1);
  r.tap(Key::K9);
  r.tap(Key::K9);  // while the first is loading: steps on from it
  r.synth.waitLoad();
  CHECK_EQ(r.synth.patchIndex(), r.synth.patchCount() - 1);
}

TEST(ui, views_draw_the_live_sound) {
  Rig r;
  r.down(Key::A);
  r.down(Key::G);
  r.pass(300.0);
  const ui::Rect plot{11, 33, 186, 85};  // the view's plot (SPEC 19 #71)
  auto lit = [&] {
    int n = 0;
    for (int y = plot.y; y < plot.y + plot.h; ++y)
      for (int x = plot.x; x < plot.x + plot.w; ++x)
        if (r.canvas.at(x, y) != ui::theme::accentBg2 && r.canvas.at(x, y) != ui::theme::accentLine) ++n;
    return n;
  };
  for (int v = 0; v < 4; ++v) {
    CHECK_EQ(r.app.playScreen().view(), v);
    r.pass(300.0);
    r.app.draw(r.canvas, r.ms, true);
    CHECK(lit() > 30);  // the mono init patch: Stereo is a vertical line
    r.tap(Key::K4);  // next view
  }
  // The channel meter of A moves, B / C stay empty (init patch: one channel).
  CHECK(r.canvas.at(195, 26) != r.canvas.at(195, 48));  // A's dot is lit, C's (unused) is not
}

TEST(ui, v09916_portamento_display_notice_and_persistence) {
  namespace fs = std::filesystem;
  const fs::path tmp = fs::temp_directory_path() / "og_test_v09916_porta";
  std::error_code ec;
  fs::remove_all(tmp, ec);
  fs::create_directories(tmp, ec);

  Rig r;
  r.synth.setSettingsDir(tmp.string());
  CHECK(!r.synth.portamento());
  CHECK(r.app.playScreen().notice(r.ms).empty());

  auto countArpPixelsInPortaArea = [&] {
    // Bottom row of right column (x = 262..312, y = 100..131): PORTA indicator area.
    // Anti-aliased amber glyphs blend theme::arp (0xFFB547) onto theme::bg.
    int n = 0;
    for (int y = 100; y <= 131; ++y)
      for (int x = 262; x <= 312; ++x) {
        const uint32_t c = r.canvas.at(x, y);
        const int cr = static_cast<int>((c >> 16) & 0xFF);
        const int cg = static_cast<int>((c >> 8) & 0xFF);
        const int cb = static_cast<int>(c & 0xFF);
        if (cr > 100 && cg > 60 && cr > cb + 40) ++n;
      }
    return n;
  };

  // OFF: no bright arp-colored pixels in the PORTA area.
  r.app.draw(r.canvas, r.ms, true);
  CHECK_EQ(countArpPixelsInPortaArea(), 0);

  // Press C on PLAY: turns ON, shows header notice, persists to settings.json, lights indicator.
  r.tap(Key::C);
  CHECK(r.synth.portamento());
  CHECK(r.synth.portaMode() == PortaMode::Always);
  CHECK(r.app.playScreen().notice(r.ms) == "PORTA ON (100ms)");
  r.app.draw(r.canvas, r.ms, true);
  CHECK(countArpPixelsInPortaArea() > 5);

  // Settings file immediately records porta_mode = Always (matches ARP / LATCH).
  Settings saved;
  REQUIRE(loadSettingsFile((tmp / "settings.json").string(), saved).ok);
  CHECK(saved.perform.portaMode == PortaMode::Always);

  // Reloading in a fresh Synth restores portamento ON.
  {
    Engine e2;
    e2.prepare(kSr);
    ui::Synth s2(e2);
    s2.setSettingsDir(tmp.string());
    CHECK(s2.portamento());
    CHECK(s2.portaMode() == PortaMode::Always);
  }

  // Notice expires after 1.5 s.
  r.pass(1600.0);
  CHECK(r.app.playScreen().notice(r.ms).empty());

  // Switch PORTA MODE to LEGATO: active mode updates and notice reports PORTA·L.
  DeviceSettings ds = r.synth.device();
  ds.portaLegato = true;
  r.synth.setDevice(ds);
  CHECK(r.synth.portaMode() == PortaMode::LegatoOnly);
  r.tap(Key::C);  // OFF
  CHECK(!r.synth.portamento());
  CHECK(r.app.playScreen().notice(r.ms) == "PORTA OFF");
  r.tap(Key::C);  // ON (Legato)
  CHECK(r.synth.portaMode() == PortaMode::LegatoOnly);
  CHECK(r.app.playScreen().notice(r.ms) == "PORTA\xC2\xB7L ON (100ms)");
  r.app.draw(r.canvas, r.ms, true);
  CHECK(countArpPixelsInPortaArea() > 5);

  // Turning OFF saves Off to settings.json and clears bright pixels.
  r.tap(Key::C);
  CHECK(!r.synth.portamento());
  REQUIRE(loadSettingsFile((tmp / "settings.json").string(), saved).ok);
  CHECK(saved.perform.portaMode == PortaMode::Off);
  r.app.draw(r.canvas, r.ms, true);
  CHECK_EQ(countArpPixelsInPortaArea(), 0);

  fs::remove_all(tmp, ec);
}
