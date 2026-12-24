// v0.98.9.2: Looper metronome click, 1-bar count-in, start quantize with
// 0.3 s preroll & early-pickup tail baking, continuous warm clickLimiter_,
// and the two carry-over fixes (MIC-only onBarGridStopped & SMP > REC bar grid).
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "alloc_guard.h"
#include "analysis.h"
#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "fx/fx_params.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "i18n.h"
#include "input/input.h"
#include "offline_render.h"
#include "perform/looper.h"
#include "score.h"
#include "settings.h"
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
    std::string err;
    ui::setLanguage(std::string(OG_SOURCE_DIR) + "/lang", "ja", &err);
    f.setCjkFirst(ui::languageFont());
  }
  return f;
}

std::string freshDir(const char* name) {
  const std::string dir = (fs::path(OG_TEST_TMP_DIR) / (std::string("v09892_") + name)).string();
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(fs::path(dir) / "Samples", ec);
  fs::create_directories(fs::path(dir) / "Patches", ec);
  return dir;
}

void runFrames(Engine& e, int frames, std::vector<float>* outL = nullptr, std::vector<float>* outR = nullptr,
               const float* mic = nullptr) {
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
    if (outL) outL->insert(outL->end(), l, l + n);
    if (outR) outR->insert(outR->end(), r, r + n);
    pos += n;
  }
}

Patch silentSynthPatch() {
  Patch p = makeInitPatch();
  for (auto& ch : p.channels) ch.enabled = false;
  return p;
}

Patch sharpImpulsePatch() {
  Patch p = makeInitPatch();
  p.channels[0].enabled = true;
  p.channels[0].setMode(SynthMode::VA);
  p.channels[0].setParam("main_wave", 2.0f);  // square: immediate non-zero sample at onset
  p.channels[0].amp.env = envAdsr(0.0f, 30.0f, 0.0f, 10.0f);
  p.channels[1].enabled = false;
  p.channels[2].enabled = false;
  return p;
}

int64_t firstOnsetIn(const std::vector<float>& x, int64_t from, int64_t to, float thresh = 1e-5f) {
  const int64_t end = std::min<int64_t>(to, static_cast<int64_t>(x.size()));
  for (int64_t i = std::max<int64_t>(0, from); i < end; ++i) {
    if (std::fabs(x[static_cast<size_t>(i)]) > thresh) return i;
  }
  return -1;
}

float peakIn(const std::vector<float>& x, int64_t from, int64_t to) {
  float pk = 0.0f;
  const int64_t end = std::min<int64_t>(to, static_cast<int64_t>(x.size()));
  for (int64_t i = std::max<int64_t>(0, from); i < end; ++i) {
    pk = std::max(pk, std::fabs(x[static_cast<size_t>(i)]));
  }
  return pk;
}

}  // namespace

