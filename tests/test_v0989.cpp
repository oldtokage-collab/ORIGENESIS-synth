// v0.98.9: Phrase Looper (SPEC 10.7 / 19 #134), global SMP > REC shortcut
// (fn+Shift+Q), MIDI Start/Stop sync, unsaved loop quit warning, and the two
// Tape Stop UI redraw fixes (Q12).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "alloc_guard.h"
#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "fx/fx_params.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "i18n.h"
#include "input/input.h"
#include "perform/looper.h"
#include "settings.h"
#include "synth.h"
#include "test.h"
#include "wav.h"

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
    std::string err;
    ui::setLanguage(std::string(OG_SOURCE_DIR) + "/lang", "ja", &err);
    f.setCjkFirst(ui::languageFont());
  }
  return f;
}

std::string freshDir(const char* name) {
  const std::string dir = (fs::path(OG_TEST_TMP_DIR) / (std::string("v0989_") + name)).string();
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(fs::path(dir) / "Samples", ec);
  fs::create_directories(fs::path(dir) / "Patches", ec);
  return dir;
}

void runFrames(Engine& e, int frames, const float* mic = nullptr) {
  float l[128], r[128], m[128];
  int pos = 0;
  while (pos < frames) {
    const int n = std::min(128, frames - pos);
    const float* in = nullptr;
    if (mic) {
      for (int i = 0; i < n; ++i) m[i] = mic[pos + i];
      in = m;
    }
    e.process(l, r, n, in);
    pos += n;
  }
}

struct UiRig {
  Engine engine;
  ui::Synth synth{engine};
  std::unique_ptr<ui::App> app;
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;

  explicit UiRig(const std::string& dataDir = "") {
    engine.prepare(kSr);
    synth.useInitPatch();
    if (!dataDir.empty()) {
      synth.setSettingsDir(dataDir);
      synth.scanData(dataDir);
      synth.useInitPatch();
    }
    app = std::make_unique<ui::App>(fonts(), &synth);
    runFrames(engine, 512);
    app->draw(canvas, ms, true);
  }

  void advance(double dtMs, const float* micConst = nullptr) {
    const int total = static_cast<int>(std::lround(dtMs * kSr / 1000.0));
    float l[128], r[128], m[128];
    if (micConst) std::fill(std::begin(m), std::end(m), *micConst);
    int done = 0;
    while (done < total) {
      const int n = std::min(128, total - done);
      engine.process(l, r, n, micConst ? m : nullptr);
      done += n;
    }
    ms += dtMs;
    app->draw(canvas, ms);
  }

  void tap(Key k, std::vector<Key> mods = {}) {
    std::vector<ui::KeyAction> acts;
    for (Key mod : mods) in.keyDown(mod, ms, acts);
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (Key mod : mods) in.keyUp(mod, ms + 6.0, acts);
    for (const auto& a : acts) app->handle(a, ms);
    app->publishKeys();
    advance(25.0);
  }

  void keyDown(Key k, std::vector<Key> mods = {}) {
    std::vector<ui::KeyAction> acts;
    for (Key mod : mods) in.keyDown(mod, ms, acts);
    in.keyDown(k, ms, acts);
    for (const auto& a : acts) app->handle(a, ms);
    app->publishKeys();
  }

  void keyUp(Key k, std::vector<Key> mods = {}) {
    std::vector<ui::KeyAction> acts;
    in.keyUp(k, ms, acts);
    for (Key mod : mods) in.keyUp(mod, ms + 1.0, acts);
    for (const auto& a : acts) app->handle(a, ms);
    app->publishKeys();
  }

  void toTab(ui::Tab t) {
    for (int guard = 0; guard < 20 && app->tab() != t; ++guard) tap(Key::Tab);
  }
};

}  // namespace

// 1. Bit-exact transparency when Looper is EMPTY (both before and after ensureLooper).
TEST(looper, empty_bit_exact) {
  Patch p;
  p.channels[0].setMode(SynthMode::VA);
  p.channels[0].slots[0].setType(ProcType::Filter);
  p.fx.setParam(FxType::Reverb, "mix", 0.25f);

  auto renderRef = [&](bool allocateLooper) {
    Engine e;
    e.prepare(kSr, 128);
    e.setPatch(p);
    if (allocateLooper) e.ensureLooper();
    e.postEvent(Event::noteOn(60, 0.85f));
    e.postEvent(Event::noteOn(67, 0.75f));
    std::vector<float> out(4096 * 2);
    for (int f = 0; f < 4096; f += 128) {
      if (f == 2048) e.postEvent(Event::noteOff(60));
      e.process(out.data() + f, out.data() + 4096 + f, 128);
    }
    return out;
  };

  const std::vector<float> a = renderRef(false);
  const std::vector<float> b = renderRef(true);
  REQUIRE(a.size() == b.size());
  CHECK(std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0);
}

