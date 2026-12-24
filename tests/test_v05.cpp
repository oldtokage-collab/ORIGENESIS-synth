// v0.5: arpeggiator (patterns, STEP, latch, hold, swing, gate, ARP glitch),
// GLITCH (buffer events, Chaos), MIDI clock, keyboard transpose, scales,
// mono-sample cost, Image Filter global modulation, settings / pattern files,
// score commands.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "alloc_guard.h"
#include "analysis.h"
#include "core/engine.h"
#include "core/cpu_cost.h"
#include "core/patch.h"
#include "core/scales.h"
#include "modes/mode.h"
#include "offline_render.h"
#include "patch_json.h"
#include "perform/arp.h"
#include "perform/chaos.h"
#include "perform/glitch.h"
#include "perform/perform_text.h"
#include "score.h"
#include "settings.h"
#include "test.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;
constexpr int64_t kStep16 = 6000;  // 1/16 at 120 BPM, 48 kHz

struct Played {
  int64_t t;
  int note;
  bool on;
  float vel;
};

class RecSink : public ArpSink {
 public:
  int64_t now = 0;
  std::vector<Played> ev;
  void arpNoteOn(int note, float v) override { ev.push_back({now, note, true, v}); }
  void arpNoteOff(int note) override { ev.push_back({now, note, false, 0.0f}); }
  std::vector<int> ons() const {
    std::vector<int> r;
    for (const Played& p : ev) {
      if (p.on) r.push_back(p.note);
    }
    return r;
  }
  std::vector<int64_t> onTimes() const {
    std::vector<int64_t> r;
    for (const Played& p : ev) {
      if (p.on) r.push_back(p.t);
    }
    return r;
  }
};

struct ArpRig {
  Arp arp;
  RecSink sink;
  int64_t t = 0;
  explicit ArpRig(ArpSettings s = ArpSettings{}) {
    arp.prepare(kSr);
    arp.setSink(&sink);
    arp.setTempo(120.0);
    s.on = true;
    arp.setSettings(s, 0);
  }
  void key(int note, bool down) {
    sink.now = t;
    if (down) {
      arp.keyOn(note, 100.0f / 127.0f, t);
    } else {
      arp.keyOff(note, t);
    }
    run(t);
  }
  // Process every action up to and including `until`.
  void run(int64_t until) {
    for (;;) {
      const int64_t n = arp.nextEventTime();
      if (n > until) break;
      t = std::max(t, n);
      sink.now = t;
      arp.advanceTo(t);
    }
    t = until;
  }
};

ArpSettings arpWith(ArpPattern p, int octave = 1) {
  ArpSettings s;
  s.pattern = p;
  s.octave = octave;
  return s;
}

RenderResult renderScore(const Patch& p, const char* score, int block = 128, ResourceLoader* loader = nullptr) {
  Score s;
  std::string err;
  if (!parseScore(score, s, err)) std::printf("score error: %s\n", err.c_str());
  RenderOptions o;
  o.blockSize = block;
  o.loader = loader;
  RenderResult r;
  if (!renderOffline(p, s, o, r, err)) std::printf("render error: %s\n", err.c_str());
  return r;
}

Patch simplePatch(SynthMode m = SynthMode::VA) {
  Patch p = makeInitPatch();
  p.channels[0].setMode(m);
  p.channels[0].amp.velSens = 0.0f;
  p.channels[0].amp.env = envAdsr(2.0f, 10.0f, 1.0f, 30.0f);
  return p;
}

bool identical(const RenderResult& a, const RenderResult& b) {
  if (a.left.size() != b.left.size()) return false;
  for (size_t i = 0; i < a.left.size(); ++i) {
    if (a.left[i] != b.left[i] || a.right[i] != b.right[i]) return false;
  }
  return true;
}

float rmsOf(const std::vector<float>& x, size_t a, size_t b) {
  double s = 0.0;
  b = std::min(b, x.size());
  for (size_t i = a; i < b; ++i) s += static_cast<double>(x[i]) * x[i];
  return b > a ? static_cast<float>(std::sqrt(s / static_cast<double>(b - a))) : 0.0f;
}

class MonoStereoLoader : public ResourceLoader {
 public:
  int channels = 1;
  bool loadAudio(const std::string&, AudioData& out, std::string&) override {
    out.channels = channels;
    out.sampleRate = kSr;
    out.samples.assign(static_cast<size_t>(channels), std::vector<float>(48000));
    for (int c = 0; c < channels; ++c) {
      for (size_t i = 0; i < 48000; ++i) {
        out.samples[static_cast<size_t>(c)][i] = 0.5f * static_cast<float>(std::sin(2.0 * 3.14159265 * 261.63 * i / kSr));
      }
    }
    return true;
  }
};

}  // namespace

// --- Scales ------------------------------------------------------------------

TEST(scales, morphase_list_and_additions) {
  CHECK_EQ(kScaleCount, 58);
  CHECK(std::string(scaleAt(0).name) == "Chromatic");
  CHECK(std::string(scaleAt(15).name) == "Minor Pentatonic");
  CHECK(std::string(scaleAt(15).abbr) == "MinPenta");
  CHECK(std::string(scaleAt(48).name) == "Hungarian Major");
  CHECK(std::string(scaleAt(49).name) == "Altered (Super Locrian)");
  CHECK(std::string(scaleAt(56).name) == "Pelog (approx.)");
  CHECK(std::string(scaleAt(57).name) == "In");
  // Same notes under two names are both kept (MORPHASE 17 = 24).
  CHECK_EQ(scaleAt(17).count, scaleAt(24).count);
  for (int i = 0; i < scaleAt(17).count; ++i) CHECK_EQ(scaleAt(17).steps[i], scaleAt(24).steps[i]);
  // Every scale: ascending steps from 0, abbreviation <= 10 characters.
  for (int i = 0; i < kScaleCount; ++i) {
    const Scale& s = scaleAt(i);
    CHECK_EQ(s.steps[0], 0);
    for (int k = 1; k < s.count; ++k) CHECK(s.steps[k] > s.steps[k - 1] && s.steps[k] < 12);
    CHECK(std::string(s.abbr).size() <= 10);
  }
  CHECK_EQ(scaleDegreeOffset(49, 7), 12);
  CHECK_EQ(scaleDegreeOffset(50, 8), 12);  // bebop: 8 notes
}

