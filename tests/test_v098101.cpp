// v0.98.10.1: the camera (SPEC 11, 19 #139; UI_SPEC 11, 13): IMG > CAMERA,
// the finder, SHOOT / TIMER, USE / DEVELOP / RETAKE, the photo names, a
// machine without a camera, the frame statistics and the shared frame memory.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "app.h"
#include "camera.h"
#include "camera_shm.h"
#include "core/engine.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "i18n.h"
#include "img.h"
#include "input/input.h"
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
  fs::copy_file(std::string(OG_SOURCE_DIR) + "/tests/fixtures/factory_v0.98/01_VA_Warm_Pad.json", d + "/Patches/01_VA_Warm_Pad.json", ec);
  if (ec) {  // the first factory patch, whatever its name
    for (const auto& e : fs::directory_iterator(std::string(OG_SOURCE_DIR) + "/tests/fixtures/factory_v0.98"))
      if (e.path().extension() == ".json") {
        fs::copy_file(e.path(), d + "/Patches/" + e.path().filename().string(), ec);
        break;
      }
  }
  fs::create_directories(d + "/Images", ec);
  return d;
}

std::string still() { return std::string(OG_SOURCE_DIR) + "/assets/images/landscape.png"; }

struct Rig {
  Engine engine;
  ui::Synth synth{engine};
  ui::App app{fonts(), &synth};
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  std::string data;
  explicit Rig(const std::string& d, ui::Camera* cam) : data(d) {
    engine.prepare(kSr);
    if (synth.scanData(d) <= 0) ogtest::fail(__FILE__, __LINE__, "setup");
    synth.selectPatch(0);
    app.setCamera(cam);
    run(engine, 20.0);
  }
  void tap(Key k) {
    std::vector<ui::KeyAction> acts;
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (const auto& a : acts) app.handle(a, ms);
    pass(30.0);
  }
  void pass(double dt) {
    const double end = ms + dt;
    while (ms < end) {
      run(engine, 10.0);
      ms += 10.0;
      app.draw(canvas, ms);
    }
  }
  void toTab(ui::Tab t) {
    while (app.tab() != t) tap(Key::Tab);
  }
  const ImgScreen& img() { return app.imgScreen(); }
  bool exists(const std::string& rel) { return fs::exists(data + "/" + rel); }
};

}  // namespace

TEST(camera, next_name) {
  const std::string d = dataDir("cam_names") + "/Images/Camera";
  fs::create_directories(d);
  CHECK(ui::nextCameraName(d) == "CAM_001.jpg");
  CHECK(ui::nextCameraName(d + "/missing") == "CAM_001.jpg");
  for (const char* n : {"CAM_001.jpg", "cam_007.JPG", "CAM_003.jpg.tmp", "CAM_x12.jpg", "CAMERA_050.jpg", "CAM_.jpg", "notes.txt"})
    std::ofstream(d + "/" + n) << "x";
  CHECK(ui::nextCameraName(d) == "CAM_008.jpg");
  std::ofstream(d + "/CAM_999.jpg") << "x";
  CHECK(ui::nextCameraName(d) == "CAM_1000.jpg");
}

TEST(camera, no_camera_no_keys) {
  // The simulator, a model without a camera: no CAMERA key, nothing opens.
  Rig r(dataDir("cam_none"), nullptr);
  r.toTab(ui::Tab::Img);
  CHECK(!r.img().cameraAvailable());
  CHECK(r.img().softKeys()[0].label.empty());
  r.tap(Key::K4);
  CHECK(r.img().state().view == ImgScreen::View::Catalog);
}

