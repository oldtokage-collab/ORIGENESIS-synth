// v0.96.2 (SPEC 6.12, 19 #86): the WEST mode (primary and MOD oscillators,
// the wavefolder with its anti-aliasing, the low pass gate), mode4 moving the
// ratio or the fixed frequency, its Chaos pool, its screen.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "app.h"
#include "core/cpu_cost.h"
#include "core/dsp_util.h"
#include "core/engine.h"
#include "core/fft.h"
#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "i18n.h"
#include "input/input.h"
#include "modes/mode.h"
#include "mod.h"
#include "modes/west.h"
#include "perform/chaos.h"
#include "synth.h"
#include "test.h"

using namespace og;
using og::ui::Key;

namespace {

constexpr double kSr = 48000.0;

ChannelPatch westChannel() {
  ChannelPatch ch;
  ch.enabled = true;
  ch.setMode(SynthMode::West);
  return ch;
}
void set(ChannelPatch& ch, const char* key, float v) {
  const int i = modeOps(ch.mode).layout->find(key);
  REQUIRE(i >= 0);
  ch.params[static_cast<size_t>(i)] = v;
}
// The gate out of the way: VCA, fully open, no strike.
ChannelPatch openChannel() {
  ChannelPatch ch = westChannel();
  set(ch, "lpg_mode", 0.0f);
  set(ch, "open", 1.0f);
  set(ch, "strike", 0.0f);
  return ch;
}

// Runs the mode alone for `n` samples in chunks of `chunk` (control every 32).
std::vector<float> runWest(const ChannelPatch& ch, int n, double pitch = 69.0, float velocity = 1.0f, int chunk = 32,
                           float* gate = nullptr) {
  initDspTables();
  const ModeOps& ops = modeOps(ch.mode);
  static ModeVoiceState st;
  static const float kOnes[16] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
  PatchResources empty;
  ModeContext ctx;
  ctx.sampleRate = kSr;
  ctx.note = static_cast<int>(pitch);
  ctx.pitch = pitch;
  ctx.velocity = velocity;
  ctx.params = ch.params.data();
  ctx.env = kOnes;
  ctx.res = &empty;
  ctx.seed = 99;
  ops.noteOn(st, ctx);
  std::vector<float> out(static_cast<size_t>(n), 0.0f), dummy(32);
  for (int i = 0; i < n; i += 32) {
    const int m = std::min(32, n - i);
    ops.control(st, ctx);
    for (int j = 0; j < m; j += chunk) ops.render(st, empty, out.data() + i + j, dummy.data(), std::min(chunk, m - j));
  }
  if (gate) {
    ModeDisplay d;
    ops.display(st, ch.params.data(), empty, d);
    *gate = d.value;
  }
  return out;
}

double rms(const std::vector<float>& x, size_t from, size_t to) {
  double a = 0.0;
  for (size_t i = from; i < to; ++i) a += static_cast<double>(x[i]) * x[i];
  return std::sqrt(a / static_cast<double>(to - from));
}
float peak(const std::vector<float>& x) {
  float p = 0.0f;
  for (float v : x) p = std::max(p, std::fabs(v));
  return p;
}

// As tests/test_v02.cpp (the measure of v0.2 / v0.96): the energy outside
// +-5 bins of the harmonics of f0, in dB relative to the total.
double inharmonicDb(const std::vector<float>& x, double f0, double top = 1e9) {
  const int n = 8192;
  std::vector<double> re(n), im(n, 0.0);
  const size_t off = x.size() - n;
  for (int i = 0; i < n; ++i) {
    const double t = 2.0 * kPi * i / n;
    const double w = 0.35875 - 0.48829 * std::cos(t) + 0.14128 * std::cos(2 * t) - 0.01168 * std::cos(3 * t);
    re[i] = x[off + i] * w;
  }
  fft(re.data(), im.data(), n, false);
  const double binHz = kSr / n;
  double total = 0.0, bad = 0.0;
  for (int i = 1; i < n / 2; ++i) {
    const double f = i * binHz;
    if (f < 0.5 * f0 || f > top) continue;  // `top`: only what can be heard
    const double p = re[i] * re[i] + im[i] * im[i];
    const double h = std::round(f / f0);
    total += p;
    if (!(h >= 1.0 && std::fabs(f - h * f0) <= 5.0 * binHz)) bad += p;
  }
  return 10.0 * std::log10(bad / total + 1e-30);
}

}  // namespace