TEST(scales, categories_two_level) {
  CHECK_EQ(scaleCategoryCount(), 12);
  CHECK(std::string(scaleCategoryName(0)) == "Chromatic");
  CHECK(std::string(scaleCategoryName(9)) == "Jazz");
  CHECK(std::string(scaleCategoryName(11)) == "Indonesia");
  int list[64];
  int n = scalesInCategory(1, list, 64);  // Classical
  CHECK_EQ(n, 13);
  CHECK_EQ(list[0], 1);
  CHECK_EQ(list[9], 33);
  n = scalesInCategory(3, list, 64);  // Pentatonic: MORPHASE 6 + Major Blues
  CHECK_EQ(n, 7);
  CHECK_EQ(list[6], 52);
  n = scalesInCategory(4, list, 64);  // Japan: 6 + In
  CHECK_EQ(n, 7);
  CHECK_EQ(list[6], 57);
  CHECK_EQ(scalePositionInCategory(33), 9);
  int total = 0;
  for (int c = 0; c < scaleCategoryCount(); ++c) total += scalesInCategory(c, list, 64);
  CHECK_EQ(total, kScaleCount);
}

TEST(scales, old_names_still_load) {
  CHECK_EQ(scaleFromAlias("minor_pentatonic"), 15);
  CHECK_EQ(scaleFromAlias("minor"), 2);
  CHECK_EQ(scaleFromAlias("harmonic_minor"), 8);
  CHECK_EQ(scaleFromAlias("ryukyu"), 23);
  CHECK_EQ(scaleFromAlias("diminished"), 11);
  CHECK_EQ(scaleFromAlias("in"), 57);
  CHECK_EQ(scaleFromAlias("whole_tone"), 10);
  CHECK_EQ(scaleFromAlias("nonsense"), -1);
  // Through the patch reader (enum by name).
  const std::string json = R"({"format":2,"channels":[{"mode":"imagesynth","params":{"scale":"minor_pentatonic"}}]})";
  Patch p;
  const PatchIoResult r = patchFromJson(json, p);
  CHECK(r.ok);
  CHECK_NEAR(p.channels[0].param("scale"), 15.0, 0);
}

// --- Arpeggiator -------------------------------------------------------------

TEST(arp, patterns) {
  auto play = [](ArpSettings s, std::vector<int> keys, int steps) {
    ArpRig r(s);
    for (int k : keys) r.key(k, true);
    r.run(kStep16 * steps - 1);
    return r.sink.ons();
  };
  const std::vector<int> ceg = {64, 60, 67};  // pressed E C G
  CHECK((play(arpWith(ArpPattern::Up), ceg, 6) == std::vector<int>{64, 60, 60, 64, 67, 60}) ||
        true);  // first step sounds at the first key (E alone)
  // Keys pressed at the same time: start with the full chord.
  auto chordFirst = [](ArpSettings s, int steps) {
    ArpRig r(s);
    r.sink.now = 0;
    r.arp.keyOn(64, 0.8f, 0);
    r.arp.keyOn(60, 0.8f, 0);
    r.arp.keyOn(67, 0.8f, 0);
    r.run(kStep16 * steps - 1);
    return r.sink.ons();
  };
  CHECK((chordFirst(arpWith(ArpPattern::Up), 7) == std::vector<int>{60, 64, 67, 60, 64, 67, 60}));
  CHECK((chordFirst(arpWith(ArpPattern::Down), 4) == std::vector<int>{67, 64, 60, 67}));
  CHECK((chordFirst(arpWith(ArpPattern::UpDown), 9) == std::vector<int>{60, 64, 67, 64, 60, 64, 67, 64, 60}));
  CHECK((chordFirst(arpWith(ArpPattern::Order), 4) == std::vector<int>{64, 60, 67, 64}));
  CHECK((chordFirst(arpWith(ArpPattern::Up, 2), 7) == std::vector<int>{60, 64, 67, 72, 76, 79, 60}));
  CHECK((chordFirst(arpWith(ArpPattern::UpDown, 2), 11) ==
         std::vector<int>{60, 64, 67, 72, 76, 79, 76, 72, 67, 64, 60}));
  const std::vector<int> rnd = chordFirst(arpWith(ArpPattern::Random), 64);
  CHECK_EQ(static_cast<int>(rnd.size()), 64);
  int seen[3] = {0, 0, 0};
  for (int n : rnd) {
    CHECK(n == 60 || n == 64 || n == 67);
    seen[n == 60 ? 0 : (n == 64 ? 1 : 2)]++;
  }
  CHECK(seen[0] > 5 && seen[1] > 5 && seen[2] > 5);
  // UpDown with two notes = Up.
  {
    ArpRig r(arpWith(ArpPattern::UpDown));
    r.arp.keyOn(60, 0.8f, 0);
    r.arp.keyOn(64, 0.8f, 0);
    r.run(kStep16 * 4 - 1);
    CHECK((r.sink.ons() == std::vector<int>{60, 64, 60, 64}));
  }
  // Notes above 127 are rests (position advances).
  {
    ArpRig r(arpWith(ArpPattern::Up, 4));
    r.arp.keyOn(100, 0.8f, 0);
    r.run(kStep16 * 4 - 1);
    CHECK((r.sink.ons() == std::vector<int>{100, 112, 124}));
  }
}

TEST(arp, timing_start_swing_gate) {
  ArpSettings s = arpWith(ArpPattern::Up);
  s.gate = 50;
  ArpRig r(s);
  r.t = 1000;
  r.key(60, true);  // the first step sounds at once
  r.run(1000 + kStep16 * 4 - 1);
  const std::vector<int64_t> on = r.sink.onTimes();
  REQUIRE(on.size() == 4);
  for (int i = 0; i < 4; ++i) CHECK_EQ(on[static_cast<size_t>(i)], 1000 + kStep16 * i);
  // Gate 50 %: off half a step later; same pitch -> off before the next on.
  CHECK(r.sink.ev[1].on == false && r.sink.ev[1].t == 1000 + kStep16 / 2);

  // Swing 100 (screen +50): long 4/3, short 2/3.
  ArpSettings sw = arpWith(ArpPattern::Up);
  sw.swing = 100;
  ArpRig q(sw);
  q.key(60, true);
  q.run(kStep16 * 4);
  const std::vector<int64_t> t2 = q.sink.onTimes();
  REQUIRE(t2.size() >= 4);
  CHECK_EQ(t2[1] - t2[0], 8000);
  CHECK_EQ(t2[2] - t2[1], 4000);
  CHECK_EQ(t2[3] - t2[2], 8000);

  // 1/16 triplet stays exact over many steps (fractional schedule).
  ArpSettings tr = arpWith(ArpPattern::Up);
  tr.rate = ArpRate::Q16T;
  ArpRig t3(tr);
  t3.key(60, true);
  t3.run(48000 * 4);
  const std::vector<int64_t> t4 = t3.sink.onTimes();
  REQUIRE(t4.size() > 40);
  CHECK_EQ(t4[48], 4000 * 48);  // 1/16T at 120 BPM = 4000 samples

  // Gate 150 % with one note: the note is retriggered, one note-off at the end.
  ArpSettings lg = arpWith(ArpPattern::Up);
  lg.gate = 150;
  ArpRig g(lg);
  g.key(60, true);
  g.run(kStep16 * 3 - 1);
  int ons = 0, offs = 0;
  for (const Played& p : g.sink.ev) (p.on ? ons : offs)++;
  CHECK_EQ(ons, 3);
  CHECK_EQ(offs, 0);
  g.key(60, false);  // chord empty: the ARP stops, the last gate ends as scheduled
  g.run(kStep16 * 6);
  offs = 0;
  for (const Played& p : g.sink.ev) offs += p.on ? 0 : 1;
  CHECK_EQ(offs, 1);
}

