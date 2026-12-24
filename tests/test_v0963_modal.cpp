// v0.96.3 (SPEC 6.13, 19 #88): the MODAL mode (exciters, resonances,
// stability, level), its Chaos pool, its screen.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "app.h"
#include "core/cpu_cost.h"
#include "core/dsp_util.h"
#include "core/engine.h"
#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "mod.h"
#include "modes/modal.h"
#include "modes/mode.h"
#include "perform/chaos.h"
#include "synth.h"
#include "test.h"

using namespace og;
using og::ui::Key;

namespace {

constexpr double kSr = 48000.0;

ChannelPatch modalChannel() {
  ChannelPatch ch;
  ch.enabled = true;
  ch.setMode(SynthMode::Modal);
  return ch;
}
void set(ChannelPatch& ch, const char* key, float v) {
  const int i = modeOps(ch.mode).layout->find(key);
  REQUIRE(i >= 0);
  ch.params[static_cast<size_t>(i)] = v;
}

// The mode alone: control every 32 samples, rendered in chunks.
struct Runner {
  ModeVoiceState st;
  ModeContext ctx;
  PatchResources empty;
  ChannelPatch ch;
  std::vector<float> l, r;
  bool stereo = false;
  int chunk = 32;
  explicit Runner(const ChannelPatch& c, double pitch = 69.0) : ch(c) {
    initDspTables();
    static const float kOnes[16] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
    ctx.sampleRate = kSr;
    ctx.note = static_cast<int>(pitch);
    ctx.pitch = pitch;
    ctx.params = ch.params.data();
    ctx.env = kOnes;
    ctx.res = &empty;
    ctx.seed = 99;
  }
  Runner(const Runner&) = delete;
  void strike(float velocity = 1.0f, bool again = false) {
    ctx.velocity = velocity;
    ctx.legato = again;
    ctx.held = true;
    modeOps(ch.mode).noteOn(st, ctx);
  }
  void run(int n) {
    const ModeOps& ops = modeOps(ch.mode);
    const size_t at = l.size();
    l.resize(at + static_cast<size_t>(n), 0.0f);
    r.resize(at + static_cast<size_t>(n), 0.0f);
    for (int i = 0; i < n; i += 32) {
      const int m = std::min(32, n - i);
      ops.control(st, ctx);
      for (int j = 0; j < m; j += chunk)
        stereo = ops.render(st, empty, l.data() + at + i + j, r.data() + at + i + j, std::min(chunk, m - j));
    }
  }
};

double rms(const std::vector<float>& x, size_t from, size_t to) {
  double a = 0.0;
  for (size_t i = from; i < to; ++i) a += static_cast<double>(x[i]) * x[i];
  return std::sqrt(a / static_cast<double>(to - from));
}
float peak(const std::vector<float>& x, size_t from = 0) {
  float p = 0.0f;
  for (size_t i = from; i < x.size(); ++i) p = std::max(p, std::fabs(x[i]));
  return p;
}
bool finite(const std::vector<float>& x) {
  for (float v : x)
    if (!std::isfinite(v)) return false;
  return true;
}
// The level of the component at `hz` (a windowed probe over x[from, to)).
double probe(const std::vector<float>& x, double hz, size_t from, size_t to) {
  double re = 0.0, im = 0.0, ws = 0.0;
  const double n = static_cast<double>(to - from);
  for (size_t i = from; i < to; ++i) {
    const double w = 0.5 - 0.5 * std::cos(kTwoPi * static_cast<double>(i - from) / n);
    const double ph = kTwoPi * hz * static_cast<double>(i) / kSr;
    re += w * x[i] * std::cos(ph);
    im += w * x[i] * std::sin(ph);
    ws += w;
  }
  return 2.0 * std::sqrt(re * re + im * im) / ws;
}

}  // namespace

TEST(modal, registered_with_its_targets) {
  CHECK_EQ(static_cast<int>(SynthMode::Modal), 11);
  const ModeOps& ops = modeOps(SynthMode::Modal);
  CHECK(std::strcmp(ops.name, "modal") == 0 && ops.implemented);
  const ParamLayout& l = *ops.layout;
  CHECK_EQ(l.count, 12);
  const char* const t[8] = {"structure", "bright", "damp", "position", "hardness", "decay_ms", "exc_level", "bow_pressure"};
  for (int k = 0; k < 8; ++k) CHECK_EQ(l.targets[static_cast<size_t>(k)], l.find(t[k]));
  SynthMode m;
  CHECK(synthModeFromName("modal", m) && m == SynthMode::Modal);
}

