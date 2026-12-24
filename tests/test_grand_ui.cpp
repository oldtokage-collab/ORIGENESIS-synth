// GRAND on the screens: chosen, its rows turned, played and randomized; its picture; the amp
// that comes and goes with it; the clock hold's row.
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "core/random_patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "gfx/theme.h"
#include "i18n.h"
#include "input/input.h"
#include "modes/grand.h"
#include "modes/mode.h"
#include "patch_json.h"
#include "synth.h"
#include "test.h"
#include "viz_data.h"
#include "widgets.h"

using namespace og;
using ui::Key;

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

}  // namespace

TEST(grand, chosen_and_turned_on_the_screen) {
  Engine engine;
  engine.prepare(48000.0);
  ui::Synth synth{engine};
  synth.useInitPatch();
  ui::App app{fonts(), &synth};
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  std::vector<float> l(128), r(128);
  const auto tap = [&](Key k) {
    std::vector<ui::KeyAction> acts;
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    ms += 30.0;
    engine.process(l.data(), r.data(), 128);
    app.draw(canvas, ms);
  };
  while (app.tab() != ui::Tab::A) tap(Key::Tab);
  if (app.channelScreen().state(0).focus != ui::ChannelScreen::Focus::Body) tap(Key::C);
  const auto& ch = [&]() -> const ChannelPatch& { return synth.patch().channels[0]; };
  for (int i = 0; i < kSynthModeCount && ch().mode != SynthMode::Grand; ++i) tap(Key::C);
  REQUIRE(ch().mode == SynthMode::Grand);
  CHECK_EQ(static_cast<int>(app.channelScreen().rows(0).size()), 1 + grand::kParamCount);
  synth.noteOn(48, 0.9f);
  for (int i = 0; i < grand::kParamCount; ++i) {
    tap(Key::X);  // the next row
    const float before = ch().params[static_cast<size_t>(i)];
    tap(Key::C);
    const float up = ch().params[static_cast<size_t>(i)];
    tap(Key::Z);
    if (!(up > before)) ogtest::fail(__FILE__, __LINE__, "row " + std::to_string(i) + " does not turn");
  }
  for (Key k : {Key::K4, Key::K5, Key::K6, Key::K7, Key::K8}) tap(k);
  for (int i = 0; i < 12; ++i) tap(Key::Tab);  // every tab draws with it
  CHECK(engine.stats().nonFiniteSamples == 0);
}

TEST(grand, random_leaves_it_alone_or_replaces_it) {
  // A whole random patch never has it: the patches the seeds gave before stay the same.
  for (uint32_t seed = 1; seed < 400; ++seed)
    for (const ChannelPatch& c : makeRandomPatch(seed).patch.channels) CHECK(c.mode != SynthMode::Grand);
  // CHANGE MODE gives another mode, as before.
  for (uint32_t seed = 1; seed < 60; ++seed) {
    Patch p = makeInitPatch();
    p.channels[0].setMode(SynthMode::Grand);
    CHECK(randomizeChannel(p, 0, false, seed).ok);
    CHECK(p.channels[0].mode != SynthMode::Grand);
  }
}

namespace {
bool sameEnv(const EnvelopeDef& a, const EnvelopeDef& b) {
  if (a.numPoints != b.numPoints || a.sustainPoint != b.sustainPoint) return false;
  for (int i = 0; i < a.numPoints; ++i) {
    const EnvPoint &x = a.points[static_cast<size_t>(i)], &y = b.points[static_cast<size_t>(i)];
    if (x.time != y.time || x.level != y.level || x.slope != y.slope || x.curve != y.curve || x.group != y.group) return false;
  }
  return true;
}
struct Play {
  Engine engine;
  ui::Synth synth{engine};
  std::vector<float> l = std::vector<float>(128), r = std::vector<float>(128);
  Play() {
    engine.prepare(48000.0);
    synth.useInitPatch();
  }
  void run(double seconds) {
    for (int n = static_cast<int>(seconds * 48000.0 / 128.0); n > 0; --n) {
      engine.process(l.data(), r.data(), 128);
      synth.pollLoad();
    }
  }
  const ChannelPatch& ch(int c = 0) const { return synth.patch().channels[static_cast<size_t>(c)]; }
};
}  // namespace

