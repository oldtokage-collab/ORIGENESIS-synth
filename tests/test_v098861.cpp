// v0.98.8.6.1 (SPEC 19 #133): the fixes of Gemini's review of v0.98.8.5.1 ..
// v0.98.8.6 (a Granular display on a level not made, the picker's SPACE, EDIT's
// SAVE in a subfolder, questions take every key, -32768 kept), the picture's
// ratio and Image Synth's TIME (FIXED / BY WIDTH).
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "app.h"
#include "core/develop.h"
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
#include "smp.h"
#include "synth.h"
#include "test.h"

using namespace og;
using og::ui::Key;

namespace {

constexpr double kSr = 48000.0;
namespace fs = std::filesystem;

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
  Rig(const std::string& data, int patch) {
    engine.prepare(kSr);
    synth.scanData(data);
    synth.selectPatch(patch);
    step();
  }
  void step() {
    std::vector<float> l(128), r(128);
    for (int i = 0; i < 6; ++i) engine.process(l.data(), r.data(), 128);
    ms += 30.0;
    app.draw(canvas, ms);
  }
  void waitWhile(const std::function<bool()>& f) {
    for (int i = 0; i < 2000 && f(); ++i) {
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
  bool toParam(int ch, const char* key) {
    const ChannelPatch& cp = synth.patch().channels[static_cast<size_t>(ch)];
    const int want = modeOps(cp.mode).layout->find(key);
    for (int i = 0; i < 30; ++i) {
      const auto rs = cs().rows(ch);
      const auto& r = rs[static_cast<size_t>(cs().state(ch).row)];
      if (r.kind == ui::ChannelScreen::Row::Param && r.index == want) return true;
      tap(Key::X);
    }
    return false;
  }
  std::vector<int> roots() {
    std::vector<int> r;
    for (int i : cs().zones(0)) r.push_back(synth.patch().samples[static_cast<size_t>(i)].root);
    return r;
  }
};

void tone(const fs::path& path, double hz) {
  AudioData a;
  a.channels = 1;
  a.sampleRate = kSr;
  a.samples.assign(1, std::vector<float>(24000));
  for (size_t i = 0; i < a.samples[0].size(); ++i)
    a.samples[0][i] = 0.3f * static_cast<float>(std::sin(2.0 * 3.14159265358979 * hz * static_cast<double>(i) / kSr));
  REQUIRE(saveSampleWav(path.string(), a));
}

// A grey picture, `w` x `h`, every pixel `v`.
ImageGrid picture(int w, int h, float v) {
  ImageData img;
  img.width = w;
  img.height = h;
  img.channels = 1;
  img.pixels.assign(static_cast<size_t>(w) * h, v);
  ImageGrid g;
  g.build(img);
  return g;
}

double rms(const std::vector<float>& x, double from, double to) {
  const size_t a = static_cast<size_t>(from * kSr), b = std::min(x.size(), static_cast<size_t>(to * kSr));
  double s = 0.0;
  for (size_t i = a; i < b; ++i) s += static_cast<double>(x[i]) * x[i];
  return b > a ? std::sqrt(s / static_cast<double>(b - a)) : 0.0;
}

}  // namespace

TEST(review098861, granular_display_skips_levels_not_made) {
  Patch p = makeInitPatch();
  p.channels[0].enabled = true;
  p.channels[0].setMode(SynthMode::Granular);
  p.channels[0].setParam("pitch", 24.0f);  // grains two octaves up: level 2
  p.samples[0].set("builtin:sine");        // read by the Granular: every level
  p.samples[1].set("builtin:sine");
  p.samples[1].highKey = 61;  // level 0 only
  PreparedPatch pp;
  preparePatch(p, pp, nullptr, kSr);
  REQUIRE(pp.ownedSamples[0]->levels() == SampleData::kLevels);
  REQUIRE(pp.ownedSamples[1]->levels() == 1);
  const ModeOps& ops = modeOps(SynthMode::Granular);
  auto st = std::make_unique<ModeVoiceState>();
  std::vector<float> work(ops.workFloats(kSr) + 1, 0.0f);
  st->work = work.data();
  st->workSize = ops.workFloats(kSr);
  static const float kOnes[16] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
  ModeShared shared;
  std::array<float, kMaxModeParams> params = p.channels[0].params;
  ModeContext ctx;
  ctx.sampleRate = kSr;
  ctx.params = params.data();
  ctx.env = kOnes;
  ctx.res = &pp.res;
  ctx.shared = &shared;
  ops.noteOn(*st, ctx);
  float l[32], r[32];
  for (int k = 0; k < 400; ++k) {  // 0.27 s: grains sounding
    ctx.time = k * 32;
    ops.control(*st, ctx);
    ops.render(*st, pp.res, l, r, 32);
  }
  ModeDisplay before;
  ops.display(*st, params.data(), pp.res, before);
  CHECK(before.grains > 0);
  // SAMPLE moved to slot 2 while the grains sound: the screen reads no level 2 there.
  params[static_cast<size_t>(modeOps(SynthMode::Granular).layout->find("sample"))] = 2.0f;
  ops.control(*st, ctx);
  ops.render(*st, pp.res, l, r, 32);
  ModeDisplay after;
  ops.display(*st, params.data(), pp.res, after);
  CHECK(after.grains < before.grains);
}

TEST(review098861, minus_full_scale_kept_exactly) {
  AudioData a;
  a.channels = 1;
  a.sampleRate = kSr;
  a.samples.assign(1, std::vector<float>(1000));
  for (size_t i = 0; i < 1000; ++i) a.samples[0][i] = static_cast<float>(static_cast<int>(i * 61 % 65536) - 32768) / 32768.0f;
  a.samples[0][5] = -1.0f;                 // -32768
  a.samples[0][6] = 32767.0f / 32768.0f;   // 32767
  SampleData d;
  d.build(a, kSr, 1);
  CHECK_EQ(d.scale(0), 1.0f / 32768.0f);
  for (size_t i = 0; i < 1000; ++i) REQUIRE(d.at(0, static_cast<int64_t>(i)) == a.samples[0][i]);
  // Louder than 16 bits on the negative side only: the negative peak at -32768.
  a.samples[0][7] = -2.0f;
  SampleData e;
  e.build(a, kSr, 1);
  CHECK_EQ(e.scale(0), 2.0f / 32768.0f);
  CHECK_EQ(e.at(0, 7), -2.0f);
}

TEST(review098861, edit_saves_next_to_the_file_in_a_subfolder) {
  const fs::path root = fs::path(OG_TEST_TMP_DIR) / "v098861_editrel";
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root / "Tapes" / "MK2 Flute");
  CHECK(ui::nextEditRel(root.string(), "Tapes/MK2 Flute/MK2Flute-C4.wav") == "Tapes/MK2 Flute/MK2Flute-C4_e1.wav");
  CHECK(ui::nextEditRel(root.string(), "Samples/REC_001.wav") == "Samples/REC_001_e1.wav");
}