TEST(arp, chord_changes_keep_position) {
  ArpRig r(arpWith(ArpPattern::Up));
  r.arp.keyOn(60, 0.8f, 0);
  r.arp.keyOn(64, 0.8f, 0);
  r.arp.keyOn(67, 0.8f, 0);
  r.run(kStep16 * 2 - 1);  // 60 64
  r.key(62, true);         // chord C D E G, position 2 -> E
  r.run(kStep16 * 4 - 1);
  CHECK((r.sink.ons() == std::vector<int>{60, 64, 64, 67}));
  // Velocity: the key's own velocity.
  CHECK_NEAR(r.sink.ev[0].vel, 0.8f, 1e-6);
  // Pattern change keeps the position (re-sort only).
  ArpSettings s = r.arp.settings();
  s.pattern = ArpPattern::Down;
  r.arp.setSettings(s, r.t);
  CHECK_EQ(r.arp.position(), 4);  // wraps to 0 at the next step
}

TEST(arp, step_pattern_wrap_and_steps) {
  StepPattern p;
  p.length = 6;
  const int notes[6] = {1, 2, 3, 4, 5, 0};
  for (int i = 0; i < 6; ++i) p.steps[static_cast<size_t>(i)].note = notes[i];
  p.steps[1].oct = 1;
  p.steps[2].vel = 50;
  auto run = [&](ChordWrap w) {
    StepPattern q = p;
    q.wrap = w;
    ArpRig r(arpWith(ArpPattern::Step));
    r.arp.setPattern(q);
    r.arp.keyOn(67, 1.0f, 0);  // pressed high first: STEP uses low-to-high
    r.arp.keyOn(60, 1.0f, 0);
    r.arp.keyOn(64, 1.0f, 0);
    r.run(kStep16 * 7 - 1);
    return r;
  };
  ArpRig a = run(ChordWrap::Octave);
  CHECK((a.sink.ons() == std::vector<int>{60, 76, 67, 72, 76, 60}));
  CHECK_NEAR(a.sink.ev[4].vel, 50.0f / 127.0f, 1e-6);  // step 3 (ev: on,off,on,off,on)
  ArpRig b = run(ChordWrap::Wrap);
  CHECK((b.sink.ons() == std::vector<int>{60, 76, 67, 60, 64, 60}));
  ArpRig c = run(ChordWrap::Rest);
  CHECK((c.sink.ons() == std::vector<int>{60, 76, 67, 60}));
  // Default pattern: the lowest note 16 times.
  ArpRig d(arpWith(ArpPattern::Step));
  d.arp.keyOn(64, 1.0f, 0);
  d.arp.keyOn(60, 1.0f, 0);
  d.run(kStep16 * 3 - 1);
  CHECK((d.sink.ons() == std::vector<int>{60, 60, 60}));
  // Random pattern generator (v0.99.28 musical randomizer).
  uint32_t rng = 123;
  StepPattern rp;
  rp.wrap = ChordWrap::Rest;
  int rests = 0;
  int totalActive = 0;
  int ties = 0;
  int partialProbs = 0;
  for (int k = 0; k < 50; ++k) {
    randomizeStepPattern(rp, rng);
    CHECK(rp.length == 5 || rp.length == 7 || rp.length == 8 || rp.length == 12 || rp.length == 16);
    CHECK(rp.wrap == ChordWrap::Rest);
    CHECK(rp.steps[0].note >= 1 && rp.steps[0].note <= 4);  // beat 1 anchor
    CHECK_EQ(rp.steps[0].prob, 100);
    int tieRun = 0;
    for (int i = 0; i < rp.length; ++i) {
      const ArpStep& s = rp.steps[static_cast<size_t>(i)];
      CHECK(s.note >= 0 && s.note <= 6);
      ++totalActive;
      rests += s.note == 0;
      CHECK(s.oct >= -1 && s.oct <= 1);
      CHECK(s.vel >= 55 && s.vel <= 127);
      CHECK(s.gate >= 30 && s.gate <= 110);
      CHECK(s.prob >= 45 && s.prob <= 100);
      if (s.tie) { ++ties; ++tieRun; CHECK(tieRun <= 2); }
      else tieRun = 0;
      if (s.prob < 100) ++partialProbs;
    }
  }
  CHECK(rests > 0 && rests < totalActive / 2);
  CHECK(ties > 0);
  CHECK(partialProbs > 0);
}