// 1. Sample-accurate downbeat alignment between Click, ARP, and Looper (both 120 BPM and fractional 129 BPM).
TEST(loopclick, click_sample_exact_alignment) {
  for (double bpm : {120.0, 129.0}) {
    // Engine A: ARP running with sharp square patch, CLICK = OFF -> measures exact ARP note onset samples.
    Engine arpEng;
    arpEng.prepare(kSr, 128);
    arpEng.setPatch(sharpImpulsePatch());
    arpEng.postEvent(Event::make(EventType::Tempo, static_cast<float>(bpm)));
    ArpSettings a;
    a.on = true;
    a.latch = true;
    a.rate = ArpRate::Q4;  // 1 note per beat
    a.gate = 25;
    arpEng.setArpSettings(a);

    // Engine B: ARP running with silent synth patch, CLICK = ON -> measures exact Click onset samples.
    Engine clkEng;
    clkEng.prepare(kSr, 128);
    clkEng.setClickOutput(true);
    clkEng.setPatch(silentSynthPatch());
    clkEng.postEvent(Event::make(EventType::Tempo, static_cast<float>(bpm)));
    clkEng.setArpSettings(a);
    LooperSettings ls;
    ls.click = LooperClick::On;
    ls.clickLevel = 80;
    ls.length = LooperLength::Bars1;
    ls.source = LooperSource::Mic;
    clkEng.ensureLooper();
    clkEng.setLooperSettings(ls);

    runFrames(arpEng, 256);
    runFrames(clkEng, 256);

    // Start ARP at mid-block offset frame = 37 (absolute sample 256 + 37 = 293).
    Event on = Event::noteOn(60, 0.9f);
    on.frame = 37;
    arpEng.postEvent(on);
    clkEng.postEvent(on);

    const int totalFrames = 220000;  // > 2 bars at 120 and 129 BPM
    std::vector<float> arpL, clkL;
    // Also trigger Looper BARS mid-bar 1 on clkEng and verify Rec starts on exact Bar 2 Beat 1!
    const int armAt = 32000;
    runFrames(arpEng, armAt, &arpL);
    runFrames(clkEng, armAt, &clkL);
    clkEng.looperCommand(LooperCommand::Trigger);
    std::vector<float> micMark(totalFrames - armAt, 0.25f);
    runFrames(arpEng, totalFrames - armAt, &arpL);
    runFrames(clkEng, totalFrames - armAt, &clkL, nullptr, micMark.data());

    const double beatF = 60.0 * kSr / bpm;
    const int64_t lat = clkEng.latency();  // 71 samples
    for (int b = 0; b <= 4; ++b) {
      // Sample `expected` is the exact phase=0 zero-crossing; `expected + 1` is the first non-zero sample.
      const int64_t expected = 37 + static_cast<int64_t>(std::ceil(b * beatF - 1e-9)) + lat + 1;
      const int64_t ao = firstOnsetIn(arpL, expected - 20, expected + 20, 1e-5f);
      const int64_t co = firstOnsetIn(clkL, expected - 20, expected + 20, 1e-6f);
      CHECK_EQ(co, ao);
      CHECK_EQ(co, expected);
    }

    // Beat 1 (bar downbeat) has stronger peak than Beat 2.
    const int64_t b0 = 37 + lat;
    const int64_t b1 = 37 + static_cast<int64_t>(std::ceil(beatF - 1e-9)) + lat;
    const float pk0 = peakIn(clkL, b0, b0 + 2000);
    const float pk1 = peakIn(clkL, b1, b1 + 2000);
    CHECK(pk0 > pk1 * 1.15f);

    // Looper BARS waited for Bar 2 (b = 4) and recorded exact 1 bar (`due(4 * beatF)` frames).
    CHECK(clkEng.looperView().state == LooperState::Play);
    std::vector<float> expL, expR;
    double sr = 0.0;
    REQUIRE(clkEng.copyLoopForExport(expL, expR, sr));
    const size_t expectedBar = static_cast<size_t>(std::ceil(4.0 * beatF - 1e-9));
    CHECK_EQ(expL.size(), expectedBar);
  }
}

