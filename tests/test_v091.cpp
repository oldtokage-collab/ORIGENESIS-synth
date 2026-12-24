// v0.91: the SLOT and AMP pages. Engine: the slots' curves for the screen
// (ProcOps::responseDb / shape / position) checked against their own DSP,
// the AMP values edited while sounding (EventType::AmpSet), what the AMP /
// SLOT pages show of the sounding voice (DisplayTap::channelView). UI: the
// slot type with per-type memory, the jumps, SWAP, the AMP rows.
#include <cmath>
#include <string>
#include <vector>

#include "app.h"
#include "core/amp_params.h"
#include "core/engine.h"
#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "mod.h"
#include "patch_json.h"
#include "proc/proc.h"
#include "resource_loader.h"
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

void run(Engine& e, double ms, double* rms = nullptr) {
  const int frames = static_cast<int>(ms * kSr / 1000.0);
  std::vector<float> l(128), r(128);
  double acc = 0.0;
  int n = 0;
  for (int done = 0; done < frames; done += 128) {
    e.process(l.data(), r.data(), 128);
    if (done >= frames / 2)
      for (int i = 0; i < 128; ++i, ++n) acc += 0.5 * (l[static_cast<size_t>(i)] * l[static_cast<size_t>(i)] + r[static_cast<size_t>(i)] * r[static_cast<size_t>(i)]);
  }
  if (rms) *rms = n ? std::sqrt(acc / n) : 0.0;
}

// A sine through slot type `t` with `params` (its own reset / control /
// process, control every 32 samples); the level change in dB once settled.
double measuredDb(ProcType t, const std::array<float, kMaxProcParams>& params, double hz) {
  const ProcOps& po = procOps(t);
  ProcState st{};
  std::vector<float> work(po.workFloats(kSr));
  st.work = work.empty() ? nullptr : work.data();
  st.workSize = work.size();
  ProcContext ctx;
  ctx.sampleRate = kSr;
  ctx.params = params.data();
  ctx.period = 32;
  po.reset(st, ctx);
  double in2 = 0.0, out2 = 0.0;
  double ph = 0.0;
  const int total = static_cast<int>(kSr * 1.0);
  for (int pos = 0; pos < total; pos += 32) {
    po.control(st, ctx);
    float x[32];
    for (float& v : x) {
      v = static_cast<float>(0.25 * std::sin(2.0 * 3.141592653589793 * ph));
      ph += hz / kSr;
    }
    float y[32];
    std::copy(x, x + 32, y);
    po.process(st, PatchResources{}, y, nullptr, 32);
    if (pos > total / 2)
      for (int i = 0; i < 32; ++i) {
        in2 += x[i] * x[i];
        out2 += y[i] * y[i];
      }
  }
  return 10.0 * std::log10(out2 / in2);
}

std::array<float, kMaxProcParams> slotParams(ProcType t, std::initializer_list<std::pair<const char*, float>> set) {
  ProcSlotPatch sp;
  sp.setType(t);
  for (const auto& kv : set) sp.params[static_cast<size_t>(procOps(t).layout->find(kv.first))] = kv.second;
  return sp.params;
}

struct Rig {
  Engine engine;
  ui::Synth synth{engine};
  ui::App app{fonts(), &synth};
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  explicit Rig(const std::string& dir = "", int patch = -1) {
    engine.prepare(kSr);
    if (!dir.empty() && synth.scanPatches(dir) > patch && patch >= 0)
      synth.selectPatch(patch);
    else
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
    run(engine, 30.0);
    ms += 30.0;
    app.draw(canvas, ms);
  }
  void tap(Key k, std::initializer_list<Key> mods = {}) { act(k, 0, mods); }
  void down(Key k) { act(k, 1); }
  const ui::ChannelScreen::Row row() {
    const auto rs = app.channelScreen().rows(0);
    return rs[static_cast<size_t>(app.channelScreen().state(0).row)];
  }
};

}  // namespace

