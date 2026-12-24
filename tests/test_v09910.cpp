// v0.99.10: the recordings of GLITCH, Tape Stop and the live input
// (AudioRing): 16-bit samples, a window that follows the settings (grown and
// pinned on the app thread before the audio thread is given it), the live
// input's ring touched only while the input comes, and 16-bit sounding as
// float within the 16-bit floor.
#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "core/audio_ring.h"
#include "core/engine.h"
#include "core/patch.h"
#include "fx/master_fx.h"
#include "pin_order.h"
#include "offline_render.h"
#include "patch_json.h"
#include "perform/glitch.h"
#include "perform/tape_stop.h"
#include "score.h"
#include "test.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;

size_t delayBytes(const Engine& e) {
  MemRanges r;
  e.memoryRanges(r, PinClass::Rings);
  size_t b = 0;
  for (const auto& x : r) b += x.second;
  return b;
}

// Records every pin call of the Rings set.
struct CountingPinner : MemoryPinner {
  std::vector<size_t> delayPins;  // bytes of each Rings set pinned
  void pin(const void*, const MemRanges& ranges, PinClass cls) override {
    if (cls != PinClass::Rings) return;
    size_t b = 0;
    for (const auto& x : ranges) b += x.second;
    delayPins.push_back(b);
  }
  void unpin(const void*) override {}
};

// Every set as it is now, by owner.
struct SetPinner : MemoryPinner {
  struct Set {
    MemRanges ranges;
    PinClass cls;
  };
  std::map<const void*, Set> sets;
  void pin(const void* owner, const MemRanges& ranges, PinClass cls) override { sets[owner] = Set{ranges, cls}; }
  void unpin(const void* owner) override { sets.erase(owner); }
  size_t bytes(PinClass c) const {
    size_t n = 0;
    for (const auto& [o, s] : sets)
      if (s.cls == c)
        for (const auto& r : s.ranges) n += r.second;
    return n;
  }
  MemRanges rangesOf(PinClass c) const {
    MemRanges out;
    for (const auto& [o, s] : sets)
      if (s.cls == c) out.insert(out.end(), s.ranges.begin(), s.ranges.end());
    return out;
  }
  // Whether [p, p + n) is all in sets of class `c`.
  bool holds(PinClass c, const void* p, size_t n) const {
    auto a = reinterpret_cast<uintptr_t>(p);
    const uintptr_t e = a + n;
    for (int pass = 0; pass < 64 && a < e; ++pass)
      for (const auto& [o, s] : sets)
        if (s.cls == c)
          for (const auto& r : s.ranges) {
            const auto b = reinterpret_cast<uintptr_t>(r.first);
            if (b <= a && a < b + r.second) a = b + r.second;
          }
    return a >= e;
  }
  // Whether any byte of [p, p + n) is in a set of class `c`.
  bool touches(PinClass c, const void* p, size_t n) const {
    const auto a = reinterpret_cast<uintptr_t>(p);
    for (const auto& [o, s] : sets)
      if (s.cls == c)
        for (const auto& r : s.ranges) {
          const auto b = reinterpret_cast<uintptr_t>(r.first);
          if (b < a + n && a < b + r.second) return true;
        }
    return false;
  }
};

}  // namespace

TEST(rings, sixteen_bit_samples_round_trip_and_count_what_clips) {
  AudioRing r;
  r.allocate(2, 1024, true, 2.0f, 1024);
  CHECK(r.samples16());
  CHECK_EQ(r.room(), 1024);
  r.beginBlock(0);
  r.write(0, 0.5f, -1.0f);
  r.write(1, 3.0f, -3.0f);  // past +-2.0: clipped there
  CHECK(std::fabs(r.read(0, 0) - 0.5f) < 1.0f / 16000.0f);
  CHECK(std::fabs(r.read(1, 0) + 1.0f) < 1.0f / 16000.0f);
  CHECK(std::fabs(r.read(0, 1) - 2.0f) < 1e-3f);
  CHECK(std::fabs(r.read(1, 1) + 2.0f) < 1e-3f);
  CHECK_EQ(r.clipped(), 2u);
  r.write(2, NAN, 0.0f);  // never a NaN out of it
  CHECK(r.read(0, 2) == 0.0f);
}

