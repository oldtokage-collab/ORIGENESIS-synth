// v0.97: the IMG tab (UI_SPEC 11, SPEC 19 #96): the catalog of the image
// slots, the develop panels, the tone curve, presets, and the develop
// reaching the sound while it plays.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "develop_presets.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "img.h"
#include "input/input.h"
#include "modes/mode.h"
#include "proc/proc.h"
#include "synth.h"
#include "test.h"

using namespace og;
using og::ui::Key;
using og::ui::ImgScreen;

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

void run(Engine& e, double ms) {
  std::vector<float> l(128), r(128);
  for (int done = 0; done < static_cast<int>(ms * kSr / 1000.0); done += 128) e.process(l.data(), r.data(), 128);
}

std::string dataDir(const char* name) {
  const std::string d = std::string(OG_TEST_TMP_DIR) + "/" + name;
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d + "/Patches", ec);
  fs::copy_file(std::string(OG_SOURCE_DIR) + "/tests/fixtures/factory_v0.98/10_ImageSynth_Ruins.json", d + "/Patches/10_ImageSynth_Ruins.json");
  fs::create_directories(d + "/Images", ec);
  fs::copy_file(std::string(OG_SOURCE_DIR) + "/assets/images/landscape.png", d + "/Images/landscape.png");
  return d;
}