TEST(review098861, picker_space_at_once_finds_the_pitch) {
  Rig r(OG_TEST_DATA_DIR, 6);  // 07 Granular Voice Cloud
  REQUIRE(r.synth.patch().channels[0].mode == SynthMode::Granular);
  r.tap(Key::Tab);
  r.tap(Key::C);
  REQUIRE(r.toParam(0, "sample"));
  r.tap(Key::Enter);
  REQUIRE(r.cs().pickerOpen());
  r.tap(Key::F);      // another file ...
  r.tap(Key::Space);  // ... and SPACE before its job starts (30 ms)
  const std::string src = r.cs().picker()->source(r.cs().picker()->row());
  CHECK(r.engine.previewPlaying() != 0u);
  r.waitWhile([&] { return !r.cs().picker()->pitchKnown(src); });
  CHECK(r.cs().picker()->pitchKnown(src));  // was left "checking..." for good
}

TEST(review098861, a_question_takes_space) {
  const fs::path root = fs::path(OG_TEST_TMP_DIR) / "v098861_question";
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root / "Tapes" / "oct");
  fs::create_directories(root / "Patches");
  tone(root / "Tapes/oct/C3.wav", 261.63);  // named an octave low
  tone(root / "Tapes/oct/E3.wav", 329.63);
  tone(root / "Tapes/oct/G3.wav", 392.0);
  Patch p = makeInitPatch();
  p.channels[0].enabled = true;
  p.channels[0].setMode(SynthMode::Tape);
  REQUIRE(savePatchFileWithMeta((root / "Patches/01_tape.json").string(), p, PatchMeta{}));
  Rig r(root.string(), 0);
  r.tap(Key::Tab);
  r.tap(Key::C);
  r.tap(Key::K4);  // TAPESET
  r.tap(Key::K4);  // EDIT
  r.tap(Key::K7);  // AUTO
  r.tap(Key::Enter);
  r.waitWhile([&] { return r.cs().octaveChecking(); });
  REQUIRE(r.cs().octaveAsked());
  REQUIRE(r.cs().questionOpen());
  r.tap(Key::Space);  // "another key": as named, nothing previewed
  CHECK(!r.cs().octaveAsked());
  CHECK((r.roots() == std::vector<int>{48, 52, 55}));
  CHECK_EQ(r.engine.previewPlaying(), 0u);
}