TEST(west, registered_with_its_targets) {
  CHECK_EQ(static_cast<int>(SynthMode::West), 10);
  const ModeOps& ops = modeOps(SynthMode::West);
  CHECK(std::strcmp(ops.name, "west") == 0 && ops.implemented);
  const ParamLayout& l = *ops.layout;
  CHECK_EQ(l.count, 16);
  CHECK_EQ(l.targets[0], l.find("fold"));
  CHECK_EQ(l.targets[1], l.find("symmetry"));
  CHECK_EQ(l.targets[2], l.find("fm"));
  CHECK_EQ(l.targets[3], l.find("mod_ratio"));
  CHECK_EQ(l.targets[4], l.find("open"));
  CHECK_EQ(l.targets[5], l.find("am"));
  CHECK_EQ(l.targets[6], -1);
  // mode4: the ratio, or the fixed frequency with TRACK FIXED.
  ChannelPatch ch = westChannel();
  CHECK_EQ(l.target(3, ch.params.data()), l.find("mod_ratio"));
  set(ch, "mod_track", 1.0f);
  CHECK_EQ(l.target(3, ch.params.data()), l.find("mod_freq"));
  CHECK_EQ(l.target(0, ch.params.data()), l.find("fold"));
  // The other modes have no such switch.
  const ParamLayout& va = *modeOps(SynthMode::VA).layout;
  ChannelPatch v;
  for (int k = 0; k < kModeTargets; ++k) CHECK_EQ(va.target(k, v.params.data()), va.targets[static_cast<size_t>(k)]);
}

TEST(west, mode4_reaches_the_mod_osc_in_both_tracks) {
  // Through the engine: the mod wheel on mode4 (and nothing else) changes the sound with TRACK
  // RATIO and with TRACK FIXED (FM in use).
  for (float track : {0.0f, 1.0f}) {
    std::vector<float> r[2];
    for (int wheel = 0; wheel < 2; ++wheel) {
      Patch p;
      p.channels[0] = openChannel();
      set(p.channels[0], "fm", 0.4f);
      set(p.channels[0], "mod_track", track);
      set(p.channels[0], "mod_freq", 200.0f);
      p.matrix[0].source = ModSource::ModWheel;
      p.matrix[0].dest = ModDest::AMode4;
      p.matrix[0].amount = 1.0f;
      Engine e;
      e.prepare(kSr);
      e.setPatch(p);
      e.postEvent(Event::make(EventType::ControlChange, wheel ? 1.0f : 0.0f, 0, 1));
      e.postEvent(Event::noteOn(57, 1.0f));
      std::vector<float> l(4800), rr(4800), keep;
      for (int k = 0; k < 4; ++k) {
        e.process(l.data(), rr.data(), 4800);
        keep.insert(keep.end(), l.begin(), l.end());
      }
      r[wheel] = keep;
    }
    double diff = 0.0;
    for (size_t i = 4800; i < r[0].size(); ++i) diff += (r[1][i] - r[0][i]) * (r[1][i] - r[0][i]);
    CHECK(std::sqrt(diff / (r[0].size() - 4800)) > 0.05);  // only mode4 differs
  }
}

TEST(west, fold_curve) {
  for (float x : {-1.0f, -0.4f, 0.0f, 0.3f, 1.0f}) CHECK_NEAR(westFold(x, 0.0f, 0.7f, 4), x, 1e-6f);  // FOLD 0: straight
  // Within +-1 everywhere; six reflections a side at FOLD 1 with six stages.
  int turns = 0;
  float last = westFold(0.0f, 1.0f, 0.0f, 6), dir = 1.0f;
  for (int i = 1; i <= 2000; ++i) {
    const float y = westFold(i / 2000.0f, 1.0f, 0.0f, 6);
    CHECK(std::fabs(y) <= 1.0f + 1e-6f);
    const float d = y - last;
    if (d * dir < 0.0f) {
      ++turns;
      dir = -dir;
    }
    last = y;
  }
  CHECK_EQ(turns, 6);
  // One stage: flat beyond the first reflection.
  CHECK_NEAR(westFold(0.5f, 1.0f, 0.0f, 1), westFold(1.0f, 1.0f, 0.0f, 1), 1e-6f);
  CHECK_NEAR(westFold(1.0f, 1.0f, 0.0f, 1), -1.0f, 1e-6f);
  // SYMMETRY moves the curve (even harmonics), not at FOLD 0.
  CHECK(std::fabs(westFold(0.0f, 0.5f, 0.5f, 4)) > 0.4f);
}

