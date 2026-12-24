// v0.98.8.6 (SPEC 19 #132): samples kept as 16-bit integers, their levels
// made only when needed (prepare's guess, a voice's ask), 48 sample slots,
// STRETCH up to the limit itself, and AUTO's check of the octave.
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "core/prepared_patch.h"
#include "core/resources.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "modes/mode.h"
#include "modes/mode_render.h"
#include "patch_json.h"
#include "patch_meta.h"
#include "sample_edit.h"
#include "synth.h"
#include "tapeset.h"
#include "test.h"

using namespace og;
using og::ui::Key;

namespace {

constexpr double kSr = 48000.0;
namespace fs = std::filesystem;

AudioData sine16(size_t frames, double hz, float amp) {
  AudioData a;
  a.channels = 1;
  a.sampleRate = kSr;
  a.samples.resize(1);
  a.samples[0].resize(frames);
  for (size_t i = 0; i < frames; ++i) {
    // On the 16-bit grid, as a 16-bit WAV reads.
    const double x = amp * std::sin(2.0 * 3.14159265358979 * hz * static_cast<double>(i) / kSr);
    a.samples[0][i] = static_cast<float>(std::lround(x * 32767.0)) / 32768.0f;
  }
  return a;
}

void tone(const fs::path& path, double hz) {
  AudioData a = sine16(24000, hz, 0.3f);
  REQUIRE(saveSampleWav(path.string(), a));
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

struct OctRig {
  Engine engine;
  ui::Synth synth{engine};
  ui::App app{fonts(), &synth};
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  explicit OctRig(const std::string& data) {
    engine.prepare(kSr);
    synth.scanData(data);
    synth.selectPatch(0);
    step();
  }
  void step() {
    std::vector<float> l(128), r(128);
    for (int i = 0; i < 6; ++i) engine.process(l.data(), r.data(), 128);
    ms += 30.0;
    app.draw(canvas, ms);
  }
  void waitCheck() {
    for (int i = 0; i < 2000 && app.channelScreen().octaveChecking(); ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      step();
    }
  }
  void tap(Key k) {
    std::vector<ui::KeyAction> acts;
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    step();
  }
  ui::ChannelScreen& cs() { return app.channelScreen(); }
  std::vector<int> roots() {
    std::vector<int> r;
    for (int i : cs().zones(0)) r.push_back(synth.patch().samples[static_cast<size_t>(i)].root);
    return r;
  }
};

// Tapes/oct/C3, E3, G3 holding C4, E4, G4 (named an octave low); a Tape on A.
fs::path makeOctData(const char* name) {
  const fs::path root = fs::path(OG_TEST_TMP_DIR) / name;
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root / "Tapes" / "oct");
  fs::create_directories(root / "Patches");
  tone(root / "Tapes/oct/C3.wav", 261.63);
  tone(root / "Tapes/oct/E3.wav", 329.63);
  tone(root / "Tapes/oct/G3.wav", 392.0);
  Patch p = makeInitPatch();
  p.setName("Tape Test");
  p.channels[0].enabled = true;
  p.channels[0].setMode(SynthMode::Tape);
  CHECK(savePatchFileWithMeta((root / "Patches/01_tape.json").string(), p, PatchMeta{}));
  return root;
}

}  // namespace

TEST(samples16, a_16_bit_sound_is_kept_exactly) {
  const AudioData a = sine16(4800, 440.0, 0.9f);
  SampleData d;
  d.build(a, kSr);
  REQUIRE(d.levels() == SampleData::kLevels);
  CHECK_EQ(d.scale(0), 1.0f / 32768.0f);
  for (size_t i = 0; i < a.samples[0].size(); ++i) REQUIRE(d.at(0, static_cast<int64_t>(i)) == a.samples[0][i]);
  // Guard samples stay silent.
  CHECK_EQ(d.data(0, 0)[-SampleData::kGuard], 0);
  CHECK_EQ(d.data(0, 0)[d.frames() + SampleData::kGuard - 1], 0);
  // 2 bytes a frame per level (was 4).
  size_t want = 0;
  for (int l = 0; l < d.levels(); ++l) want += static_cast<size_t>(d.frames(l) + 2 * SampleData::kGuard) * 2;
  CHECK_EQ(d.bytes(), want);
  // hermite() on the integers equals hermite() on the floats, bit for bit.
  std::vector<float> f(16);
  for (int i = 0; i < 16; ++i) f[static_cast<size_t>(i)] = d.at(0, 100 + i);
  for (float fr : {0.0f, 0.13f, 0.5f, 0.77f, 0.999f})
    CHECK(hermite(d.data(0, 0) + 104, fr, d.scale(0)) == hermite(f.data() + 4, fr));
}