// 2. Real-time rule: zero heap allocations on the audio thread across all states.
TEST(looper, no_alloc_in_process) {
  Engine e;
  e.prepare(kSr, 128);
  e.ensureLooper();

  LooperSettings s;
  s.source = LooperSource::Mic;
  s.length = LooperLength::Free;
  s.quantize = LooperQuantize::Off;
  s.feedback = 80;
  e.setLooperSettings(s);

  float l[128], r[128], mic[128];
  for (int i = 0; i < 128; ++i) mic[i] = 0.25f * std::sin(0.1f * static_cast<float>(i));
  e.process(l, r, 128, mic);  // adopt storage once

  ogtest::AllocGuard guard;
  e.looperCommand(LooperCommand::Trigger);  // Empty -> Rec
  for (int b = 0; b < 40; ++b) e.process(l, r, 128, mic);
  e.looperCommand(LooperCommand::Trigger);  // Rec -> Play
  for (int b = 0; b < 20; ++b) e.process(l, r, 128, mic);
  e.looperCommand(LooperCommand::Trigger);  // Play -> Overdub
  for (int b = 0; b < 50; ++b) e.process(l, r, 128, mic);
  e.looperCommand(LooperCommand::Trigger);  // Overdub -> Play
  for (int b = 0; b < 10; ++b) e.process(l, r, 128, mic);
  e.looperCommand(LooperCommand::Undo);     // Undo
  for (int b = 0; b < 10; ++b) e.process(l, r, 128, mic);
  e.looperCommand(LooperCommand::Undo);     // Redo
  for (int b = 0; b < 10; ++b) e.process(l, r, 128, mic);
  e.looperCommand(LooperCommand::PlayStop); // Stop
  for (int b = 0; b < 10; ++b) e.process(l, r, 128, mic);
  e.looperCommand(LooperCommand::Clear);    // Clear
  for (int b = 0; b < 10; ++b) e.process(l, r, 128, mic);
  CHECK_EQ(guard.count(), size_t{0});
}

// 3. Default settings (2 BARS, BEAT), sample-accurate BARS length, first-note start, and ARP bar sync.
TEST(looper, bars_exact_and_arp_sync) {
  const LooperSettings def;
  CHECK(def.length == LooperLength::Bars2);
  CHECK(def.quantize == LooperQuantize::Beat);

  // (a) ARP off + SYNTH: waits for first NoteOn, then records exact 2 bars at 120 BPM (192,000 frames).
  {
    Engine e;
    e.prepare(kSr, 128);
    e.ensureLooper();
    e.postEvent(Event::make(EventType::Tempo, 120.0f));
    runFrames(e, 256);

    e.looperCommand(LooperCommand::Trigger);
    runFrames(e, 1024);
    CHECK(e.looperView().state == LooperState::Waiting);

    Event on = Event::noteOn(60, 0.8f);
    on.frame = 37;  // mid-block sample-accurate NoteOn!
    e.postEvent(on);
    float l[128], r[128];
    e.process(l, r, 128);  // records 128 - 37 = 91 frames in this block
    CHECK(e.looperView().state == LooperState::Rec);

    // Remaining frames to reach 192,000: 192,000 - 91 = 191,909.
    runFrames(e, 191800);
    CHECK(e.looperView().state == LooperState::Rec);
    runFrames(e, 109);
    CHECK(e.looperView().state == LooperState::Play);
    CHECK_EQ(e.looperView().bars, 2);
    CHECK_NEAR(e.looperView().loopSeconds, 4.0, 1e-6);

    std::vector<float> expL, expR;
    double sr = 0.0;
    REQUIRE(e.copyLoopForExport(expL, expR, sr));
    CHECK_EQ(expL.size(), size_t{192000});
  }

  // (b) ARP on: starts strictly on the next bar boundary of the running ARP.
  {
    Engine e;
    e.prepare(kSr, 64);
    e.ensureLooper();
    e.postEvent(Event::make(EventType::Tempo, 120.0f));
    ArpSettings a;
    a.on = true;
    a.latch = true;
    a.rate = ArpRate::Q16;
    e.setArpSettings(a);
    LooperSettings ls;
    ls.length = LooperLength::Bars1;  // 96,000 frames at 120 BPM
    e.setLooperSettings(ls);
    runFrames(e, 128);

    e.postEvent(Event::noteOn(60, 0.8f));  // starts ARP bar at frame 0 of next block
    runFrames(e, 30000);                   // ~1.25 beats into bar 1
    e.looperCommand(LooperCommand::Trigger);
    runFrames(e, 64);
    CHECK(e.looperView().state == LooperState::Waiting);

    // At 30,064 frames into bar 1, 65,936 frames remain until bar 2 starts (frame 96,000).
    runFrames(e, 65800);
    CHECK(e.looperView().state == LooperState::Waiting);
    runFrames(e, 200);
    CHECK(e.looperView().state == LooperState::Rec);
  }
}

