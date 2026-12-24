// v0.96.1 (SPEC 6.11, 19 #85): the VECTOR mode (four corner waves mixed on a
// plane, the path), SHAPE and VECTOR in the voice estimate, the PAD, the tilt
// routes made with the mode, the VECTOR screen and its path editing.
#include <algorithm>
#include <cmath>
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
#include "i18n.h"
#include "input/input.h"
#include "modes/mode.h"
#include "perform/chaos.h"
#include "synth.h"
#include "test.h"

using namespace og;
using og::ui::Key;

namespace {

constexpr double kSr = 48000.0;

ChannelPatch vectorChannel() {
  ChannelPatch ch;
  ch.enabled = true;
  ch.setMode(SynthMode::Vector);
  return ch;
}
void set(ChannelPatch& ch, const char* key, float v) {
  const int i = modeOps(ch.mode).layout->find(key);
  REQUIRE(i >= 0);
  ch.params[static_cast<size_t>(i)] = v;
}
float get(const ChannelPatch& ch, const char* key) {
  const int i = modeOps(ch.mode).layout->find(key);
  return i >= 0 ? ch.params[static_cast<size_t>(i)] : -999.0f;
}

// Runs the mode alone for `n` samples; the display (X / Y) after the last block.
struct Run {
  std::vector<float> out;
  float x = 0.0f, y = 0.0f;
};
Run runVector(const ChannelPatch& ch, int n, double pitch = 69.0, double tempo = 120.0) {
  initDspTables();
  const ModeOps& ops = modeOps(ch.mode);
  static ModeVoiceState st;
  static const float kOnes[16] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
  PatchResources empty;
  ModeContext ctx;
  ctx.sampleRate = kSr;
  ctx.note = static_cast<int>(pitch);
  ctx.pitch = pitch;
  ctx.params = ch.params.data();
  ctx.env = kOnes;
  ctx.res = &empty;
  ctx.seed = 99;
  ctx.tempo = tempo;
  ops.noteOn(st, ctx);
  Run r;
  r.out.assign(static_cast<size_t>(n), 0.0f);
  std::vector<float> dummy(32);
  for (int i = 0; i < n; i += 32) {
    const int m = std::min(32, n - i);
    ops.control(st, ctx);
    ops.render(st, empty, r.out.data() + i, dummy.data(), m);
  }
  ModeDisplay d;
  ops.display(st, ch.params.data(), empty, d);
  r.x = d.value;
  r.y = d.value2;
  return r;
}
double rms(const std::vector<float>& v) {
  double s = 0.0;
  for (float x : v) s += static_cast<double>(x) * x;
  return std::sqrt(s / std::max<size_t>(1, v.size()));
}
int risingZeros(const std::vector<float>& v) {
  int n = 0;
  for (size_t i = 1; i < v.size(); ++i) n += v[i - 1] < 0.0f && v[i] >= 0.0f;
  return n;
}

ui::Fonts& fonts() {
  static ui::Fonts f;
  static bool once = false;
  if (!once) {
    once = true;
    f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts");
  }
  return f;
}
std::string langDir() { return std::string(OG_SOURCE_DIR) + "/lang"; }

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
  void tap(Key k, const std::vector<Key>& mods = {}) {
    std::vector<ui::KeyAction> acts;
    for (Key m : mods) in.keyDown(m, ms, acts);
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (Key m : mods) in.keyUp(m, ms + 6.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    ms += 30.0;
    app.draw(canvas, ms);
  }
  // Tab A with the MODE row switched to VECTOR (the last mode).
  void toVector() {
    while (app.tab() != ui::Tab::A) tap(Key::Tab);
    tap(Key::C);  // into the body: the MODE row
    for (int i = 0; i < kSynthModeCount && a().mode != SynthMode::Vector; ++i) tap(Key::C);  // VA is the first of them
  }
  const ChannelPatch& a() const { return synth.patch().channels[0]; }
  int routesTo(ModDest d) const {
    int n = 0;
    for (const ModSlot& m : synth.patch().matrix) n += m.source != ModSource::None && m.dest == d;
    return n;
  }
};

}  // namespace