TEST(rings, a_window_reaches_the_audio_thread_at_its_next_block_and_the_history_stays) {
  AudioRing r;
  r.allocate(1, 4096, false, 1.0f, 256);
  CHECK_EQ(r.window(), 256);
  CHECK_EQ(r.cover(), 256);
  for (int i = 0; i < 300; ++i) r.write(i, static_cast<float>(i));
  CHECK(r.read(0, 299) == 299.0f);
  r.growTo(1024);
  r.publishWindow(1024);
  CHECK_EQ(r.window(), 1024);
  CHECK_EQ(r.windowInUse(), 256);  // not taken yet
  CHECK(r.beginBlock(300));
  CHECK_EQ(r.windowInUse(), 1024);
  CHECK(!r.beginBlock(400));  // once
  // Grown: what the old window held reads on, and the new samples too.
  CHECK(r.readAt(0, 299, 300) == 299.0f);
  CHECK(r.readAt(0, 44, 300) == 44.0f);   // the oldest the 256 frames kept
  CHECK(r.readAt(0, 43, 300) == 0.0f);    // written over before the change
  for (int i = 300; i < 1500; ++i) {
    r.write(i, static_cast<float>(i));
    // Every sample within the old window's reach stays right while the new
    // window fills.
    const int64_t back = i + 1 - 256;
    CHECK(r.readAt(0, back, i + 1) == static_cast<float>(back));
    CHECK(r.readAt(0, i, i + 1) == static_cast<float>(i));
  }
  CHECK(r.readAt(0, 1500 - 1024, 1500) == static_cast<float>(1500 - 1024));  // the new window's reach
  // Shrunk again: the samples within the smaller window read on.
  r.publishWindow(256);
  CHECK(r.beginBlock(1500));
  for (int i = 1500; i < 2000; ++i) {
    r.write(i, static_cast<float>(i));
    const int64_t back = i + 1 - 256;
    CHECK(r.readAt(0, back, i + 1) == static_cast<float>(back));
  }
  // A reset: nothing before it.
  r.invalidate(2000);
  CHECK(r.readAt(0, 1999, 2000) == 0.0f);
  // A window is never published larger than what growTo() made present.
  r.publishWindow(4096);
  CHECK_EQ(r.window(), 1024);
}

TEST(rings, glitch_ring_holds_the_longest_read_at_the_tempo_whatever_the_settings) {
  // The author's choice (v0.99.10): the longest LENGTH with AMOUNT 0 at the
  // tempo, so a setting changed just before the GLITCH key reads what it
  // read before v0.99.10. Settings leave it; a slower tempo makes it longer.
  Engine e;
  e.prepare(kSr);
  CountingPinner pin;
  e.setMemoryPinner(&pin);
  std::vector<float> l(128), r(128);
  auto settle = [&] {
    for (int i = 0; i < 4; ++i) {
      e.process(l.data(), r.data(), 128);
      e.collectGarbage();
    }
  };
  GlitchSettings s;
  s.buffer = GlitchBuffer::Gate;
  e.setGlitchSettings(s);
  settle();
  const int64_t at120 = e.glitchRingFrames();
  // 1/8 at 120 BPM: 0.25 s + 0.125 s (18,000 frames): 32,768, not the old 4 s.
  CHECK_EQ(at120, 32768);
  CHECK(at120 >= Glitch::ringNeed(s, 120.0, kSr));
  s.buffer = GlitchBuffer::Reverse;
  s.length = GlitchLength::Q32;
  s.amount = 100;
  e.setGlitchSettings(s);
  settle();
  CHECK_EQ(e.glitchRingFrames(), at120);

  // 40 BPM: the audio thread asks, the UI grows it (pinned first).
  const size_t pinsBefore = pin.delayPins.size();
  e.postEvent(Event::make(EventType::Tempo, 40.0f));
  settle();
  CHECK(e.glitchRingFrames() > at120);
  CHECK(e.glitchRingFrames() >= Glitch::ringNeed(s, 40.0, kSr));
  CHECK(pin.delayPins.size() > pinsBefore);
  e.setMemoryPinner(nullptr);
}