TEST(samples16, a_loud_sound_gets_its_own_scale) {
  AudioData a;
  a.channels = 2;
  a.sampleRate = kSr;
  a.samples.assign(2, std::vector<float>(1000));
  for (size_t i = 0; i < 1000; ++i) {
    a.samples[0][i] = 2.5f * std::sin(0.01f * static_cast<float>(i));
    a.samples[1][i] = -0.5f * std::sin(0.02f * static_cast<float>(i));
  }
  SampleData d;
  d.build(a, kSr, 1);
  CHECK_EQ(d.channels(), 2);
  CHECK(d.scale(0) > 2.5f / 32768.0f);
  float err = 0.0f;
  for (int c = 0; c < 2; ++c)
    for (size_t i = 0; i < 1000; ++i) err = std::max(err, std::fabs(d.at(c, static_cast<int64_t>(i)) - a.samples[static_cast<size_t>(c)][i]));
  CHECK(err <= 0.5f * d.scale(0) + 1e-7f);  // half a step
}

TEST(samples16, levels_are_made_when_asked) {
  const AudioData a = sine16(9600, 220.0, 0.5f);
  SampleData eager;
  eager.build(a, kSr);
  SampleData lazy;
  lazy.build(a, kSr, 1);
  CHECK_EQ(lazy.levels(), 1);
  CHECK(lazy.bytes() < eager.bytes() * 6 / 10);
  CHECK(!lazy.missingAsked());
  CHECK_EQ(lazy.use(2), 0);  // the highest made; level 2 asked for
  CHECK(lazy.missingAsked());
  CHECK(lazy.buildAsked());
  CHECK_EQ(lazy.levels(), 3);
  CHECK(!lazy.missingAsked());
  CHECK_EQ(lazy.use(2), 2);
  // The same as made at once.
  for (int l = 0; l < 3; ++l) {
    REQUIRE(lazy.frames(l) == eager.frames(l));
    CHECK(std::memcmp(lazy.data(l, 0), eager.data(l, 0), static_cast<size_t>(lazy.frames(l)) * 2) == 0);
    CHECK_EQ(lazy.scale(l), eager.scale(l));
  }
  CHECK(!lazy.ensureLevels(2));  // made already
}

TEST(samples16, prepare_makes_the_levels_the_zone_reaches) {
  Patch p = makeInitPatch();
  p.channels[0].enabled = true;
  p.channels[0].setMode(SynthMode::Tape);
  p.samples[0].set("builtin:sine");  // root 60, keys 0..127: up to +67
  p.samples[1].set("builtin:sine");
  p.samples[1].root = 60;
  p.samples[1].highKey = 61;  // +1 (+2 for the bend): level 0 only
  p.samples[2].set("builtin:sine");
  p.samples[2].root = 60;
  p.samples[2].highKey = 66;  // +6 +2 = 8 semitones: rate 1.59, level 1
  CHECK_EQ(sampleLevelsFor(p, 0), SampleData::kLevels);
  CHECK_EQ(sampleLevelsFor(p, 1), 1);
  CHECK_EQ(sampleLevelsFor(p, 2), 2);
  p.channels[0].transpose = 12;  // the Tape plays an octave up
  CHECK_EQ(sampleLevelsFor(p, 1), 2);
  p.channels[0].transpose = 0;
  // A Granular channel reading slot 2: all of them.
  p.channels[1].enabled = true;
  p.channels[1].setMode(SynthMode::Granular);
  p.channels[1].setParam("sample", 2.0f);
  CHECK_EQ(sampleLevelsFor(p, 1), SampleData::kLevels);

  PreparedPatch pp;
  preparePatch(p, pp, nullptr, kSr);
  REQUIRE(pp.ownedSamples[2] != nullptr);
  CHECK_EQ(pp.ownedSamples[0]->levels(), SampleData::kLevels);
  CHECK_EQ(pp.ownedSamples[1]->levels(), SampleData::kLevels);
  CHECK_EQ(pp.ownedSamples[2]->levels(), 2);
  // Taken over by the next prepare, the levels a new zone reaches are added.
  ResourceReuse reuse = resourceReuseFrom(pp, kSr);
  Patch q = p;
  q.samples[2].highKey = 127;
  PreparedPatch pq;
  preparePatch(q, pq, nullptr, kSr, &reuse);
  CHECK(pq.ownedSamples[2] == pp.ownedSamples[2]);  // the same data
  CHECK_EQ(pq.ownedSamples[2]->levels(), SampleData::kLevels);
}