TEST(modal, pitch_and_ratios) {
  // The lowest resonance is the key (A4 = 440 Hz); the bar's second one is
  // at 2.756 times; the bell's pitch is its prime, the hum an octave below.
  ChannelPatch ch = modalChannel();
  set(ch, "material", 0.0f);  // STRING
  set(ch, "decay_ms", 4000.0f);
  set(ch, "damp", 0.0f);
  set(ch, "bright", 1.0f);
  {
    Runner a(ch);
    a.strike();
    a.run(24000);
    const double at = probe(a.l, 440.0, 4800, 24000);
    CHECK(at > 0.01);
    CHECK(probe(a.l, 428.0, 4800, 24000) < at * 0.2);
    CHECK(probe(a.l, 452.0, 4800, 24000) < at * 0.2);
    CHECK(probe(a.l, 880.0, 4800, 24000) > 0.003);  // harmonic
  }
  set(ch, "material", 1.0f);  // BAR
  {
    Runner a(ch);
    a.strike();
    a.run(24000);
    CHECK(probe(a.l, 440.0 * 2.756, 4800, 24000) > 0.003);
    CHECK(probe(a.l, 880.0, 4800, 24000) < probe(a.l, 440.0 * 2.756, 4800, 24000) * 0.2);
  }
  set(ch, "material", 3.0f);  // BELL
  {
    Runner a(ch);
    a.strike();
    a.run(24000);
    CHECK(probe(a.l, 440.0, 4800, 24000) > 0.003);
    CHECK(probe(a.l, 220.0, 4800, 24000) > 0.001);
    CHECK(probe(a.l, 528.0, 4800, 24000) > 0.001);  // tierce 1.2
  }
  // STRUCTURE leaves the lowest resonance and stretches the others: the
  // string's second one moves from 2 to 2^2 at STRUCTURE 1.
  set(ch, "material", 0.0f);
  set(ch, "structure", 1.0f);
  float ratio[kModalMaxModes], gain[kModalMaxModes];
  const int n = modalPicture(ch.params.data(), 69.0, kSr, ratio, gain);
  REQUIRE(n >= 4);
  CHECK_NEAR(ratio[0], 1.0f, 1e-5f);
  CHECK_NEAR(ratio[1], 4.0f, 1e-3f);
  double sum = 0.0;
  for (int k = 0; k < n; ++k) sum += static_cast<double>(gain[k]) * gain[k];
  CHECK_NEAR(static_cast<float>(sum), 1.0f, 1e-3f);
  // Nothing at or above the top of the band: 32 harmonics of 1760 Hz are 11.
  set(ch, "structure", 0.5f);
  set(ch, "modes", 3.0f);
  const int high = modalPicture(ch.params.data(), 93.0, kSr, ratio, gain);
  CHECK(high >= 10 && high <= 12);
  CHECK(ratio[high - 1] * 1760.0f < 21000.0f);
}