TEST(rings, settings_posted_one_after_another_grow_the_ring_before_the_next_block) {
  // A score (or MIDI) changes BUFFER, LENGTH and AMOUNT one event after the
  // other, with no block between: the window is for the last of them
  // before the audio thread runs (it once waited for the first change to be
  // taken, and an event at once was cut to the small window).
  Engine e;
  e.prepare(kSr);
  auto post = [&e](GlitchParamId id, float v) {
    e.postEvent(Event::make(EventType::GlitchParam, v, 0, static_cast<int>(id)));
  };
  post(GlitchParamId::Buffer, static_cast<float>(GlitchBuffer::Reverse));
  post(GlitchParamId::Length, static_cast<float>(GlitchLength::Q8));
  post(GlitchParamId::Amount, 0.0f);
  GlitchSettings s;
  s.buffer = GlitchBuffer::Reverse;
  s.length = GlitchLength::Q8;
  s.amount = 0;
  CHECK(e.glitchRingFrames() >= Glitch::ringNeed(s, 120.0, kSr));
}

TEST(rings, glitch_tape_stop_events_keep_their_length_with_a_small_glitch_ring) {
  // GLITCH's TAPE STOP reads the Tape Stop's recording: its events are as
  // long as before, whatever GLITCH's own window is.
  Glitch g;
  g.prepare(kSr, true);
  GlitchSettings s;
  s.buffer = GlitchBuffer::TapeStop;
  s.length = GlitchLength::Q8;  // 0.25 s at 120 BPM
  s.amount = 100;
  g.setSettings(s, 0);
  g.setTempo(120.0, 0);
  Patch p;
  ChaosState chaos;
  bool fired = false;
  for (int64_t t = 0; t < 48000 * 4 && !fired; t += 64) fired = g.tick(t, true, 1.0f, p, chaos);
  CHECK(fired);
  int64_t len = 0;
  CHECK(g.takeTapeEvent(len));
  CHECK(len >= 10000);  // 0.25 s: not cut to GLITCH's own window
  CHECK(Glitch::tapeEventFrames(s, 120.0, kSr) >= len);
}

TEST(rings, tape_ring_is_what_its_settings_need_and_the_whole_room_with_the_tilt) {
  Engine e;
  e.prepare(kSr);
  std::vector<float> l(128), r(128);
  TapeStopSettings t;  // STOP 1000 ms, START 500 ms
  e.setTapeStopSettings(t);
  e.process(l.data(), r.data(), 128);
  e.collectGarbage();
  const int64_t small = e.tapeRingFrames();
  CHECK(small >= TapeStop::ringNeed(t, false, 0, kSr));
  CHECK(small < (int64_t{1} << TapeStop::kBufferBits));

  t.mode = TapeStopMode::Spinback;
  t.stopMs = 4000;
  t.curve = 100;
  t.startMs = 2000;
  e.setTapeStopSettings(t);
  CHECK(e.tapeRingFrames() > small);
  // (Past the room: the room, as the whole buffer always was.)
  CHECK(e.tapeRingFrames() >= std::min(TapeStop::ringNeed(t, false, 0, kSr), int64_t{1} << TapeStop::kBufferBits));

  e.postEvent(Event::make(EventType::TapeTilt, 0.5f));
  CHECK_EQ(e.tapeRingFrames(), int64_t{1} << TapeStop::kBufferBits);
}

TEST(rings, the_live_ring_is_pinned_only_while_the_input_comes) {
  Engine e;
  e.prepare(kSr);
  CountingPinner pin;
  e.setMemoryPinner(&pin);
  const size_t off = delayBytes(e);
  e.setLiveInput(true);
  const size_t on = delayBytes(e);
  CHECK(on > off);
  CHECK(!pin.delayPins.empty() && pin.delayPins.back() == on);
  std::vector<float> l(128), r(128), in(128, 0.25f);
  e.process(l.data(), r.data(), 128, in.data());
  e.setLiveInput(false);
  e.collectGarbage();
  CHECK_EQ(delayBytes(e), on);  // the input came in the last block: still pinned
  e.process(l.data(), r.data(), 128);
  e.collectGarbage();
  CHECK_EQ(delayBytes(e), off);
  e.setMemoryPinner(nullptr);
}