// 4. FREE end rounding: OFF, BEAT (late & early press), and BAR.
TEST(looper, free_quantize_modes) {
  auto recordFree = [](LooperQuantize q, int holdFrames, int afterFrames) -> size_t {
    Engine e;
    e.prepare(kSr, 64);
    e.ensureLooper();
    e.postEvent(Event::make(EventType::Tempo, 120.0f));  // 1 beat = 24,000 frames, 1 bar = 96,000 frames
    LooperSettings s;
    s.source = LooperSource::Mic;
    s.length = LooperLength::Free;
    s.quantize = q;
    e.setLooperSettings(s);
    runFrames(e, 128);

    std::vector<float> mic(static_cast<size_t>(holdFrames + afterFrames + 256), 0.2f);
    e.looperCommand(LooperCommand::Trigger);  // starts immediately for MIC
    runFrames(e, holdFrames, mic.data());
    e.looperCommand(LooperCommand::Trigger);  // end FREE
    runFrames(e, afterFrames, mic.data() + holdFrames);

    std::vector<float> expL, expR;
    double sr = 0.0;
    if (!e.copyLoopForExport(expL, expR, sr)) return 0;
    return expL.size();
  };

  // OFF: exact frame count held.
  CHECK_EQ(recordFree(LooperQuantize::Off, 31232, 128), size_t{31232});
  // BEAT, pressed slightly late (2.15 beats = 51,600 -> truncates to 2 beats = 48,000).
  CHECK_EQ(recordFree(LooperQuantize::Beat, 51584, 128), size_t{48000});
  // BEAT, pressed slightly early (1.85 beats = 44,416 -> extends to 2 beats = 48,000).
  CHECK_EQ(recordFree(LooperQuantize::Beat, 44416, 6000), size_t{48000});
  // BAR, pressed at ~0.8 bars (76,800 -> rounds to 1 bar = 96,000).
  CHECK_EQ(recordFree(LooperQuantize::Bar, 76800, 22000), size_t{96000});
}

// 5. Slow tempo > 30 s auto bar reduction + toast notice (Addition 1).
TEST(looper, slow_tempo_auto_reduce) {
  CHECK_EQ(fitLooperBars(8, 60.0, 30.0), 4);   // 8 bars @ 60 BPM = 32 s -> 4 bars (16 s)
  CHECK_EQ(fitLooperBars(8, 120.0, 30.0), 8);  // 8 bars @ 120 BPM = 16 s -> 8 bars

  UiRig rig;
  rig.synth.setTempo(60.0);
  LooperSettings s = rig.synth.looperSettings();
  s.source = LooperSource::Mic;
  s.length = LooperLength::Bars8;
  rig.synth.setLooperSettings(s);

  std::string notice;
  rig.synth.looperCommand(LooperCommand::Trigger, &notice);
  CHECK(rig.synth.looperSettings().length == LooperLength::Bars4);
  CHECK(notice.find("8 BARS") != std::string::npos);
  CHECK(notice.find("4 BARS") != std::string::npos);
}

// 6. External MIDI clock: bar length is locked to recTempo at REC start (Addition 3).
TEST(looper, midi_clock_locks_start_tempo) {
  Engine e;
  e.prepare(kSr, 64);
  e.ensureLooper();

  ArpSettings a;
  a.clockSync = true;
  e.setArpSettings(a);

  LooperSettings s;
  s.source = LooperSource::Mic;
  s.length = LooperLength::Bars1;
  e.setLooperSettings(s);
  runFrames(e, 128);

  // Feed 48 steady MIDI clock ticks at 120 BPM (1000 frames per tick -> 24,000 frames/beat).
  auto feedClock = [&](int ticks, int framesPerTick) {
    std::vector<float> mic(static_cast<size_t>(framesPerTick), 0.1f);
    for (int t = 0; t < ticks; ++t) {
      e.postMidiEvent(Event::make(EventType::MidiClock, 0.0f));
      runFrames(e, framesPerTick, mic.data());
    }
  };
  feedClock(48, 1000);
  const double startBpm = e.display().clockTempo();
  CHECK_NEAR(startBpm, 120.0, 1.5);

  // Start 1 BAR recording, then accelerate external clock to ~160 BPM (750 frames/tick) mid-take!
  e.looperCommand(LooperCommand::Trigger);
  feedClock(160, 750);  // 120,000 frames total

  CHECK(e.looperView().state == LooperState::Play);
  std::vector<float> expL, expR;
  double sr = 0.0;
  REQUIRE(e.copyLoopForExport(expL, expR, sr));
  const double expected = std::round(4.0 * 60.0 / e.looperView().recTempo * kSr);
  CHECK_NEAR(static_cast<double>(expL.size()), expected, 2.0);
  CHECK_NEAR(e.looperView().recTempo, startBpm, 1.5);
}