// 2. Click is never recorded anywhere (Looper loop, WAV export, SMP > REC RecordRing, DisplayTap, default og_render)
//    and is never slowed down by Tape Stop.
TEST(loopclick, click_never_recorded_and_ignores_tapestop) {
  Engine e;
  e.prepare(kSr, 128);
  e.setClickOutput(true);
  e.setPatch(silentSynthPatch());
  e.ensureLooper();

  LooperSettings ls;
  ls.source = LooperSource::Synth;
  ls.length = LooperLength::Bars1;
  ls.countIn = LooperCountIn::Bar1;
  ls.click = LooperClick::On;
  ls.clickLevel = 100;
  e.setLooperSettings(ls);
  runFrames(e, 256);

  // Arm SMP > REC (Output, Now) while CountIn + 1-bar Rec run with loud clicks and silent synth!
  e.recordArm(RecSource::Output, RecStart::Now, 0);
  e.looperCommand(LooperCommand::Trigger);  // CountIn (96,000) -> Rec (96,000) -> Play
  std::vector<float> monL, monR;
  runFrames(e, 96000 * 2 + 1024, &monL, &monR);
  e.recordStopTake();
  runFrames(e, 256);

  // Monitor output HAD loud clicks (> 0.3 peak)...
  CHECK(peakIn(monL, 0, static_cast<int64_t>(monL.size())) > 0.30f);

  // ...yet exported loop has ZERO click leakage (all 0.0f)!
  REQUIRE(e.looperView().state == LooperState::Play);
  std::vector<float> expL, expR;
  double sr = 0.0;
  REQUIRE(e.copyLoopForExport(expL, expR, sr));
  CHECK_EQ(peakIn(expL, 0, static_cast<int64_t>(expL.size())), 0.0f);
  CHECK_EQ(peakIn(expR, 0, static_cast<int64_t>(expR.size())), 0.0f);

  // ...and RecordRing (SMP > REC / fn+Shift+Q) has ZERO click leakage!
  float ringPeak = 0.0f;
  float rbuf[512];
  while (const uint32_t got = e.recordRing().read(rbuf, 512)) {
    for (uint32_t i = 0; i < got; ++i) ringPeak = std::max(ringPeak, std::fabs(rbuf[i]));
  }
  CHECK_EQ(ringPeak, 0.0f);

  // ...and DisplayTap capture has ZERO click leakage!
  e.display().request(1024, false);
  runFrames(e, 2048);
  REQUIRE(e.display().ready());
  float tapPeak = 0.0f;
  for (int i = 0; i < e.display().frames(); ++i) {
    tapPeak = std::max(tapPeak, std::fabs(e.display().left()[i]));
  }
  e.display().release();
  CHECK_EQ(tapPeak, 0.0f);

  // Tape Stop slows synth+loop to a full stop, while Click continues on exact beats at full pitch/level!
  TapeStopSettings ts;
  ts.mode = TapeStopMode::Stop;
  ts.stopMs = 80;
  e.setTapeStopSettings(ts);
  e.postEvent(Event::make(EventType::TapeStop, 1.0f));
  runFrames(e, 12000);  // Tape Stop is now completely stopped (speed == 0)
  CHECK_NEAR(e.tapeSpeed(), 0.0f, 1e-4f);
  std::vector<float> stoppedMonL;
  runFrames(e, 48000, &stoppedMonL);  // 2 beats pass while tape is stopped
  CHECK(peakIn(stoppedMonL, 0, static_cast<int64_t>(stoppedMonL.size())) > 0.25f);

  // Offline render: without --click (opt.click = false), click is completely absent; with opt.click = true, present & click-free.
  Score sc;
  std::string err;
  REQUIRE(parseScore("tempo 120\nunit beats\n0.0 loop count_in 1_bar\n0.0 loop click on\n0.0 loop trigger\n4.0 end\n", sc, err));
  RenderOptions optClean;
  RenderResult rrClean, rrClick;
  REQUIRE(renderOffline(silentSynthPatch(), sc, optClean, rrClean, err));
  CHECK_EQ(peakIn(rrClean.left, 0, static_cast<int64_t>(rrClean.left.size())), 0.0f);

  RenderOptions optClick = optClean;
  optClick.click = true;
  REQUIRE(renderOffline(silentSynthPatch(), sc, optClick, rrClick, err));
  CHECK(peakIn(rrClick.left, 0, static_cast<int64_t>(rrClick.left.size())) > 0.15f);
  const AudioReport ar = analyzeAudio(rrClick.left, rrClick.right, kSr);
  CHECK_EQ(ar.clicks, 0);
}

