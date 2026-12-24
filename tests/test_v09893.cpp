// v0.98.9.3: the fixes of Claude Code's review of v0.98.9.2 (devdocs/REVIEW_CLAUDECODE_V09892.md):
// G1 the external clock's click only with CLK SYNC, G2 a wait on the free grid follows tempo
// changes, P1 no start from the past with CLOCK OUT, G4 the loop's own beats lead the click,
// C1 ARP during the count-in, C2 the count-in's pickup and tempo, P2 the pickup seam,
// G3 MIDI events at their own sample, P3 what a waiting take waits for.
#include <algorithm>
#include <cmath>
#include <vector>

#include "core/engine.h"
#include "core/patch.h"
#include "perform/looper.h"
#include "test.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;

void runFrames(Engine& e, int frames, std::vector<float>* outL = nullptr, const float* mic = nullptr, int block = 128) {
  std::vector<float> l(static_cast<size_t>(block)), r(static_cast<size_t>(block)), m(static_cast<size_t>(block));
  int pos = 0;
  while (pos < frames) {
    const int n = std::min(block, frames - pos);
    const float* in = nullptr;
    if (mic) {
      for (int i = 0; i < n; ++i) m[static_cast<size_t>(i)] = mic[pos + i];
      in = m.data();
    }
    e.process(l.data(), r.data(), n, in);
    if (outL) outL->insert(outL->end(), l.begin(), l.begin() + n);
    pos += n;
  }
}

Patch silentPatch() {
  Patch p = makeInitPatch();
  for (auto& ch : p.channels) ch.enabled = false;
  return p;
}

// Click onsets: the first sample above `th` after at least `gap` quiet samples.
std::vector<int64_t> onsets(const std::vector<float>& x, float th = 1e-6f, int gap = 3000) {
  std::vector<int64_t> o;
  int quiet = gap;
  for (size_t i = 0; i < x.size(); ++i) {
    if (std::fabs(x[i]) > th) {
      if (quiet >= gap) o.push_back(static_cast<int64_t>(i));
      quiet = 0;
    } else {
      ++quiet;
    }
  }
  return o;
}

void prepareClickEngine(Engine& e, LooperSettings& ls, int block = 128) {
  e.prepare(kSr, block);
  e.setClickOutput(true);
  e.setPatch(silentPatch());
  e.ensureLooper();
  e.postEvent(Event::make(EventType::Tempo, 120.0f));  // beat = 24,000, bar = 96,000
  ls.click = LooperClick::On;
  ls.clickLevel = 80;
  e.setLooperSettings(ls);
}

}  // namespace

// G1: with CLK SYNC off, an external MIDI Start / clock does not add a second click grid.
TEST(looptiming, ext_clock_click_needs_clk_sync) {
  for (bool sync : {false, true}) {
    Engine e;
    LooperSettings ls;
    prepareClickEngine(e, ls, 1000);
    ArpSettings a;
    a.clockSync = sync;
    e.setArpSettings(a);
    runFrames(e, 1000, nullptr, nullptr, 1000);
    e.setLoopPanelOpen(true);  // the free grid starts at sample 1,000
    runFrames(e, 12000, nullptr, nullptr, 1000);
    // External Start at 13,000 (half a beat off the free grid), then a clock every 1,000 samples (120 BPM).
    e.postMidiEvent(Event::make(EventType::MidiStart, 0.0f));
    std::vector<float> out;
    for (int k = 0; k < 120; ++k) {  // 5 beats
      e.postMidiEvent(Event::make(EventType::MidiClock, 0.0f));
      runFrames(e, 1000, &out, nullptr, 1000);
    }
    const std::vector<int64_t> o = onsets(out);
    // 5 beats: 5 clicks, all on one grid (v0.98.9.2: 10 without CLK SYNC, the free grid's and the clock's).
    CHECK(o.size() >= 4 && o.size() <= 6);
    const int64_t lat = e.latency();
    for (int64_t t : o) {
      const int64_t abs = 13000 + t - lat;              // sample of the click's start
      const int64_t phase = ((abs - 1000) % 24000 + 24000) % 24000;  // against the free grid
      if (sync) CHECK(std::abs(phase - 12000) < 40);   // the external beats
      else CHECK(phase < 40 || phase > 24000 - 40);    // the free grid only
    }
  }
}