// 7. Seamless wrap (no click), Overdub + Feedback decay + Source isolation (no self-recording).
TEST(looper, seamless_wrap_overdub_feedback_and_sources) {
  Looper lp;
  LooperStorage st;
  st.allocate(static_cast<int64_t>(kSr * 4.0));
  lp.prepare(kSr);
  lp.setStorage(&st);

  LooperSettings s;
  s.source = LooperSource::Synth;
  s.length = LooperLength::Free;
  s.quantize = LooperQuantize::Off;
  s.feedback = 100;
  s.level = 100;
  lp.setSettings(s);

  // Adopt storage before sending commands.
  float dummyL[16] = {}, dummyR[16] = {};
  lp.process(dummyL, dummyR, nullptr, 16, 0, 120.0);

  // Record exactly 4800 frames (100 ms, an integer number of 200 Hz cycles: 20 cycles).
  constexpr int kLen = 4800;
  int64_t now = 16;
  std::vector<float> l(kLen), r(kLen);
  lp.command(LooperCommand::Trigger, now, 120.0, -1);  // Empty -> Rec
  for (int i = 0; i < kLen; ++i) {
    const float v = 0.4f * std::sin(6.283185307f * 200.0f * static_cast<float>(i) / static_cast<float>(kSr));
    l[i] = v;
    r[i] = -v;
  }
  lp.process(l.data(), r.data(), nullptr, kLen, now, 120.0);
  now += kLen;
  lp.command(LooperCommand::Trigger, now, 120.0, -1);  // Rec -> Play

  // Play 3 full cycles with zero synth input and verify smooth continuity across every wrap!
  std::vector<float> playL(kLen * 3, 0.0f), playR(kLen * 3, 0.0f);
  lp.process(playL.data(), playR.data(), nullptr, kLen * 3, now, 120.0);
  now += kLen * 3;

  float maxStep = 0.0f;
  for (int i = kLen / 2; i < kLen * 3; ++i) {
    maxStep = std::max(maxStep, std::fabs(playL[i] - playL[i - 1]));
  }
  // 200 Hz sine @ 0.4 amp steps by at most ~0.0105 per sample; a click would be >> 0.05.
  CHECK(maxStep < 0.03f);

  // Overdub silence for 2 full cycles at FEEDBACK 100 %: loop must NOT double-record itself!
  lp.command(LooperCommand::Trigger, now, 120.0, -1);  // Play -> Overdub
  std::vector<float> silL(kLen * 2, 0.0f), silR(kLen * 2, 0.0f);
  lp.process(silL.data(), silR.data(), nullptr, kLen * 2, now, 120.0);
  now += kLen * 2;
  lp.command(LooperCommand::Trigger, now, 120.0, -1);  // Overdub -> Play
  std::vector<float> chkL(kLen, 0.0f), chkR(kLen, 0.0f);
  lp.process(chkL.data(), chkR.data(), nullptr, kLen, now, 120.0);
  now += kLen;
  float peakAfter100 = 0.0f;
  for (int i = 256; i < kLen - 256; ++i) peakAfter100 = std::max(peakAfter100, std::fabs(chkL[i]));
  CHECK_NEAR(peakAfter100, 0.4f, 0.01f);

  // Overdub silence for exactly 1 cycle at FEEDBACK 70 %: amplitude decays to ~0.28!
  s.feedback = 70;
  lp.setSettings(s);
  lp.command(LooperCommand::Trigger, now, 120.0, -1);  // Play -> Overdub
  std::fill(chkL.begin(), chkL.end(), 0.0f);
  std::fill(chkR.begin(), chkR.end(), 0.0f);
  lp.process(chkL.data(), chkR.data(), nullptr, kLen, now, 120.0);
  now += kLen;
  lp.command(LooperCommand::Trigger, now, 120.0, -1);  // Overdub -> Play
  std::vector<float> after70L(kLen * 2, 0.0f), after70R(kLen * 2, 0.0f);
  lp.process(after70L.data(), after70R.data(), nullptr, kLen * 2, now, 120.0);
  now += kLen * 2;
  float peakAfter70 = 0.0f;
  for (int i = kLen + 256; i < kLen * 2 - 256; ++i) peakAfter70 = std::max(peakAfter70, std::fabs(after70L[i]));
  CHECK_NEAR(peakAfter70, 0.4f * 0.7f, 0.02f);

  // SOURCE = MIC ignores synth l/r and does not pass live mic straight to output during Rec.
  lp.command(LooperCommand::Clear, now, 120.0, -1);
  std::fill(chkL.begin(), chkL.end(), 0.0f);
  std::fill(chkR.begin(), chkR.end(), 0.0f);
  lp.process(chkL.data(), chkR.data(), nullptr, 256, now, 120.0);
  now += 256;
  s.source = LooperSource::Mic;
  s.feedback = 100;
  lp.setSettings(s);
  lp.command(LooperCommand::Trigger, now, 120.0, -1);  // Empty -> Rec
  std::vector<float> synL(1024, 0.5f), synR(1024, 0.5f), micIn(1024, -0.3f);
  lp.process(synL.data(), synR.data(), micIn.data(), 1024, now, 120.0);
  now += 1024;
  // Output during MIC Rec is untouched synth (0.5), NOT 0.5 + (-0.3) (no howling monitor)!
  CHECK_NEAR(synL[512], 0.5f, 1e-5f);
  lp.command(LooperCommand::Trigger, now, 120.0, -1);  // Rec -> Play
  lp.process(dummyL, dummyR, nullptr, 16, now, 120.0);
  std::vector<float> expL, expR;
  double sr = 0.0;
  REQUIRE(lp.copyForExport(expL, expR, sr));
  // Mono mic is panned equally to L and R at -3 dB (1 / sqrt(2) = 0.70710678).
  CHECK_NEAR(expL[512], -0.3f * 0.70710678f, 0.002f);
}