// 3. Bit-for-bit identity when CLICK = OFF (including with preroll active) and zero-click switching of clickLimiter_ (Refinement #2).
TEST(loopclick, bit_exact_off_and_warm_limiter_switch_no_click) {
  Patch p;
  p.channels[0].setMode(SynthMode::VA);
  p.channels[0].setParam("unison", 4.0f);
  p.channels[0].slots[0].setType(ProcType::Filter);
  p.fx.setParam(FxType::Chorus, "mix", 0.3f);
  p.fx.setParam(FxType::Reverb, "mix", 0.25f);

  auto renderCase = [&](bool clickOut, bool allocAndPreroll) {
    Engine e;
    e.prepare(kSr, 128);
    e.setClickOutput(clickOut);
    e.setPatch(p);
    if (allocAndPreroll) {
      e.ensureLooper();
      LooperSettings ls;
      ls.quantize = LooperQuantize::Beat;  // preroll actively filling while EMPTY!
      ls.click = LooperClick::Off;
      ls.countIn = LooperCountIn::Off;
      e.setLooperSettings(ls);
    } else {
      LooperSettings ls;
      ls.quantize = LooperQuantize::Off;
      ls.click = LooperClick::Off;
      ls.countIn = LooperCountIn::Off;
      e.setLooperSettings(ls);
    }
    e.postEvent(Event::noteOn(48, 0.95f));
    e.postEvent(Event::noteOn(55, 0.90f));
    e.postEvent(Event::noteOn(64, 0.90f));
    std::vector<float> out(8192 * 2);
    for (int f = 0; f < 8192; f += 128) {
      if (f == 4096) e.postEvent(Event::noteOff(64));
      e.process(out.data() + f, out.data() + 8192 + f, 128);
    }
    return out;
  };

  const std::vector<float> ref = renderCase(false, false);
  const std::vector<float> withMon = renderCase(true, false);
  const std::vector<float> withPre = renderCase(true, true);
  CHECK_EQ(std::memcmp(ref.data(), withMon.data(), ref.size() * sizeof(float)), 0);
  CHECK_EQ(std::memcmp(ref.data(), withPre.data(), ref.size() * sizeof(float)), 0);

  // Refinement #2: toggle CLICK OFF -> ON -> OFF -> REC -> OFF during a loud chord driving the limiter!
  {
    Patch loud = makeInitPatch();
    loud.channels[0].setMode(SynthMode::VA);
    loud.channels[0].setParam("main_wave", 0.0f);  // pure sine so any step glitch stands out immediately
    loud.channels[0].level = 1.0f;
    loud.gainDb = 6.0f;  // hot enough to engage -1 dBFS limiter!

    Engine e;
    e.prepare(kSr, 64);
    e.setClickOutput(true);
    e.setPatch(loud);
    e.ensureLooper();
    e.setLoopPanelOpen(true);  // CLICK = ON sounds immediately

    ArpSettings a;
    a.on = false;
    e.setArpSettings(a);

    for (int n : {48, 52, 55, 60, 64, 67}) e.postEvent(Event::noteOn(n, 1.0f));
    runFrames(e, 4096);  // settle voices & warm up limiter_ under heavy limiting

    LooperSettings ls;
    ls.length = LooperLength::Free;
    ls.clickLevel = 70;
    std::vector<float> outL, outR;
    outL.reserve(40000);
    outR.reserve(40000);

    ogtest::AllocGuard guard;
    // Toggle OFF -> ON -> OFF (mid-click and between clicks!) -> REC -> Trigger -> OFF!
    ls.click = LooperClick::On;
    e.setLooperSettings(ls);
    runFrames(e, 512, &outL, &outR);   // switched ON right on Beat 1!
    ls.click = LooperClick::Off;
    e.setLooperSettings(ls);
    runFrames(e, 2048, &outL, &outR);  // switched OFF right in the middle of the 28 ms click!
    ls.click = LooperClick::On;
    e.setLooperSettings(ls);
    runFrames(e, 25000, &outL, &outR); // across Beat 2
    ls.click = LooperClick::Rec;
    e.setLooperSettings(ls);
    runFrames(e, 1024, &outL, &outR);  // clickLimiter_ stays warm even while Rec is not running yet!
    e.looperCommand(LooperCommand::Trigger);  // Rec starts
    runFrames(e, 8192, &outL, &outR);
    ls.click = LooperClick::Off;
    e.setLooperSettings(ls);
    runFrames(e, 2048, &outL, &outR);
    CHECK_EQ(guard.count(), size_t{0});

    const AudioReport ar = analyzeAudio(outL, outR, kSr);
    CHECK_EQ(ar.nonFinite, uint64_t{0});
    CHECK_EQ(ar.clicks, 0);
    CHECK(ar.peak <= e.stats().minLimiterGain + 1.0f);
    CHECK(ar.peak <= 0.892f);  // strictly within -1.0 dBFS ceiling (0.89125)!
  }
}