TEST(grand, random_same_mode_moves_the_knobs_only) {
  Patch first = makeInitPatch();
  first.channels[0].setMode(SynthMode::Grand);
  first.channels[0].level = 0.7f;
  first.channels[0].pan = 0.25f;
  first.channels[0].amp.env = grand::pianoAmpEnv();
  first.channels[0].amp.velSens = 0.0f;
  first.channels[0].slots[0].setType(ProcType::Filter);
  first.matrix[0].source = ModSource::Lfo1;
  first.matrix[0].dest = ModDest::ChALevel;
  first.matrix[0].amount = 0.5f;
  bool moved = false;
  for (uint32_t seed = 1; seed < 300; ++seed) {
    Patch p = first;
    const RandomChannelResult res = randomizeChannel(p, 0, true, seed);
    CHECK(res.ok && res.mode == SynthMode::Grand && res.modAdded == 0);
    for (int i = 0; i < grand::kParamCount; ++i) {
      const float v = p.channels[0].params[static_cast<size_t>(i)];
      CHECK(v >= 0.25f && v <= 0.6875f);  // mild: around the middle
      if (v != 0.5f) moved = true;
      p.channels[0].params[static_cast<size_t>(i)] = first.channels[0].params[static_cast<size_t>(i)];
    }
    CHECK(patchToJson(p) == patchToJson(first));  // nothing else moved
  }
  CHECK(moved);
  // A channel that is off has no mode to keep: another one, as before.
  Patch off = first;
  off.channels[0].enabled = false;
  CHECK(randomizeChannel(off, 0, true, 5).ok);
  CHECK(off.channels[0].mode != SynthMode::Grand);
}

TEST(grand, chosen_brings_the_pianos_amp_and_left_gives_the_old_one_back) {
  Play p;
  p.synth.setChannelMode(0, true, SynthMode::FM);
  const AmpPatch fm = p.ch().amp;
  p.synth.setChannelMode(0, true, SynthMode::Additive);  // the other modes: the amp stays, as ever
  CHECK(sameEnv(p.ch().amp.env, fm.env) && p.ch().amp.velSens == fm.velSens);
  p.synth.setAmpParam(0, 0, 0.6f);  // LEVEL: the channel's, not the mode's
  const float level = p.ch().level;
  p.synth.setChannelMode(0, true, SynthMode::Grand);
  CHECK(grand::isPianoAmpEnv(p.ch().amp.env));
  CHECK_EQ(p.ch().amp.velSens, 0.0f);
  CHECK_EQ(p.ch().level, level);
  // The author's own change to the piano's amp waits for its return.
  p.synth.setEnvField(16, 3, EnvField::Time, 250.0f);
  const EnvelopeDef own = p.ch().amp.env;
  CHECK(!grand::isPianoAmpEnv(own));
  p.synth.setChannelMode(0, true, SynthMode::VA);
  CHECK(sameEnv(p.ch().amp.env, fm.env) && p.ch().amp.velSens == fm.velSens);
  p.synth.setChannelMode(0, true, SynthMode::Grand);
  CHECK(sameEnv(p.ch().amp.env, own));
  // Switched off and on again: nothing moves.
  p.synth.setChannelMode(0, false, SynthMode::Grand);
  p.synth.setChannelMode(0, true, SynthMode::Grand);
  CHECK(sameEnv(p.ch().amp.env, own));
  // The other channels have their own.
  CHECK(!grand::isPianoAmpEnv(p.ch(1).amp.env));
  // SAME MODE keeps the memory, another mode drops it.
  p.synth.randomizeChannel(0, true, 3);
  CHECK(p.ch().mode == SynthMode::Grand && sameEnv(p.ch().amp.env, own));
  p.synth.setChannelMode(0, true, SynthMode::VA);
  CHECK(sameEnv(p.ch().amp.env, fm.env));
}

TEST(grand, left_in_a_patch_saved_with_it) {
  // The factory patch: its amp is the one GRAND brings, and the first other mode does not sound for 30 s.
  Play p;
  Patch file;
  REQUIRE(loadPatchFile(std::string(OG_SOURCE_DIR) + "/patches/factory/01_Concert_Grand_Piano.json", file).ok);
  CHECK(sameEnv(file.channels[0].amp.env, grand::pianoAmpEnv()));
  CHECK_EQ(file.channels[0].amp.velSens, grand::kPianoAmpVelSens);
  p.synth.setPatchFromCard(file, PatchMeta{});
  REQUIRE(p.ch().mode == SynthMode::Grand);
  p.synth.setChannelMode(0, true, SynthMode::VA);
  CHECK(sameEnv(p.ch().amp.env, AmpPatch{}.env));
  CHECK_EQ(p.ch().amp.velSens, AmpPatch{}.velSens);
}