// 8. Q1.14 saturation on repeated heavy overdubs: clamps at [-2.0, +2.0], never wraps (Addition 2).
TEST(looper, q14_saturation_no_wrap) {
  CHECK_EQ(floatToLooperQ14(10.0f), int16_t{32767});
  CHECK_EQ(floatToLooperQ14(-10.0f), int16_t{-32768});

  Looper lp;
  LooperStorage st;
  st.allocate(4096);
  lp.prepare(kSr);
  lp.setStorage(&st);

  LooperSettings s;
  s.length = LooperLength::Free;
  s.quantize = LooperQuantize::Off;
  s.feedback = 100;
  lp.setSettings(s);

  float dummyL[16] = {}, dummyR[16] = {};
  lp.process(dummyL, dummyR, nullptr, 16, 0, 120.0);

  constexpr int kN = 1024;
  int64_t now = 16;
  std::vector<float> posIn(kN, 0.8f), negIn(kN, -0.8f);
  lp.command(LooperCommand::Trigger, now, 120.0, -1);  // Rec
  lp.process(posIn.data(), negIn.data(), nullptr, kN, now, 120.0);
  now += kN;
  lp.command(LooperCommand::Trigger, now, 120.0, -1);  // Play
  lp.command(LooperCommand::Trigger, now, 120.0, -1);  // Overdub

  for (int pass = 0; pass < 8; ++pass) {
    std::fill(posIn.begin(), posIn.end(), 0.8f);
    std::fill(negIn.begin(), negIn.end(), -0.8f);
    lp.process(posIn.data(), negIn.data(), nullptr, kN, now, 120.0);
    now += kN;
  }
  std::vector<float> expL, expR;
  double sr = 0.0;
  CHECK(!lp.copyForExport(expL, expR, sr));  // v0.98.9.1: never during OVERDUB
  lp.command(LooperCommand::Trigger, now, 120.0, -1);  // Overdub -> Play (64-sample ramp out)
  std::fill(posIn.begin(), posIn.end(), 0.0f);
  std::fill(negIn.begin(), negIn.end(), 0.0f);
  lp.process(posIn.data(), negIn.data(), nullptr, 128, now, 120.0);
  now += 128;
  REQUIRE(lp.view().state == LooperState::Play);
  REQUIRE(lp.copyForExport(expL, expR, sr));
  for (int i = 128; i < kN - 128; ++i) {
    CHECK(expL[i] > 1.99f && expL[i] <= 2.0f);   // saturated positive, never wrapped negative!
    CHECK(expR[i] < -1.99f && expR[i] >= -2.0f); // saturated negative, never wrapped positive!
  }
}