// G2 + P3: a take waiting for the free grid's bar follows a tempo change; the notice says BAR / BEAT.
TEST(looptiming, free_grid_wait_follows_tempo) {
  Engine e;
  LooperSettings ls;
  ls.length = LooperLength::Free;
  ls.quantize = LooperQuantize::Bar;
  prepareClickEngine(e, ls);
  e.setLoopPanelOpen(true);   // free grid origin = 0
  runFrames(e, 50048);
  e.looperCommand(LooperCommand::Trigger);  // at 50,048: bar 2 (96,000) is the nearest boundary
  runFrames(e, 128);
  REQUIRE(e.looperView().state == LooperState::Waiting);
  CHECK(static_cast<Looper::WaitFor>(e.looperView().waitFor) == Looper::WaitFor::Bar);
  runFrames(e, 60032 - 50176);
  e.postEvent(Event::make(EventType::Tempo, 60.0f));  // at 60,032: 2.501 beats in, 1.499 beats left
  // 1.4987 beats at 60 BPM = 71,936 samples: bar 2 now at 131,968.
  runFrames(e, 131904 - 60032);
  CHECK(e.looperView().state == LooperState::Waiting);  // v0.98.9.2 started at 96,000
  runFrames(e, 128);
  CHECK(e.looperView().state == LooperState::Rec);

  // BEAT: the notice says the next beat.
  Engine b;
  LooperSettings lb;
  lb.length = LooperLength::Free;
  lb.quantize = LooperQuantize::Beat;
  prepareClickEngine(b, lb);
  b.setLoopPanelOpen(true);
  runFrames(b, 14080);
  b.looperCommand(LooperCommand::Trigger);
  runFrames(b, 128);
  REQUIRE(b.looperView().state == LooperState::Waiting);
  CHECK(static_cast<Looper::WaitFor>(b.looperView().waitFor) == Looper::WaitFor::Beat);
}

// P1: with CLOCK OUT about to send MIDI Start, a late press waits for the next beat instead
// of starting from the past; without CLOCK OUT it still starts from the past (preroll).
TEST(looptiming, clock_out_never_starts_in_the_past) {
  for (bool clockOut : {false, true}) {
    Engine e;
    LooperSettings ls;
    ls.length = LooperLength::Free;
    ls.quantize = LooperQuantize::Beat;
    prepareClickEngine(e, ls);
    if (clockOut) e.postEvent(Event::make(EventType::MidiOutSet, 0.0f, 0, 2));
    e.setLoopPanelOpen(true);
    runFrames(e, 26048);  // 2,048 samples after beat 2 (24,000)
    e.looperCommand(LooperCommand::Trigger);
    runFrames(e, 128);
    if (!clockOut) {
      CHECK(e.looperView().state == LooperState::Rec);
      continue;
    }
    CHECK(e.looperView().state == LooperState::Waiting);
    Event ev;
    while (e.popMidiOut(ev)) CHECK(ev.type != EventType::MidiStart);
    runFrames(e, 48000 - 26176);  // up to 48,000 (beat 3)
    CHECK(e.looperView().state == LooperState::Waiting);
    runFrames(e, 128);
    CHECK(e.looperView().state == LooperState::Rec);
    bool start = false;
    while (e.popMidiOut(ev)) {
      if (ev.type == EventType::MidiStart) {
        start = true;
        CHECK_EQ(static_cast<int>(ev.frame), 0);  // on beat 3 itself
      }
    }
    CHECK(start);
  }
}

// G4: while a loop records, the click follows the loop's beats even with the ARP running.
TEST(looptiming, click_follows_loop_while_arp_runs) {
  Engine e;
  LooperSettings ls;
  ls.length = LooperLength::Free;
  ls.quantize = LooperQuantize::Off;
  ls.source = LooperSource::Mic;
  prepareClickEngine(e, ls);
  ArpSettings a;
  a.on = true;
  a.latch = true;
  a.rate = ArpRate::Q4;
  e.setArpSettings(a);
  runFrames(e, 256);
  e.postEvent(Event::noteOn(60, 0.9f));  // ARP from 256
  runFrames(e, 10000 - 256);
  e.looperCommand(LooperCommand::Trigger);  // REC from 10,000 (off the ARP's beats)
  std::vector<float> out;
  runFrames(e, 60000, &out);
  REQUIRE(e.looperView().state == LooperState::Rec);
  const std::vector<int64_t> o = onsets(out);
  const int64_t lat = e.latency();
  REQUIRE(o.size() >= 2);
  for (int64_t t : o) {
    const int64_t phase = ((10000 + t - lat - 10000) % 24000 + 24000) % 24000;  // against the loop's beats
    CHECK(phase < 40 || phase > 24000 - 40);
  }
}