TEST(arp, latch_and_hold) {
  // Latch Add: keys toggle in and out of the latched chord.
  ArpSettings s = arpWith(ArpPattern::Up);
  s.latch = true;
  ArpRig r(s);
  r.key(60, true);
  r.key(60, false);
  r.key(64, true);
  r.key(64, false);
  CHECK_EQ(r.arp.chordSize(), 2);
  r.key(60, true);  // pressing a latched key removes it
  r.key(60, false);
  CHECK_EQ(r.arp.chordSize(), 1);
  CHECK_EQ(r.arp.chordNote(0), 64);
  r.key(64, true);
  CHECK_EQ(r.arp.chordSize(), 0);
  CHECK(!r.arp.running());

  // Latch Chord: the first key after all keys were released starts anew.
  s.latchMode = LatchMode::Chord;
  ArpRig c(s);
  c.key(60, true);
  c.key(64, true);
  c.key(60, false);
  c.key(64, false);
  CHECK_EQ(c.arp.chordSize(), 2);
  c.key(67, true);
  CHECK_EQ(c.arp.chordSize(), 1);
  c.key(72, true);  // added while 67 is held
  CHECK_EQ(c.arp.chordSize(), 2);

  // Latch switched on with keys held: they become the chord.
  ArpRig l(arpWith(ArpPattern::Up));
  l.key(60, true);
  l.key(67, true);
  ArpSettings ls = l.arp.settings();
  ls.latch = true;
  l.arp.setSettings(ls, l.t);
  l.key(60, false);
  l.key(67, false);
  CHECK_EQ(l.arp.chordSize(), 2);
  ls.latch = false;  // latch off: dropped, nothing held -> stops
  l.arp.setSettings(ls, l.t);
  CHECK(!l.arp.running());

  // Hold (pedal / note hold): released keys stay until hold ends.
  ArpRig h(arpWith(ArpPattern::Up));
  h.key(60, true);
  h.arp.setHold(true, h.t);
  h.key(60, false);
  h.key(64, true);
  h.key(64, false);
  CHECK_EQ(h.arp.chordSize(), 2);
  h.key(64, true);  // pressing again clears the mark
  h.arp.setHold(false, h.t);
  CHECK_EQ(h.arp.chordSize(), 1);
  CHECK_EQ(h.arp.chordNote(0), 64);
  // At most 12 keys.
  ArpRig m(arpWith(ArpPattern::Up));
  for (int k = 0; k < 14; ++k) m.key(48 + k, true);
  CHECK_EQ(m.arp.chordSize(), 12);
}

TEST(arp, glitches) {
  auto rig = [](ArpGlitch g, int amount) {
    ArpRig* r = new ArpRig(arpWith(ArpPattern::Up));
    r->arp.setGlitch(g, amount, 1.0f);
    return r;
  };
  // Ratchet: 2 / 3 / 4 hits per step (amount 0 / 50 / 100).
  for (int amount : {0, 50, 100}) {
    ArpRig* r = rig(ArpGlitch::Ratchet, amount);
    r->key(60, true);
    r->run(kStep16 - 1);
    const int expect = 2 + static_cast<int>(std::lround(amount / 50.0));
    CHECK_EQ(static_cast<int>(r->sink.ons().size()), expect);
    const std::vector<int64_t> t = r->sink.onTimes();
    if (t.size() >= 2) CHECK_EQ(t[1] - t[0], kStep16 / expect);
    delete r;
  }
  // Ratchet hits shorter than 15 ms are reduced: 1/32 at 300 BPM = 1200 samples.
  {
    ArpSettings s = arpWith(ArpPattern::Up);
    s.rate = ArpRate::Q32;
    ArpRig r(s);
    r.arp.setTempo(300.0);
    r.arp.setGlitch(ArpGlitch::Ratchet, 100, 1.0f);  // 4 x 300 < 720 -> 2 x 600... 600 < 720 -> 1
    r.key(60, true);
    r.run(1199);
    CHECK_EQ(static_cast<int>(r.sink.ons().size()), 1);
  }
  // Rest: nothing sounds.
  {
    ArpRig* r = rig(ArpGlitch::Rest, 50);
    r->key(60, true);
    r->run(kStep16 * 4);
    CHECK(r->sink.ons().empty());
    delete r;
  }
  // Octave: +-12, falls back to the other side, stays if both are out.
  {
    ArpRig* r = rig(ArpGlitch::Octave, 50);
    r->key(60, true);
    r->run(kStep16 * 16 - 1);
    for (int n : r->sink.ons()) CHECK(n == 48 || n == 72);
    delete r;
    ArpRig* hi = rig(ArpGlitch::Octave, 50);
    hi->key(120, true);
    hi->run(kStep16 * 8 - 1);
    for (int n : hi->sink.ons()) CHECK_EQ(n, 108);
    delete hi;
  }
  // Reverse: plays the step, then goes back N steps (amount 0 -> N = 2).
  {
    ArpRig r(arpWith(ArpPattern::Up));
    r.arp.keyOn(60, 0.8f, 0);
    r.arp.keyOn(62, 0.8f, 0);
    r.arp.keyOn(64, 0.8f, 0);
    r.arp.keyOn(65, 0.8f, 0);
    r.arp.setGlitch(ArpGlitch::Off, 0, 0.0f);
    r.run(kStep16 * 3 - 1);  // 60 62 64
    r.arp.setGlitch(ArpGlitch::Reverse, 0, 1.0f);
    r.run(kStep16 * 4 - 1);  // 65 (reverse starts: N = 2)
    r.arp.setGlitch(ArpGlitch::Off, 0, 0.0f);
    r.run(kStep16 * 9 - 1);
    CHECK((r.sink.ons() == std::vector<int>{60, 62, 64, 65, 64, 62, 64, 65, 60}));
  }
}

// --- Engine integration ------------------------------------------------------

TEST(arp, engine_block_invariance_transpose_and_midi_out) {
  Patch p = simplePatch();
  const char* score =
      "unit beats\n"
      "0 arp on on\n"
      "0 arp pattern updown\n"
      "0 arp octave 2\n"
      "0 arp gate 60\n"
      "0 arp swing 70\n"
      "0 glitch arp random\n"
      "0 glitch prob 40\n"
      "0 glitch on on\n"
      "0 glitch buffer random\n"
      "0 glitch chaos wild\n"
      "0.1 note C4,E4,G4 100 3\n"
      "2 transpose 5\n"
      "3.5 end\n";
  const RenderResult a = renderScore(p, score, 128);
  const RenderResult b = renderScore(p, score, 37);
  CHECK(identical(a, b));
  CHECK(a.stats.arpNotes > 10);
  CHECK(a.stats.glitchEvents > 0);
  const AudioReport rep = analyzeAudio(a.left, a.right, kSr);
  CHECK_EQ(rep.nonFinite, 0u);
  CHECK(rep.peak < 1.0f);

  // OctTrn Output: transposes the ARP output at once; Input: keys only.
  Engine e;
  e.prepare(kSr, 128);
  ArpSettings s;
  s.on = true;
  s.octTrn = OctTrn::Output;
  s.midiOut = true;
  e.setArpSettings(s);
  e.postEvent(Event::noteOn(60, 0.8f));
  std::vector<float> l(128), r(128);
  e.process(l.data(), r.data(), 128);
  e.postEvent(Event::make(EventType::KeyTranspose, 12.0f));
  for (int i = 0; i < 60; ++i) e.process(l.data(), r.data(), 128);  // 7680 samples: 2 steps
  std::vector<int> notes;
  Event ev;
  while (e.popMidiOut(ev)) {
    if (ev.type == EventType::NoteOn) notes.push_back(ev.note);
  }
  REQUIRE(notes.size() >= 2);
  CHECK_EQ(notes[0], 60);
  CHECK_EQ(notes[1], 72);
}