// 4. Count-In: exact 1 bar, clicks even when CLICK = OFF, MIDI Start at REC start (Q9), and fn+Q / fn+E cancel.
TEST(loopclick, count_in_bar_midi_start_and_cancel) {
  Engine e;
  e.prepare(kSr, 64);
  e.setClickOutput(true);
  e.setPatch(silentSynthPatch());
  e.ensureLooper();
  e.postEvent(Event::make(EventType::Tempo, 120.0f));  // 1 bar = 96,000 samples
  e.postEvent(Event::make(EventType::MidiOutSet, 0.0f, 0, 2));  // CLOCK OUT ON
  LooperSettings ls;
  ls.length = LooperLength::Bars1;
  ls.countIn = LooperCountIn::Bar1;
  ls.click = LooperClick::Off;  // count-in must click even with CLICK = OFF!
  ls.clickLevel = 60;
  e.setLooperSettings(ls);
  runFrames(e, 256);
  Event ev;
  while (e.popMidiOut(ev)) {}

  // (a) Cancel via Trigger (fn+Q) and via PlayStop (fn+E).
  e.looperCommand(LooperCommand::Trigger);
  runFrames(e, 10000);
  CHECK(e.looperView().state == LooperState::CountIn);
  CHECK_EQ(e.looperView().countIn, 4);
  e.looperCommand(LooperCommand::Trigger);  // cancel!
  runFrames(e, 128);
  CHECK(e.looperView().state == LooperState::Empty);

  e.looperCommand(LooperCommand::Trigger);
  runFrames(e, 30000);  // into beat 2 -> countIn == 3
  CHECK(e.looperView().state == LooperState::CountIn);
  CHECK_EQ(e.looperView().countIn, 3);
  e.looperCommand(LooperCommand::PlayStop);  // fn+E cancel!
  runFrames(e, 128);
  CHECK(e.looperView().state == LooperState::Empty);
  while (e.popMidiOut(ev)) {
    CHECK(ev.type != EventType::MidiStart);  // never sent MidiStart during cancelled count-in!
  }

  // (b) Full 1-bar count-in (96,000 samples: [0 .. 95,999]) -> transitions to Rec on sample 96,000 and sends MidiStart there!
  e.looperCommand(LooperCommand::Trigger);
  std::vector<float> ciL;
  runFrames(e, 96000, &ciL);  // renders all 96,000 samples of CountIn ([0 .. 95,999])
  CHECK(e.looperView().state == LooperState::CountIn);
  CHECK_EQ(e.looperView().countIn, 1);
  while (e.popMidiOut(ev)) {
    CHECK(ev.type != EventType::MidiStart);
  }
  // Clicks were audible during CountIn despite CLICK = OFF:
  CHECK(peakIn(ciL, 0, static_cast<int64_t>(ciL.size())) > 0.15f);

  // Next 64-sample block starts at exact sample 96,000 -> Rec starts at frame 0 of this block!
  float l[64], r[64];
  e.process(l, r, 64);
  CHECK(e.looperView().state == LooperState::Rec);
  bool sawStart = false, sawFirstClock = false;
  while (e.popMidiOut(ev)) {
    if (ev.type == EventType::MidiStart && ev.frame == 0) sawStart = true;
    if (ev.type == EventType::MidiClock && sawStart && ev.frame == 0) sawFirstClock = true;
  }
  CHECK(sawStart);
  CHECK(sawFirstClock);

  // Because CLICK = OFF, once inside Rec (past the 71-sample lookahead flush), monitor is silent again!
  std::vector<float> recL;
  runFrames(e, 48000, &recL);
  CHECK_EQ(peakIn(recL, 512, static_cast<int64_t>(recL.size())), 0.0f);
}

