// GRAND: the piano mode, its soundboard on the channel, the voices that end by themselves, and
// the choice of the note to give up when the voices run out. (That it sounds as the prototype
// does is measured by tools/grand_proto, `grand_full engine`.)
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "alloc_guard.h"
#include "core/engine.h"
#include "core/patch.h"
#include "core/prepared_patch.h"
#include "modes/grand.h"
#include "modes/mode.h"
#include "modes/vocoder.h"
#include "patch_card.h"
#include "patch_json.h"
#include "perform/chaos.h"
#include "synth.h"
#include "test.h"

using namespace og;

namespace {

const ParamLayout& layout() { return *modeOps(SynthMode::Grand).layout; }
constexpr const char* kKnobs[grand::kParamCount] = {"bright", "hammer", "decay", "body", "motion", "noise", "width"};

// As assets/patches/grand/grand.json, dry: the amp envelope stays out of the way.
Patch grandPatch() {
  Patch p = makeInitPatch();
  ChannelPatch& c = p.channels[0];
  c.setMode(SynthMode::Grand);
  c.level = 0.8f;
  c.amp.velSens = 0.0f;
  EnvelopeDef& e = c.amp.env;
  e = EnvelopeDef{};
  e.numPoints = 4;
  e.points[0] = EnvPoint{0.0f, 1.0f};
  e.points[1] = EnvPoint{1.0f, 1.0f};
  e.points[2] = EnvPoint{30000.0f, 1.0f};
  e.points[3] = EnvPoint{1.0f, 0.0f};
  e.sustainPoint = 1;
  p.voice.voices = 8;
  p.fx = FxPatch{};
  return p;
}
void setKnob(Patch& p, const char* key, float v) { p.channels[0].params[static_cast<size_t>(layout().find(key))] = v; }

struct Rig {
  Engine e;
  double sr;
  int block;
  std::vector<float> l, r;
  explicit Rig(const Patch& p, double rate = 48000.0, int frames = 128) : sr(rate), block(frames) {
    e.prepare(sr, block);
    e.setPatch(p);
    run(0.02);
    l.clear(), r.clear();
  }
  void run(double seconds) {
    std::vector<float> a(static_cast<size_t>(block)), b(static_cast<size_t>(block));
    for (int n = static_cast<int>(std::lround(seconds * sr)); n > 0; n -= block) {
      const int m = std::min(n, block);
      e.process(a.data(), b.data(), m);
      l.insert(l.end(), a.begin(), a.begin() + m), r.insert(r.end(), b.begin(), b.begin() + m);
    }
  }
  void on(int note, int vel) { e.postEvent(Event::noteOn(note, static_cast<float>(vel) / 127.0f)); }
  void off(int note) { e.postEvent(Event::noteOff(note)); }
  void pedal(bool down) { e.postEvent(Event::make(EventType::Sustain, down ? 1.0f : 0.0f)); }
  size_t at() const { return l.size(); }
  double rms(size_t from, size_t to) const {
    double s = 0.0;
    for (size_t i = from; i < to; ++i) s += 0.5 * (static_cast<double>(l[i]) * l[i] + static_cast<double>(r[i]) * r[i]);
    return std::sqrt(s / static_cast<double>(std::max<size_t>(1, to - from)));
  }
  double peak(size_t from, size_t to) const {
    double s = 0.0;
    for (size_t i = from; i < to; ++i) s = std::max({s, std::fabs(static_cast<double>(l[i])), std::fabs(static_cast<double>(r[i]))});
    return s;
  }
  // The largest bend of the wave (second difference): a jump stands far above the sound around it.
  double kink(size_t from, size_t to) const {
    double s = 0.0;
    for (size_t i = std::max<size_t>(from, 2); i < to; ++i)
      for (const std::vector<float>* x : {&l, &r}) s = std::max(s, std::fabs(static_cast<double>((*x)[i]) - 2.0 * (*x)[i - 1] + (*x)[i - 2]));
    return s;
  }
  bool finite() const {
    for (size_t i = 0; i < l.size(); ++i)
      if (!std::isfinite(l[i]) || !std::isfinite(r[i])) return false;
    return e.stats().nonFiniteSamples == 0;
  }
};
double db(double x) { return 20.0 * std::log10(std::max(x, 1e-12)); }

// The frequency near `hz` where x is loudest (Goertzel over a Hann window).
double pitchNear(const std::vector<float>& x, size_t from, size_t n, double hz, double sr) {
  double best = 0.0, at = hz;
  for (double c = -60.0; c <= 60.0; c += 1.0) {
    const double f = hz * std::exp2(c / 1200.0), w = 2.0 * kPi * f / sr;
    double re = 0.0, im = 0.0;
    for (size_t i = 0; i < n; ++i) {
      const double h = 0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i) / static_cast<double>(n));
      re += h * x[from + i] * std::cos(w * static_cast<double>(i)), im += h * x[from + i] * std::sin(w * static_cast<double>(i));
    }
    if (re * re + im * im > best) best = re * re + im * im, at = f;
  }
  return at;
}