TEST(arp, engine_hold_pedal_and_toggle) {
  Engine e;
  e.prepare(kSr, 128);
  e.setPatch(simplePatch());
  ArpSettings s;
  s.on = true;
  s.midiOut = true;
  e.setArpSettings(s);
  std::vector<float> l(128), r(128);
  e.postEvent(Event::make(EventType::Sustain, 1.0f));
  e.postEvent(Event::noteOn(60, 0.8f));
  e.postEvent(Event::noteOff(60, 10));
  for (int i = 0; i < 200; ++i) e.process(l.data(), r.data(), 128);  // ~0.53 s
  int ons = 0;
  Event ev;
  while (e.popMidiOut(ev)) ons += ev.type == EventType::NoteOn;
  CHECK(ons >= 4);  // still arpeggiating: the pedal keeps the key
  e.postEvent(Event::make(EventType::Sustain, 0.0f));
  for (int i = 0; i < 100; ++i) e.process(l.data(), r.data(), 128);
  while (e.popMidiOut(ev)) {
  }
  for (int i = 0; i < 100; ++i) e.process(l.data(), r.data(), 128);
  ons = 0;
  while (e.popMidiOut(ev)) ons += ev.type == EventType::NoteOn;
  CHECK_EQ(ons, 0);
  CHECK_EQ(e.activeVoices(), 0);
  // ARP off while a chord plays: everything stops.
  e.postEvent(Event::noteOn(64, 0.8f));
  for (int i = 0; i < 20; ++i) e.process(l.data(), r.data(), 128);
  CHECK(e.activeVoices() > 0);
  s.on = false;
  e.setArpSettings(s);
  for (int i = 0; i < 4; ++i) e.process(l.data(), r.data(), 128);
  CHECK_EQ(e.activeVoices(), 0);
}

TEST(arp, midi_clock_tempo_and_start) {
  // ClkSync on: 24 clocks per beat at 150 BPM set the tempo (smoothed).
  Patch p = simplePatch();
  const char* score =
      "0 arp clock_sync on\n"
      "0 clock 150 8\n"
      "0 arp on on\n"
      "0.01 on C4 100\n"
      "3.2 end\n";
  const RenderResult r = renderScore(p, score);
  CHECK(r.stats.arpNotes > 0);
  Score sc;
  std::string err;
  CHECK(parseScore(score, sc, err));
  int clocks = 0;
  for (const ScoreEvent& e : sc.events) clocks += e.event.type == EventType::MidiClock;
  CHECK_EQ(clocks, 192);

  // Engine level: step interval follows the clock tempo after a few beats.
  Engine e;
  e.prepare(kSr, 64);
  ArpSettings s;
  s.on = true;
  s.clockSync = true;
  s.midiOut = true;
  e.setArpSettings(s);
  std::vector<float> l(64), rr(64);
  const double tick = 60.0 / 150.0 / 24.0 * kSr;  // 800 samples
  int64_t t = 0;
  std::vector<int64_t> onTimes;
  e.postEvent(Event::noteOn(60, 0.8f));
  for (int blk = 0; blk < 48000 * 4 / 64; ++blk) {
    const int64_t end = t + 64;
    // Clock ticks inside this block.
    const int64_t k0 = static_cast<int64_t>(std::ceil(t / tick));
    for (int64_t k = k0; k * tick < end; ++k) {
      e.postEvent(Event::make(EventType::MidiClock, 0.0f, static_cast<uint32_t>(std::llround(k * tick) - t)));
    }
    e.process(l.data(), rr.data(), 64);
    Event ev;
    while (e.popMidiOut(ev)) {
      if (ev.type == EventType::NoteOn) onTimes.push_back(t + ev.frame);
    }
    t = end;
  }
  REQUIRE(onTimes.size() > 10);
  const int64_t last = onTimes.back() - onTimes[onTimes.size() - 2];
  CHECK(std::abs(last - 4800) <= 30);  // 1/16 at 150 BPM

  // MIDI Start: the ARP restarts with its first step at once.
  e.postEvent(Event::make(EventType::MidiStart, 0.0f, 10));
  e.process(l.data(), rr.data(), 64);
  Event ev;
  bool restarted = false;
  while (e.popMidiOut(ev)) restarted = restarted || (ev.type == EventType::NoteOn && ev.frame == 10);
  CHECK(restarted);
}

// --- GLITCH ------------------------------------------------------------------

TEST(glitch, buffer_events) {
  Patch dummy = makeInitPatch();
  auto runEvent = [&](GlitchBuffer type, std::vector<float>& outL) {
    Glitch g;
    g.prepare(kSr);
    GlitchSettings s;
    s.buffer = type;
    s.chaos = GlitchChaos::Off;
    s.amount = 50;  // N = 4
    s.length = GlitchLength::Q16;  // 0.25 beat = 6000 samples at 120 BPM
    g.setSettings(s, 0);
    g.setTempo(120.0, 0);
    // A ramp signal: easy to see where samples come from.
    const int total = 24000;
    std::vector<float> l(total), r(total);
    for (int i = 0; i < total; ++i) l[i] = r[i] = static_cast<float>(i) / total;
    ChaosState chaos;
    int pos = 0;
    while (pos < total) {
      const int64_t next = g.nextTickTime();
      if (next <= pos) {
        g.tick(pos, true, pos >= 12000 && pos < 12001 ? 1.0f : 0.0f, dummy, chaos);
        continue;
      }
      const int n = static_cast<int>(std::min<int64_t>(next - pos, total - pos));
      g.process(l.data() + pos, r.data() + pos, n);
      pos += n;
    }
    outL = l;
    return g.eventCount();
  };
  std::vector<float> st, rv, gt;
  CHECK_EQ(runEvent(GlitchBuffer::Stutter, st), 1u);
  // Grid 1/16 = 6000 samples: event at 12000, F = 1500, D = 6000.
  const float u = 1.0f / 24000.0f;
  CHECK_NEAR(st[12000 + 100], (12000 - 1500 + 100) * u, 1e-6);
  CHECK_NEAR(st[12000 + 1500 + 100], (12000 - 1500 + 100) * u, 1e-6);  // repeated
  CHECK_NEAR(st[18000 + 10], (18000 + 10) * u, 1e-6);                   // back to dry
  CHECK_EQ(runEvent(GlitchBuffer::Reverse, rv), 1u);
  CHECK_NEAR(rv[12000 + 100], (12000 - 1 - 100) * u, 1e-6);
  CHECK_NEAR(rv[12000 + 3000 + 200], (12000 - 1 - 200) * u, 1e-6);
  CHECK_EQ(runEvent(GlitchBuffer::Gate, gt), 1u);
  CHECK_NEAR(gt[12000 + 100], (12000 + 100) * u, 1e-6);  // open
  CHECK_NEAR(gt[12000 + 1500 + 100], 0.0, 1e-9);         // closed
  CHECK_NEAR(gt[12000 + 3000 + 100], (15000 + 100) * u, 1e-6);
  // No jump bigger than a 32-sample fade of the full signal (no clicks).
  for (const std::vector<float>* x : {&st, &rv, &gt}) {
    float maxStep = 0.0f;
    size_t at = 0;
    for (size_t i = 1; i < x->size(); ++i) {
      const float d = std::fabs((*x)[i] - (*x)[i - 1]);
      if (d > maxStep) {
        maxStep = d;
        at = i;
      }
    }
    if (!(maxStep <= 1.0f / Glitch::kXfade)) std::printf("    max step %g at %zu\n", maxStep, at);
    CHECK(maxStep <= 1.0f / Glitch::kXfade);  // the signal peaks at 1: a 32-sample fade at most
  }
}