TEST(slots, curves_match_the_dsp) {
  struct Case {
    ProcType t;
    std::array<float, kMaxProcParams> p;
    std::vector<double> hz;
  };
  const std::vector<Case> cases = {
      {ProcType::Filter, slotParams(ProcType::Filter, {{"filter_type", 4}, {"cutoff", 1000}, {"reso", 0.5f}}), {300, 1000, 3000}},
      {ProcType::Filter, slotParams(ProcType::Filter, {{"filter_type", 1}, {"cutoff", 2000}, {"reso", 0.2f}}), {500, 2000, 6000}},
      {ProcType::Filter, slotParams(ProcType::Filter, {{"filter_type", 2}, {"cutoff", 800}, {"reso", 0.7f}}), {400, 800, 1600}},
      {ProcType::Filter, slotParams(ProcType::Filter, {{"filter_type", 8}, {"cutoff", 1500}, {"reso", 0.6f}}), {500, 1500, 4000}},
      {ProcType::Comb, slotParams(ProcType::Comb, {{"freq", 300}, {"keytrack", 0}, {"feedback", 0.7f}}), {300, 450, 900}},
      {ProcType::Formant, slotParams(ProcType::Formant, {{"vowel", 0.25f}}), {400, 1000, 1700}},
  };
  for (const Case& c : cases) {
    for (double hz : c.hz) {
      const double want = procOps(c.t).responseDb(c.p.data(), hz, kSr, 60.0);
      const double got = measuredDb(c.t, c.p, hz);
      if (std::fabs(want - got) > 0.6) std::printf("  %s %.0f Hz: curve %.2f dB, dsp %.2f dB\n", procOps(c.t).name, hz, want, got);
      CHECK(std::fabs(want - got) <= 0.6);
    }
  }
  // Ring: the modulator's gain; Shaper: the transfer (built-in soft clip).
  const PatchResources none{};
  const auto ring = slotParams(ProcType::Ring, {{"mix", 1.0f}});
  CHECK(std::fabs(procOps(ProcType::Ring).shape(ring.data(), none, 0.25f) - 1.0f) < 0.01f);
  CHECK(std::fabs(procOps(ProcType::Ring).shape(ring.data(), none, 0.75f) + 1.0f) < 0.01f);
  const auto sh = slotParams(ProcType::Shaper, {{"drive", 0.5f}});
  const ProcOps& so = procOps(ProcType::Shaper);
  CHECK(std::fabs(so.shape(sh.data(), none, 0.0f)) < 0.02f);
  CHECK(so.shape(sh.data(), none, 0.5f) > so.shape(sh.data(), none, 0.1f));
  CHECK(so.shape(sh.data(), none, -0.5f) < 0.0f);
  CHECK(procOps(ProcType::Filter).shape == nullptr && procOps(ProcType::Off).responseDb == nullptr);
}

TEST(engine, amp_values_while_sounding) {
  Engine e;
  e.prepare(kSr);
  Patch p = makeInitPatch();
  p.channels[0].amp.env = envAdsr(5.0f, 10.0f, 1.0f, 50.0f);
  sanitize(p);
  e.setPatch(p);
  run(e, 20.0);
  e.postEvent(Event::noteOn(60, 1.0f));
  double before = 0.0, after = 0.0;
  run(e, 200.0, &before);
  Event ev;
  ev.type = EventType::AmpSet;
  ev.data = 0;
  ev.note = static_cast<uint8_t>(AmpParam::Level);
  ev.value = 0.4f;  // from 0.8: -6 dB
  e.postEvent(ev);
  run(e, 100.0, &after);
  CHECK(!e.patchChangePending());
  CHECK(e.activeVoices() == 1);
  CHECK(std::fabs(20.0 * std::log10(after / before) + 6.02) < 0.5);
  // The table and the setter agree with the patch fields.
  Patch q = makeInitPatch();
  CHECK(setAmpParam(q, 1, static_cast<int>(AmpParam::Transpose), 7.4f));
  CHECK(q.channels[1].transpose == 7);
  CHECK(setAmpParam(q, 2, static_cast<int>(AmpParam::AdsrR), 99.0f));
  CHECK(q.masterAdsr.release == kMasterAdsrMaxTime);
  CHECK(!setAmpParam(q, 3, 0, 1.0f) && !setAmpParam(q, 0, kAmpParamCount, 1.0f));
  for (int i = 0; i < kAmpParamCount; ++i) CHECK(ampParam(makeInitPatch(), 0, i) == ampLayout().params[i].def);
}