// A partial stands at `hz` in the last third of a second: 6 dB above half a semitone beside it.
bool stands(const Rig& g, double hz) {
  double here = 0.0, beside = 0.0;
  for (double c : {0.0, 0.5, -0.5}) {
    const double w = 2.0 * kPi * hz * std::exp2(c / 12.0) / g.sr;
    double re = 0.0, im = 0.0;
    for (size_t i = 0; i < 16384; ++i) {
      const double h = 0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i) / 16384.0);
      re += h * g.l[g.at() - 16384 + i] * std::cos(w * static_cast<double>(i)), im += h * g.l[g.at() - 16384 + i] * std::sin(w * static_cast<double>(i));
    }
    (c == 0.0 ? here : beside) = std::max(c == 0.0 ? here : beside, re * re + im * im);
  }
  return here > 4.0 * beside;
}

void morphTo(Engine& e, const Patch& p, float ms) {
  auto* pp = new PreparedPatch();
  preparePatch(p, *pp, nullptr, e.sampleRate());
  pp->morphMs = ms;
  e.setPrepared(pp);
}

}  // namespace

TEST(grand, registered_with_neutral_defaults) {
  CHECK_EQ(static_cast<int>(SynthMode::Grand), 13);
  SynthMode m = SynthMode::VA;
  CHECK(synthModeFromName("grand", m) && m == SynthMode::Grand);
  REQUIRE(layout().count == grand::kParamCount);
  for (int i = 0; i < grand::kParamCount; ++i) {
    const ParamDesc& d = layout().params[i];
    CHECK(std::strcmp(d.key, kKnobs[i]) == 0);
    CHECK(d.min == 0.0f && d.max == 1.0f && d.def == 0.5f && d.kind == ParamKind::Float);
    CHECK_EQ(static_cast<int>(layout().targets[static_cast<size_t>(i)]), i);
  }
  CHECK(std::strcmp(ui::modeShortName(SynthMode::Grand), "GRAND") == 0);
  const ChaosPoolItem* items = nullptr;
  CHECK_EQ(chaosPool(static_cast<int>(SynthMode::Grand), &items), 0);
  // What the engine asks of a mode is there for this one and for no other.
  for (int i = 0; i < kSynthModeCount; ++i) {
    const ModeOps& o = modeOps(static_cast<SynthMode>(i));
    const bool is = i == static_cast<int>(SynthMode::Grand);
    CHECK((o.finished != nullptr) == is && (o.renderSend != nullptr) == is && (o.loudness != nullptr) == is);
  }
}

TEST(grand, the_block_size_changes_nothing) {
  Patch p = grandPatch();
  setKnob(p, "bright", 0.7f), setKnob(p, "body", 0.8f), setKnob(p, "width", 0.9f);
  p.channels[0].slots[0].setType(ProcType::Filter);
  std::vector<std::vector<float>> out;
  for (int block : {128, 37, 64, 256}) {
    Rig g(grandPatch(), 48000.0, block);
    auto at = [&](const Event& ev, uint32_t frame) {  // within the next call
      Event x = ev;
      x.frame = frame;
      g.e.postEvent(x);
    };
    // The same sample for every block size: a call of 9472 = 128 x 74 = 37 x 256 = 64 x 148 = 256 x 37.
    std::vector<float> a(9472), b(9472);
    for (int turn = 0; turn < 8; ++turn) {
      if (turn == 0) at(Event::noteOn(33, 0.9f), 0), at(Event::noteOn(64, 0.7f), 501), at(Event::noteOn(90, 0.7f), 4999);
      if (turn == 2) at(Event::noteOff(64), 77), at(Event::noteOn(65, 0.5f), 300);
      if (turn == 4) at(Event::make(EventType::PitchBend, 0.6f), 1234), at(Event::noteOff(33), 4000);
      g.e.process(a.data(), b.data(), 9472);
      g.l.insert(g.l.end(), a.begin(), a.end()), g.l.insert(g.l.end(), b.begin(), b.end());
    }
    out.push_back(g.l);
  }
  for (size_t i = 1; i < out.size(); ++i) CHECK(out[i] == out[0]);
  Rig x(p, 48000.0, 128), y(p, 48000.0, 64);  // with a slot and the knobs away from the middle
  for (Rig* g : {&x, &y}) g->on(45, 100), g->on(72, 80), g->run(1.024);
  CHECK(x.l == y.l && x.r == y.r);
  CHECK(x.rms(0, x.at()) > 1e-3);
}