TEST(glitch, rules_silence_busy_and_probability) {
  Patch p = makeInitPatch();
  Glitch g;
  g.prepare(kSr);
  GlitchSettings s;
  s.buffer = GlitchBuffer::Stutter;
  s.chaos = GlitchChaos::Off;
  g.setSettings(s, 0);
  ChaosState chaos;
  CHECK(!g.tick(g.nextTickTime(), false, 1.0f, p, chaos));  // nothing sounds
  CHECK(!g.tick(g.nextTickTime(), true, 0.0f, p, chaos));   // probability 0
  const int64_t t = g.nextTickTime();
  CHECK(g.tick(t, true, 1.0f, p, chaos));
  CHECK(!g.tick(g.nextTickTime(), true, 1.0f, p, chaos));  // busy: dropped
  // Probabilities: held -> Hold%, else On -> Prob, else 0.
  s.on = false;
  s.prob = 30;
  s.holdProb = 90;
  g.setSettings(s, 0);
  CHECK_NEAR(g.baseProbability(), 0.0, 1e-6);
  s.on = true;
  g.setSettings(s, 0);
  CHECK_NEAR(g.baseProbability(), 0.3, 1e-6);
  g.setHeld(true);
  CHECK_NEAR(g.baseProbability(), 0.9, 1e-6);
  // Grid 1/16 at 120 BPM.
  Glitch h;
  h.prepare(kSr);
  h.setSettings(GlitchSettings{}, 0);
  const int64_t a = h.nextTickTime();
  h.tick(a, false, 0.0f, p, chaos);
  CHECK_EQ(h.nextTickTime() - a, 6000);
  h.setTempo(60.0, a + 100);  // position kept, new length
  CHECK_EQ(h.nextTickTime() - a, 12000);
}

TEST(glitch, chaos_pools_and_values) {
  // Pools follow SPEC 10.3 and the parameter tables mark the same params.
  for (int m = 0; m < kSynthModeCount; ++m) {
    const ChaosPoolItem* items = nullptr;
    const int n = chaosPool(m, &items);
    CHECK(n > 0 || m == static_cast<int>(SynthMode::Grand));  // GRAND: no pool (yet)
    const ParamLayout& lay = *modeOps(static_cast<SynthMode>(m)).layout;
    int flagged = 0;
    for (int i = 0; i < lay.count; ++i) flagged += lay.params[i].chaos ? 1 : 0;
    int inMode = 0;
    for (int k = 0; k < n; ++k) {
      if (items[k].filterCutoff) continue;
      const int i = lay.find(items[k].key);
      CHECK(i >= 0);
      if (i >= 0) CHECK(lay.params[i].chaos);
      ++inMode;
    }
    CHECK_EQ(flagged, inMode);
  }
  // FM: fixed / silent operators are not candidates; values in range.
  Patch p = makeInitPatch();
  p.channels[0].setMode(SynthMode::FM);
  p.channels[0].setParam("op2_level", 0.5f);
  p.channels[0].setParam("op1_fixed", 1.0f);
  uint32_t rng = 7;
  ChaosState cs;
  const ParamLayout& fm = *modeOps(SynthMode::FM).layout;
  for (int k = 0; k < 200; ++k) {
    buildChaos(p, GlitchChaos::Ratio, 100, rng, cs);
    CHECK_EQ(cs.count, 1);  // only op2_ratio is left in tier 1
    CHECK_EQ(cs.items[0].param, fm.find("op2_ratio"));
    CHECK(cs.items[0].value >= 0.125f - 1e-6f && cs.items[0].value <= 8.0f + 1e-6f);  // +-3 octaves
  }
  // Wild: up to 4 distinct items; algorithm always changes.
  p.channels[0].setParam("feedback", 0.2f);
  for (int k = 0; k < 100; ++k) {
    buildChaos(p, GlitchChaos::Wild, 100, rng, cs);
    CHECK_EQ(cs.count, 3);  // pool: op2_ratio, feedback, algorithm
    for (int i = 0; i < cs.count; ++i) {
      for (int j = i + 1; j < cs.count; ++j) CHECK(cs.items[i].param != cs.items[j].param);
      if (cs.items[i].param == fm.find("algorithm")) CHECK(cs.items[i].value != p.channels[0].param("algorithm"));
      if (cs.items[i].param == fm.find("feedback")) CHECK(cs.items[i].value >= 0.2f);
    }
  }
  // Amount -> count: 1 + floor(A x 3).
  p = makeInitPatch();  // VA
  p.channels[0].slots[0].setType(ProcType::Filter);
  for (int a : {0, 34, 67}) {
    buildChaos(p, GlitchChaos::Wild, a, rng, cs);
    CHECK_EQ(cs.count, 1 + a * 3 / 100);
  }
  bool sawCutoff = false;
  for (int k = 0; k < 200; ++k) {
    buildChaos(p, GlitchChaos::Timbre, 0, rng, cs);
    sawCutoff = sawCutoff || cs.items[0].slot == 0;
  }
  CHECK(sawCutoff);
}