TEST(engine, channel_view_follows_the_voice) {
  Engine e;
  e.prepare(kSr);
  Patch p = makeInitPatch();
  p.channels[0].amp.env = envAdsr(200.0f, 200.0f, 0.5f, 100.0f);
  sanitize(p);
  e.setPatch(p);
  run(e, 20.0);
  ChannelView v;
  e.postEvent(Event::noteOn(60, 1.0f));
  run(e, 50.0);
  CHECK(!e.display().channelView(0, v));  // nobody looks
  e.display().touch();
  run(e, 50.0);
  REQUIRE(e.display().channelView(0, v));
  CHECK(v.envSegment == 1);  // the attack
  const float f1 = v.envFraction;
  CHECK(f1 > 0.2f && f1 < 0.8f);
  CHECK(std::fabs(v.note - 60.0f) < 0.01f);
  CHECK(v.slot[0][1] == p.channels[0].slots[0].params[1]);  // no modulation: the patch's cutoff
  e.display().touch();
  run(e, 600.0);
  REQUIRE(e.display().channelView(0, v));
  CHECK(v.envSustain && std::fabs(v.envLevel - 0.5f) < 0.01f);
  // Image Filter: the read position moves.
  Patch img;
  REQUIRE(loadPatchFile(std::string(OG_SOURCE_DIR) + "/assets/patches/v0.4/08_imagefilter_bars.json", img).ok);
  FileResourceLoader loader(std::string(OG_SOURCE_DIR) + "/assets/patches/v0.4");
  e.setPatch(img, &loader);
  run(e, 100.0);
  e.postEvent(Event::noteOn(48, 1.0f));
  e.display().touch();
  run(e, 100.0);
  REQUIRE(e.display().channelView(0, v));
  const float a = v.slotPos[0];
  e.display().touch();
  run(e, 300.0);
  REQUIRE(e.display().channelView(0, v));
  CHECK(a >= 0.0f && v.slotPos[0] >= 0.0f && v.slotPos[0] != a);
  CHECK(v.slotPos[1] < 0.0f);  // slot 2 has no position
}