TEST(grand, stays_in_its_memory_and_allocates_nothing) {
  const ModeOps& ops = modeOps(SynthMode::Grand);
  const size_t need = ops.workFloats(48000.0);
  for (int c = 0; c < 4; ++c) {  // the memory may start anywhere
    std::vector<float> work(need + 64, 123.0f);
    auto st = std::make_unique<ModeVoiceState>();
    st->work = work.data() + 32 + c;
    st->workSize = need;
    float params[kMaxModeParams];
    layout().defaults(params, kMaxModeParams);
    PatchResources res;
    ModeContext ctx;
    ctx.params = params, ctx.res = &res;
    float l[32], r[32], s[32];
    ogtest::AllocGuard guard;
    for (int note : {21, 30, 45, 61, 69, 70, 108}) {
      ctx.note = note, ctx.pitch = ctx.keyPitch = note, ctx.velocity = 0.9f, ctx.held = true, ctx.legato = note == 45;
      ops.noteOn(*st, ctx);
      ctx.legato = false;
      for (int i = 0; i < 600; ++i) {
        ctx.held = i < 400;
        ctx.pitch = note + 0.01 * i;
        ops.control(*st, ctx);
        ops.renderSend(*st, res, l, r, s, 32);
      }
    }
    CHECK_EQ(guard.count(), static_cast<size_t>(0));
    bool clean = true;
    for (size_t i = 0; i < static_cast<size_t>(32 + c); ++i) clean = clean && work[i] == 123.0f;
    for (size_t i = need + 32 + static_cast<size_t>(c); i < work.size(); ++i) clean = clean && work[i] == 123.0f;
    CHECK(clean);
  }
  Rig g(grandPatch());
  g.on(40, 100), g.on(64, 100), g.on(88, 100);
  std::vector<float> a(128), b(128);
  size_t count = 1;
  {
    ogtest::AllocGuard guard;
    for (int i = 0; i < 400; ++i) g.e.process(a.data(), b.data(), 128);
    count = guard.count();
  }
  CHECK_EQ(count, static_cast<size_t>(0));
}

TEST(grand, a_note_that_has_died_away_frees_its_voice) {
  Rig g(grandPatch());
  g.pedal(true);
  for (int n : {96, 100, 103, 108}) g.on(n, 90);
  g.run(0.1);
  CHECK_EQ(g.e.activeVoices(), 4);
  g.run(9.0);  // held all along
  CHECK(g.e.activeVoices() <= 1);
  g.on(24, 100);
  g.run(4.0);
  CHECK(g.e.activeVoices() >= 1);  // the bass sounds on
  CHECK(g.finite());
  // Another mode's voice stays with its envelope as before.
  Rig v(makeInitPatch());
  v.on(60, 100);
  v.run(9.0);
  CHECK_EQ(v.e.activeVoices(), 1);
}

TEST(grand, the_damper) {
  Rig g(grandPatch());
  g.on(45, 100);
  g.run(0.5);
  const size_t a = g.at();
  g.off(45);
  g.run(1.0);
  CHECK(db(g.rms(g.at() - 4800, g.at())) < db(g.rms(a - 4800, a)) - 40.0);
  // The pedal holds it.
  Rig h(grandPatch());
  h.pedal(true);
  h.on(45, 100);
  h.run(0.5);
  h.off(45);
  h.run(1.0);
  CHECK(db(h.rms(h.at() - 4800, h.at())) > db(h.rms(a - 4800, a)) - 15.0);
  // A very short note still strikes.
  for (int n : {40, 64, 90}) {
    Rig s(grandPatch());
    s.e.postEvent(Event::noteOn(n, 0.8f, 3)), s.e.postEvent(Event::noteOff(n, 20));
    s.run(0.2);
    CHECK(s.peak(0, s.at()) > 0.01);
  }
}