TEST(rings, sixteen_bit_recordings_sound_as_float_within_the_16_bit_floor) {
  const char* score =
      "unit beats\ntempo 120\n"
      "0 glitch on on\n0 glitch prob 80\n0 glitch buffer random\n0 glitch chaos off\n0 glitch length 1/16\n"
      "0 tape mode spinback\n0 tape stop_ms 1500\n0 tape start_ms 800\n"
      "0 note C4,E4,G4 100 6\n2 tapestop on\n4 tapestop off\n7 end\n";
  Score sc;
  std::string err;
  CHECK(parseScore(score, sc, err));
  Patch p;
  std::ifstream f(std::string(OG_SOURCE_DIR) + "/tests/fixtures/factory_v0.98/01_VA_Warm_Pad.json");
  std::stringstream text;
  text << f.rdbuf();
  CHECK(patchFromJson(text.str(), p).ok);
  RenderOptions a, b;
  a.ringFloat = true;
  RenderResult ra, rb;
  CHECK(renderOffline(p, sc, a, ra, err));
  CHECK(renderOffline(p, sc, b, rb, err));
  CHECK_EQ(ra.left.size(), rb.left.size());
  double diff = 0.0, sig = 0.0;
  float worst = 0.0f;
  for (size_t i = 0; i < ra.left.size(); ++i) {
    const float d = ra.left[i] - rb.left[i];
    diff += static_cast<double>(d) * d;
    sig += static_cast<double>(ra.left[i]) * ra.left[i];
    worst = std::max(worst, std::fabs(d));
  }
  CHECK(sig > 0.0);
  CHECK(diff > 0.0);  // the recordings were read
  // The 16-bit step at +6 dB full scale is 2/32767 (-84 dBFS); the
  // difference stays about there (RMS below -80 dBFS).
  CHECK(10.0 * std::log10(diff / static_cast<double>(ra.left.size()) + 1e-30) < -80.0);
  CHECK(worst < 1e-3f);
}