// 9. UNDO / REDO toggle, tempo mismatch preservation, PANIC -> STOP, and CLEAR.
TEST(looper, undo_redo_panic_and_tempo_change) {
  Engine e;
  e.prepare(kSr, 128);
  e.ensureLooper();
  e.postEvent(Event::make(EventType::Tempo, 120.0f));

  LooperSettings s;
  s.source = LooperSource::Mic;
  s.length = LooperLength::Free;
  s.quantize = LooperQuantize::Off;
  s.feedback = 100;
  e.setLooperSettings(s);
  runFrames(e, 128);

  constexpr int kN = 4096;
  std::vector<float> layer1(kN, 0.25f), layer2(kN, 0.35f), zero(kN, 0.0f);
  e.looperCommand(LooperCommand::Trigger);  // Rec
  runFrames(e, kN, layer1.data());
  e.looperCommand(LooperCommand::Trigger);  // Play
  runFrames(e, 256, zero.data());

  e.looperCommand(LooperCommand::Trigger);  // Overdub
  runFrames(e, kN, layer2.data());
  e.looperCommand(LooperCommand::Trigger);  // Play
  runFrames(e, 256, zero.data());
  CHECK(e.looperView().undoAvailable);
  CHECK(!e.looperView().redoAvailable);

  auto midSample = [&]() -> float {
    std::vector<float> l, r;
    double sr = 0.0;
    if (!e.copyLoopForExport(l, r, sr) || l.size() <= kN / 2) return -999.0f;
    return l[kN / 2];
  };
  constexpr float kMonoPan = 0.70710678f;
  CHECK_NEAR(midSample(), 0.60f * kMonoPan, 0.01f);

  // Undo restores layer 1 (0.25 * kMonoPan).
  e.looperCommand(LooperCommand::Undo);
  runFrames(e, 256, zero.data());
  CHECK(!e.looperView().undoAvailable);
  CHECK(e.looperView().redoAvailable);
  CHECK_NEAR(midSample(), 0.25f * kMonoPan, 0.01f);

  // Second Undo toggles Redo -> restores layer 1 + layer 2 (0.60 * kMonoPan)!
  e.looperCommand(LooperCommand::Undo);
  runFrames(e, 256, zero.data());
  CHECK(e.looperView().undoAvailable);
  CHECK(!e.looperView().redoAvailable);
  CHECK_NEAR(midSample(), 0.60f * kMonoPan, 0.01f);

  // Tempo change after recording keeps exact sample length and recTempo = 120.
  e.postEvent(Event::make(EventType::Tempo, 145.0f));
  runFrames(e, 256, zero.data());
  CHECK_NEAR(e.looperView().recTempo, 120.0, 1e-4);
  std::vector<float> expL, expR;
  double sr = 0.0;
  REQUIRE(e.copyLoopForExport(expL, expR, sr));
  CHECK_EQ(expL.size(), size_t{kN});

  // PANIC (AllSoundOff) stops playback without losing the loop or Undo.
  e.postEvent(Event::make(EventType::AllSoundOff, 0.0f));
  runFrames(e, 256, zero.data());
  CHECK(e.looperView().state == LooperState::Stop);
  CHECK(e.looperView().undoAvailable);

  // Trigger from Stop resumes Play; Clear returns to Empty.
  e.looperCommand(LooperCommand::Trigger);
  runFrames(e, 256, zero.data());
  CHECK(e.looperView().state == LooperState::Play);
  e.looperCommand(LooperCommand::Clear);
  runFrames(e, 256, zero.data());
  CHECK(e.looperView().state == LooperState::Empty);
}