TEST(west, fold_zero_is_the_plain_wave_and_the_level_stays_in_range) {
  ChannelPatch ch = openChannel();
  set(ch, "fold", 0.0f);
  const std::vector<float> s = runWest(ch, 24000, 69.0);
  CHECK(inharmonicDb(s, 440.0) < -70.0);
  CHECK_NEAR(rms(s, 12000, 24000), 0.7071, 0.01);
  // The extremes stay near full scale (the half-band filter may ring a little).
  for (float shape : {0.0f, 0.5f, 1.0f}) {
    for (float sym : {0.0f, 1.0f}) {
      ChannelPatch x = openChannel();
      set(x, "shape", shape);
      set(x, "fold", 1.0f);
      set(x, "stages", 6.0f);
      set(x, "symmetry", sym);
      set(x, "fm", 0.7f);
      set(x, "am", 0.5f);
      set(x, "mod_ratio", 3.37f);
      const float pk = peak(runWest(x, 48000, 57.0));
      CHECK(pk < 1.2f);
      CHECK(pk > 0.5f);
    }
  }
}

TEST(west, anti_aliasing_comparison) {
  // SPEC 19 #86: FOLD 1, six stages, a sine, at 1760 and 3520 Hz (notes 93,
  // 105): none, ADAA alone, 2x + ADAA (the product), 4x, 4x + ADAA.
  struct Q {
    const char* name;
    int os;
    bool adaa;
  };
  const Q qs[] = {{"none", 1, false}, {"ADAA", 1, true}, {"2x", 2, false}, {"2x + ADAA", 2, true}, {"4x", 4, false}, {"4x + ADAA", 4, true}};
  double db[6][4];
  ChannelPatch ch = openChannel();
  set(ch, "fold", 1.0f);
  set(ch, "stages", 6.0f);
  std::printf("    inharmonic energy (dB re total), FOLD 1, 6 stages: 1760 Hz, 3520 Hz; below 20 kHz only: 1760 Hz, 3520 Hz\n");
  for (int q = 0; q < 6; ++q) {
    westSetQuality(qs[q].os, qs[q].adaa);
    const std::vector<float> a = runWest(ch, 24000, 93.0), b = runWest(ch, 24000, 105.0);
    db[q][0] = inharmonicDb(a, 1760.0);
    db[q][1] = inharmonicDb(b, 3520.0);
    db[q][2] = inharmonicDb(a, 1760.0, 20000.0);
    db[q][3] = inharmonicDb(b, 3520.0, 20000.0);
    std::printf("      %-10s %8.1f %8.1f %8.1f %8.1f\n", qs[q].name, db[q][0], db[q][1], db[q][2], db[q][3]);
  }
  CHECK(db[3][0] < db[0][0] - 25.0);
  CHECK(db[3][2] < db[0][2] - 25.0);  // what can be heard
  CHECK(db[3][3] < db[0][3] - 25.0);
  westSetQuality(2, true);
}

TEST(west, block_split_does_not_change_the_sound) {
  ChannelPatch ch = westChannel();
  set(ch, "fm", 0.3f);
  set(ch, "symmetry", 0.4f);
  const std::vector<float> a = runWest(ch, 9600, 60.0, 0.8f, 32);
  const std::vector<float> b = runWest(ch, 9600, 60.0, 0.8f, 7);
  bool same = true;
  for (size_t i = 0; i < a.size(); ++i) same = same && a[i] == b[i];
  CHECK(same);
}