TEST(grand, the_quietest_note_is_given_up) {
  Rig g(grandPatch());
  g.pedal(true);
  g.on(28, 115), g.run(0.3), g.off(28);
  g.on(35, 100), g.run(0.3), g.off(35);
  int most = 0;
  for (int i = 0; i < 40; ++i) {  // a fast treble over the bass
    const int n = 72 + (i * 5) % 24;
    g.on(n, 70), g.run(0.05), g.off(n), g.run(0.03);
    most = std::max(most, g.e.activeVoices());
  }
  CHECK(g.finite());
  CHECK(most <= grand::kMaxVoices + 2);
  CHECK(g.e.stats().fades > 5);
  CHECK(g.e.stats().fadeDb < -10.0f);
  // The bass is still there: its first partials stand in the spectrum as without the treble.
  Rig b(grandPatch());
  b.pedal(true);
  b.on(28, 115), b.run(0.3), b.off(28), b.on(35, 100), b.run(0.3), b.off(35), b.run(3.2);
  auto part = [](const Rig& x, double hz) {
    double re = 0, im = 0;
    for (size_t i = x.at() - 24000, k = 0; k < 24000; ++i, ++k) {
      const double h = 0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(k) / 24000.0), w = 2.0 * kPi * hz / 48000.0 * static_cast<double>(k);
      re += h * x.l[i] * std::cos(w), im += h * x.l[i] * std::sin(w);
    }
    return db(std::sqrt(re * re + im * im));
  };
  const double f0 = 440.0 * std::exp2((28 - 69) / 12.0);
  CHECK(std::fabs(part(g, 3.0 * f0) - part(b, 3.0 * f0)) < 1.0);
}

TEST(grand, a_chord_of_more_notes_than_voices_keeps_its_bass) {
  Patch p = grandPatch();
  p.voice.voices = 4;
  const int notes[6] = {36, 52, 55, 60, 64, 67}, vel[6] = {60, 80, 50, 80, 40, 100};
  Rig g(p), h(p);
  for (int i = 0; i < 6; ++i) g.on(notes[i], vel[i]);
  for (int i : {0, 1, 3, 5}) h.on(notes[i], vel[i]);
  for (Rig* r : {&g, &h}) r->run(1.0);
  CHECK_EQ(g.e.activeVoices(), 4);
  CHECK_EQ(static_cast<int>(g.e.stats().fades), 2);
  // The weakest two went; what is left is the chord without them. (Their hammer noise is not the same.)
  double d = 0.0, s = 0.0;
  for (size_t i = 24000; i < g.at(); ++i) d += (g.l[i] - h.l[i]) * (g.l[i] - h.l[i]), s += h.l[i] * h.l[i];
  CHECK(d < 0.05 * s);
}

TEST(grand, a_chord_too_large_right_after_another_keeps_its_bass) {
  // All voices taken, then ten notes in one moment: most of them wait for a voice. The two that
  // do not fit are the weakest, whether they wait or not; the lowest key stays.
  for (int bass : {0, 9}) {  // struck first or last
    Rig g(grandPatch());
    for (int n : {60, 62, 64, 65, 67, 69, 71, 72}) g.on(n, 90);
    g.run(0.5);
    for (int n : {60, 62, 64, 65, 67, 69, 71, 72}) g.off(n);
    g.run(0.02);
    const int notes[9] = {43, 48, 55, 59, 62, 67, 70, 74, 79};
    for (int i = 0; i < 10; ++i) {
      if (i == bass) g.on(36, 60);
      if (i < 9) g.on(notes[i], i == 3 || i == 5 ? 30 : 90);
    }
    g.run(0.6);
    CHECK_EQ(g.e.activeVoices(), 8);
    CHECK(stands(g, 5.0 * 440.0 * std::exp2((36 - 69) / 12.0)));  // no other key has a partial there
    CHECK(!stands(g, 440.0 * std::exp2((59 - 69) / 12.0)) && !stands(g, 440.0 * std::exp2((67 - 69) / 12.0) * 5.0));
    CHECK(stands(g, 440.0 * std::exp2((62 - 69) / 12.0)) && stands(g, 440.0 * std::exp2((79 - 69) / 12.0)));
  }
}

TEST(grand, a_full_chord_right_after_another_loses_no_note) {
  // Eight notes held, then eight others in the same moment: two find a free voice, the others
  // wait 3 ms for one. Every one of them must sound.
  for (int gap : {0, 1, 5}) {
    Rig g(grandPatch());
    g.pedal(true);
    for (int n : {36, 43, 48, 52, 55, 60, 64, 67}) g.on(n, 90);
    g.run(0.5);
    const int now[8] = {38, 45, 50, 53, 57, 62, 65, 69};
    for (int n : now) {
      g.on(n, 90);
      if (gap) g.run(0.001 * gap);
    }
    g.run(0.1);
    CHECK_EQ(g.e.activeVoices(), 8);
    // Only the second chord is left: letting its keys go under no pedal silences everything, and
    // each of its notes has its fundamental or second partial in the spectrum.
    g.run(0.4);
    for (int n : now) {
      if (!stands(g, 880.0 * std::exp2((n - 69) / 12.0))) ogtest::fail(__FILE__, __LINE__, "key " + std::to_string(n) + " is missing (gap " + std::to_string(gap) + " ms)");
    }
  }
}