TEST(camera, finder_shoot_use) {
  ui::StillCamera cam(still());
  Rig r(dataDir("cam_use"), &cam);
  r.toTab(ui::Tab::Img);
  CHECK(r.img().cameraAvailable());
  CHECK(r.img().softKeys()[0].label == "CAMERA");
  r.tap(Key::K4);  // CAMERA
  CHECK(r.img().state().view == ImgScreen::View::Camera);
  CHECK_EQ(cam.starts, 1);
  CHECK(r.img().softKeys()[0].label == "SHOOT");
  CHECK(r.img().softKeys()[1].label == "TIMER");
  r.pass(100.0);  // frames come
  CHECK(r.img().cameraStats().brightness > 0.05f);
  r.tap(Key::Enter);  // ENTER = SHOOT
  CHECK(r.img().state().view == ImgScreen::View::Shot);
  CHECK(r.img().shotPath() == "Images/Camera/CAM_001.jpg");
  r.pass(30.0);
  CHECK(r.img().shotSaved());
  CHECK(r.exists("Images/Camera/CAM_001.jpg"));
  CHECK(r.img().softKeys()[0].label == "USE" && r.img().softKeys()[2].label == "RETAKE");
  r.tap(Key::Enter);  // ENTER = USE
  CHECK(r.img().state().view == ImgScreen::View::Catalog);
  CHECK(std::string(r.img().patch().images[0].source.data()) == "Images/Camera/CAM_001.jpg");
  CHECK_EQ(cam.stops, 1);  // the camera closes
  CHECK(r.exists("Images/Camera/CAM_001.jpg"));
  // The next photo: CAM_002; DEVELOP puts it in the slot and opens the develop module.
  r.tap(Key::C);  // right: image:2
  r.tap(Key::K4);
  r.pass(60.0);
  r.tap(Key::K4);  // SHOOT
  r.pass(30.0);
  CHECK(r.img().shotPath() == "Images/Camera/CAM_002.jpg");
  r.tap(Key::K5);  // DEVELOP
  CHECK(r.img().state().view == ImgScreen::View::Develop);
  CHECK(std::string(r.img().patch().images[1].source.data()) == "Images/Camera/CAM_002.jpg");
  CHECK_EQ(cam.stops, 2);
}

TEST(camera, retake_deletes) {
  ui::StillCamera cam(still());
  Rig r(dataDir("cam_retake"), &cam);
  r.toTab(ui::Tab::Img);
  r.tap(Key::K4);
  r.pass(60.0);
  r.tap(Key::K4);  // SHOOT
  r.pass(30.0);
  CHECK(r.exists("Images/Camera/CAM_001.jpg"));
  r.tap(Key::K6);  // RETAKE: deleted, back to the finder
  CHECK(r.img().state().view == ImgScreen::View::Camera);
  CHECK(!r.exists("Images/Camera/CAM_001.jpg"));
  CHECK(r.img().patch().images[0].empty());
  // ESC in the shot is RETAKE too; the number is used again.
  r.pass(60.0);
  r.tap(Key::Enter);
  r.pass(30.0);
  CHECK(r.img().shotPath() == "Images/Camera/CAM_001.jpg");
  r.tap(Key::Esc);
  CHECK(!r.exists("Images/Camera/CAM_001.jpg"));
  CHECK(r.img().state().view == ImgScreen::View::Camera);
  // RETAKE while it is still being saved: deleted as soon as it is there.
  cam.holdShots = true;
  r.pass(60.0);
  r.tap(Key::Enter);
  CHECK(r.exists("Images/Camera/CAM_001.jpg"));  // the test camera writes at once, answers later
  r.tap(Key::Enter);  // USE before it is saved: waits
  CHECK(r.img().state().view == ImgScreen::View::Shot);
  r.tap(Key::Esc);
  cam.holdShots = false;
  r.pass(30.0);
  CHECK(!r.exists("Images/Camera/CAM_001.jpg"));
  // ESC in the finder closes the camera.
  r.tap(Key::Esc);
  CHECK(r.img().state().view == ImgScreen::View::Catalog);
  CHECK(cam.state() == ui::Camera::State::Off);
}

TEST(camera, failed_shot_and_leaving) {
  ui::StillCamera cam(still());
  Rig r(dataDir("cam_fail"), &cam);
  r.toTab(ui::Tab::Img);
  r.tap(Key::K4);
  r.pass(60.0);
  cam.failShots = true;
  r.tap(Key::K4);
  r.pass(30.0);
  CHECK(r.img().state().view == ImgScreen::View::Camera);  // back to the finder, with the reason
  CHECK(!r.img().message().empty());
  cam.failShots = false;
  // Leaving the tab closes the camera; IMG comes back to the catalog.
  const int stops = cam.stops;
  r.tap(Key::Tab);
  CHECK(cam.stops == stops + 1);
  CHECK(cam.state() == ui::Camera::State::Off);
  r.toTab(ui::Tab::Img);
  CHECK(r.img().state().view == ImgScreen::View::Catalog);
}

TEST(camera, timer) {
  ui::StillCamera cam(still());
  Rig r(dataDir("cam_timer"), &cam);
  r.toTab(ui::Tab::Img);
  r.tap(Key::K4);
  r.pass(60.0);
  r.tap(Key::K5);  // TIMER on
  CHECK(r.img().softKeys()[1].label == "TIMER 3s");
  r.tap(Key::K4);  // SHOOT: the count starts
  r.pass(2500.0);
  CHECK(r.img().state().view == ImgScreen::View::Camera);
  r.pass(600.0);
  CHECK(r.img().state().view == ImgScreen::View::Shot);
  CHECK(r.img().shotPath() == "Images/Camera/CAM_001.jpg");
  // SHOOT again while counting stops the count.
  r.tap(Key::Enter);  // USE
  r.tap(Key::K4);
  r.pass(60.0);
  r.tap(Key::K4);
  r.pass(1000.0);
  r.tap(Key::K4);
  r.pass(3000.0);
  CHECK(r.img().state().view == ImgScreen::View::Camera);
}