TEST(west, low_pass_gate) {
  // A strike alone (OPEN 0): it rings and closes; DECAY sets how long.
  ChannelPatch ch = westChannel();
  set(ch, "open", 0.0f);
  set(ch, "strike", 1.0f);
  set(ch, "lpg_mode", 0.0f);  // VCA: the level is c^2
  set(ch, "decay_ms", 400.0f);
  float gate = 0.0f;
  std::vector<float> s = runWest(ch, 48000, 69.0, 1.0f, 32, &gate);
  const double start = rms(s, 480, 1440), atDecay = rms(s, 19200 - 480, 19200 + 480), late = rms(s, 43200, 48000);
  CHECK(start > 0.3);
  std::printf("    VCA strike, DECAY 400 ms: %.1f dB at 20 ms, %.1f dB at 400 ms, %.1f dB at 0.95 s\n",
              20 * std::log10(start), 20 * std::log10(atDecay + 1e-12), 20 * std::log10(late + 1e-12));
  CHECK(20 * std::log10(atDecay / start) < -45.0);
  CHECK(20 * std::log10(atDecay / start) > -75.0);
  CHECK(late < atDecay);
  CHECK(gate < 0.01f);
  // The fall slows down as the gate closes: the first half loses more.
  const double mid = rms(s, 9600 - 480, 9600 + 480);
  CHECK(start / mid > mid / atDecay);
  // The screen's curve is the same law.
  CHECK_NEAR(westGateFall(1.0f, 0.0f, 0.4f, 400.0f), 0.0316f, 0.01f);

  // Velocity: a softer strike is quieter (and darker with BOTH).
  set(ch, "lpg_mode", 2.0f);
  const double loud = rms(runWest(ch, 4800, 69.0, 1.0f), 480, 2400);
  const double soft = rms(runWest(ch, 4800, 69.0, 0.4f), 480, 2400);
  CHECK(loud > soft * 1.8);

  // OPEN alone holds the note; OPEN + the strike never passes 1.
  set(ch, "strike", 0.0f);
  set(ch, "open", 1.0f);
  s = runWest(ch, 48000, 69.0, 1.0f, 32, &gate);
  CHECK(rms(s, 43200, 48000) > 0.3);
  CHECK_NEAR(gate, 1.0f, 0.01f);
  set(ch, "strike", 1.0f);
  runWest(ch, 480, 69.0, 1.0f, 32, &gate);
  CHECK(gate <= 1.0f);

  // LPF: darker when closed, never silent; BOTH: darker and quieter.
  auto zc = [](const std::vector<float>& x, size_t a, size_t b) {
    int n = 0;
    for (size_t i = a + 1; i < b; ++i) n += (x[i - 1] < 0.0f) != (x[i] < 0.0f);
    return n;
  };
  ChannelPatch f = westChannel();
  set(f, "fold", 0.8f);
  set(f, "strike", 0.0f);
  set(f, "lpg_mode", 1.0f);
  set(f, "open", 1.0f);
  const std::vector<float> bright = runWest(f, 24000, 57.0);
  set(f, "open", 0.3f);
  const std::vector<float> dark = runWest(f, 24000, 57.0);
  CHECK(zc(bright, 12000, 24000) > zc(dark, 12000, 24000) * 2);
  CHECK(rms(dark, 12000, 24000) > 0.02);
}

TEST(west, mono_retrigger_strikes_on_top) {
  // A second note-on with `legato` (mono retrigger): the gate goes on from
  // where it is, no restart from zero.
  initDspTables();
  ChannelPatch ch = westChannel();
  set(ch, "open", 0.0f);
  set(ch, "strike", 0.8f);
  const ModeOps& ops = modeOps(ch.mode);
  static ModeVoiceState st;
  static const float kOnes[16] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
  PatchResources empty;
  ModeContext ctx;
  ctx.sampleRate = kSr;
  ctx.pitch = 60.0;
  ctx.params = ch.params.data();
  ctx.env = kOnes;
  ctx.res = &empty;
  ops.noteOn(st, ctx);
  std::vector<float> buf(32), dummy(32);
  ModeDisplay d;
  auto run = [&](int periods) {
    for (int i = 0; i < periods; ++i) {
      ops.control(st, ctx);
      ops.render(st, empty, buf.data(), dummy.data(), 32);
    }
    ops.display(st, ch.params.data(), empty, d);
    return d.value;
  };
  const float before = run(150);  // 100 ms
  CHECK(before > 0.05f && before < 0.7f);
  ctx.legato = true;
  ops.noteOn(st, ctx);
  ops.control(st, ctx);
  ops.render(st, empty, buf.data(), dummy.data(), 1);
  ops.display(st, ch.params.data(), empty, d);
  CHECK(d.value >= before * 0.98f);  // no drop to zero
  CHECK(run(8) > 0.7f);              // struck again
}