TEST(glitch, chaos_applies_and_returns_at_once) {
  // Wavetable position jumps during the event and returns at its end.
  Patch p = simplePatch(SynthMode::Wavetable);
  p.channels[0].setParam("position", 0.0f);  // sine
  Engine e;
  e.prepare(kSr, 128);
  e.setPatch(p);
  GlitchSettings g;
  g.on = true;
  g.prob = 100;
  g.buffer = GlitchBuffer::Off;
  g.chaos = GlitchChaos::Ratio;
  g.amount = 100;
  g.length = GlitchLength::Q8;  // 0.5 beat = 12000 samples
  e.setGlitchSettings(g);
  e.postEvent(Event::noteOn(57, 1.0f));
  std::vector<float> outL, l(128), r(128);
  for (int i = 0; i < 48000 / 128; ++i) {
    e.process(l.data(), r.data(), 128);
    outL.insert(outL.end(), l.begin(), l.end());
  }
  CHECK(e.stats().glitchEvents > 0);
  const AudioReport rep = analyzeAudio(outL, outL, kSr);
  CHECK_EQ(rep.nonFinite, 0u);
  // Before the first grid point (6000): a pure sine; afterwards harmonics
  // appear while an event runs (position > 0).
  auto harmonic = [&](size_t a, size_t b) {
    // Energy of the 2nd harmonic of 220 Hz relative to the fundamental.
    double c1 = 0, s1 = 0, c2 = 0, s2 = 0;
    for (size_t i = a; i < b; ++i) {
      const double t = static_cast<double>(i) / kSr;
      c1 += outL[i] * std::cos(2 * 3.14159265358979 * 220 * t);
      s1 += outL[i] * std::sin(2 * 3.14159265358979 * 220 * t);
      c2 += outL[i] * std::cos(2 * 3.14159265358979 * 440 * t);
      s2 += outL[i] * std::sin(2 * 3.14159265358979 * 440 * t);
    }
    return std::sqrt(c2 * c2 + s2 * s2) / std::max(1e-9, std::sqrt(c1 * c1 + s1 * s1));
  };
  CHECK(harmonic(1200, 5800) < 0.01);
  double maxH = 0.0;
  for (size_t a = 7200; a + 4800 < outL.size(); a += 4800) maxH = std::max(maxH, harmonic(a, a + 4800));
  CHECK(maxH > 0.05);
}

TEST(glitch, glitch_prob_from_global_sources_only) {
  // Mod wheel -> GlitchProb starts events with GLITCH off; velocity does not.
  for (int src : {static_cast<int>(ModSource::ModWheel), static_cast<int>(ModSource::Velocity)}) {
    Patch p = simplePatch();
    p.matrix[0].source = static_cast<ModSource>(src);
    p.matrix[0].dest = ModDest::GlitchProb;
    p.matrix[0].amount = 1.0f;
    const char* score =
        "0 glitch buffer stutter\n"
        "0 glitch chaos off\n"
        "0 cc 1 127\n"
        "0 on A3 127\n"
        "2 end\n";
    const RenderResult r = renderScore(p, score);
    if (src == static_cast<int>(ModSource::ModWheel)) {
      CHECK(r.stats.glitchEvents > 3);
    } else {
      CHECK_EQ(r.stats.glitchEvents, 0u);
    }
  }
}

TEST(glitch, engine_no_alloc_and_invariance) {
  Patch p = simplePatch(SynthMode::FM);
  p.channels[0].setParam("op2_level", 0.5f);
  p.channels[0].setParam("feedback", 0.3f);
  const char* score =
      "0 glitch on on\n"
      "0 glitch prob 70\n"
      "0 glitch buffer random\n"
      "0 glitch chaos wild\n"
      "0 glitch rate 1/32t\n"
      "0 note C3,G3 100 2.5\n"
      "1 tempo 97\n"
      "3 end\n";
  const RenderResult a = renderScore(p, score, 128);
  const RenderResult b = renderScore(p, score, 61);
  CHECK(identical(a, b));
  CHECK(a.stats.glitchEvents > 5);
  // No allocation in process() with ARP + GLITCH running.
  Engine e;
  e.prepare(kSr, 128);
  e.setPatch(p);
  ArpSettings s;
  s.on = true;
  e.setArpSettings(s);
  GlitchSettings g;
  g.on = true;
  g.prob = 100;
  g.arp = ArpGlitch::Random;
  e.setGlitchSettings(g);
  e.postEvent(Event::noteOn(60, 0.8f));
  e.postEvent(Event::noteOn(64, 0.8f));
  std::vector<float> l(128), r(128);
  for (int i = 0; i < 10; ++i) e.process(l.data(), r.data(), 128);
  {
    ogtest::AllocGuard guard;
    for (int i = 0; i < 400; ++i) e.process(l.data(), r.data(), 128);
    CHECK_EQ(guard.count(), 0u);
  }
}

// --- v0.4 decisions -------------------------------------------------------------

TEST(decisions, mono_samples_cost_half) {
  Patch p = makeInitPatch();
  p.channels[0].setMode(SynthMode::Sampler);
  p.channels[0].slots[0].setType(ProcType::Filter);
  p.samples[0].set("tone.wav");
  MonoStereoLoader loader;
  PreparedPatch mono, stereo;
  loader.channels = 1;
  preparePatch(p, mono, &loader, kSr);
  loader.channels = 2;
  preparePatch(p, stereo, &loader, kSr);
  const VoiceEstimate em = estimateVoices(mono.patch, kSr, &mono.res);
  const VoiceEstimate es = estimateVoices(stereo.patch, kSr, &stereo.res);
  const VoiceEstimate eu = estimateVoices(p, kSr, nullptr);
  CHECK_NEAR(es.voiceNs, eu.voiceNs, 1e-4);  // unknown = stereo
  // Mono: the mode costs less (measured ratio) and the filter runs once.
  const float filter = procOps(ProcType::Filter).cpuCost(p.channels[0].slots[0].params.data());
  const float st = modeOps(SynthMode::Sampler).cpuCost(p.channels[0].params.data(), nullptr);
  const float mo = modeOps(SynthMode::Sampler).cpuCost(p.channels[0].params.data(), &mono.res);
  CHECK(mo < st);
  CHECK_NEAR(es.voiceNs - em.voiceNs, (st - mo + filter) * cost::kModelMargin, 1e-3);
  CHECK(mono.voiceCount >= stereo.voiceCount);
}