// v0.93 (Slot_Edit): TYPE steps the slot type, the table has the type's
// values and the routes; a route's slot is made when its amount leaves 0
// and removed when it returns there.
TEST(ui, slot_page) {
  Rig r;
  const auto& cs = r.app.channelScreen();
  r.tap(Key::Tab);
  r.tap(Key::X);  // SLOT 1
  r.tap(Key::C);  // into the page
  REQUIRE(cs.state(0).page == 1 && cs.state(0).focus == ui::ChannelScreen::Focus::Body);
  CHECK(r.synth.patch().channels[0].slots[0].type == ProcType::Off);  // the init patch: no rows
  CHECK(cs.rows(0).empty());
  r.tap(Key::X);  // nothing to move to
  r.tap(Key::K4);  // TYPE: OFF -> FILTER (a patch hand-over)
  CHECK(r.synth.patch().channels[0].slots[0].type == ProcType::Filter);
  run(r.engine, 100.0);
  r.tap(Key::K5);  // CUTOFF
  const int cutoff = procOps(ProcType::Filter).layout->find("cutoff");
  CHECK(r.row().kind == ui::ChannelScreen::Row::SlotParam && r.row().index == cutoff);
  const float c0 = r.synth.patch().channels[0].slots[0].params[static_cast<size_t>(cutoff)];
  r.tap(Key::C);
  const float c1 = r.synth.patch().channels[0].slots[0].params[static_cast<size_t>(cutoff)];
  CHECK(c1 > c0 * 1.05f && c1 < c0 * 1.07f);  // a semitone, as an event
  CHECK(!r.engine.patchChangePending());
  // TYPE / Shift+TYPE: FILTER -> COMB -> FILTER keeps the edited cutoff.
  r.tap(Key::K4);
  CHECK(r.synth.patch().channels[0].slots[0].type == ProcType::Comb);
  r.tap(Key::K4, {Key::Shift});
  CHECK(r.synth.patch().channels[0].slots[0].type == ProcType::Filter);
  CHECK(r.synth.patch().channels[0].slots[0].params[static_cast<size_t>(cutoff)] == c1);
  // ENV: the envelope route to the cutoff (the mockup's ENV 2 +0.40).
  r.tap(Key::K7);
  CHECK(r.row().kind == ui::ChannelScreen::Row::RouteBoth);
  CHECK(cs.routeSlot(0, 0) < 0);
  r.tap(Key::C);  // the amount leaves 0: a slot (ENV 1 -> A slot 1 cutoff)
  const int s = cs.routeSlot(0, 0);
  REQUIRE(s >= 0);
  CHECK(r.synth.patch().matrix[static_cast<size_t>(s)].source == ModSource::Env1);
  CHECK(std::fabs(r.synth.patch().matrix[static_cast<size_t>(s)].amount - 0.01f) < 1e-4f);
  r.tap(Key::Enter);  // the next envelope
  CHECK(r.synth.patch().matrix[static_cast<size_t>(s)].source == ModSource::Env2);
  r.tap(Key::Z);  // back to 0: the slot this screen made goes
  CHECK(r.synth.patch().matrix[static_cast<size_t>(s)].source == ModSource::None);
  CHECK(cs.routeSlot(0, 0) < 0);
  // VELOCITY: a fixed source.
  r.tap(Key::X);
  CHECK(r.row().kind == ui::ChannelScreen::Row::RouteAmt);
  // A full matrix says so.
  for (int i = 0; i < 16; ++i) {
    ModSlot m;
    m.source = ModSource::ModWheel;
    m.dest = ModDest::Pan;
    m.amount = 0.1f;
    r.synth.setMatrixSlot(i, m);
  }
  r.tap(Key::C);
  CHECK(cs.message().find("16") != std::string::npos);
  // SWAP.
  r.tap(Key::K8);
  CHECK(r.synth.patch().channels[0].slots[0].type == ProcType::Off);
  CHECK(r.synth.patch().channels[0].slots[1].type == ProcType::Filter);
  // Each page keeps its row.
  r.tap(Key::Esc);
  r.tap(Key::F);  // SOURCE
  CHECK(cs.state(0).page == 0 && cs.state(0).row == 0);
}

TEST(ui, amp_page) {
  Rig r;
  const auto& cs = r.app.channelScreen();
  r.tap(Key::Tab);
  for (int i = 0; i < 3; ++i) r.tap(Key::X);
  r.tap(Key::C);
  REQUIRE(cs.state(0).page == 3);
  CHECK(r.row().kind == ui::ChannelScreen::Row::Amp && r.row().index == 0);
  r.tap(Key::Z);  // LEVEL 80 % -> 79 %
  CHECK(std::fabs(r.synth.patch().channels[0].level - 0.79f) < 1e-4f);
  r.tap(Key::K7);  // ADSR
  CHECK(r.row().index == static_cast<int>(AmpParam::AdsrA));
  r.tap(Key::C);
  CHECK(std::fabs(r.synth.patch().masterAdsr.attack - 1.05f) < 1e-4f);
  r.tap(Key::Del);
  CHECK(r.synth.patch().masterAdsr.attack == 1.0f);
  CHECK(formatParam(ampLayout().params[static_cast<int>(AmpParam::Transpose)], -12.0f) == "-12 st");
  CHECK(!r.engine.patchChangePending());
  // v0.93: ENV opens the amp envelope on the MOD tab.
  r.tap(Key::K8);
  CHECK(r.app.tab() == ui::Tab::Mod);
  CHECK(ui::ModScreen::envId(r.app.modScreen().state().envIndex) == kAmpEnvId);
}