TEST(west, chaos_pool_tiers) {
  const ChaosPoolItem* items = nullptr;
  const int n = chaosPool(static_cast<int>(SynthMode::West), &items);
  CHECK_EQ(n, 7);
  int tiers[4] = {0, 0, 0, 0};
  const ParamLayout& l = *modeOps(SynthMode::West).layout;
  for (int i = 0; i < n; ++i) {
    ++tiers[items[i].tier];
    CHECK(l.find(items[i].key) >= 0);
  }
  CHECK_EQ(tiers[1], 2);  // MOD RATIO / MOD FREQ (the one TRACK uses)
  CHECK_EQ(tiers[2], 3);  // FOLD, SYMMETRY, FM
  CHECK_EQ(tiers[3], 2);  // MOD WAVE, LPG MODE
  // Tier 1 picks the ratio with TRACK RATIO, the frequency with TRACK FIXED.
  for (float track : {0.0f, 1.0f}) {
    Patch p;
    p.channels[0] = westChannel();
    set(p.channels[0], "mod_track", track);
    uint32_t rng = 5;
    for (int k = 0; k < 20; ++k) {
      ChaosState cs;
      buildChaos(p, GlitchChaos::Ratio, 100, rng, cs);
      REQUIRE(cs.count == 1);
      CHECK_EQ(static_cast<int>(cs.items[0].param), l.find(track >= 0.5f ? "mod_freq" : "mod_ratio"));
    }
  }
}


// --- The screen ---------------------------------------------------------------------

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
  // Tab A with the MODE row switched to `m` (C: the next mode).
  void toMode(SynthMode m) {
    while (app.tab() != ui::Tab::A) tap(Key::Tab);
    if (app.channelScreen().state(0).focus != ui::ChannelScreen::Focus::Body) tap(Key::C);  // into the body: the MODE row
    for (int i = 0; i < kSynthModeCount && a().mode != m; ++i) tap(Key::C);
  }
  const ChannelPatch& a() const { return synth.patch().channels[0]; }
  int routesTo(ModDest d) const {
    int n = 0;
    for (const ModSlot& m : synth.patch().matrix) n += m.source != ModSource::None && m.dest == d;
    return n;
  }
  const ModSlot* routeTo(ModDest d) const {
    for (const ModSlot& m : synth.patch().matrix)
      if (m.source != ModSource::None && m.dest == d) return &m;
    return nullptr;
  }
};

}  // namespace

TEST(west, mode_makes_and_removes_the_tilt_route) {
  const ModDest fold = ModDest::AMode1, y = ModDest::AMode2;
  Rig r;
  r.toMode(SynthMode::Vector);  // on the way: VECTOR's tilt X -> X, tilt Y -> Y
  CHECK_EQ(r.routesTo(fold), 1);
  CHECK_EQ(r.routesTo(y), 1);
  r.toMode(SynthMode::West);  // VECTOR's routes go, tilt Y -> FOLD 0.6 comes
  REQUIRE(r.a().mode == SynthMode::West);
  CHECK_EQ(r.routesTo(y), 0);
  REQUIRE(r.routesTo(fold) == 1);
  CHECK(r.routeTo(fold)->source == ModSource::ImuTiltY);
  CHECK_EQ(r.routeTo(fold)->amount, 0.6f);
  // Away (back to VECTOR): gone; VECTOR makes its own tilt X -> X there.
  r.tap(Key::Z);  // the mode before (VECTOR)
  CHECK(r.a().mode != SynthMode::West);
  REQUIRE(r.routesTo(fold) == 1);
  CHECK(r.routeTo(fold)->source == ModSource::ImuTiltX);
  // Changed by hand: it stays.
  r.toMode(SynthMode::West);
  for (int s = 0; s < config::kNumModSlots; ++s) {
    ModSlot m = r.synth.patch().matrix[static_cast<size_t>(s)];
    if (m.dest == fold) {
      m.amount = 0.3f;
      r.synth.setMatrixSlot(s, m);
    }
  }
  r.tap(Key::Z);  // the mode before (VECTOR)
  CHECK_EQ(r.routesTo(fold), 1);
  CHECK(r.routeTo(fold)->source == ModSource::ImuTiltY);  // WEST's, as changed; VECTOR adds nothing there
  CHECK_EQ(r.routeTo(fold)->amount, 0.3f);
}