TEST(vector, registered_with_its_targets) {
  CHECK_EQ(static_cast<int>(SynthMode::Vector), 9);
  const ModeOps& ops = modeOps(SynthMode::Vector);
  CHECK(std::strcmp(ops.name, "vector") == 0);
  CHECK(ops.implemented);
  const ParamLayout& lay = *ops.layout;
  CHECK_EQ(lay.targets[0], lay.find("x"));          // mode 1
  CHECK_EQ(lay.targets[1], lay.find("y"));          // mode 2
  CHECK_EQ(lay.targets[2], lay.find("path_rate"));  // mode 3
  CHECK_EQ(lay.targets[3], lay.find("spread"));     // mode 4
  // The defaults: Saw / Pulse / Triangle / Sine, the centre, POWER, no path.
  const ChannelPatch ch = vectorChannel();
  CHECK_EQ(static_cast<int>(get(ch, "a_wave")), 0);
  CHECK_EQ(static_cast<int>(get(ch, "b_wave")), 1);
  CHECK_EQ(static_cast<int>(get(ch, "c_wave")), 2);
  CHECK_EQ(static_cast<int>(get(ch, "d_wave")), 3);
  CHECK_EQ(get(ch, "x"), 0.0f);
  CHECK_EQ(get(ch, "mix_law"), 1.0f);
  CHECK_EQ(get(ch, "path"), 0.0f);
  CHECK_EQ(get(ch, "path_points"), 4.0f);
}

TEST(vector, corners_and_mix_laws) {
  ChannelPatch ch = vectorChannel();
  for (const char* k : {"a_wave", "b_wave", "c_wave", "d_wave"}) set(ch, k, 3.0f);  // four sines
  // A corner alone: one sine at full level.
  set(ch, "x", -1.0f);
  set(ch, "y", 1.0f);
  const double one = rms(runVector(ch, 24000).out);
  CHECK_NEAR(one, 0.7071, 0.02);
  // The centre: LINEAR adds up to the same level, POWER to twice (+6 dB) for equal waves.
  set(ch, "x", 0.0f);
  set(ch, "y", 0.0f);
  set(ch, "mix_law", 0.0f);
  CHECK_NEAR(rms(runVector(ch, 24000).out), one, 0.02);
  set(ch, "mix_law", 1.0f);
  CHECK_NEAR(rms(runVector(ch, 24000).out), 2.0 * one, 0.04);
  // Each corner is where the mockup shows it: A top left ... D bottom right.
  const float cx[4] = {-1.0f, 1.0f, -1.0f, 1.0f}, cy[4] = {1.0f, 1.0f, -1.0f, -1.0f};
  const char* const lv[4] = {"a_level", "b_level", "c_level", "d_level"};
  for (int k = 0; k < 4; ++k) {
    ChannelPatch c2 = ch;
    set(c2, "x", cx[k]);
    set(c2, "y", cy[k]);
    CHECK_NEAR(rms(runVector(c2, 12000).out), one, 0.02);
    set(c2, lv[k], 0.0f);  // its level at 0: silence there
    CHECK(rms(runVector(c2, 12000).out) < 1e-4);
  }
}

TEST(vector, spread_and_tune_move_the_corners) {
  ChannelPatch ch = vectorChannel();
  set(ch, "a_wave", 3.0f);
  set(ch, "x", -1.0f);
  set(ch, "y", 1.0f);
  CHECK_NEAR(risingZeros(runVector(ch, 48000).out), 440, 2);
  set(ch, "spread", 100.0f);  // A: -1 x SPREAD
  CHECK_NEAR(risingZeros(runVector(ch, 48000).out), 415, 2);
  set(ch, "spread", 0.0f);
  set(ch, "a_tune", 12.0f);
  CHECK_NEAR(risingZeros(runVector(ch, 48000).out), 880, 3);
  // D: +1 x SPREAD.
  set(ch, "d_wave", 3.0f);
  set(ch, "x", 1.0f);
  set(ch, "y", -1.0f);
  set(ch, "spread", 100.0f);
  CHECK_NEAR(risingZeros(runVector(ch, 48000).out), 466, 2);
}