// 5. Start quantize: late trigger preroll from EMPTY (Refinement #1), lookback cap (Q5a), and early pickup baking (Q4).
TEST(loopclick, start_quantize_preroll_and_pickup) {
  // (a) Late press from EMPTY (Refinement #1): continuous 250 Hz sine on mic, ARP running at 120 BPM (beat = 24,000).
  {
    Engine e;
    e.prepare(kSr, 64);
    e.setPatch(silentSynthPatch());
    e.ensureLooper();
    e.postEvent(Event::make(EventType::Tempo, 120.0f));
    ArpSettings a;
    a.on = true;
    a.latch = true;
    e.setArpSettings(a);
    LooperSettings ls;
    ls.source = LooperSource::Mic;
    ls.length = LooperLength::Free;
    ls.quantize = LooperQuantize::Beat;
    e.setLooperSettings(ls);
    runFrames(e, 64);

    int64_t samplePos = 0;
    auto feedSine = [&](int frames) {
      std::vector<float> m(static_cast<size_t>(frames));
      for (int i = 0; i < frames; ++i) {
        m[static_cast<size_t>(i)] = 0.4f * std::sin(6.28318530718 * 250.0 * static_cast<double>(samplePos + i) / kSr);
      }
      runFrames(e, frames, nullptr, nullptr, m.data());
      samplePos += frames;
    };

    e.postEvent(Event::noteOn(60, 0.8f));  // ARP beat grid starts here (samplePos = 0)
    // Advance to 1 beat + 3,200 samples (66.7 ms LATE after Beat 2 = 24,000) while Looper is EMPTY!
    feedSine(24000 + 3200);
    REQUIRE(e.looperView().state == LooperState::Empty);

    // Press Trigger late -> snaps back 3,200 samples to 24,000 using preroll!
    e.looperCommand(LooperCommand::Trigger);
    feedSine(64);
    REQUIRE(e.looperView().state == LooperState::Rec);

    // Record until ~2 beats total (48,000 - 3,264 = 44,736 frames) and end FREE!
    feedSine(44736);
    e.looperCommand(LooperCommand::Trigger);
    feedSine(256);
    REQUIRE(e.looperView().state == LooperState::Play);

    std::vector<float> expL, expR;
    double sr = 0.0;
    REQUIRE(e.copyLoopForExport(expL, expR, sr));
    CHECK_EQ(expL.size(), size_t{48000});  // exact 2 beats!

    // Verify preroll filled head [0..3200) and joined seamlessly at 3200 with zero click!
    CHECK(peakIn(expL, 0, 500) > 0.25f);
    float maxStep = 0.0f;
    for (size_t i = 1; i < 6000; ++i) {
      maxStep = std::max(maxStep, std::fabs(expL[i] - expL[i - 1]));
    }
    // 250 Hz sine @ 0.4 * 0.7071 has max slope ~0.0093/sample; any seam glitch would be >> 0.03.
    CHECK(maxStep < 0.02f);
  }

  // (b) Q5(a): BAR lookback reaches up to 0.3 s (14,400 samples), while exceeding 0.3 s waits for next boundary.
  {
    Engine e;
    e.prepare(kSr, 64);
    e.setPatch(silentSynthPatch());
    e.ensureLooper();
    e.postEvent(Event::make(EventType::Tempo, 120.0f));  // 1 beat = 24,000, 1 bar = 96,000
    ArpSettings a;
    a.on = true;
    a.latch = true;
    e.setArpSettings(a);
    LooperSettings ls;
    ls.source = LooperSource::Mic;
    ls.length = LooperLength::Free;
    ls.quantize = LooperQuantize::Bar;
    e.setLooperSettings(ls);
    runFrames(e, 64);
    e.postEvent(Event::noteOn(60, 0.8f));
    std::vector<float> mic(110000, 0.2f);
    // 96,000 + 13,500 frames (0.281 s past Bar 2: > 0.5 beat, <= 0.30 s!): BAR snaps back via preroll!
    runFrames(e, 96000 + 13500, nullptr, nullptr, mic.data());
    e.looperCommand(LooperCommand::Trigger);
    runFrames(e, 64, nullptr, nullptr, mic.data());
    CHECK(e.looperView().state == LooperState::Rec);

    // Reset and press at 192,000 + 16,000 = 208,000 frames since noteOn (0.333 s > 0.30 s, still < 0.5 bar):
    // we are currently at 96,000 + 13,500 + 64 = 109,564 frames since noteOn, so advance 98,436 frames -> waits for Bar 4!
    e.looperCommand(LooperCommand::Clear);
    runFrames(e, 98436, nullptr, nullptr, mic.data());
    e.looperCommand(LooperCommand::Trigger);
    runFrames(e, 64, nullptr, nullptr, mic.data());
    CHECK(e.looperView().state == LooperState::Waiting);
  }

  // (c) Early pickup baked into loop tail (Q4): BARS + SYNTH + CLICK = ON, NoteOn 2,400 samples (50 ms) BEFORE Beat 5!
  {
    Engine e;
    e.prepare(kSr, 64);
    e.setPatch(sharpImpulsePatch());
    e.ensureLooper();
    e.postEvent(Event::make(EventType::Tempo, 120.0f));  // 1 beat = 24,000, 1 bar = 96,000
    LooperSettings ls;
    ls.source = LooperSource::Synth;
    ls.length = LooperLength::Bars1;
    ls.quantize = LooperQuantize::Beat;
    ls.click = LooperClick::On;
    e.setLooperSettings(ls);
    runFrames(e, 64);

    // Enter Waiting at grid origin (Beat 1 = 0).
    e.looperCommand(LooperCommand::Trigger);
    runFrames(e, 96000 - 2400);  // 2,400 samples BEFORE Beat 5 (96,000)!
    REQUIRE(e.looperView().state == LooperState::Waiting);

    // Play bass note 50 ms early!
    e.postEvent(Event::noteOn(48, 0.9f));
    runFrames(e, 2400);  // renders [93,600 .. 95,999]: still Waiting right up to sample 95,999!
    CHECK(e.looperView().state == LooperState::Waiting);
    runFrames(e, 64);    // starts at exact sample 96,000 -> Rec starts on frame 0!
    CHECK(e.looperView().state == LooperState::Rec);

    runFrames(e, 20000);
    e.postEvent(Event::noteOff(48));
    runFrames(e, 76000);  // finishes 96,000-sample 1-bar Rec -> Play!
    REQUIRE(e.looperView().state == LooperState::Play);

    std::vector<float> expL, expR;
    double sr = 0.0;
    REQUIRE(e.copyLoopForExport(expL, expR, sr));
    CHECK_EQ(expL.size(), size_t{96000});
    // Early pickup [93,600 .. 95,999] is baked into the tail of the loop!
    CHECK(peakIn(expL, 94000, 95999) > 0.05f);
    // And wrap from 95,999 -> 0 is continuous (no click step at wrap)!
    CHECK(std::fabs(expL[0] - expL[95999]) < 0.02f);
  }
}