TEST(modal, never_blows_up) {
  // DECAY and BRIGHT at their maximum, 32 resonances, every exciter, with
  // the material, the structure, the pitch and the other values jumping
  // every control period and a strike every 50 ms.
  float worst = 0.0f;
  for (int exc = 0; exc < 3; ++exc) {
    ChannelPatch ch = modalChannel();
    set(ch, "exciter", static_cast<float>(exc));
    set(ch, "decay_ms", 20000.0f);
    set(ch, "bright", 1.0f);
    set(ch, "damp", 0.0f);
    set(ch, "modes", 3.0f);
    set(ch, "hardness", 1.0f);
    set(ch, "exc_level", 1.0f);
    set(ch, "bow_pressure", 1.0f);
    Runner a(ch);
    a.strike();
    uint32_t x = 12345u + static_cast<uint32_t>(exc);
    auto rnd = [&x]() {
      x = x * 1664525u + 1013904223u;
      return static_cast<float>(x >> 8) / 16777216.0f;
    };
    for (int i = 0; i < 6000; ++i) {  // 4 s
      set(a.ch, "material", std::floor(rnd() * 6.999f));
      set(a.ch, "structure", rnd());
      set(a.ch, "position", rnd());
      set(a.ch, "damp", rnd() < 0.5f ? 0.0f : rnd());
      set(a.ch, "space", rnd());
      set(a.ch, "modes", std::floor(rnd() * 3.999f));
      a.ctx.pitch = 21.0 + 100.0 * static_cast<double>(rnd());
      if (i % 75 == 0) a.strike(1.0f, true);
      a.run(32);
    }
    CHECK(finite(a.l) && finite(a.r));
    worst = std::max(worst, std::max(peak(a.l), peak(a.r)));
  }
  std::printf("    worst peak with everything jumping: %.2f\n", static_cast<double>(worst));
  CHECK(worst < 4.5f);  // the ceiling: two strikes ringing and one landing, each up to 1.5
  // Left alone at the longest decay it only falls.
  ChannelPatch ch = modalChannel();
  set(ch, "decay_ms", 20000.0f);
  set(ch, "damp", 0.0f);
  Runner a(ch);
  a.strike();
  a.run(480000);
  CHECK(rms(a.l, 432000, 480000) < rms(a.l, 4800, 52800));
  CHECK(rms(a.l, 432000, 480000) > 1e-3);  // 20 s to -60 dB: -27 dB after 9 s
}

TEST(modal, level) {
  // One full strike, every material and number of resonances, BRIGHT 1 and
  // the hardest mallet: the peak stays in range, and the loudness (the RMS of
  // the first 100 ms) does not depend much on MATERIAL and MODES.
  float top = 0.0f;
  double lo = 1e9, hi = 0.0;
  for (int mat = 0; mat < 7; ++mat) {
    for (int modes = 0; modes < 4; ++modes) {
      ChannelPatch ch = modalChannel();
      set(ch, "material", static_cast<float>(mat));
      set(ch, "modes", static_cast<float>(modes));
      set(ch, "bright", 1.0f);
      set(ch, "hardness", 1.0f);
      set(ch, "exc_level", 1.0f);
      set(ch, "damp", 0.0f);
      set(ch, "space", 0.0f);
      Runner a(ch, 48.0);
      a.strike();
      a.run(9600);
      CHECK(!a.stereo);
      top = std::max(top, peak(a.l));
      const double e = rms(a.l, 0, 4800);
      lo = std::min(lo, e);
      hi = std::max(hi, e);
    }
  }
  std::printf("    one strike: worst peak %.2f, RMS %.3f .. %.3f (%.1f dB apart)\n", static_cast<double>(top), lo, hi,
              20.0 * std::log10(hi / lo));
  CHECK(top <= 1.5f);
  CHECK(top > 0.5f);
  CHECK(hi / lo < 2.0);  // 6 dB
  // The velocity: half as hard is about half as loud (and a little darker).
  ChannelPatch ch = modalChannel();
  Runner hard(ch), soft(ch);
  hard.strike(1.0f);
  soft.strike(0.5f);
  hard.run(4800);
  soft.run(4800);
  const double ratio = rms(soft.l, 0, 4800) / rms(hard.l, 0, 4800);
  CHECK(ratio > 0.3 && ratio < 0.6);
}