TEST(vector, path_moves_loops_stops_and_syncs) {
  ChannelPatch ch = vectorChannel();
  set(ch, "path", 1.0f);
  set(ch, "path_points", 2.0f);
  set(ch, "p1_x", -0.5f);
  set(ch, "p1_y", 0.5f);
  set(ch, "p2_x", 0.5f);
  set(ch, "p2_y", -0.5f);
  // Straight lines: half-way after half the first point's time (1 s).
  Run r = runVector(ch, 24000);
  CHECK_NEAR(r.x, 0.0f, 0.02f);
  CHECK_NEAR(r.y, 0.0f, 0.02f);
  // LOOP: after 1.5 s it is on its way back to the first point.
  r = runVector(ch, 72000);
  CHECK_NEAR(r.x, 0.0f, 0.02f);
  r = runVector(ch, 96000 - 480);
  CHECK_NEAR(r.x, -0.5f, 0.03f);
  // LOOP off: it stays at the last point.
  set(ch, "path_loop", 0.0f);
  r = runVector(ch, 144000);
  CHECK_NEAR(r.x, 0.5f, 0.001f);
  CHECK_NEAR(r.y, -0.5f, 0.001f);
  // RATE x2: there in half the time. X / Y add to the path and clamp.
  set(ch, "path_rate", 2.0f);
  r = runVector(ch, 12000);
  CHECK_NEAR(r.x, 0.0f, 0.02f);
  set(ch, "x", 0.8f);
  r = runVector(ch, 48000);
  CHECK_NEAR(r.x, 1.0f, 0.001f);
  // PATH SYNC: the time in beats (1 beat at 120 BPM = 0.5 s).
  set(ch, "x", 0.0f);
  set(ch, "path_rate", 1.0f);
  set(ch, "path_sync", 1.0f);
  r = runVector(ch, 12000);
  CHECK_NEAR(r.x, 0.0f, 0.02f);
  r = runVector(ch, 12000, 69.0, 60.0);  // half the tempo: half as far
  CHECK_NEAR(r.x, -0.25f, 0.02f);
}

TEST(vector, a_corner_coming_back_does_not_click) {
  // The weight of a silent corner comes back smoothly (its phase kept running).
  ChannelPatch ch = vectorChannel();
  for (const char* k : {"a_wave", "b_wave", "c_wave", "d_wave"}) set(ch, k, 3.0f);
  set(ch, "path", 1.0f);
  set(ch, "path_points", 2.0f);
  set(ch, "p1_x", -1.0f);
  set(ch, "p1_y", 1.0f);
  set(ch, "p2_x", 1.0f);
  set(ch, "p2_y", -1.0f);
  set(ch, "p1_time_ms", 50.0f);
  set(ch, "p2_time_ms", 50.0f);
  const Run r = runVector(ch, 48000);
  float jump = 0.0f, peak = 0.0f;
  for (size_t i = 1; i < r.out.size(); ++i) {
    jump = std::max(jump, std::fabs(r.out[i] - r.out[i - 1]));
    peak = std::max(peak, std::fabs(r.out[i]));
  }
  CHECK(peak <= 2.01f);
  CHECK(jump < 0.2f);  // a 440 Hz sine of amplitude 2 steps 0.115 at most
}

TEST(vector, voice_estimate_counts_shape_and_corners) {
  // v0.96.1: SHAPE away from 50 % costs (measured), also when only the matrix moves it.
  ChannelPatch va;
  va.enabled = true;
  va.setMode(SynthMode::VA);
  const ModeOps& vops = modeOps(SynthMode::VA);
  const float plain = vops.cpuCost(va.params.data(), nullptr);
  va.params[static_cast<size_t>(vops.layout->find("main_pw"))] = 0.3f;
  CHECK_NEAR(vops.cpuCost(va.params.data(), nullptr) - plain, cost::kShapeNs, 0.01f);
  Patch p = makeInitPatch();
  const float base = estimateVoices(p).voiceNs;
  p.matrix[0].source = ModSource::Lfo1;
  p.matrix[0].dest = static_cast<ModDest>(static_cast<int>(ModDest::AMode1));
  p.matrix[0].amount = 0.5f;
  CHECK(estimateVoices(p).voiceNs > base + cost::kShapeNs * 0.9f);

  // VECTOR: the corners that sound.
  ChannelPatch ch = vectorChannel();
  const ModeOps& ops = modeOps(SynthMode::Vector);
  const float four = ops.cpuCost(ch.params.data(), nullptr);
  set(ch, "a_shape", 0.3f);
  const float shaped = ops.cpuCost(ch.params.data(), nullptr);
  CHECK(shaped > four);
  CHECK(four > plain);
}

TEST(vector, chaos_pool_tiers) {
  const ChaosPoolItem* items = nullptr;
  const int n = chaosPool(static_cast<int>(SynthMode::Vector), &items);
  CHECK_EQ(n, 7);
  int tiers[4] = {0, 0, 0, 0};
  for (int i = 0; i < n; ++i) {
    ++tiers[items[i].tier];
    CHECK(modeOps(SynthMode::Vector).layout->find(items[i].key) >= 0);
  }
  CHECK_EQ(tiers[1], 1);  // SPREAD
  CHECK_EQ(tiers[2], 2);  // X, Y
  CHECK_EQ(tiers[3], 4);  // the corner waves
}