TEST(grand, chosen_on_the_screen_it_rings_like_the_patch) {
  // Init, GRAND chosen, a key held for 2 s and let go with the pedal down: as loud as the factory
  // patch's piano without its room, and not cut.
  const auto tail = [](Play& p) {
    p.run(0.1);
    p.engine.postEvent(Event::make(EventType::Sustain, 1.0f));
    p.engine.postEvent(Event::noteOn(48, 0.8f));
    p.run(1.0);
    p.engine.postEvent(Event::noteOff(48));
    p.run(2.0);
    double s = 0.0;
    for (int i = 0; i < 40; ++i) {
      p.engine.process(p.l.data(), p.r.data(), 128);
      for (float v : p.l) s += static_cast<double>(v) * v;
    }
    return std::sqrt(s / (40.0 * 128.0));
  };
  Play a, b;
  a.synth.setChannelMode(0, true, SynthMode::Grand);
  Patch file;
  REQUIRE(loadPatchFile(std::string(OG_SOURCE_DIR) + "/patches/factory/01_Concert_Grand_Piano.json", file).ok);
  file.fx = a.synth.patch().fx;
  file.channels[0].level = a.ch().level;
  b.synth.setPatchFromCard(file, PatchMeta{});
  const double x = tail(a), y = tail(b);
  std::printf("  3 s after the strike: chosen %.5f, the patch %.5f\n", x, y);
  CHECK(y > 1e-4);
  CHECK(std::fabs(x - y) < 0.02 * y);
}

// A note more than the voices takes one over 45 ms: the screens never say "9/8".
TEST(grand, never_more_voices_shown_than_there_are) {
  Play p;
  p.synth.setChannelMode(0, true, SynthMode::Grand);
  p.run(0.1);
  int more = 0, most = 0;
  for (int k = 0; k < 24; ++k) {
    p.engine.postEvent(Event::noteOn(40 + k, 0.8f));
    for (int i = 0; i < 8; ++i) {
      p.run(0.003);
      if (p.engine.activeVoices() > p.synth.voiceCount()) ++more;
      most = std::max(most, p.synth.shownVoices());
    }
  }
  CHECK(more > 0);  // the case is there
  CHECK_EQ(most, p.synth.voiceCount());
}

TEST(grand, what_the_picture_is_told) {
  Play p;
  p.synth.setChannelMode(0, true, SynthMode::Grand);
  p.run(0.1);
  DisplayTap& tap = p.engine.display();
  ModeDisplay d;
  tap.touch();
  p.run(0.02);
  CHECK(!tap.modeDisplay(0, d));  // silence: nothing
  p.synth.noteOn(40, 1.0f);
  p.synth.noteOn(76, 0.2f);
  tap.touch();
  p.run(0.1);
  REQUIRE(tap.modeDisplay(0, d));
  REQUIRE(d.heads == 2);
  const int lo = d.headNote[0] == 40 ? 0 : 1, hi = 1 - lo;
  CHECK_EQ(static_cast<int>(d.headNote[static_cast<size_t>(hi)]), 76);
  CHECK(d.headHeld[0] && d.headHeld[1]);
  CHECK(d.headVel[static_cast<size_t>(lo)] > 0.95f && d.headVel[static_cast<size_t>(hi)] < 0.25f);
  CHECK(d.headAge[0] > 0.05f && d.headAge[0] < 0.2f);
  std::printf("  level 0.1 s after the strike: E2 at 127 %.2f, E5 at 25 %.2f\n", static_cast<double>(d.headLevel[static_cast<size_t>(lo)]),
              static_cast<double>(d.headLevel[static_cast<size_t>(hi)]));
  CHECK(d.headLevel[static_cast<size_t>(lo)] > d.headLevel[static_cast<size_t>(hi)] + 0.1f);
  CHECK(d.headLevel[static_cast<size_t>(hi)] > 0.15f);
  const float loud = d.headLevel[static_cast<size_t>(lo)];
  for (int i = 0; i < 20; ++i) tap.touch(), p.run(0.1);
  REQUIRE(tap.modeDisplay(0, d) && d.heads == 2);
  const int lo2 = d.headNote[0] == 40 ? 0 : 1;
  CHECK(d.headLevel[static_cast<size_t>(lo2)] < loud && d.headLevel[static_cast<size_t>(lo2)] > 0.2f);
  p.synth.noteOff(40);
  tap.touch();
  p.run(0.03);
  REQUIRE(tap.modeDisplay(0, d));
  for (int i = 0; i < d.heads; ++i)
    if (d.headNote[static_cast<size_t>(i)] == 40) CHECK(!d.headHeld[static_cast<size_t>(i)]);
}

TEST(grand, the_plan_of_the_piano) {
  const ui::GrandPlan& g = ui::grandPlan();
  int black = 0;
  for (size_t k = 0; k < 88; ++k) {
    black += g.black[k];
    CHECK(g.x[k] > 0.0f && g.x[k] < 1.0f);
    if (k) CHECK(g.x[k] > g.x[k - 1]);                   // left to right
    CHECK(g.end[k] > ui::grandRimY(g.x[k]));             // the bridge is on the soundboard
    CHECK(g.end[k] < 0.9f);
  }
  CHECK_EQ(black, 36);
  CHECK(g.end[87] > g.end[0] + 0.4f);                    // long in the bass, short in the treble
}