TEST(samples16, a_voice_above_the_levels_asks_for_them) {
  Patch p = makeInitPatch();
  p.channels[0].enabled = true;
  p.channels[0].setMode(SynthMode::Sampler);
  p.samples[0].set("builtin:sine");
  p.samples[0].root = 60;
  p.samples[0].highKey = 61;
  PreparedPatch pp;
  preparePatch(p, pp, nullptr, kSr);
  const SampleData& d = *pp.ownedSamples[0];
  REQUIRE(d.levels() == 1);
  // Two octaves up (rate 4: level 2): read from level 0 and asked for.
  AudioData out;
  REQUIRE(renderModeNote(SynthMode::Sampler, p.channels[0].params.data(), pp.res, 84.0, 0.05, kSr, out));
  CHECK(d.missingAsked());
  CHECK(buildAskedLevels(pp));
  CHECK_EQ(d.levels(), 3);
  // Played again: no more asks.
  REQUIRE(renderModeNote(SynthMode::Sampler, p.channels[0].params.data(), pp.res, 84.0, 0.05, kSr, out));
  CHECK(!d.missingAsked());
  float peak = 0.0f;
  for (float x : out.samples[0]) peak = std::max(peak, std::fabs(x));
  CHECK(peak > 0.1f);
  // The Tape asks the same way.
  Patch t = p;
  t.channels[0].setMode(SynthMode::Tape);
  PreparedPatch pt;
  preparePatch(t, pt, nullptr, kSr);
  const SampleData& dt = *pt.ownedSamples[0];
  REQUIRE(dt.levels() == 1);
  REQUIRE(renderModeNote(SynthMode::Tape, t.channels[0].params.data(), pt.res, 84.0, 0.2, kSr, out));
  CHECK(dt.missingAsked());
  CHECK(buildAskedLevels(pt));
  CHECK_EQ(dt.levels(), 3);
}

TEST(samples16, forty_eight_slots) {
  CHECK_EQ(kNumSampleSlots, 48);
  Patch p = makeInitPatch();
  p.samples[47].set("Tapes/last.wav");
  p.samples[47].root = 72;
  p.samples[47].group = 3;
  Patch back;
  REQUIRE(patchFromJson(patchToJson(p), back).ok);
  CHECK(std::string(back.samples[47].source.data()) == "Tapes/last.wav");
  CHECK_EQ(static_cast<int>(back.samples[47].root), 72);
  // Granular's and the Vocoder's SAMPLE reach slot 48.
  for (SynthMode m : {SynthMode::Granular, SynthMode::Vocoder}) {
    const ParamLayout& l = *modeOps(m).layout;
    bool found = false;
    for (int i = 0; i < l.count; ++i)
      if (std::strcmp(l.params[i].key, "sample") == 0) {
        found = true;
        CHECK_EQ(l.params[i].max, 48.0f);
      }
    CHECK(found);
  }
  // 48 zones are prepared and found.
  for (int i = 0; i < kNumSampleSlots; ++i) {
    p.samples[static_cast<size_t>(i)].set("builtin:sine");
    p.samples[static_cast<size_t>(i)].root = static_cast<uint8_t>(30 + i);
    p.samples[static_cast<size_t>(i)].lowKey = static_cast<uint8_t>(30 + i);
    p.samples[static_cast<size_t>(i)].highKey = static_cast<uint8_t>(30 + i);
    p.samples[static_cast<size_t>(i)].group = 0;
  }
  PreparedPatch pp;
  preparePatch(p, pp, nullptr, kSr);
  CHECK(pp.warnings.empty());
  CHECK(pp.res.findZone(0, 77, 100) == &pp.res.samples[47]);
  CHECK(pp.res.sample(48) == &pp.res.samples[47]);
  CHECK(pp.res.sample(49) == nullptr);
  // Each zone reaches its own root only (+2 for the bend < 7): level 0.
  CHECK_EQ(pp.ownedSamples[10]->levels(), 1);
}