TEST(ui, pad_moves_with_alt_arrows) {
  Rig r;
  CHECK_EQ(r.app.padX(), 0.0f);
  r.tap(Key::C, {Key::Alt});
  r.tap(Key::C, {Key::Alt});
  CHECK_NEAR(r.app.padX(), 0.10f, 1e-4f);
  r.tap(Key::F, {Key::Alt});
  CHECK_NEAR(r.app.padY(), 0.05f, 1e-4f);
  r.tap(Key::Z, {Key::Alt, Key::Shift});
  CHECK_NEAR(r.app.padX(), -0.15f, 1e-4f);
  for (int i = 0; i < 10; ++i) r.tap(Key::X, {Key::Alt, Key::Shift});
  CHECK_EQ(r.app.padY(), -1.0f);  // the range
  // On every screen, and it does not move what the arrows alone move.
  r.tap(Key::Tab);
  const float x = r.app.padX();
  r.tap(Key::C, {Key::Alt});
  CHECK_NEAR(r.app.padX(), x + 0.05f, 1e-4f);
  CHECK(r.app.channelScreen().state(0).focus == ui::ChannelScreen::Focus::Pages);
}

TEST(ui, vector_mode_makes_and_removes_tilt_routes) {
  const ModDest dx = static_cast<ModDest>(static_cast<int>(ModDest::AMode1));
  const ModDest dy = static_cast<ModDest>(static_cast<int>(ModDest::AMode1) + 1);
  {
    Rig r;
    r.toVector();
    CHECK(r.a().mode == SynthMode::Vector);
    CHECK_EQ(r.routesTo(dx), 1);
    CHECK_EQ(r.routesTo(dy), 1);
    int sx = -1;
    for (int s = 0; s < config::kNumModSlots; ++s)
      if (r.synth.patch().matrix[static_cast<size_t>(s)].dest == dx) sx = s;
    REQUIRE(sx >= 0);
    CHECK(r.synth.patch().matrix[static_cast<size_t>(sx)].source == ModSource::ImuTiltX);
    CHECK_EQ(r.synth.patch().matrix[static_cast<size_t>(sx)].amount, 1.0f);
    // Away from VECTOR: both gone.
    r.tap(Key::Z);
    CHECK(r.a().mode != SynthMode::Vector);
    CHECK_EQ(r.routesTo(dx), 0);
    CHECK_EQ(r.routesTo(dy), 0);
    // Back, the X route changed by hand: it stays when the mode leaves.
    r.tap(Key::C);
    for (int s = 0; s < config::kNumModSlots; ++s) {
      ModSlot m = r.synth.patch().matrix[static_cast<size_t>(s)];
      if (m.dest == dx) {
        m.amount = 0.5f;
        r.synth.setMatrixSlot(s, m);
      }
    }
    r.tap(Key::Z);
    CHECK_EQ(r.routesTo(dx), 1);
    CHECK_EQ(r.routesTo(dy), 0);
    // Something routed to X already: nothing is added there.
    r.tap(Key::C);
    CHECK_EQ(r.routesTo(dx), 1);
    CHECK_EQ(r.routesTo(dy), 1);
  }
  {
    // A full matrix: a message, nothing made.
    Rig r;
    for (int s = 0; s < config::kNumModSlots; ++s) {
      ModSlot m;
      m.source = ModSource::Lfo1;
      m.dest = ModDest::Pitch;
      m.amount = 0.01f;
      r.synth.setMatrixSlot(s, m);
    }
    r.toVector();
    CHECK(r.a().mode == SynthMode::Vector);
    CHECK_EQ(r.routesTo(dx), 0);
    CHECK(!r.app.channelScreen().message().empty());
  }
}