TEST(review098861, picture_ratio_and_width_share) {
  ImageGrid g = picture(200, 100, 0.8f);
  CHECK_NEAR(g.aspect(), 2.0, 1e-6);
  CHECK_EQ(g.widthShare(), 1.0f);
  ImageDeveloper dev;
  DevelopSettings d;
  d.cropLeft = 25.0f;
  d.cropRight = 25.0f;
  ImageGrid out;
  dev.run(g, d, 1u, out);
  CHECK_NEAR(out.aspect(), 1.0, 1e-4);  // half the width: square
  CHECK_NEAR(out.widthShare(), 0.5, 1e-4);
  d.cropTop = 50.0f;  // and half the height
  dev.run(g, d, 1u, out);
  CHECK_NEAR(out.aspect(), 2.0, 1e-4);
  CHECK_NEAR(out.widthShare(), 0.5, 1e-4);
  DevelopSettings plain;
  plain.exposure = 0.5f;  // developed, not cropped
  dev.run(g, plain, 1u, out);
  CHECK_NEAR(out.aspect(), 2.0, 1e-4);
  CHECK_EQ(out.widthShare(), 1.0f);
}

TEST(review098861, image_synth_time_by_width) {
  ImageGrid g = picture(200, 100, 0.9f);
  ImageDeveloper dev;
  DevelopSettings d;
  d.cropLeft = 25.0f;
  d.cropRight = 25.0f;
  ImageGrid cropped;
  dev.run(g, d, 1u, cropped);
  PatchResources res;
  res.images[0] = &cropped;
  const ParamLayout& lay = *modeOps(SynthMode::ImageSynth).layout;
  std::array<float, kMaxModeParams> p = defaultModeParams(SynthMode::ImageSynth);
  auto set = [&](const char* k, float v) { p[static_cast<size_t>(lay.find(k))] = v; };
  CHECK_EQ(p[static_cast<size_t>(lay.find("time_mode"))], 0.0f);  // FIXED: older patches and cards
  set("duration", 2.0f);
  set("loop", 0.0f);
  AudioData fixed, byWidth;
  REQUIRE(renderModeNote(SynthMode::ImageSynth, p.data(), res, 60.0, 2.4, kSr, fixed));
  set("time_mode", 1.0f);
  REQUIRE(renderModeNote(SynthMode::ImageSynth, p.data(), res, 60.0, 2.4, kSr, byWidth));
  CHECK(rms(fixed.samples[0], 1.5, 1.9) > 0.01);   // FIXED: 2 s
  CHECK(rms(byWidth.samples[0], 0.5, 0.9) > 0.01);  // BY WIDTH: half the width, 1 s
  CHECK(rms(byWidth.samples[0], 1.2, 1.9) < 1e-4);
  // SYNC: 8 beats x 0.3 = 2.4, rounded to a sixteenth: 2.5 beats = 1.25 s at 120 BPM.
  d.cropLeft = d.cropRight = 35.0f;
  dev.run(g, d, 1u, cropped);
  set("sync", 1.0f);
  set("beats", 8.0f);
  AudioData synced;
  REQUIRE(renderModeNote(SynthMode::ImageSynth, p.data(), res, 60.0, 2.0, kSr, synced));
  CHECK(rms(synced.samples[0], 1.0, 1.2) > 0.01);
  CHECK(rms(synced.samples[0], 1.35, 1.9) < 1e-4);
  // Not cropped: BY WIDTH is FIXED.
  res.images[0] = &g;
  set("sync", 0.0f);
  AudioData whole;
  REQUIRE(renderModeNote(SynthMode::ImageSynth, p.data(), res, 60.0, 2.4, kSr, whole));
  CHECK(rms(whole.samples[0], 1.5, 1.9) > 0.01);
}

TEST(review098861, new_image_synth_plays_by_width) {
  Engine e;
  e.prepare(kSr);
  ui::Synth s(e);
  s.setChannelMode(1, true, SynthMode::ImageSynth);
  CHECK_EQ(s.patch().channels[1].param("time_mode"), 1.0f);
  // A patch without the key (older): FIXED.
  Patch back;
  REQUIRE(patchFromJson(R"({"format": 3, "channels": [{"mode": "imagesynth", "params": {"duration": 6}}]})", back).ok);
  CHECK_EQ(back.channels[0].param("time_mode"), 0.0f);
  Patch p = makeInitPatch();
  p.channels[0].setMode(SynthMode::ImageSynth);
  p.channels[0].setParam("time_mode", 1.0f);
  REQUIRE(patchFromJson(patchToJson(p), back).ok);
  CHECK_EQ(back.channels[0].param("time_mode"), 1.0f);
}