TEST(west, screen_rows_and_soft_keys) {
  Rig r;
  r.toMode(SynthMode::West);
  ui::ChannelScreen& cs = r.app.channelScreen();
  using Row = ui::ChannelScreen::Row;
  const ParamLayout& lay = *modeOps(SynthMode::West).layout;
  auto cur = [&]() { return cs.rows(0)[static_cast<size_t>(cs.state(0).row)]; };
  auto has = [&](const char* key) {
    for (const Row& row : cs.rows(0))
      if (row.kind == Row::Param && row.index == lay.find(key)) return true;
    return false;
  };
  // MODE + 15 values: RATIO or FREQ, the one TRACK uses.
  CHECK_EQ(static_cast<int>(cs.rows(0).size()), 16);
  CHECK(has("mod_ratio") && !has("mod_freq"));
  const char* const labels[5] = {"FOLD", "SYM", "FM", "LPG", "STRIKE"};
  const char* const keys[5] = {"fold", "symmetry", "fm", "lpg_mode", "strike"};
  const Key soft[5] = {Key::K4, Key::K5, Key::K6, Key::K7, Key::K8};
  for (int i = 0; i < 5; ++i) {
    CHECK(cs.softKeys(0)[static_cast<size_t>(i)].label == std::string(labels[i]));
    r.tap(soft[i]);
    CHECK(cur().kind == Row::Param && cur().index == lay.find(keys[i]));
    CHECK(cs.softKeys(0)[static_cast<size_t>(i)].on);
  }
  // The names on the PLAY column and the destination: FREQ with TRACK FIXED.
  CHECK(ui::modeShortName(SynthMode::West) == std::string("WEST"));
  Patch p = r.synth.patch();
  CHECK(ui::modDestLabel(p, ModDest::AMode4) == std::string("A RATIO"));
  p.channels[0].params[static_cast<size_t>(lay.find("mod_track"))] = 1.0f;
  CHECK(ui::modDestLabel(p, ModDest::AMode4) == std::string("A FREQ"));
  CHECK(ui::modDestLabel(p, ModDest::AMode1) == std::string("A FOLD"));
  // A note: the screen draws with a sounding voice (the gate's meter and line).
  r.synth.noteOn(60, 0.9f);
  std::vector<float> l(4800), rr(4800);
  r.engine.process(l.data(), rr.data(), 4800);
  r.app.draw(r.canvas, r.ms + 100.0);
  CHECK(r.a().mode == SynthMode::West);
}

TEST(west, voice_estimate) {
  // The measured cost (docs/benchmarks.md): the MOD OSC counts when FM or AM
  // is set, or moved by the matrix; SHAPE above 0 counts.
  ChannelPatch ch = westChannel();
  const ModeOps& ops = modeOps(SynthMode::West);
  const float plain = ops.cpuCost(ch.params.data(), nullptr);
  CHECK_NEAR(plain, kWestBaseNs, 0.01f);
  set(ch, "am", 0.3f);
  CHECK_NEAR(ops.cpuCost(ch.params.data(), nullptr) - plain, kWestModNs, 0.01f);
  set(ch, "shape", 0.6f);
  CHECK_NEAR(ops.cpuCost(ch.params.data(), nullptr) - plain, kWestModNs + kWestShapeNs, 0.01f);
  Patch p;
  p.channels[0] = westChannel();
  const VoiceEstimate e0 = estimateVoices(p);
  p.matrix[0].source = ModSource::Lfo1;
  p.matrix[0].dest = ModDest::AMode3;  // FM
  p.matrix[0].amount = 0.5f;
  const VoiceEstimate e1 = estimateVoices(p);
  CHECK(e1.voiceNs > e0.voiceNs + kWestModNs * 0.9f);
  std::printf("    WEST voices (model, 48 kHz): %d plain, %d with the MOD OSC\n", e0.voices, e1.voices);
  CHECK(e0.fit >= 8);
}