// 10. UI keys (fn+Q/W/E, fn+W 1 s hold), WAV export, unsaved-loop ESC quit warning (Addition 4),
//     fn+Shift+Q global SMP auto-save, MIDI Start/Stop sync, and settings.json persistence.
TEST(looper, ui_keys_export_quit_warning_and_shortcuts) {
  const std::string dir = freshDir("ui");
  UiRig rig(dir);

  LooperSettings ls = rig.synth.looperSettings();
  ls.source = LooperSource::Mic;
  ls.length = LooperLength::Free;
  ls.quantize = LooperQuantize::Off;
  ls.feedback = 85;
  ls.level = 90;
  rig.synth.setLooperSettings(ls);

  // Settings round-trip + MIDI Learn switch persistence.
  {
    Settings loaded;
    REQUIRE(loadSettingsFile(dir + "/settings.json", loaded).ok);
    CHECK(loaded.looper.source == LooperSource::Mic);
    CHECK(loaded.looper.length == LooperLength::Free);
    CHECK(loaded.looper.quantize == LooperQuantize::Off);
    CHECK_EQ(loaded.looper.feedback, 85);
    CHECK_EQ(loaded.looper.level, 90);

    LearnEntry m;
    m.kind = LearnKind::Switch;
    m.cc = 64;
    m.sw = LearnSwitch::LoopRec;
    loaded.device.learn.push_back(m);
    m.cc = 65;
    m.sw = LearnSwitch::LoopMute;
    loaded.device.learn.push_back(m);
    std::string err;
    REQUIRE(saveSettingsFile(dir + "/settings.json", loaded, &err));
    Settings loaded2;
    REQUIRE(loadSettingsFile(dir + "/settings.json", loaded2).ok);
    REQUIRE(loaded2.device.learn.size() == 2);
    CHECK(loaded2.device.learn[0].sw == LearnSwitch::LoopRec);
    CHECK(loaded2.device.learn[1].sw == LearnSwitch::LoopMute);
  }

  // Enable CLOCK OUT to test MIDI Start (0xFA) / Stop (0xFC) sync with Looper.
  DeviceSettings dev = rig.synth.device();
  dev.outOn = true;
  dev.clockOut = true;
  rig.synth.setDevice(dev);
  rig.advance(20.0);
  Event ev;
  while (rig.engine.popMidiOut(ev)) {}  // drain initial events

  // fn+Q: Empty -> Rec (sends MidiStart!). v0.98.9.1: the microphone is open
  // (a MIC take waits for it otherwise; test_v09891 covers that).
  {
    ui::HeaderStatus hs;
    hs.mic = 1;
    rig.app->setStatus(hs);
  }
  const float micTone = 0.3f;
  rig.tap(Key::Q, {Key::Fn});
  rig.advance(250.0, &micTone);
  CHECK(rig.synth.looperView().state == LooperState::Rec);
  bool sawStart = false;
  while (rig.engine.popMidiOut(ev)) {
    if (ev.type == EventType::MidiStart) sawStart = true;
  }
  CHECK(sawStart);

  // fn+Q: Rec -> Play; loop is now unsaved!
  rig.tap(Key::Q, {Key::Fn});
  rig.advance(60.0);
  CHECK(rig.synth.looperView().state == LooperState::Play);
  CHECK(rig.synth.loopUnsaved());

  // Hold ESC for 1.1 s: quit confirmation opens while loopUnsaved() is true (Addition 4).
  rig.keyDown(Key::Esc);
  rig.advance(1100.0);
  CHECK(rig.app->quitAsked());
  rig.keyUp(Key::Esc);
  rig.tap(Key::Esc);  // cancel quit
  CHECK(!rig.app->quitAsked());

  // Navigate to PERF > LOOP and save via soft key 5 (Key::K8) -> Enter -> Samples/LOOP_001.wav!
  rig.toTab(ui::Tab::Perf);
  rig.tap(Key::Esc);
  for (int i = 0; i < 5; ++i) rig.tap(Key::C);  // ARP -> LOOP (v0.98.9.4: 6 wraps back to ARP)
  rig.tap(Key::Enter);
  CHECK_EQ(rig.app->perfScreen().state().page, 5);

  rig.tap(Key::K8);  // SAVE soft key -> opens TextInput prefilled with LOOP_001
  CHECK(rig.app->perfScreen().textActive());
  rig.tap(Key::Enter);
  rig.app->perfScreen().waitJobs();
  rig.advance(50.0);

  const std::string wavPath = dir + "/Samples/LOOP_001.wav";
  CHECK(fs::exists(wavPath));
  WavData wd;
  std::string werr;
  REQUIRE(readWav(wavPath, wd, &werr));
  CHECK_EQ(wd.channels, 2);
  CHECK_EQ(wd.sampleRate, 48000);
  CHECK(!rig.synth.loopUnsaved());  // saved!

  // fn+Q -> Overdub -> fn+Q -> Play marks loop unsaved again!
  rig.tap(Key::Q, {Key::Fn});
  rig.advance(80.0, &micTone);
  rig.tap(Key::Q, {Key::Fn});
  rig.advance(40.0);
  CHECK(rig.synth.loopUnsaved());

  // fn+E stops Looper and sends MidiStop!
  while (rig.engine.popMidiOut(ev)) {}
  rig.tap(Key::E, {Key::Fn});
  rig.advance(40.0);
  CHECK(rig.synth.looperView().state == LooperState::Stop);
  bool sawStop = false;
  while (rig.engine.popMidiOut(ev)) {
    if (ev.type == EventType::MidiStop) sawStop = true;
  }
  CHECK(sawStop);

  // fn+W held 1.1 s clears loop to Empty!
  rig.keyDown(Key::W, {Key::Fn});
  rig.advance(1100.0);
  rig.keyUp(Key::W, {Key::Fn});
  rig.advance(40.0);
  CHECK(rig.synth.looperView().state == LooperState::Empty);
  CHECK(!rig.synth.loopUnsaved());

  // fn+Shift+Q on PLAY starts global SMP > REC take, and pressing again auto-saves RES_001.wav!
  dev = rig.synth.device();
  dev.recSource = 1;         // RESAMPLE
  dev.recResampleStart = 0;  // MANUAL
  rig.synth.setDevice(dev);
  rig.toTab(ui::Tab::Play);
  rig.keyDown(Key::A);  // play a note on PLAY so RESAMPLE MANUAL captures audio
  rig.advance(60.0);
  rig.tap(Key::Q, {Key::Fn, Key::Shift});  // start take
  for (int i = 0; i < 10; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    rig.advance(30.0);
  }
  rig.tap(Key::Q, {Key::Fn, Key::Shift});  // stop & auto-save!
  rig.keyUp(Key::A);
  for (int i = 0; i < 40 && !fs::exists(dir + "/Samples/RES_001.wav"); ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    rig.advance(30.0);
  }
  CHECK(fs::exists(dir + "/Samples/RES_001.wav"));
}