TEST(modal, strikes_add_up_to_a_ceiling_without_clicks) {
  ChannelPatch ch = modalChannel();
  set(ch, "material", 1.0f);
  set(ch, "decay_ms", 20000.0f);
  set(ch, "damp", 0.0f);
  set(ch, "exc_level", 1.0f);
  set(ch, "space", 0.0f);
  Runner one(ch);
  one.strike();
  one.run(48000);
  const float single = peak(one.l);
  // The second strike lands on the first: more sound than one.
  Runner two(ch);
  two.strike();
  two.run(9600);
  two.strike(1.0f, true);
  two.run(38400);
  CHECK(rms(two.l, 24000, 48000) > 1.15 * rms(one.l, 24000, 48000));
  // 16 strikes a second for 5 s: bounded by the ceiling (2 strikes + the one landing).
  Runner many(ch);
  many.strike();
  for (int i = 0; i < 80; ++i) {
    many.run(3008);
    many.strike(1.0f, true);
  }
  many.run(4800);
  std::printf("    one strike peaks at %.2f, 80 strikes at %.2f\n", static_cast<double>(single), static_cast<double>(peak(many.l)));
  CHECK(peak(many.l) < 3.3f * single);
  CHECK(peak(many.l) > 1.2f * single);
  // No click: a soft mallet on the ringing bank makes no step larger than
  // the ringing itself makes.
  set(ch, "hardness", 0.0f);
  Runner a(ch);
  a.strike();
  a.run(9600);
  float before = 0.0f, at = 0.0f;
  for (size_t i = 4800; i < 9600; ++i) before = std::max(before, std::fabs(a.l[i] - a.l[i - 1]));
  a.strike(1.0f, true);
  a.run(960);
  for (size_t i = 9600; i < 9632; ++i) at = std::max(at, std::fabs(a.l[i] - a.l[i - 1]));
  CHECK(at < 1.5f * before);
}

TEST(modal, block_split_does_not_change_the_sound) {
  for (int exc = 0; exc < 3; ++exc) {
    ChannelPatch ch = modalChannel();
    set(ch, "exciter", static_cast<float>(exc));
    Runner a(ch), b(ch);
    b.chunk = 7;
    a.strike();
    b.strike();
    for (int i = 0; i < 100; ++i) {
      const float pos = 0.1f + 0.008f * static_cast<float>(i);
      set(a.ch, "position", pos);
      set(b.ch, "position", pos);
      a.run(32);
      b.run(32);
    }
    CHECK(a.stereo && b.stereo);
    CHECK(a.l == b.l);
    CHECK(a.r == b.r);
    CHECK(peak(a.l) > 0.01f);
  }
}

TEST(modal, bow_sustains_and_its_level_does_not_follow_the_decay) {
  double level[2];
  int n = 0;
  for (float decay : {600.0f, 6000.0f}) {
    ChannelPatch ch = modalChannel();
    set(ch, "exciter", 2.0f);
    set(ch, "material", 0.0f);
    set(ch, "decay_ms", decay);
    set(ch, "damp", 0.0f);
    Runner a(ch, 57.0);
    a.strike();
    a.run(480000);  // 10 s held
    level[n++] = rms(a.l, 384000, 480000);
    CHECK(rms(a.l, 384000, 480000) > 0.5 * rms(a.l, 288000, 384000));  // it holds
    // Key up: the bow stops, the bank rings out.
    a.ctx.held = false;
    a.run(static_cast<int>(decay * 48.0f * 2.0f));
    CHECK(rms(a.l, a.l.size() - 4800, a.l.size()) < 0.02 * level[n - 1]);
  }
  std::printf("    bow, RMS held: DECAY 0.6 s %.3f, 6 s %.3f\n", level[0], level[1]);
  CHECK(level[0] > 0.03 && level[0] < 0.7);
  CHECK(level[1] / level[0] > 0.5 && level[1] / level[0] < 2.0);
}

TEST(modal, exciters_and_a_bank_that_fell_silent) {
  // A short decay ends in exact silence (the voice then skips the bank);
  // NOISE strikes about as loud as the mallet.
  ChannelPatch ch = modalChannel();
  set(ch, "decay_ms", 50.0f);
  set(ch, "space", 0.0f);
  {
    Runner m(ch);
    m.strike();
    m.run(48000);
    CHECK(peak(m.l) > 0.05f);
    CHECK(peak(m.l, 24000) == 0.0f);
  }
  set(ch, "decay_ms", 2000.0f);
  {
    Runner a(ch), b(ch);
    set(b.ch, "exciter", 1.0f);
    a.strike();
    b.strike();
    a.run(9600);
    b.run(9600);
    const double q = rms(b.l, 2400, 9600) / rms(a.l, 2400, 9600);
    std::printf("    noise burst / mallet (RMS): %.2f\n", q);
    CHECK(q > 0.3 && q < 3.0);
  }
  // HARDNESS: the hard mallet is brighter (more of the 30th harmonic of a low string).
  auto brightness = [&](float hard) {
    ChannelPatch c2 = modalChannel();
    set(c2, "material", 0.0f);
    set(c2, "modes", 3.0f);
    set(c2, "bright", 1.0f);
    set(c2, "hardness", hard);
    Runner r2(c2, 45.0);
    r2.strike();
    r2.run(4800);
    return probe(r2.l, 110.0 * 30.0, 0, 4800) / probe(r2.l, 110.0, 0, 4800);
  };
  CHECK(brightness(1.0f) > 5.0 * brightness(0.0f));
}