struct Rig {
  Engine engine;
  ui::Synth synth{engine};
  ui::App app{fonts(), &synth};
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  explicit Rig(const std::string& data) {
    engine.prepare(kSr);
    REQUIRE_SETUP(synth.scanData(data) > 0);
    synth.selectPatch(0);
    run(engine, 20.0);
  }
  static void REQUIRE_SETUP(bool ok) {
    if (!ok) ogtest::fail(__FILE__, __LINE__, "setup");
  }
  void act(Key k, ui::KeyAction::Type t, const std::vector<Key>& mods = {}) {
    std::vector<ui::KeyAction> acts;
    for (Key m : mods) in.keyDown(m, ms, acts);
    if (t == ui::KeyAction::Press) in.keyDown(k, ms, acts);
    else in.keyUp(k, ms, acts);
    for (Key m : mods) in.keyUp(m, ms + 1.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    run(engine, 30.0);
    ms += 30.0;
    app.draw(canvas, ms);
  }
  void tap(Key k, const std::vector<Key>& mods = {}) {
    std::vector<ui::KeyAction> acts;
    for (Key m : mods) in.keyDown(m, ms, acts);
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (Key m : mods) in.keyUp(m, ms + 6.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    run(engine, 30.0);
    ms += 30.0;
    app.draw(canvas, ms);
  }
  void toTab(ui::Tab t) {
    while (app.tab() != t) tap(Key::Tab);
  }
  const ImgScreen& img() { return app.imgScreen(); }
  // Lets a develop hand-over finish and the engine take it.
  void settle() {
    synth.waitLoad();
    run(engine, 20.0);
  }
};

const DevelopSettings& engineDevelop(Engine& e, int slot) {
  return e.currentPatch()->patch.images[static_cast<size_t>(slot)].develop;
}

}  // namespace

TEST(img, rows_follow_the_develop_ranges) {
  using P = ImgScreen::Panel;
  CHECK_EQ(ImgScreen::rowCount(P::Basic), 13);
  CHECK_EQ(ImgScreen::rowCount(P::Curve), 0);
  CHECK_EQ(ImgScreen::rowCount(P::Detail), 7);
  CHECK_EQ(ImgScreen::rowCount(P::Fx), 6);
  CHECK_EQ(ImgScreen::rowCount(P::Crop), 8);
  // Lightroom's order: TEMP and TINT first, TEXTURE / CLARITY / DEHAZE included.
  CHECK(ImgScreen::rowLabel(P::Basic, 0) == "TEMP");
  CHECK(ImgScreen::rowLabel(P::Basic, 2) == "EXPOSURE");
  CHECK(ImgScreen::rowLabel(P::Basic, 10) == "DEHAZE");
  DevelopSettings d;
  for (int i = 0; i < 7; ++i) CHECK(ImgScreen::stepRow(P::Basic, 2, 1, false, d));
  CHECK(ImgScreen::rowValue(P::Basic, 2, d) == "+0.35");
  for (int i = 0; i < 4; ++i) ImgScreen::stepRow(P::Basic, 4, -1, true, d);
  CHECK(ImgScreen::rowValue(P::Basic, 4, d) == "−40");  // the minus sign of the mockup
  CHECK(ImgScreen::rowValue(P::Basic, 0, d) == "0");          // TEMP: relative, not kelvin
  for (int i = 0; i < 30; ++i) ImgScreen::stepRow(P::Basic, 4, -1, true, d);
  CHECK_NEAR(d.highlights, -100.0f, 1e-4);
  CHECK(!ImgScreen::stepRow(P::Basic, 4, -1, false, d));  // the end of the range
  // DEL goes back to the default, not to 0 (DETAIL 25, RADIUS 1.0).
  ImgScreen::stepRow(P::Detail, 2, 1, true, d);
  ImgScreen::resetRow(P::Detail, 2, d);
  CHECK_NEAR(d.sharpenDetail, 25.0f, 1e-6);
  CHECK(ImgScreen::rowValue(P::Detail, 1, d) == "1.0");
  // Choices: the directions and the flips.
  CHECK(ImgScreen::rowValue(P::Detail, 4, d) == "BOTH");
  CHECK(ImgScreen::stepRow(P::Detail, 4, 1, false, d));
  CHECK(d.sharpenDirection == DevelopDirection::Horizontal);
  CHECK(ImgScreen::stepRow(P::Crop, 4, 1, false, d));
  CHECK(d.flipHorizontal && ImgScreen::rowValue(P::Crop, 4, d) == "ON");
  // The crop of two opposite sides always leaves 1 %.
  for (int i = 0; i < 12; ++i) ImgScreen::stepRow(P::Crop, 0, 1, true, d);
  for (int i = 0; i < 12; ++i) ImgScreen::stepRow(P::Crop, 1, 1, true, d);
  CHECK_NEAR(d.cropLeft + d.cropRight, 99.0f, 1e-4);
}

TEST(img, versions_and_users_of_a_slot) {
  Patch p;
  p.images[0].set("Images/landscape.png");
  p.images[1].set("Images/stripes.png");
  p.images[2].set("Images/landscape.png");  // the same file again: its version B
  int n = 0;
  CHECK(ImgScreen::versionOf(p, 0, &n) == 'A' && n == 2);
  CHECK(ImgScreen::versionOf(p, 2, &n) == 'B' && n == 2);
  CHECK(ImgScreen::versionOf(p, 1, &n) == 'A' && n == 1);
  // Users: an Image Synth channel, an IMG FLT slot, a wave's row, a table.
  ChannelPatch& a = p.channels[0];
  a.enabled = true;
  a.mode = SynthMode::ImageSynth;
  const ParamLayout& lay = *modeOps(a.mode).layout;
  for (int k = 0; k < lay.count; ++k) a.params[static_cast<size_t>(k)] = lay.params[k].def;
  a.params[static_cast<size_t>(lay.find("image"))] = 3.0f;
  ChannelPatch& b = p.channels[1];
  b.enabled = true;
  b.slots[1].type = ProcType::ImageFilter;
  const ParamLayout& fl = *procOps(ProcType::ImageFilter).layout;
  for (int k = 0; k < fl.count; ++k) b.slots[1].params[static_cast<size_t>(k)] = fl.params[k].def;
  b.slots[1].params[static_cast<size_t>(fl.find("image"))] = 3.0f;
  p.waves[2].set("image:3?row=64");
  p.waves[3].set("image:30");  // not image 3
  p.tables[1].set("image:3");
  const std::vector<std::string> u = ImgScreen::usedBy(p, 2);
  REQUIRE(u.size() == 4);
  CHECK(u[0] == "A IMAGE SYNTH");
  CHECK(u[1] == "B SLOT 2 IMG FLT");
  CHECK(u[2].rfind("WAVE 3", 0) == 0 && u[2].find("64") != std::string::npos);
  CHECK(u[3] == "TABLE 2");
  CHECK(ImgScreen::usedBy(p, 0).empty());
}

TEST(ui, img_catalog_and_develop_keys) {
  Rig r(dataDir("img_keys"));
  r.toTab(ui::Tab::Img);
  CHECK(r.img().state().view == ImgScreen::View::Catalog);
  // The simulator has no camera: the first soft key is blank (UI_SPEC 13).
  CHECK(r.img().softKeys()[0].label.empty());
  CHECK(r.img().softKeys()[3].label == "DEVELOP");
  r.tap(Key::Enter);
  CHECK(r.img().state().view == ImgScreen::View::Develop);
  CHECK(!r.img().state().tabs);
  // ESC: up to the panel tabs; ←→ choose, Enter goes in; ESC again: the catalog.
  r.tap(Key::Esc);
  CHECK(r.img().state().tabs);
  r.tap(Key::C);
  CHECK_EQ(r.img().state().panel, 1);
  r.tap(Key::Enter);
  CHECK(!r.img().state().tabs && r.img().softKeys()[0].label == "◀ PT");
  r.tap(Key::Esc);
  r.tap(Key::Esc);
  CHECK(r.img().state().view == ImgScreen::View::Catalog);
  // ◀ PANEL / PANEL ▶ on BASIC.
  r.tap(Key::Enter);
  r.tap(Key::Esc);
  r.tap(Key::Z);
  r.tap(Key::Enter);
  CHECK_EQ(r.img().state().panel, 0);
  r.tap(Key::K4);  // round: CROP
  CHECK_EQ(r.img().state().panel, 4);
  r.tap(Key::K5);
  CHECK_EQ(r.img().state().panel, 0);
  // BEFORE is on only while its key is held.
  r.act(Key::K6, ui::KeyAction::Press);
  CHECK(r.img().state().before);
  r.act(Key::K6, ui::KeyAction::Release);
  CHECK(!r.img().state().before);
}

TEST(ui, img_develop_reaches_the_sound) {
  Rig r(dataDir("img_sound"));
  r.toTab(ui::Tab::Img);
  r.tap(Key::Enter);
  r.tap(Key::X);
  r.tap(Key::X);  // EXPOSURE
  for (int i = 0; i < 7; ++i) r.tap(Key::C);
  CHECK_NEAR(r.synth.patch().images[0].develop.exposure, 0.35f, 1e-4);
  CHECK(r.synth.edited());
  {
    // How long the sound takes to follow one change (prepared on the worker).
    r.settle();  // the changes made above handed over first
    DevelopSettings d = r.synth.patch().images[0].develop;
    d.contrast = 12.0f;
    const auto t0 = std::chrono::steady_clock::now();
    r.synth.setImageDevelop(0, d);
    r.synth.waitLoad();
    std::printf("    develop hand-over of 10 ImageSynth Ruins (1024 x 683): %.1f ms\n",
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    d.contrast = 0.0f;
    r.synth.setImageDevelop(0, d);
  }
  r.settle();
  CHECK_NEAR(engineDevelop(r.engine, 0).exposure, 0.35f, 1e-4);
  CHECK(!r.synth.loading());  // a develop hand-over is not a patch load (no header notice)
  // The image the engine plays is the developed one (brighter than the file).
  const ImageGrid* g = r.engine.currentPatch()->res.images[0];
  REQUIRE(g != nullptr);
  const ImageGrid* src = r.engine.currentPatch()->sourceImages[0].get();
  REQUIRE(src != nullptr);
  double a = 0.0, b = 0.0;
  for (int row = 0; row < ImageGrid::kRows; ++row)
    for (int c = 0; c < g->cols(); ++c) {
      a += g->at(ImageGrid::Luma, row, c);
      b += src->at(ImageGrid::Luma, row, c);
    }
  CHECK(a > b * 1.05);
  // DEL: back to 0 (and the undeveloped image: no source kept).
  r.tap(Key::Del);
  r.settle();
  CHECK_NEAR(engineDevelop(r.engine, 0).exposure, 0.0f, 1e-6);
  CHECK(r.engine.currentPatch()->sourceImages[0] == nullptr);
}

TEST(ui, img_develop_keeps_edits_made_meanwhile) {
  // A develop prepared on the worker while another value changes: the patch
  // is prepared again from the newest one, so neither edit is lost.
  Engine e;
  e.prepare(kSr);
  ui::Synth s(e);
  REQUIRE(s.scanData(dataDir("img_meanwhile")) > 0);
  REQUIRE(s.selectPatch(0));
  run(e, 10.0);
  DevelopSettings d = s.patch().images[0].develop;
  d.shadows = 40.0f;
  s.setImageDevelop(0, d);
  CHECK(s.developPending());
  const og::ParamLayout& lay = *modeOps(s.patch().channels[0].mode).layout;
  const int k = lay.find("duration");
  REQUIRE(k >= 0);
  const float v = lay.clampValue(k, s.patch().channels[0].params[static_cast<size_t>(k)] * 0.5f + 0.1f);
  s.setParam(0, k, v);
  s.waitLoad();
  run(e, 20.0);
  CHECK_NEAR(e.currentPatch()->patch.images[0].develop.shadows, 40.0f, 1e-4);
  CHECK_NEAR(e.currentPatch()->patch.channels[0].params[static_cast<size_t>(k)], v, 1e-5);
}

TEST(ui, img_tone_curve_points) {
  Rig r(dataDir("img_curve"));
  r.toTab(ui::Tab::Img);
  r.tap(Key::Enter);
  r.tap(Key::K5);  // PANEL ▶: CURVE
  REQUIRE(r.img().state().panel == 1);
  r.tap(Key::K6);  // + PT: half way between the two end points, on the curve
  const DevelopSettings& d = r.synth.patch().images[0].develop;
  REQUIRE(d.curvePoints == 3);
  CHECK_EQ(r.img().state().point, 1);
  CHECK_NEAR(d.curve[1].x, 128.0f, 0.6);
  CHECK_NEAR(d.curve[1].y, 128.0f, 1.0);
  r.tap(Key::F, {Key::Shift});
  r.tap(Key::F, {Key::Shift});
  CHECK_NEAR(d.curve[1].y, 148.0f, 1.0);
  r.tap(Key::C);
  CHECK_NEAR(d.curve[1].x, 129.0f, 0.6);
  // The input stays between its neighbours.
  for (int i = 0; i < 20; ++i) r.tap(Key::C, {Key::Shift});
  CHECK_NEAR(d.curve[1].x, 254.0f, 0.6);
  r.tap(Key::Del);  // back on the diagonal
  CHECK_NEAR(d.curve[1].y, d.curve[1].x, 1e-4);
  // The end points stay.
  r.tap(Key::K4);
  r.tap(Key::K4);
  CHECK_EQ(r.img().state().point, 0);
  r.tap(Key::K7);
  CHECK(d.curvePoints == 3);
  CHECK(!r.img().message().empty());
  r.tap(Key::K5);
  r.tap(Key::K7);
  CHECK(d.curvePoints == 2);
  // 16 points at most.
  DevelopSettings full = d;
  full.curvePoints = kToneCurveMaxPoints;
  for (int i = 0; i < kToneCurveMaxPoints; ++i) {
    const float x = 17.0f * static_cast<float>(i);
    full.curve[static_cast<size_t>(i)] = {x, x};
  }
  r.synth.setImageDevelop(0, full);
  r.tap(Key::K6);
  CHECK(d.curvePoints == kToneCurveMaxPoints);
  CHECK(!r.img().message().empty());
  r.settle();
  CHECK_EQ(engineDevelop(r.engine, 0).curvePoints, kToneCurveMaxPoints);
}

TEST(ui, img_copy_clear_and_presets) {
  const std::string data = dataDir("img_copy");
  Rig r(data);
  r.toTab(ui::Tab::Img);
  r.tap(Key::K6);  // COPY: the same file into image:2, its version B
  const Patch& p = r.synth.patch();
  CHECK(std::string(p.images[1].source.data()) == "Images/landscape.png");
  CHECK_EQ(r.img().state().slot, 1);
  CHECK(ImgScreen::versionOf(p, 1) == 'B');
  // CLEAR: twice; a used slot says where it is used.
  r.tap(Key::Z);  // image:1 (used by A IMAGE SYNTH)
  r.tap(Key::K8);
  CHECK(!p.images[0].empty());
  CHECK(r.img().message().find("A IMAGE SYNTH") != std::string::npos);
  r.tap(Key::C);  // another key: no longer armed
  r.tap(Key::K8);
  r.tap(Key::K8);
  CHECK(p.images[1].empty());
  // PRESET: Monochrome replaces every setting; its name shows in the details.
  r.tap(Key::Z);
  r.tap(Key::Enter);
  r.tap(Key::K7);
  REQUIRE(r.img().state().overlay == ImgScreen::Overlay::Presets);
  r.tap(Key::X);  // the first built-in preset
  r.tap(Key::Enter);
  const DevelopPreset& mono = builtinDevelopPresets().front();
  DevelopSettings want = mono.settings;
  sanitize(want);
  CHECK(p.images[0].develop == want);
  ui::ImgScreen& img = r.app.imgScreen();
  CHECK(img.presetName(p.images[0].develop) == mono.name);
  // Saved as a preset of its own (the first entry, a name typed).
  r.tap(Key::Esc);
  r.tap(Key::K7);
  r.tap(Key::Enter);
  REQUIRE(img.textActive());
  for (Key k : {Key::M, Key::Y}) r.tap(k);
  r.tap(Key::Enter);
  CHECK(fs::exists(data + "/DevelopPresets/my.json"));
  CHECK(!img.textActive());
}

TEST(ui, img_opened_from_the_image_row) {
  Rig r(dataDir("img_jump"));
  r.toTab(ui::Tab::A);  // Image Synth
  r.tap(Key::K4);       // IMAGE: its row
  r.tap(Key::Enter);    // the develop of that image
  CHECK(r.app.tab() == ui::Tab::Img);
  CHECK(r.img().state().view == ImgScreen::View::Develop);
  CHECK_EQ(r.img().state().slot, 0);
}