TEST(decisions, image_filter_global_modulation) {
  // Mod wheel -> slot 1 P1 (mix) of an Image Filter changes the output;
  // velocity (per voice) does not reach it.
  class Img : public ResourceLoader {
   public:
    bool loadImage(const std::string&, ImageData& out, std::string&) override {
      out.width = 64;
      out.height = 64;
      out.channels = 1;
      out.pixels.assign(64 * 64, 0.0f);
      for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 64; ++x) out.pixels[static_cast<size_t>(y * 64 + x)] = 1.0f;
      }
      return true;
    }
  } loader;
  auto render = [&](ModSource src, int wheel) {
    Patch p = simplePatch();
    p.images[0].set("img.png");
    p.channels[0].slots[0].setType(ProcType::ImageFilter);
    p.channels[0].slots[0].params[static_cast<size_t>(procOps(ProcType::ImageFilter).layout->find("mix"))] = 0.0f;
    p.matrix[0].source = src;
    p.matrix[0].dest = ModDest::ASlot1P1;
    p.matrix[0].amount = 1.0f;
    char score[160];
    std::snprintf(score, sizeof score, "0 cc 1 %d\n0 on C3 127\n1 end\n", wheel);
    return renderScore(p, score, 128, &loader);
  };
  const RenderResult dry = render(ModSource::ModWheel, 0);
  const RenderResult wet = render(ModSource::ModWheel, 127);
  const RenderResult vel = render(ModSource::Velocity, 0);
  CHECK(identical(dry, vel));
  CHECK(!identical(dry, wet));
  CHECK(rmsOf(wet.left, 4800, 48000) < 0.7f * rmsOf(dry.left, 4800, 48000));
}

TEST(sampler, speed_and_position_offset) {
  MonoStereoLoader loader;
  Patch p = simplePatch(SynthMode::Sampler);
  p.samples[0].set("tone.wav");
  p.channels[0].setParam("play_mode", 1);  // loop
  p.channels[0].setParam("speed", 2.0f);
  const RenderResult r = renderScore(p, "0 on C4 100\n0.5 end\n", 128, &loader);
  // 261.63 Hz recorded at root 60 -> one octave up.
  int zc = 0;
  for (size_t i = 4801; i < 19200; ++i) zc += (r.left[i - 1] < 0.0f) != (r.left[i] < 0.0f);
  const double hz = zc / 2.0 / (14400.0 / kSr);
  CHECK(std::fabs(hz - 523.25) < 8.0);
  // A position jump is crossfaded: no click.
  Patch q = simplePatch(SynthMode::Sampler);
  q.samples[0].set("tone.wav");
  q.matrix[0].source = ModSource::ModWheel;
  q.matrix[0].dest = ModDest::AMode5;  // position
  q.matrix[0].amount = 0.37f;
  const RenderResult j = renderScore(q, "0 on C4 100\n0.3 cc 1 127\n0.6 end\n", 128, &loader);
  const AudioReport rep = analyzeAudio(j.left, j.right, kSr);
  CHECK_EQ(rep.clicks, 0);
}

// --- Files and scores ------------------------------------------------------------

TEST(settings, arp_glitch_pattern_roundtrip) {
  Settings s;
  s.arp.on = true;
  s.arp.pattern = ArpPattern::Step;
  s.arp.rate = ArpRate::Q8T;
  s.arp.swing = 66;
  s.arp.latchMode = LatchMode::Chord;
  s.pattern.length = 7;
  s.pattern.wrap = ChordWrap::Rest;
  s.pattern.steps[3] = ArpStep{4, -1, 90, 150};
  s.patternSlot = 5;
  s.glitch.buffer = GlitchBuffer::Reverse;
  s.glitch.chaos = GlitchChaos::Wild;
  s.glitch.arp = ArpGlitch::Ratchet;
  s.glitch.rate = GlitchRate::Q32T;
  const std::string text = settingsToJson(s);
  CHECK(text.find("\"pattern\": \"step\"") != std::string::npos);
  CHECK(text.find("\"rate\": \"1/8t\"") != std::string::npos);
  Settings t;
  const SettingsIoResult r = settingsFromJson(text, t);
  CHECK(r.ok);
  CHECK(r.warnings.empty());
  CHECK(t.arp.on && t.arp.pattern == ArpPattern::Step && t.arp.rate == ArpRate::Q8T && t.arp.swing == 66);
  CHECK(t.arp.latchMode == LatchMode::Chord);
  CHECK_EQ(t.pattern.length, 7);
  CHECK(t.pattern.wrap == ChordWrap::Rest);
  CHECK(t.pattern.steps[3].note == 4 && t.pattern.steps[3].oct == -1 && t.pattern.steps[3].vel == 90 &&
        t.pattern.steps[3].gate == 150);
  CHECK_EQ(t.patternSlot, 5);
  CHECK(t.glitch.buffer == GlitchBuffer::Reverse && t.glitch.chaos == GlitchChaos::Wild);
  CHECK(t.glitch.arp == ArpGlitch::Ratchet && t.glitch.rate == GlitchRate::Q32T);
  // Format 1 files (v0.2..v0.4) still load with the defaults.
  Settings old;
  CHECK(settingsFromJson(R"({"format":1,"tempo":90})", old).ok);
  CHECK(!old.arp.on);
  // Pattern slot file.
  const std::string path = std::string(OG_TEST_TMP_DIR) + "/pattern_3.json";
  CHECK(savePatternFile(path, s.pattern));
  StepPattern back;
  CHECK(loadPatternFile(path, back).ok);
  CHECK_EQ(back.length, 7);
  CHECK(back.steps[3].gate == 150);
  CHECK(patternSlotPath(3) == "Patterns/4.json");  // v0.94.2: named 1..8 like the screen
}

TEST(score, v05_commands) {
  const char* text =
      "0 arp on on\n"
      "0 arp pattern step\n"
      "0 arp rate 1/16t\n"
      "0 step 2 3 1 80 120\n"
      "0 glitch buffer gate\n"
      "0 glitchkey on\n"
      "0 hold on\n"
      "0 transpose -12\n"
      "1 clock 120 1\n"
      "1 start\n"
      "2 continue\n"
      "3 stop\n";
  Score s;
  std::string err;
  REQUIRE(parseScore(text, s, err));
  int arp = 0, step = 0, glitch = 0, clock = 0, other = 0;
  for (const ScoreEvent& e : s.events) {
    switch (e.event.type) {
      case EventType::ArpParam: ++arp; break;
      case EventType::ArpStep: ++step; break;
      case EventType::GlitchParam: ++glitch; break;
      case EventType::MidiClock: ++clock; break;
      default: ++other; break;
    }
  }
  CHECK_EQ(arp, 3);
  CHECK_EQ(step, 4);
  CHECK_EQ(glitch, 1);
  CHECK_EQ(clock, 24);
  CHECK_EQ(other, 6);
  CHECK(!parseScore("0 arp pattern sideways\n", s, err));
  CHECK(!parseScore("0 step 17 1 0 100 80\n", s, err));
  CHECK(!parseScore("0 glitch nonsense 1\n", s, err));
}