// 6. Carry-over fixes (Instruction §4): MIC-only onBarGridStopped, and SMP > REC RecStart::Bar tempo & clock tracking.
TEST(loopclick, carryover_mic_arp_stop_and_smp_bar_tempo) {
  // (a) MIC-only waiting for ARP bar starts when ARP stops (does not hang waiting for a synth note).
  {
    Engine e;
    e.prepare(kSr, 64);
    e.ensureLooper();
    ArpSettings a;
    a.on = true;
    a.latch = false;
    e.setArpSettings(a);
    LooperSettings ls;
    ls.source = LooperSource::Mic;
    ls.length = LooperLength::Bars1;
    ls.quantize = LooperQuantize::Off;
    e.setLooperSettings(ls);
    runFrames(e, 64);

    e.postEvent(Event::noteOn(60, 0.8f));  // starts ARP
    runFrames(e, 10000);
    e.looperCommand(LooperCommand::Trigger);  // waits for ARP's next bar
    runFrames(e, 64);
    REQUIRE(e.looperView().state == LooperState::Waiting);

    e.postEvent(Event::noteOff(60));  // stops ARP while MIC-only take is waiting!
    runFrames(e, 128);
    CHECK(e.looperView().state == LooperState::Rec);
  }

  // (b) SMP > REC RecStart::Bar follows mid-wait tempo change (120 -> 90 BPM) and records 1 bar at 90 BPM (128,000 frames).
  {
    Engine e;
    e.prepare(kSr, 128);
    e.postEvent(Event::make(EventType::Tempo, 120.0f));
    ArpSettings a;
    a.on = true;
    a.latch = true;
    e.setArpSettings(a);
    runFrames(e, 128);
    int64_t t = 128;

    e.postEvent(Event::noteOn(60, 0.8f));
    runFrames(e, 128);
    const int64_t origin = t;
    t += 128;
    runFrames(e, 12000);
    t += 12000;

    e.recordArm(RecSource::Output, RecStart::Bar, 1);  // 1 bar from next ARP bar
    runFrames(e, 128);
    t += 128;
    REQUIRE(!e.takeStarted());

    const int64_t change = t;
    e.postEvent(Event::make(EventType::Tempo, 90.0f));
    const double beats = static_cast<double>(change - origin) * 120.0 / (60.0 * kSr);
    const int64_t expectedStart = change + static_cast<int64_t>(std::ceil((4.0 - beats) * 60.0 * kSr / 90.0 - 1e-9));

    int64_t sawStartAt = -1;
    float rbuf[512];
    while (e.takesEnded() < e.takesArmed() && t < 12 * 48000) {
      runFrames(e, 128);
      t += 128;
      while (e.recordRing().read(rbuf, 512) > 0) {}  // drain ring so 2.67 s stereo take never overflows
      if (sawStartAt < 0 && e.takeStarted()) sawStartAt = t - e.takeFrames();
    }
    CHECK_NEAR(static_cast<double>(sawStartAt), static_cast<double>(expectedStart), 2.0);
    CHECK_EQ(e.takeFrames(), int64_t{128000});  // 1 bar at 90 BPM = 4 * 60 / 90 * 48000 = 128,000!
  }

  // (c) SMP > REC RecStart::Bar with external MIDI clock (ARP off) starts on downbeat clock 96.
  {
    Engine e;
    e.prepare(kSr, 64);
    ArpSettings a;
    a.clockSync = true;
    e.setArpSettings(a);
    runFrames(e, 64);
    e.postMidiEvent(Event::make(EventType::MidiStart, 0.0f));
    runFrames(e, 64);
    for (int c = 0; c < 110; ++c) {
      if (c == 10) e.recordArm(RecSource::Output, RecStart::Bar, 1);
      e.postMidiEvent(Event::make(EventType::MidiClock, 0.0f));
      runFrames(e, 500);
      if (c == 95) CHECK(!e.takeStarted());
      if (c == 96) CHECK(e.takeStarted());
    }
  }
}