TEST(grand, the_picture_moves_with_the_keys) {
  // In every colour preset and language: something is drawn, it changes while a note sounds,
  // and it lies inside its panel (the value table beside it stays).
  Play p;
  p.synth.setChannelMode(0, true, SynthMode::Grand);
  ui::App app{fonts(), &p.synth};
  ui::Input in;
  double ms = 0.0;
  const auto tap = [&](Key k) {
    std::vector<ui::KeyAction> acts;
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    ms += 30.0;
  };
  while (app.tab() != ui::Tab::A) tap(Key::Tab);
  const auto differs = [](const ui::Canvas& a, const ui::Canvas& b, int x0, int x1, int y0, int y1) {
    int n = 0;
    for (int y = y0; y < y1; ++y)
      for (int x = x0; x < x1; ++x) n += a.at(x, y) != b.at(x, y);
    return n;
  };
  ui::Canvas quiet, one, later, glow;
  for (UiTheme t : {UiTheme::Glow, UiTheme::OffWhite, UiTheme::Cud, UiTheme::HighContrast}) {
    ui::theme::apply(t);
    p.engine.display().touch();
    p.run(0.05);
    app.draw(quiet, ms += 40.0, true);  // a theme alone is no reason to draw again
    if (t == UiTheme::Glow) glow = quiet;
    else CHECK(differs(quiet, glow, 66, 196, 21, 131) > 1000);
    p.synth.noteOn(45, 1.0f);
    p.run(0.03);
    app.draw(one, ms += 40.0);
    p.run(0.03);
    app.draw(later, ms += 40.0);
    CHECK(differs(quiet, one, 66, 196, 21, 131) > 150);   // the string, the key, the rings, the name
    CHECK(differs(one, later, 66, 196, 21, 131) > 60);    // it moves
    CHECK_EQ(differs(quiet, one, 200, 313, 21, 131), 0);  // the table does not
    p.synth.noteOff(45);
    for (int i = 0; i < 30; ++i) p.engine.display().touch(), p.run(0.1);
    app.draw(later, ms += 40.0);
    CHECK(differs(quiet, later, 66, 196, 21, 131) < 20);  // at rest again
  }
  ui::theme::apply(UiTheme::Glow);
}

TEST(grand, a_text_for_every_knob_in_every_language) {
  const std::string was = ui::languageCode(), dir = std::string(OG_SOURCE_DIR) + "/lang";
  for (const char* lang : {"en", "ja", "zh-Hans", "zh-Hant"}) {
    REQUIRE(ui::setLanguage(dir, lang));
    for (const char* k : {"play", "bright", "hammer", "decay", "body", "motion", "noise", "width"}) {
      const std::string key = std::string("ch.grand_") + k, text = ui::tr(key.c_str());
      CHECK(text != key && !text.empty());
      // It fits the two lines under the picture.
      const std::vector<std::string> lines = ui::wrapText(fonts(), ui::Face::Text, ui::theme::kTiny, text, 122, 9);
      if (lines.size() > 2) ogtest::fail(__FILE__, __LINE__, std::string(lang) + " " + key + " is too long");
    }
    // SET > AUDIO: three lines.
    CHECK(ui::wrapText(fonts(), ui::Face::Text, ui::theme::kTiny, ui::tr("set.clock_hold_note"), 241, 9).size() <= 3u);
  }
  ui::setLanguage(dir, was);
}

TEST(grand, clock_hold_on_the_screen) {
  Play p;
  ui::App app{fonts(), &p.synth};
  CHECK(p.synth.device().clockHold);
  ui::Input in;
  double ms = 0.0;
  ui::Canvas canvas;
  const auto tap = [&](Key k) {
    std::vector<ui::KeyAction> acts;
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    app.draw(canvas, ms += 30.0);
  };
  while (app.tab() != ui::Tab::Set) tap(Key::Tab);
  for (int i = 0; i < ui::SetScreen::Audio; ++i) tap(Key::X);
  REQUIRE(app.setScreen().state().page == ui::SetScreen::Audio);
  tap(Key::Enter);
  for (int i = 0; i < 5; ++i) tap(Key::X);
  CHECK_EQ(app.setScreen().state().row[ui::SetScreen::Audio], 5);
  tap(Key::Z);
  CHECK(!p.synth.device().clockHold);
  tap(Key::C);
  CHECK(p.synth.device().clockHold);
}