TEST(camera, frame_stats) {
  ui::CameraFrame f;
  f.width = 16;
  f.height = 12;
  f.rgb.assign(16 * 12 * 3, 0);
  for (size_t i = 0; i < f.rgb.size(); i += 3) f.rgb[i] = 255;  // red
  ui::CameraStats s = ui::analyseFrame(f, nullptr);
  CHECK(s.hueValid);
  CHECK(s.hue < 0.01f || s.hue > 0.99f);
  CHECK(std::abs(s.brightness - 0.299f) < 0.01f);
  CHECK_EQ(s.motion, 0.0f);
  ui::CameraFrame g = f;
  for (size_t i = 0; i < g.rgb.size(); i += 3) {
    g.rgb[i] = 0;
    g.rgb[i + 2] = 255;  // blue
  }
  s = ui::analyseFrame(g, &f);
  CHECK(std::abs(s.hue - 2.0f / 3.0f) < 0.01f);
  CHECK(s.motion > 0.5f);
  for (auto& v : g.rgb) v = 128;  // grey: no hue
  s = ui::analyseFrame(g, nullptr);
  CHECK(!s.hueValid);
  CHECK(std::abs(s.brightness - 128.0f / 255.0f) < 0.01f);
}

TEST(camera, shared_frame) {
  auto shm = std::make_unique<camera::Shm>();
  shm->magic = camera::kShmMagic;
  std::vector<uint8_t> px(160 * 120 * 3, 7), out(camera::kMaxWidth * camera::kMaxHeight * 3);
  uint32_t last = 0, w = 0, h = 0;
  CHECK(!camera::readFrame(*shm, last, out.data(), w, h));  // nothing yet
  camera::writeFrame(*shm, px.data(), 160, 120);
  CHECK(camera::readFrame(*shm, last, out.data(), w, h));
  CHECK(w == 160 && h == 120 && out[0] == 7 && out[160 * 120 * 3 - 1] == 7);
  CHECK(!camera::readFrame(*shm, last, out.data(), w, h));  // not newer
  shm->seq.fetch_add(1);  // being written
  CHECK(!camera::readFrame(*shm, last, out.data(), w, h));
}

// --- v0.98.10.2: camera modulation sources ----------------------------------

TEST(camera, smoother_hue_wrap_and_grey) {
  ui::CameraSmoother sm;
  ui::CameraStats s;
  s.brightness = 0.8f;
  s.hue = 0.98f;
  s.hueValid = true;
  s.motion = 0.6f;
  // First frame: brightness & hue snap; motion starts at 0.
  ui::CameraStats o = sm.update(s, 0.0);
  CHECK(std::abs(o.brightness - 0.8f) < 1e-4f);
  CHECK(std::abs(o.hue - 0.98f) < 1e-4f);
  CHECK_EQ(o.motion, 0.0f);
  // Cross 0 <-> 1 (red): 0.98 -> 0.02 must go through 0.0, never 0.5 (cyan).
  s.brightness = 0.2f;
  s.hue = 0.02f;
  s.motion = 0.8f;
  for (int i = 1; i <= 5; ++i) {
    o = sm.update(s, i * 33.3);
    CHECK(o.hue > 0.90f || o.hue < 0.10f);
  }
  CHECK(o.brightness < 0.5f && o.brightness > 0.2f);
  CHECK(o.motion > 0.5f && o.motion < 0.8f);
  // Low saturation keeps the last hue.
  const float keepHue = o.hue;
  s.hue = 0.5f;
  s.hueValid = false;
  o = sm.update(s, 200.0);
  CHECK(!o.hueValid);
  CHECK(std::abs(o.hue - keepHue) < 1e-5f);
}