// 7. Settings JSON round-trip, PERF > LOOP 10 rows (QUANTIZE undimmed on BARS, Refinement #4),
//    edit-tab header "CNT N" (Refinement #3), and MIDI Learn LOOP CLICK toggle.
TEST(loopclick, settings_ui_rows_header_cnt_and_midi_learn) {
  const std::string dir = freshDir("ui");
  {
    Settings s;
    s.looper.click = LooperClick::Rec;
    s.looper.clickLevel = 73;
    s.looper.countIn = LooperCountIn::Bar1;
    LearnEntry le;
    le.kind = LearnKind::Switch;
    le.cc = 80;
    le.sw = LearnSwitch::LoopClick;
    s.device.learn.push_back(le);

    std::string err;
    REQUIRE(saveSettingsFile(dir + "/settings.json", s, &err));
    Settings loaded;
    REQUIRE(loadSettingsFile(dir + "/settings.json", loaded).ok);
    CHECK(loaded.looper.click == LooperClick::Rec);
    CHECK_EQ(loaded.looper.clickLevel, 73);
    CHECK(loaded.looper.countIn == LooperCountIn::Bar1);
    REQUIRE(loaded.device.learn.size() == 1);
    CHECK(loaded.device.learn[0].sw == LearnSwitch::LoopClick);
  }

  Engine engine;
  ui::Synth synth{engine};
  engine.prepare(kSr);
  synth.setSettingsDir(dir);
  synth.scanData(dir);
  synth.useInitPatch();
  ui::App app(fonts(), &synth);
  ui::Canvas canvas;
  ui::Input in;
  double ms = 0.0;
  runFrames(engine, 256);
  app.draw(canvas, ms, true);

  CHECK_EQ(ui::PerfScreen::kLoopRows, 11);  // v0.98.9.4: + TEMPO (row 2)

  auto tap = [&](Key k, std::vector<Key> mods = {}) {
    std::vector<ui::KeyAction> acts;
    for (Key mod : mods) in.keyDown(mod, ms, acts);
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (Key mod : mods) in.keyUp(mod, ms + 6.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    app.publishKeys();
    runFrames(engine, 1200);
    ms += 25.0;
    app.draw(canvas, ms);
  };

  // Navigate to PERF > LOOP and verify QUANTIZE (row 2) can be changed while LENGTH = 2 BARS.
  while (app.tab() != ui::Tab::Perf) tap(Key::Tab);
  tap(Key::Esc);
  for (int i = 0; i < 5; ++i) tap(Key::C);  // ARP -> LOOP (v0.98.9.4: 6 wraps back to ARP)
  tap(Key::Enter);
  REQUIRE(app.perfScreen().state().page == 5);
  CHECK(synth.looperSettings().length == LooperLength::Bars2);

  // MIDI Learn CC 80 (LOOP CLICK): loaded with CLICK = REC -> first press turns OFF, second press restores REC!
  app.midi(0xB0, 80, 127, ms);
  app.midi(0xB0, 80, 0, ms + 5.0);
  CHECK(synth.looperSettings().click == LooperClick::Off);
  app.midi(0xB0, 80, 127, ms + 10.0);
  app.midi(0xB0, 80, 0, ms + 15.0);
  CHECK(synth.looperSettings().click == LooperClick::Rec);

  // Start 1-bar Count-In via fn+Q, switch to MOD tab, and verify header loopBar is "CNT 4" (Refinement #3, not "C4")!
  tap(Key::Q, {Key::Fn});
  REQUIRE(synth.looperView().state == LooperState::CountIn);
  while (app.tab() != ui::Tab::Mod) tap(Key::Tab);
  CHECK(app.status().loopBar == "CNT 4");
}