TEST(grand, the_same_key_again) {
  Rig g(grandPatch());
  g.pedal(true);
  int most = 0;
  for (int i = 0; i < 30; ++i) {
    g.on(60, 90), g.run(0.06), g.off(60), g.run(0.06);
    most = std::max(most, g.e.activeVoices());
  }
  CHECK(most <= 8);
  const double early = g.peak(0, 24000), late = g.peak(g.at() - 24000, g.at());
  CHECK(late < 2.0 * early);  // the strikes do not pile up
  CHECK_EQ(static_cast<int>(g.e.stats().steals), 0);
  CHECK(g.finite());
  // Mono: the string is struck again under the fading old sound, without a jump.
  Patch m = grandPatch();
  m.voice.voices = 1;
  m.voice.monoMode = MonoMode::Retrigger;
  Rig h(m);
  h.on(40, 110), h.run(0.4);
  const double before = h.kink(h.at() - 9600, h.at()), first = h.kink(0, 9600);
  h.on(42, 30), h.run(0.2);
  CHECK(h.kink(h.at() - 9600, h.at()) < std::max(before, first) * 1.1);
  CHECK(h.finite());
}

// Every knob at both ends and in between, alone and in the worst corners.
TEST(grand, no_knob_makes_it_loud_or_unstable) {
  struct K {
    int note, vel;
  };
  const std::vector<K> notes = {{21, 127}, {33, 64}, {45, 127}, {61, 127}, {69, 20}, {84, 127}, {108, 127}};
  for (const K& k : notes) {
    auto play = [&](const Patch& p, double& peak, double& rms, double& end, bool& ok) {
      Rig g(p);
      g.on(k.note, k.vel);
      g.run(0.6);
      g.off(k.note);
      g.run(0.9);
      peak = g.peak(0, g.at()), rms = g.rms(0, 24000), end = g.rms(g.at() - 4800, g.at()), ok = g.finite();
    };
    double peak0, rms0, end0, peak, rms, end;
    bool ok;
    play(grandPatch(), peak0, rms0, end0, ok);
    CHECK(ok && peak0 > 1e-3);
    auto check = [&](const Patch& p, const std::string& what) {
      play(p, peak, rms, end, ok);
      const std::string at = what + " key " + std::to_string(k.note) + " strength " + std::to_string(k.vel);
      if (!ok) ogtest::fail(__FILE__, __LINE__, at + ": not finite");
      if (db(peak) > db(peak0) + 9.0 || db(rms) > db(rms0) + 9.0)
        ogtest::fail(__FILE__, __LINE__, at + ": louder by " + std::to_string(db(peak) - db(peak0)) + " dB (peak), " + std::to_string(db(rms) - db(rms0)) + " dB");
      if (end > 0.12 * peak0) ogtest::fail(__FILE__, __LINE__, at + ": does not end");
    };
    for (const char* key : kKnobs)
      for (float v : {0.0f, 0.25f, 0.75f, 1.0f}) {
        Patch p = grandPatch();
        setKnob(p, key, v);
        check(p, std::string(key) + " " + std::to_string(v));
      }
    Patch p = grandPatch();
    for (const char* key : kKnobs) setKnob(p, key, 0.0f);
    check(p, "all 0");
  }
}

TEST(grand, all_knobs_up_stays_finite_and_ends) {
  Patch p = grandPatch();
  for (const char* key : kKnobs) setKnob(p, key, 1.0f);
  for (int n : {21, 45, 69, 108}) {
    Rig g(p);
    g.on(n, 127), g.run(1.0), g.off(n), g.run(1.0);
    CHECK(g.finite());
    CHECK(g.peak(0, g.at()) <= 1.0);
    CHECK(g.rms(g.at() - 4800, g.at()) < 0.1 * g.rms(0, 24000));
  }
}