TEST(samples16, stretch_up_to_the_limit_itself) {
  EditParams p;
  p.factor = 2.0;
  CHECK_EQ(editLength(30 * 48000, EditKind::Stretch, p), static_cast<size_t>(60 * 48000));
  const AudioData a = sine16(48000, 440.0, 0.5f);
  const AudioData st = editSample(a, EditKind::Stretch, p, 0, a.frames());
  CHECK_EQ(st.frames(), editLength(a.frames(), EditKind::Stretch, p));
  p.semitones = 7.0;
  const AudioData up = editSample(a, EditKind::Pitch, p, 0, a.frames());
  CHECK(editLength(a.frames(), EditKind::Pitch, p) >= up.frames());
  CHECK(editLength(a.frames(), EditKind::Pitch, p) <= up.frames() + 1);
}

TEST(samples16, octave_check_of_tapes) {
  const fs::path root = makeOctData("v09886_octave");
  std::vector<TapeEntry> t = {{"Tapes/oct/C3.wav", 48, 0, 50, 0.0f, 0.0f},
                              {"Tapes/oct/E3.wav", 52, 51, 53, 0.0f, 0.0f},
                              {"Tapes/oct/G3.wav", 55, 54, 127, 0.0f, 0.0f}};
  OctaveCheck r = checkTapeOctaves(root.string(), t);
  CHECK_EQ(r.checked, 3);
  CHECK_EQ(r.pitched, 3);
  CHECK_EQ(r.shift, 12);  // they sound an octave above their names
  // Named right: nothing to fix.
  std::vector<TapeEntry> right = t;
  shiftTapeRoots(right, 12);
  CHECK_EQ(right[0].root, 60);
  CHECK_EQ(right[0].high, 62);
  CHECK_EQ(right[2].low, 66);
  CHECK_EQ(checkTapeOctaves(root.string(), right).shift, 0);
  // Not all the same: nothing.
  std::vector<TapeEntry> mixed = t;
  mixed[1].root = 64;
  CHECK_EQ(checkTapeOctaves(root.string(), mixed).shift, 0);
  // A semitone off as well: not a plain octave.
  std::vector<TapeEntry> off = t;
  for (TapeEntry& e : off) e.root -= 2;
  CHECK_EQ(checkTapeOctaves(root.string(), off).shift, 0);
  // Named above B4 (an octave up would be over the detection's 1000 Hz):
  // not looked at; with fewer than two left, nothing is said.
  std::vector<TapeEntry> high = t;
  high[0].root = 72;
  high[1].root = 76;
  OctaveCheck h = checkTapeOctaves(root.string(), high);
  CHECK_EQ(h.checked, 0);
  CHECK_EQ(h.shift, 0);
  // Stopped: nothing.
  std::atomic<bool> stop{true};
  CHECK_EQ(checkTapeOctaves(root.string(), t, 5, &stop).checked, 0);
}

TEST(samples16, auto_asks_and_fixes_the_roots) {
  const fs::path root = makeOctData("v09886_auto");
  for (int answer = 0; answer < 3; ++answer) {  // ENTER, another key, ESC
    OctRig r(root.string());
    r.tap(Key::Tab);
    r.tap(Key::C);
    r.tap(Key::K4);  // TAPESET
    r.tap(Key::K4);  // EDIT
    r.tap(Key::K7);  // AUTO
    REQUIRE(r.cs().autoListOpen(0));
    r.tap(Key::Enter);  // Tapes/oct/
    r.waitCheck();
    REQUIRE(r.cs().octaveAsked());
    CHECK_EQ(r.cs().octaveShift(), 12);
    CHECK(r.cs().zones(0).empty());  // nothing loaded yet
    r.tap(answer == 0 ? Key::Enter : answer == 1 ? Key::Z : Key::Esc);
    CHECK(!r.cs().octaveAsked());
    if (answer == 0) {
      CHECK((r.roots() == std::vector<int>{60, 64, 67}));
      CHECK(!r.cs().autoListOpen(0));
    } else if (answer == 1) {
      CHECK((r.roots() == std::vector<int>{48, 52, 55}));
    } else {
      CHECK(r.cs().zones(0).empty());
      CHECK(r.cs().autoListOpen(0));
    }
  }
}