TEST(camera, mod_auto_start_stop_and_set_off) {
  ui::StillCamera cam(still());
  Rig r(dataDir("cam_mod_auto"), &cam);
  r.pass(60.0);
  // Patch does not use camera: stays off, header CAM is off.
  CHECK_EQ(cam.starts, 0);
  CHECK_EQ(r.app.cameraHeader(), 0);
  CHECK(ui::modSourceAvailable(ModSource::CameraBrightness, true));
  CHECK(!ui::modSourceAvailable(ModSource::CameraBrightness, false));

  // Add a camera source route with non-zero amount: camera starts automatically.
  ModSlot slot;
  slot.source = ModSource::CameraBrightness;
  slot.dest = ModDest::ASlot1P1;
  slot.amount = 0.5f;
  r.synth.setMatrixSlot(0, slot);
  r.pass(100.0);
  CHECK_EQ(cam.starts, 1);
  CHECK_EQ(r.app.cameraHeader(), 2);
  CHECK(r.app.cameraModStats().brightness > 0.05f);

  // Opening and closing the finder while patch uses camera does not restart or stop it.
  r.toTab(ui::Tab::Img);
  r.tap(Key::K4);  // CAMERA
  CHECK(r.img().state().view == ImgScreen::View::Camera);
  CHECK_EQ(cam.starts, 1);
  r.tap(Key::Esc);  // back to catalog
  CHECK_EQ(cam.stops, 0);
  CHECK_EQ(r.app.cameraHeader(), 2);

  // SET > CAMERA -> OFF stops the camera and clears header CAM.
  r.toTab(ui::Tab::Set);
  for (int i = 0; i < ui::SetScreen::Camera; ++i) r.tap(Key::X);
  REQUIRE(r.app.setScreen().state().page == ui::SetScreen::Camera);
  r.tap(Key::Enter);
  r.tap(Key::C);  // right -> OFF
  CHECK(r.synth.device().cameraModOff);
  CHECK_EQ(cam.stops, 1);
  CHECK_EQ(r.app.cameraHeader(), 0);

  // settings.json round-trip for camera.mod.
  Settings st;
  st.device.cameraModOff = true;
  Settings back;
  CHECK(settingsFromJson(settingsToJson(st), back).ok);
  CHECK(back.device.cameraModOff);

  // Back to AUTO restarts the camera.
  r.tap(Key::Z);  // left -> AUTO
  CHECK(!r.synth.device().cameraModOff);
  CHECK_EQ(cam.starts, 2);
  CHECK_EQ(r.app.cameraHeader(), 2);

  // Setting amount to 0 stops the camera again.
  slot.amount = 0.0f;
  r.synth.setMatrixSlot(0, slot);
  r.pass(60.0);
  CHECK_EQ(cam.stops, 2);
  CHECK_EQ(r.app.cameraHeader(), 0);

  // Via camera source also triggers the camera.
  slot.source = ModSource::Lfo1;
  slot.via = ModSource::CameraMotion;
  slot.amount = 0.4f;
  r.synth.setMatrixSlot(0, slot);
  r.pass(60.0);
  CHECK_EQ(cam.starts, 3);
  CHECK_EQ(r.app.cameraHeader(), 2);
}

TEST(camera, no_camera_and_off_patch_load_toast) {
  const std::string d = dataDir("cam_toast");
  // Add a second patch using CameraBrightness.
  Patch cp = makeInitPatch();
  std::snprintf(cp.name.data(), cp.name.size(), "Cam Test");
  cp.matrix[0].source = ModSource::CameraBrightness;
  cp.matrix[0].dest = ModDest::ASlot1P1;
  cp.matrix[0].amount = 0.6f;
  CHECK(savePatchFileWithMeta(d + "/Patches/02_Cam_Test.json", cp, PatchMeta{}));

  // Machine without a camera: loading the camera patch shows a toast and never starts a camera.
  {
    std::string lerr;
    ui::setLanguage(std::string(OG_SOURCE_DIR) + "/lang", "en", &lerr);
    Rig r(d, nullptr);
    r.synth.requestPatch(1);
    for (int i = 0; i < 100 && r.synth.loading(); ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      r.pass(10.0);
    }
    r.pass(30.0);
    CHECK(r.app.toastText().find("no camera") != std::string::npos);
    CHECK_EQ(r.app.cameraHeader(), 0);
  }

  // Machine with a camera but SET > CAMERA OFF: loading shows a toast and does not start the camera.
  {
    ui::StillCamera cam(still());
    Rig r(d, &cam);
    DeviceSettings dev = r.synth.device();
    dev.cameraModOff = true;
    r.synth.setDevice(dev);
    r.synth.requestPatch(1);
    for (int i = 0; i < 100 && r.synth.loading(); ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      r.pass(10.0);
    }
    r.pass(30.0);
    CHECK_EQ(cam.starts, 0);
    CHECK(r.app.toastText().find("OFF") != std::string::npos);
    CHECK_EQ(r.app.cameraHeader(), 0);
  }
}