TEST(grand, turning_a_knob_on_a_held_note_makes_no_click) {
  // Not rougher at any moment than the same note with the knob left alone in one of the positions.
  const auto turn = [](Rig& g, int k, float v) {
    Event ev = Event::make(EventType::ParamSet, v, 0, paramSetTarget(0, -1));
    ev.note = static_cast<uint8_t>(k);
    g.e.postEvent(ev);
  };
  for (int note : {36, 60, 84}) {
    for (int k = 0; k < grand::kParamCount; ++k) {
      double still = 0.0, turned = 0.0;
      for (float v : {0.0f, 0.5f, 1.0f, -1.0f}) {
        Rig g(grandPatch());
        g.on(note, 90);
        g.run(0.3);
        if (v >= 0.0f) turn(g, k, v);
        g.run(0.2);
        const size_t a = g.at();
        for (float x : {1.0f, 0.0f, 1.0f, 0.5f}) {
          if (v < 0.0f) turn(g, k, x);
          g.run(0.1);
        }
        (v < 0.0f ? turned : still) = std::max(v < 0.0f ? turned : still, g.kink(a, g.at()));
        CHECK(g.finite());
      }
      if (turned > still * 1.05)
        ogtest::fail(__FILE__, __LINE__, std::string(kKnobs[k]) + " key " + std::to_string(note) + ": " + std::to_string(turned) + " against " + std::to_string(still));
    }
  }
}

TEST(grand, at_44100) {
  for (int n : {24, 45, 69, 93}) {
    Rig a(grandPatch(), 48000.0), b(grandPatch(), 44100.0);
    a.on(n, 90), b.on(n, 90);
    a.run(1.0), b.run(1.0);
    CHECK_NEAR(db(a.rms(0, a.at())), db(b.rms(0, b.at())), 0.5);
    CHECK_NEAR(db(a.rms(a.at() / 2, a.at())), db(b.rms(b.at() / 2, b.at())), 0.8);
    const double hz = 440.0 * std::exp2((n - 69) / 12.0) * (n < 40 ? 3.0 : 1.0);
    const double fa = pitchNear(a.l, 9600, 24000, hz, 48000.0), fb = pitchNear(b.l, 8820, 22050, hz, 44100.0);
    CHECK_NEAR(1200.0 * std::log2(fa / fb), 0.0, 2.5);
    CHECK(b.finite());
  }
}

TEST(grand, bend_and_keys_beyond_the_piano) {
  Rig g(grandPatch());
  g.on(57, 90), g.run(0.3);
  const size_t a = g.at();
  g.e.postEvent(Event::make(EventType::PitchBend, 1.0f));
  g.run(0.8);
  const double up = pitchNear(g.l, a + 4800, 24000, 220.0 * std::exp2(2.0 / 12.0), 48000.0), at = pitchNear(g.l, 2400, 9600, 220.0, 48000.0);
  CHECK_NEAR(1200.0 * std::log2(up / at), 200.0, 8.0);
  CHECK(g.kink(a, g.at()) < g.kink(0, a));
  // The highest keys bent far up, and back.
  PerformSettings ps;
  ps.bendRange = 24.0f;
  for (int n : {21, 100, 108, 127}) {
    Rig h(grandPatch());
    h.e.setPerformSettings(ps);
    h.on(n, 127), h.run(0.05);
    const double before = h.peak(0, h.at());
    for (float b : {1.0f, -1.0f, 1.0f, 0.0f}) h.e.postEvent(Event::make(EventType::PitchBend, b)), h.run(0.1);
    CHECK(h.finite());
    CHECK(h.peak(2400, h.at()) < 1.5 * before + 1e-3);
  }
  // Outside A0 .. C8: the last key moved in pitch.
  for (int n : {0, 12, 20, 109, 112, 127}) {
    Rig h(grandPatch());
    h.on(n, 100), h.run(0.5);
    CHECK(h.finite());
    CHECK(h.peak(0, h.at()) > 1e-3 && h.peak(0, h.at()) < 1.0);
  }
  Rig h(grandPatch());
  h.on(110, 100), h.run(0.3);
  const double c8 = 440.0 * std::exp2((110 - 69) / 12.0);
  CHECK_NEAR(1200.0 * std::log2(pitchNear(h.l, 1200, 9600, c8, 48000.0) / c8), 0.0, 12.0);
}