// C1: ARP started during the count-in ends it; the take starts with the ARP's first bar.
// C2: the count-in's end keeps an early pickup, and the take uses the count-in's tempo.
TEST(looptiming, count_in_arp_and_pickup) {
  {
    Engine e;
    LooperSettings ls;
    ls.length = LooperLength::Bars1;
    ls.countIn = LooperCountIn::Bar1;
    ls.source = LooperSource::Mic;
    prepareClickEngine(e, ls);
    ArpSettings a;
    a.on = true;
    a.latch = true;
    e.setArpSettings(a);
    runFrames(e, 256);
    e.looperCommand(LooperCommand::Trigger);
    runFrames(e, 30000);
    REQUIRE(e.looperView().state == LooperState::CountIn);
    e.postEvent(Event::noteOn(60, 0.9f));
    runFrames(e, 128);
    CHECK(e.looperView().state == LooperState::Rec);
  }
  {
    Engine e;
    LooperSettings ls;
    ls.length = LooperLength::Bars1;
    ls.countIn = LooperCountIn::Bar1;
    ls.quantize = LooperQuantize::Off;  // the count-in keeps its preroll anyway
    ls.source = LooperSource::Mic;
    prepareClickEngine(e, ls);
    runFrames(e, 256);
    e.looperCommand(LooperCommand::Trigger);  // count-in [256, 96,256), REC from 96,256
    // Mic: 0.25 in the 5,000 samples before REC only (an early pickup), silent after.
    std::vector<float> mic(96000 + 100000, 0.0f);
    for (int i = 96000 - 5000; i < 96000; ++i) mic[static_cast<size_t>(i)] = 0.25f;
    runFrames(e, 40000, nullptr, mic.data());
    e.postEvent(Event::make(EventType::Tempo, 100.0f));  // during the count-in
    runFrames(e, 96000 + 100000 - 40000, nullptr, mic.data() + 40000);
    REQUIRE(e.looperView().state == LooperState::Play);
    std::vector<float> L, R;
    double sr = 0.0;
    REQUIRE(e.copyLoopForExport(L, R, sr));
    CHECK_EQ(static_cast<int>(L.size()), 96000);  // 1 bar at the count-in's 120 BPM
    const float want = 0.25f * 0.70710678f;
    CHECK(std::fabs(L[L.size() - 2500] - want) < 0.002f);  // the pickup in the tail
    CHECK(std::fabs(L[L.size() - 1] - want) < 0.002f);     // up to the seam
    CHECK(std::fabs(L[40000]) < 0.002f);
  }
}

// P2: a take keeps its own tail up to the seam, and what sounded past its end is added into
// the head, fading out over 0.3 s (14,400 samples), with or without an early pickup.
TEST(looptiming, seam_keeps_tail_and_overlays_past_end) {
  for (bool pickup : {true, false}) {
    Engine e;
    LooperSettings ls;
    ls.length = LooperLength::Bars1;
    ls.quantize = LooperQuantize::Bar;
    ls.source = LooperSource::Mic;
    prepareClickEngine(e, ls);
    e.setLoopPanelOpen(true);  // free grid origin = 0
    std::vector<float> mic(400000, 0.25f);  // a steady input across the whole take
    // 3,968 samples before bar 2: early pickup; 50,048: too early for one (the take waits only).
    const int at = pickup ? 92032 : 50048;
    runFrames(e, at, nullptr, mic.data());
    e.looperCommand(LooperCommand::Trigger);
    runFrames(e, 400000 - at, nullptr, mic.data() + at);
    REQUIRE(e.looperView().state == LooperState::Play);
    std::vector<float> L, R;
    double sr = 0.0;
    REQUIRE(e.copyLoopForExport(L, R, sr));
    REQUIRE(L.size() == 96000);
    const float v = 0.25f * 0.70710678f;
    const float tail = pickup ? 2.0f * v : v;  // the take, plus the pickup
    // Tail: kept whole up to the seam (v0.98.9.2 faded the take out over its last 64 samples).
    CHECK(std::fabs(L[L.size() - 32] - tail) < 0.003f);
    CHECK(std::fabs(L[L.size() - 1] - tail) < 0.003f);
    // Head: what went on past the end (v), fading out, on the take's head (faded in without pickup).
    CHECK(std::fabs(L[0] - L[L.size() - 1]) < 0.01f);
    CHECK(std::fabs(L[200] - 2.0f * v) < 0.003f);
    CHECK(std::fabs(L[7200] - 1.5f * v) < 0.003f);  // halfway through the 0.3 s fade
    CHECK(std::fabs(L[20000] - v) < 0.002f);         // after it: the take alone
  }
}