TEST(ui, vector_screen_keys_and_path_edit) {
  Rig r;
  r.toVector();
  ui::ChannelScreen& cs = r.app.channelScreen();
  using Row = ui::ChannelScreen::Row;
  auto cur = [&]() { return cs.rows(0)[static_cast<size_t>(cs.state(0).row)]; };
  const ParamLayout& lay = *modeOps(SynthMode::Vector).layout;
  // The table: MODE, the plane and the path, CORNER, the corner's values (no
  // USER WAVE row unless its wave is USER; no path points).
  CHECK_EQ(static_cast<int>(cs.rows(0).size()), 16);
  CHECK(cs.softKeys(0)[0].label == std::string("CORNER"));
  // CORNER: to its row, then A -> B -> C -> D -> A.
  r.tap(Key::K4);
  CHECK(cur().kind == Row::Corner);
  CHECK_EQ(cs.state(0).corner, 0);
  r.tap(Key::K4);
  CHECK_EQ(cs.state(0).corner, 1);
  r.tap(Key::C);  // the arrows on the row too
  CHECK_EQ(cs.state(0).corner, 2);
  r.tap(Key::K4);
  r.tap(Key::K4);
  CHECK_EQ(cs.state(0).corner, 0);
  r.tap(Key::K4);  // B
  // WAVE / TUNE: that corner's rows.
  r.tap(Key::K5);
  CHECK(cur().kind == Row::Param);
  CHECK_EQ(cur().index, lay.find("b_wave"));
  for (int i = 0; i < 6; ++i) r.tap(Key::C);  // USER: its USER WAVE row appears
  CHECK_EQ(static_cast<int>(r.a().params[static_cast<size_t>(lay.find("b_wave"))]), 6);
  CHECK_EQ(static_cast<int>(cs.rows(0).size()), 17);
  r.tap(Key::K6);
  CHECK_EQ(cur().index, lay.find("b_tune"));
  r.tap(Key::C);
  CHECK_EQ(r.a().params[static_cast<size_t>(lay.find("b_tune"))], 1.0f);
  // LOOP: toggles.
  r.tap(Key::K8);
  CHECK_EQ(r.a().params[static_cast<size_t>(lay.find("path_loop"))], 0.0f);
  r.tap(Key::K8);
  CHECK_EQ(r.a().params[static_cast<size_t>(lay.find("path_loop"))], 1.0f);

  // PATH: the points on the picture.
  r.tap(Key::K7);
  CHECK(cs.pathEditing(0));
  CHECK(cs.softKeys(0)[1].label == std::string("PT ▶"));
  const int p1 = lay.find("p1_x");
  auto pv = [&](int point, int k) { return r.a().params[static_cast<size_t>(p1 + point * 4 + k)]; };
  const float x0 = pv(0, 0), y0 = pv(0, 1), t0 = pv(0, 2);
  r.tap(Key::C);
  r.tap(Key::C);
  r.tap(Key::F);
  CHECK_NEAR(pv(0, 0), x0 + 0.10f, 1e-4f);
  CHECK_NEAR(pv(0, 1), y0 + 0.05f, 1e-4f);
  r.tap(Key::C, {Key::Shift});  // the time to the next point
  CHECK(pv(0, 2) > t0);
  CHECK_NEAR(pv(0, 0), x0 + 0.10f, 1e-4f);
  r.tap(Key::K5);  // PT >
  CHECK_EQ(cs.state(0).point, 1);
  r.tap(Key::K4);
  r.tap(Key::K4);  // < PT, round
  CHECK_EQ(cs.state(0).point, 3);
  r.tap(Key::K6);  // + PT: the new point chosen
  CHECK_EQ(r.a().params[static_cast<size_t>(lay.find("path_points"))], 5.0f);
  CHECK_EQ(cs.state(0).point, 4);
  for (int i = 0; i < 6; ++i) r.tap(Key::K6);
  CHECK_EQ(r.a().params[static_cast<size_t>(lay.find("path_points"))], 8.0f);
  for (int i = 0; i < 9; ++i) r.tap(Key::K7);  // - PT down to 2
  CHECK_EQ(r.a().params[static_cast<size_t>(lay.find("path_points"))], 2.0f);
  CHECK_EQ(cs.state(0).point, 1);
  // With PATH SYNC the time is in beats.
  r.synth.setParam(0, lay.find("path_sync"), 1.0f);
  const float b0 = pv(1, 3);
  r.tap(Key::C, {Key::Shift});
  CHECK(pv(1, 3) > b0);
  r.tap(Key::Del);  // the point back to its default
  CHECK_EQ(pv(1, 3), lay.params[p1 + 4 + 3].def);
  r.tap(Key::Esc);
  CHECK(!cs.pathEditing(0));
  CHECK(cs.state(0).focus == ui::ChannelScreen::Focus::Body);  // ESC left the path only

  // Drawn in every language, sounding and silent, editing or not.
  for (const char* l : {"en", "ja", "zh-Hans", "zh-Hant"}) {
    REQUIRE(ui::setLanguage(langDir(), l));
    r.synth.setParam(0, lay.find("path"), 1.0f);
    r.tap(Key::K7);
    r.tap(Key::Esc);
    r.tap(Key::X);
  }
  ui::setLanguage(langDir(), "en");
  // The other screens draw a VECTOR channel too (PLAY's right column, PERF, PATCH).
  for (int i = 0; i < 12; ++i) r.tap(Key::Tab);
}