// Everything at once, by chance: notes in and out of the range, the pedal, the bend, every knob
// turned while LFOs move all of them, at both rates and with short and long calls.
TEST(grand, played_wildly) {
  for (uint32_t seed = 1; seed <= 12; ++seed) {
    uint32_t x = seed * 2654435761u;
    const auto rnd = [&x](int n) {
      x ^= x << 13, x ^= x >> 17, x ^= x << 5;
      return static_cast<int>(x % static_cast<uint32_t>(n));
    };
    Patch p = grandPatch();
    p.voice.voices = 1 + rnd(16);
    if (seed % 4 == 0) p.voice.monoMode = MonoMode::Legato, p.voice.voices = 1;
    for (int i = 0; i < 4; ++i) p.lfos[static_cast<size_t>(i)].rateHz = 0.3f + 3.0f * static_cast<float>(i);
    for (int i = 0; i < grand::kParamCount; ++i) {
      ModSlot& m = p.matrix[static_cast<size_t>(i)];
      m.source = static_cast<ModSource>(static_cast<int>(ModSource::Lfo1) + i % 4);
      m.dest = static_cast<ModDest>(static_cast<int>(ModDest::AMode1) + i);
      m.amount = 1.0f;
    }
    if (seed % 3 == 0) p.channels[0].slots[0].setType(ProcType::Filter);
    PerformSettings ps;
    ps.bendRange = 12.0f;
    Rig g(p, seed % 2 ? 48000.0 : 44100.0, seed % 3 ? 128 : 37);
    g.e.setPerformSettings(ps);
    for (int i = 0; i < 60; ++i) {
      const int what = rnd(10);
      if (what < 5) g.on(rnd(128), 1 + rnd(127));
      else if (what < 7) g.off(rnd(128));
      else if (what == 7) g.pedal(rnd(2) != 0);
      else if (what == 8) g.e.postEvent(Event::make(EventType::PitchBend, static_cast<float>(rnd(201) - 100) * 0.01f));
      else {
        Event ev = Event::make(EventType::ParamSet, static_cast<float>(rnd(101)) * 0.01f, 0, paramSetTarget(0, -1));
        ev.note = static_cast<uint8_t>(rnd(grand::kParamCount));
        g.e.postEvent(ev);
      }
      g.run(0.001 * (1 + rnd(40)));
    }
    CHECK(g.finite());
    CHECK(g.peak(0, g.at()) <= 1.0);
    g.pedal(false);
    for (int n = 0; n < 128; ++n) g.off(n), n % 16 == 15 ? g.run(0.001) : void();
    g.run(2.5);
    if (g.peak(g.at() - 4800, g.at()) > 0.01) ogtest::fail(__FILE__, __LINE__, "seed " + std::to_string(seed) + " does not end: " + std::to_string(g.peak(g.at() - 4800, g.at())));
  }
}

TEST(grand, saved_read_and_on_a_card) {
  Patch p = grandPatch();
  for (int i = 0; i < grand::kParamCount; ++i) setKnob(p, kKnobs[i], 0.05f + 0.125f * static_cast<float>(i));
  Patch q;
  REQUIRE(patchFromJson(patchToJson(p), q).ok);
  CHECK(patchToJson(q) == patchToJson(p));
  CHECK(q.channels[0].mode == SynthMode::Grand);
  for (int i = 0; i < grand::kParamCount; ++i) CHECK_NEAR(q.channels[0].param(kKnobs[i]), 0.05f + 0.125f * static_cast<float>(i), 1e-6);
  const std::string compact = patchToCompactJson(p);
  Patch c;
  REQUIRE(patchFromCompactJson(compact, kCardFormat, c).ok);
  CHECK(patchToJson(c) == patchToJson(p));
  Patch file;
  REQUIRE(loadPatchFile(std::string(OG_SOURCE_DIR) + "/assets/patches/grand/grand.json", file).ok);
  CHECK(file.channels[0].mode == SynthMode::Grand);
  CHECK_EQ(effectiveVoiceCount(file, 48000.0, nullptr), grand::kMaxVoices);
  file.voice.voices = 16;
  CHECK_EQ(effectiveVoiceCount(file, 48000.0, nullptr), grand::kMaxVoices);
}