// 11. Q12 Bug Fixes #1 & #2: PlayScreen::update and PerfScreen::update redraw on Tape Stop changes.
TEST(looper, tapestop_ui_redraw_fixes) {
  UiRig rig;
  TapeStopSettings ts = rig.synth.tapeStopSettings();
  ts.mode = TapeStopMode::Stop;
  ts.stopMs = 200;
  ts.startMs = 200;
  ts.curve = 100;  // flat speed near start (progress moves before speed drops by 0.005!)
  rig.synth.setTapeStopSettings(ts);
  rig.advance(50.0);

  // Settle PlayScreen::update while completely silent (0 voices).
  for (int i = 0; i < 10; ++i) {
    rig.app->playScreen().update(rig.ms);
    rig.app->draw(rig.canvas, rig.ms);
  }
  CHECK(!rig.app->playScreen().update(rig.ms));

  // Bug Fix #1: pressing Tape Stop during silence must wake PlayScreen::update!
  rig.synth.setTapeHeld(true);
  runFrames(rig.engine, 256);
  rig.ms += 5.0;
  CHECK(rig.app->playScreen().update(rig.ms));
  rig.synth.setTapeHeld(false);
  rig.advance(300.0);

  // Bug Fix #2: on PERF > TAPE with CURVE 100, progress-only motion and Stopping -> Stopped must wake PerfScreen::update!
  rig.toTab(ui::Tab::Perf);
  rig.tap(Key::Esc);
  for (int i = 0; i < 4; ++i) rig.tap(Key::C);  // page 4 = TAPE
  rig.tap(Key::Enter);
  CHECK_EQ(rig.app->perfScreen().state().page, 4);

  for (int i = 0; i < 5; ++i) {
    rig.app->perfScreen().update(rig.ms);
    rig.app->draw(rig.canvas, rig.ms);
  }
  CHECK(!rig.app->perfScreen().update(rig.ms));

  // Start stopping: after 256 frames (5.3 ms of 200 ms, x=0.026 at CURVE 100 -> speed = 1 - x^5 = 0.999999!),
  // speed hasn't moved by 0.005, yet progress moved -> PerfScreen::update must return true!
  rig.synth.setTapeHeld(true);
  runFrames(rig.engine, 256);
  rig.ms += 5.0;
  CHECK(rig.app->perfScreen().update(rig.ms));

  // Advance just up to near-stopped, settle, then cross into Stopped (speed already ~0, phase changes!).
  runFrames(rig.engine, 9000);  // ~187.5 ms of 200 ms: speed is already 0 (< 0.25 -> faded), phase still Stopping
  rig.ms += 188.0;
  rig.app->perfScreen().update(rig.ms);
  runFrames(rig.engine, 1024);  // crosses 200 ms -> Phase::Stopped!
  rig.ms += 22.0;
  CHECK(rig.app->perfScreen().update(rig.ms));
}