TEST(modal, position_moves_a_ringing_sound_and_space_spreads_it) {
  // The centre silences the even resonances of a string, also while it rings.
  ChannelPatch ch = modalChannel();
  set(ch, "material", 0.0f);
  set(ch, "decay_ms", 8000.0f);
  set(ch, "damp", 0.0f);
  set(ch, "bright", 1.0f);
  set(ch, "position", 0.3f);
  set(ch, "space", 0.0f);
  {
    Runner a(ch);
    a.strike();
    a.run(24000);
    const double before = probe(a.l, 880.0, 4800, 24000);
    set(a.ch, "position", 1.0f);
    a.run(24000);
    CHECK(before > 0.003);
    CHECK(probe(a.l, 880.0, 28800, 48000) < 0.1 * before);
    CHECK(probe(a.l, 440.0, 28800, 48000) > 0.003);
  }
  // SPACE: the lowest resonance in the middle, the next one off it.
  set(ch, "space", 1.0f);
  Runner s(ch);
  s.strike();
  s.run(24000);
  CHECK(s.stereo);
  CHECK_NEAR(static_cast<float>(probe(s.l, 440.0, 4800, 24000) / probe(s.r, 440.0, 4800, 24000)), 1.0f, 0.05f);
  CHECK(probe(s.l, 880.0, 4800, 24000) > 3.0 * probe(s.r, 880.0, 4800, 24000));
  CHECK(modeOps(SynthMode::Modal).stereoOut(ch.params.data(), nullptr));
  set(ch, "space", 0.0f);
  CHECK(!modeOps(SynthMode::Modal).stereoOut(ch.params.data(), nullptr));
}

TEST(modal, chaos_pool_tiers) {
  const ChaosPoolItem* items = nullptr;
  const int n = chaosPool(static_cast<int>(SynthMode::Modal), &items);
  REQUIRE(n == 6);
  auto tier = [&](const char* key) {
    for (int i = 0; i < n; ++i)
      if (std::strcmp(items[i].key, key) == 0) return items[i].tier;
    return 0;
  };
  CHECK_EQ(tier("structure"), 1);
  CHECK_EQ(tier("bright"), 2);
  CHECK_EQ(tier("damp"), 2);
  CHECK_EQ(tier("position"), 2);
  CHECK_EQ(tier("material"), 3);
  CHECK_EQ(tier("exciter"), 3);
}

TEST(modal, voice_estimate) {
  Patch p;
  p.voice.voices = 16;
  p.channels[0] = modalChannel();
  const ModeOps& ops = modeOps(SynthMode::Modal);
  float last = 0.0f;
  std::printf("    MODAL voices (model, 48 kHz), MODES 8 / 16 / 24 / 32:");
  for (int m = 0; m < 4; ++m) {
    set(p.channels[0], "modes", static_cast<float>(m));
    const float c = ops.cpuCost(p.channels[0].params.data(), nullptr);
    CHECK(c > last);
    last = c;
    std::printf(" %d", estimateVoices(p).fit);
  }
  std::printf("\n");
  set(p.channels[0], "space", 0.0f);
  CHECK(ops.cpuCost(p.channels[0].params.data(), nullptr) < last);
  set(p.channels[0], "modes", 1.0f);
  CHECK(estimateVoices(p).fit >= 8);
}

// The screen ------------------------------------------------------------------

namespace {

ui::Fonts& fonts() {
  static ui::Fonts f;
  static bool once = false;
  if (!once) {
    once = true;
    f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts");
  }
  return f;
}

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
  }
  void tap(Key k) {
    std::vector<ui::KeyAction> acts;
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    ms += 30.0;
    app.draw(canvas, ms);
  }
  void toMode(SynthMode m) {
    while (app.tab() != ui::Tab::A) tap(Key::Tab);
    if (app.channelScreen().state(0).focus != ui::ChannelScreen::Focus::Body) tap(Key::C);
    for (int i = 0; i < kSynthModeCount && a().mode != m; ++i) tap(Key::C);
  }
  const ChannelPatch& a() const { return synth.patch().channels[0]; }
  const ModSlot* routeTo(ModDest d) const {
    for (const ModSlot& m : synth.patch().matrix)
      if (m.source != ModSource::None && m.dest == d) return &m;
    return nullptr;
  }
};

}  // namespace