TEST(grand, with_the_rest_of_the_engine) {
  // A slot in stereo, LEVEL 0 and MUTE, a VOCODER that listens, another channel beside it.
  Patch p = grandPatch();
  p.channels[0].slots[0].setType(ProcType::Filter);
  p.channels[0].slots[1].setType(ProcType::Comb);
  Rig f(p);
  f.on(50, 100), f.run(0.5);
  CHECK(f.finite());
  CHECK(f.rms(0, f.at()) > 1e-3);
  double side = 0.0;
  for (size_t i = 0; i < f.at(); ++i) side = std::max(side, std::fabs(static_cast<double>(f.l[i]) - f.r[i]));
  CHECK(side > 1e-3);  // still in stereo
  Patch q = grandPatch();
  q.channels[0].mute = true;
  Rig m(q);
  m.on(50, 100), m.run(0.3);
  CHECK(m.peak(0, m.at()) < 1e-6);
  q.channels[1].enabled = true;
  q.channels[1].setMode(SynthMode::Vocoder);
  q.channels[1].params[static_cast<size_t>(vocoder::sourceParam())] = static_cast<float>(vocoder::kChA);
  q.channels[1].params[static_cast<size_t>(vocoder::gateParam())] = modeOps(SynthMode::Vocoder).layout->params[vocoder::gateParam()].min;
  Rig v(q);
  v.on(50, 100), v.run(0.5);
  CHECK(v.finite());
  CHECK(v.rms(0, v.at()) > 1e-4);  // GRAND is muted: what sounds is the VOCODER hearing it
  // PANIC stops the board too.
  Rig s(grandPatch());
  s.on(33, 120), s.run(0.5);
  s.e.postEvent(Event::make(EventType::AllSoundOff, 0.0f));
  s.run(0.1);
  CHECK(s.peak(s.at() - 2400, s.at()) < 1e-5);
}

TEST(grand, patch_morphs) {
  const Patch a = grandPatch();
  Patch va = makeInitPatch();
  va.channels[0].level = 0.5f;
  Patch other = grandPatch();
  other.channels[0].level = 0.7f;
  setKnob(other, "bright", 0.9f), setKnob(other, "width", 0.0f);
  Patch slot = other;
  slot.channels[0].slots[0].setType(ProcType::Filter);
  for (const Patch* to : std::vector<const Patch*>{&va, &other, &slot}) {
    Rig g(a);
    g.on(40, 110), g.on(66, 90);
    g.run(0.4);
    const size_t at = g.at();
    const double strike = g.kink(0, 9600);
    morphTo(g.e, *to, 300.0f);
    g.run(0.5);
    if (g.kink(at, g.at()) >= strike) ogtest::fail(__FILE__, __LINE__, std::string(to == &va ? "to VA" : to == &other ? "to GRAND" : "to GRAND with a slot") + ": " + std::to_string(g.kink(at, g.at())) + " against " + std::to_string(strike));
    CHECK(g.finite());
    if (to == &va) CHECK(g.peak(g.at() - 4800, g.at()) < 1e-3);
    g.on(60, 100), g.run(0.1);
    CHECK(g.peak(g.at() - 4000, g.at()) > 1e-3);
    morphTo(g.e, a, 100.0f);
    g.run(0.2);
    g.on(52, 100), g.run(0.3);
    CHECK(g.finite());
    CHECK(g.peak(g.at() - 4800, g.at()) > 1e-3);
  }
}

// The sound on its own thread while another one plays, turns the knobs, gives new patches (at
// once and by a morph) and reads the numbers (for ThreadSanitizer).
TEST(grand, edited_from_another_thread) {
  Engine e;
  e.prepare(48000.0);
  e.setPatch(grandPatch());
  std::atomic<bool> stop{false};
  bool finite = true;
  std::thread sound([&] {
    std::vector<float> l(128), r(128);
    while (!stop.load(std::memory_order_relaxed)) {
      e.process(l.data(), r.data(), 128);
      for (int i = 0; i < 128; ++i) finite = finite && std::isfinite(l[static_cast<size_t>(i)]) && std::isfinite(r[static_cast<size_t>(i)]);
      std::this_thread::sleep_for(std::chrono::microseconds(50));
    }
  });
  Patch slot = grandPatch();
  slot.channels[0].slots[0].setType(ProcType::Filter);
  const Patch some[3] = {slot, makeInitPatch(), grandPatch()};
  uint32_t faded = 0;
  for (int i = 0; i < 300; ++i) {
    e.postEvent(Event::noteOn(30 + (i * 7) % 70, 0.7f));
    Event ev = Event::make(EventType::ParamSet, static_cast<float>(i % 11) * 0.1f, 0, paramSetTarget(0, -1));
    ev.note = static_cast<uint8_t>(i % grand::kParamCount);
    e.postEvent(ev);
    if (i % 25 == 24) i % 50 == 49 ? static_cast<void>(e.setPatch(some[(i / 25) % 3])) : morphTo(e, some[(i / 25) % 3], 20.0f);
    faded = std::max(faded, e.stats().fades);
    e.collectGarbage();
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  stop = true;
  sound.join();
  CHECK(finite);
  CHECK(faded > 0);
}