TEST(mempin, only_the_fx_lines_and_work_area_the_patches_use_are_pinned_first) {
  // v0.99.10: the FX lines of the units a patch hears (mix > 0, modulated, or
  // opened by a live edit) as PinClass::Delay, the work area of its modes and
  // slots as PinClass::Voices; each page once. v0.99.10.1: the rest is not
  // pinned.
  Engine e;
  e.prepare(kSr, 128);
  SetPinner pin;
  e.setMemoryPinner(&pin);
  std::vector<float> l(128), r(128);
  auto settle = [&] {
    for (int i = 0; i < 8; ++i) {
      e.process(l.data(), r.data(), 128);
      e.collectGarbage();
    }
  };
  // The pinned lines and work area are inside the engine's, and no page is in
  // both sets.
  MemRanges lines, work;
  e.memoryRanges(lines, PinClass::Delay);
  e.memoryRanges(work, PinClass::Voices);
  auto inside = [](const MemRanges& set, const void* at) {
    const auto p = reinterpret_cast<uintptr_t>(at);
    for (const auto& x : set) {
      const auto b = reinterpret_cast<uintptr_t>(x.first);
      if (p + 4096 > b && p < b + x.second + 4096) return true;  // whole pages
    }
    return false;
  };
  auto sound = [&] {
    MemRanges both = lines;
    both.insert(both.end(), work.begin(), work.end());
    for (PinClass c : {PinClass::Delay, PinClass::Voices})
      for (const auto& x : pin.rangesOf(c)) {
        if (!inside(both, x.first)) return false;
        const auto a = reinterpret_cast<const char*>(x.first);
        for (size_t o = 0; o < x.second; o += 4096)
          if (pin.touches(c == PinClass::Delay ? PinClass::Voices : PinClass::Delay, a + o, 1)) return false;
      }
    return pin.bytes(PinClass::Spare) == 0;
  };

  // The init patch: no line, no work area of its own.
  CHECK_EQ(pin.bytes(PinClass::Voices), 0u);
  CHECK(sound());

  // Additive on A (a work area per voice), Reverb at mix 0.5.
  Patch p = makeInitPatch();
  for (int u = 0; u < kFxCount; ++u) p.fx.units[static_cast<size_t>(u)].params[static_cast<size_t>(fxMixIndex(static_cast<FxType>(u)))] = 0.0f;
  p.fx.units[static_cast<size_t>(FxType::Reverb)].params[static_cast<size_t>(fxMixIndex(FxType::Reverb))] = 0.5f;
  p.channels[0].mode = SynthMode::Additive;
  p.channels[0].enabled = true;
  for (int c = 1; c < config::kNumChannels; ++c) p.channels[static_cast<size_t>(c)].enabled = false;
  auto* pp = new PreparedPatch();
  preparePatch(p, *pp, nullptr, kSr);
  CHECK(e.setPrepared(pp));
  settle();
  const size_t additive = modeOps(SynthMode::Additive).workFloats(kSr) * sizeof(float) * config::kMaxVoices;
  CHECK(pin.bytes(PinClass::Voices) >= additive);
  CHECK(pin.bytes(PinClass::Voices) < additive + config::kMaxVoices * 2 * 4096);
  const size_t reverb = pin.bytes(PinClass::Delay);
  CHECK(reverb > 0);
  CHECK(reverb < 512 * 1024);  // the reverb's lines, not the delay's 1 MiB
  CHECK(sound());

  // Delay opened by a live edit of the playing patch: its lines join first.
  Event ev;
  ev.type = EventType::FxSet;
  ev.data = static_cast<uint8_t>(FxType::Delay);
  ev.note = static_cast<uint8_t>(fxMixIndex(FxType::Delay));
  ev.value = 0.4f;
  e.postEvent(ev);
  CHECK(pin.bytes(PinClass::Delay) > reverb + 512 * 1024);
  CHECK(sound());
  settle();  // applied: the audio thread says Delay is in use
  CHECK(pin.bytes(PinClass::Delay) > reverb + 512 * 1024);
  // Closed again by a live edit: its lines stay while it fades out.
  ev.value = 0.0f;
  e.postEvent(ev);
  settle();

  // Another patch (VA, no FX): once the old one is gone and the units have
  // faded out (the playing patch's are reported by the audio thread), back
  // to nothing.
  Patch q = makeInitPatch();
  for (int u = 0; u < kFxCount; ++u) q.fx.units[static_cast<size_t>(u)].params[static_cast<size_t>(fxMixIndex(static_cast<FxType>(u)))] = 0.0f;
  auto* qp = new PreparedPatch();
  preparePatch(q, *qp, nullptr, kSr);
  CHECK(e.setPrepared(qp));
  for (int i = 0; i < 20; ++i) settle();  // 0.4 s
  CHECK_EQ(pin.bytes(PinClass::Voices), 0u);
  CHECK_EQ(pin.bytes(PinClass::Delay), 0u);
  CHECK(sound());
  e.setMemoryPinner(nullptr);
  CHECK(pin.sets.empty());
}