TEST(modal, mode_makes_and_removes_the_tilt_route) {
  Rig r;
  r.toMode(SynthMode::Modal);
  REQUIRE(r.a().mode == SynthMode::Modal);
  // WEST's tilt Y -> FOLD went on the way; tilt X -> POSITION (mode4) 0.5 came.
  CHECK(r.routeTo(ModDest::AMode1) == nullptr);
  REQUIRE(r.routeTo(ModDest::AMode4) != nullptr);
  CHECK(r.routeTo(ModDest::AMode4)->source == ModSource::ImuTiltX);
  CHECK_EQ(r.routeTo(ModDest::AMode4)->amount, 0.5f);
  CHECK(ui::modDestLabel(r.synth.patch(), ModDest::AMode4) == std::string("A POSITION"));
  CHECK(ui::modDestLabel(r.synth.patch(), ModDest::AMode7) == std::string("A EXC LEVEL"));
  r.tap(Key::Z);  // the mode before (WEST)
  CHECK(r.a().mode == SynthMode::West);
  CHECK(r.routeTo(ModDest::AMode4) == nullptr);
}

TEST(modal, screen_rows_and_soft_keys) {
  Rig r;
  r.toMode(SynthMode::Modal);
  ui::ChannelScreen& cs = r.app.channelScreen();
  using Row = ui::ChannelScreen::Row;
  const ParamLayout& lay = *modeOps(SynthMode::Modal).layout;
  auto cur = [&]() { return cs.rows(0)[static_cast<size_t>(cs.state(0).row)]; };
  auto has = [&](const char* key) {
    for (const Row& row : cs.rows(0))
      if (row.kind == Row::Param && row.index == lay.find(key)) return true;
    return false;
  };
  auto value = [&](const char* key) { return r.a().params[static_cast<size_t>(lay.find(key))]; };
  // MODE + 11 values; BOW PRESSURE only with the bow.
  CHECK_EQ(static_cast<int>(cs.rows(0).size()), 12);
  CHECK(!has("bow_pressure"));
  const char* const labels[5] = {"MATERIAL", "EXCITER", "POSITION", "BRIGHT", "DECAY"};
  const char* const keys[5] = {"material", "exciter", "position", "bright", "decay_ms"};
  const Key soft[5] = {Key::K4, Key::K5, Key::K6, Key::K7, Key::K8};
  for (int i = 0; i < 5; ++i) CHECK(cs.softKeys(0)[static_cast<size_t>(i)].label == std::string(labels[i]));
  // MATERIAL and EXCITER step round; the others go to their rows.
  const float mat = value("material");
  r.tap(soft[0]);
  CHECK_EQ(value("material"), mat + 1.0f);
  for (int i = 0; i < 7; ++i) r.tap(soft[0]);  // v0.99.18: eight materials (PIANO)
  CHECK_EQ(value("material"), mat);
  r.tap(soft[1]);
  r.tap(soft[1]);
  CHECK_EQ(value("exciter"), 2.0f);  // BOW
  CHECK(has("bow_pressure"));
  CHECK_EQ(static_cast<int>(cs.rows(0).size()), 13);
  for (int i = 2; i < 5; ++i) {
    r.tap(soft[i]);
    CHECK(cur().kind == Row::Param && cur().index == lay.find(keys[i]));
    CHECK(cs.softKeys(0)[static_cast<size_t>(i)].on);
  }
  CHECK(ui::modeShortName(SynthMode::Modal) == std::string("MODAL"));
  // A note: the screen draws with a sounding voice (the bars).
  r.synth.noteOn(60, 0.9f);
  std::vector<float> l(4800), rr(4800);
  r.engine.process(l.data(), rr.data(), 4800);
  r.app.draw(r.canvas, r.ms + 100.0);
  CHECK(r.a().mode == SynthMode::Modal);
}