// P2: stopped 2,048 samples into cycle 1, the head gets what was gathered, faded out by
// then (no step where the gathering stopped).
TEST(looptiming, seam_stopped_early_fades_out) {
  Engine e;
  LooperSettings ls;
  ls.length = LooperLength::Bars1;
  ls.quantize = LooperQuantize::Bar;
  ls.source = LooperSource::Mic;
  prepareClickEngine(e, ls);
  e.setLoopPanelOpen(true);
  std::vector<float> mic(300000, 0.25f);
  runFrames(e, 50048, nullptr, mic.data());
  e.looperCommand(LooperCommand::Trigger);  // REC [96,000, 192,000)
  runFrames(e, 192000 + 2048 - 50048, nullptr, mic.data() + 50048);
  REQUIRE(e.looperView().state == LooperState::Play);
  e.looperCommand(LooperCommand::PlayStop);
  runFrames(e, 256);
  REQUIRE(e.looperView().state == LooperState::Stop);
  std::vector<float> L, R;
  double sr = 0.0;
  REQUIRE(e.copyLoopForExport(L, R, sr));
  const float v = 0.25f * 0.70710678f;
  CHECK(std::fabs(L[200] - 2.0f * v) < 0.01f);
  CHECK(std::fabs(L[1024] - 1.5f * v) < 0.01f);
  CHECK(std::fabs(L[2047] - v) < 0.003f);
  CHECK(std::fabs(L[3000] - v) < 0.002f);
}

// G3: with timestamps on, a stamped MIDI event is applied one period after it arrived,
// at its own sample; off, at the chunk's start (renders, tests).
TEST(looptiming, timed_midi_events) {
  for (bool stamps : {false, true}) {
    Engine e;
    LooperSettings ls;
    prepareClickEngine(e, ls, 256);
    ArpSettings a;
    a.clockSync = true;
    e.setArpSettings(a);
    e.setLoopPanelOpen(true);
    runFrames(e, 256, nullptr, nullptr, 256);
    // The external clock takes over the beat grid (unstamped), and its first click dies away.
    e.postMidiEvent(Event::make(EventType::MidiStart, 0.0f));
    e.postMidiEvent(Event::make(EventType::MidiClock, 0.0f));
    runFrames(e, 2560, nullptr, nullptr, 256);
    // Timestamps from here on (this test runs faster than real time: the first stamped
    // call anchors the audio clock to the steady clock).
    e.setMidiTimestamps(stamps);
    Event st = Event::make(EventType::MidiStart, 0.0f);
    Event ck = Event::make(EventType::MidiClock, 0.0f);
    st.arriveUs = ck.arriveUs = Engine::midiStampNow() - 2000u;  // received 2 ms ago
    e.postMidiEvent(st);
    e.postMidiEvent(ck);
    std::vector<float> out;
    runFrames(e, 2560, &out, nullptr, 256);
    const std::vector<int64_t> o = onsets(out, 1e-6f, 100);
    REQUIRE(!o.empty());
    const int64_t at = o[0] - e.latency() - 1;
    if (!stamps) {
      CHECK_EQ(at, 0);
    } else {
      // 256 - 96 (2 ms) = 160, give or take the time this test takes between the calls.
      CHECK(at >= 120 && at <= 175);
    }
  }
}