TEST(mempin, a_panic_clears_only_the_fx_units_in_use) {
  // v0.99.10.1: the lines of a unit no patch uses are not pinned, so a PANIC
  // (requestReset) must not make the audio thread clear them: only a unit
  // that ran since its lines were last cleared, and is not waiting to be
  // cleared when it resumes (a silent unit is), is cleared.
  MasterFx fx;
  fx.prepare(kSr);
  FxPatch p = makeInitPatch().fx;
  for (int u = 0; u < kFxCount; ++u) p.units[static_cast<size_t>(u)].params[static_cast<size_t>(fxMixIndex(static_cast<FxType>(u)))] = 0.0f;
  std::vector<float> l(128, 0.1f), r(128, 0.1f);
  auto run = [&](int blocks) {
    for (int i = 0; i < blocks; ++i) {
      std::fill(l.begin(), l.end(), 0.1f);
      std::fill(r.begin(), r.end(), 0.1f);
      fx.process(p, 120.0, l.data(), r.data(), 128, 0, kFxCount);
    }
  };
  const uint32_t rev = 1u << static_cast<int>(FxType::Reverb), dly = 1u << static_cast<int>(FxType::Delay);
  // Nothing has run: a PANIC clears nothing.
  run(4);
  fx.requestReset();
  CHECK_EQ(fx.runningMask(), 0u);
  CHECK(!fx.clearingAny());
  // Reverb runs: it is cleared (and reported as running while it is).
  p.units[static_cast<size_t>(FxType::Reverb)].params[static_cast<size_t>(fxMixIndex(FxType::Reverb))] = 0.5f;
  run(8);
  CHECK(fx.runningMask() & rev);
  fx.requestReset();
  CHECK_EQ(fx.runningMask(), rev);
  CHECK(fx.clearingAny());
  run(2000);
  CHECK(!fx.clearingAny());
  // Delay ran and fell silent (mix 0, faded out): it is not cleared by a
  // PANIC (its lines are cleared when it resumes), the Reverb still is.
  p.units[static_cast<size_t>(FxType::Delay)].params[static_cast<size_t>(fxMixIndex(FxType::Delay))] = 0.5f;
  run(8);
  p.units[static_cast<size_t>(FxType::Delay)].params[static_cast<size_t>(fxMixIndex(FxType::Delay))] = 0.0f;
  run(400);
  CHECK_EQ(fx.runningMask() & dly, 0u);
  fx.requestReset();
  CHECK_EQ(fx.runningMask(), rev);
  run(2000);
  CHECK(!fx.clearingAny());
  // Resumed, the Delay starts from silence (its stale lines cleared first).
  p.units[static_cast<size_t>(FxType::Reverb)].params[static_cast<size_t>(fxMixIndex(FxType::Reverb))] = 0.0f;
  run(400);  // the Reverb fades out
  p.units[static_cast<size_t>(FxType::Delay)].params[static_cast<size_t>(fxMixIndex(FxType::Delay))] = 0.5f;
  std::fill(l.begin(), l.end(), 0.0f);
  std::fill(r.begin(), r.end(), 0.0f);
  fx.process(p, 120.0, l.data(), r.data(), 128, 0, kFxCount);
  float peak = 0.0f;
  for (int i = 0; i < 128; ++i) peak = std::max(peak, std::max(std::fabs(l[static_cast<size_t>(i)]), std::fabs(r[static_cast<size_t>(i)])));
  CHECK(peak < 1e-6f);
}

TEST(mempin, a_set_is_pinned_in_the_order_its_ranges_were_given) {
  // v0.99.10.3 (platform/zero/pin_order.h): MemPin takes a set's ranges in
  // the order they were given (the patch object, the objects holding its
  // material, then the material), not in address order, when the limit
  // cannot take them all.
  using og::zero::PageRange;
  const uintptr_t P = 4096;
  const std::vector<PageRange> given = {
      {0x900000 + 16, 0x900000 + 16 + 3000},  // 0: the patch object, at the highest address
      {0x500000 + 8, 0x500000 + 100},         // 1: a header, inside the material's first page
      {0x500000, 0x500000 + 40 * P},          // 2: material
      {0x100000, 0x100000 + 8 * P},           // 3: more material, at the lowest address
  };
  const auto r = og::zero::rangesInOrder(given, P);
  CHECK_EQ(r.size(), 3u);
  // Page-rounded, merged, sorted by address ...
  CHECK(r[0].first == PageRange(0x100000, 0x100000 + 8 * P));
  CHECK(r[1].first == PageRange(0x500000, 0x500000 + 40 * P));
  CHECK(r[2].first == PageRange(0x900000, 0x900000 + P));
  // ... each with the place of the first range it holds.
  CHECK_EQ(r[0].second, 3u);
  CHECK_EQ(r[1].second, 1u);
  CHECK_EQ(r[2].second, 0u);
  // Taken by place: the object first, though it is at the highest address.
  auto order = r;
  std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
  CHECK(order.front().first.first == 0x900000);
  // An empty range is left out.
  CHECK(og::zero::rangesInOrder({{0x1000, 0x1000}}, P).empty());
}
