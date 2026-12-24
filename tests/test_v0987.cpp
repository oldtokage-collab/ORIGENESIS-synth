// v0.98.7 (SPEC 13): the IMU's tilt. The shaping (dead zone, curve,
// sensitivity), ON / OFF and HOLD, the complementary filter on made-up
// samples (axes, the gyroscope's sign, the shake), the settings, the keys
// (fn+G / fn+V / fn+R / fn+Y), the Tape Stop's TILT and the shake's trigger.
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "perform/tape_stop.h"
#include "settings.h"
#include "synth.h"
#include "test.h"
#include "tilt.h"

using namespace og;
using og::ui::Key;

namespace {

constexpr double kSr = 48000.0;
constexpr float kG = 9.80665f;
constexpr float kDeg = 3.14159265f / 180.0f;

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

bool near(float a, float b, float tol) { return std::fabs(a - b) <= tol; }

// The chip's reading for the device tilted by (x, y) degrees (the axes of
// TiltFilter: X the right side down, Y the far side down).
ui::ImuSample still(float xDeg, float yDeg) {
  ui::ImuSample s;
  s.ax = kG * std::sin(yDeg * kDeg);
  s.ay = -kG * std::sin(xDeg * kDeg);
  s.az = std::sqrt(std::max(0.0f, kG * kG - s.ax * s.ax - s.ay * s.ay));
  return s;
}

struct UiRig {
  Engine engine;
  ui::Synth synth{engine};
  std::unique_ptr<ui::App> app;
  ui::Input in;
  ui::Canvas canvas;
  ui::PlatformInfo platform;
  double ms = 0.0;
  UiRig() {
    engine.prepare(kSr);
    synth.useInitPatch();
    app = std::make_unique<ui::App>(fonts(), &synth);
    platform.imu = true;
    app->setPlatform(platform);
    run(engine, 20.0);
  }
  void imu(float x, float y, float shake = 0.0f) {
    platform.imuX = x;
    platform.imuY = y;
    platform.imuShake = shake;
    app->setPlatform(platform);
  }
  void send(std::vector<ui::KeyAction>& acts) {
    for (const auto& a : acts) app->handle(a, ms);
    acts.clear();
    wait(30.0);
  }
  void wait(double t) {
    for (double done = 0.0; done < t; done += 30.0) {
      run(engine, 30.0);
      ms += 30.0;
      app->draw(canvas, ms);
    }
  }
  void tap(Key k, std::vector<Key> mods = {}) {
    std::vector<ui::KeyAction> acts;
    for (Key m : mods) in.keyDown(m, ms, acts);
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (Key m : mods) in.keyUp(m, ms + 6.0, acts);
    send(acts);
  }
  void down(Key k) {
    std::vector<ui::KeyAction> acts;
    in.keyDown(k, ms, acts);
    send(acts);
  }
  void up(Key k) {
    std::vector<ui::KeyAction> acts;
    in.keyUp(k, ms, acts);
    send(acts);
  }
  void toTab(ui::Tab t) {
    while (app->tab() != t) tap(Key::Tab);
  }
};

}  // namespace

TEST(imu, shape_dead_zone_curve_sensitivity) {
  CHECK(near(ui::shapeTilt(35.0f, 1.0f, 0, false), 1.0f, 1e-5f));
  CHECK(near(ui::shapeTilt(17.5f, 1.0f, 0, false), 0.5f, 1e-5f));
  CHECK(near(ui::shapeTilt(-17.5f, 1.0f, 0, false), -0.5f, 1e-5f));
  CHECK(near(ui::shapeTilt(17.5f, 2.0f, 0, false), 1.0f, 1e-5f));  // x2.0: 17.5 degrees to the end
  CHECK(near(ui::shapeTilt(90.0f, 1.0f, 0, false), 1.0f, 1e-5f));  // never past the end
  CHECK(ui::shapeTilt(3.0f, 1.0f, 10, false) == 0.0f);              // inside 10 % (3.5 degrees)
  CHECK(near(ui::shapeTilt(35.0f, 1.0f, 10, false), 1.0f, 1e-5f));   // the rest stretched to the end
  CHECK(near(ui::shapeTilt(17.5f, 1.0f, 0, true), 0.25f, 1e-5f));   // EXP: squared
  CHECK(near(ui::shapeTilt(-17.5f, 1.0f, 0, true), -0.25f, 1e-5f));
}

TEST(imu, off_ramps_to_the_centre_and_hold_freezes) {
  ui::Tilt t;
  t.update(0.6f, -0.4f, 0.0);
  CHECK(near(t.x(), 0.6f, 1e-6f));
  t.setOn(0, false, 0.0);
  t.setOn(1, false, 0.0);
  t.update(0.6f, -0.4f, 100.0);  // half way through 0.2 s
  CHECK(near(t.x(), 0.3f, 0.01f));
  t.update(0.6f, -0.4f, 250.0);
  CHECK(t.x() == 0.0f && t.y() == 0.0f);
  t.setOn(0, true, 300.0);  // back: from 0 to the live value, not a jump
  t.setOn(1, true, 300.0);
  t.update(0.6f, -0.4f, 300.0);
  CHECK(near(t.x(), 0.0f, 1e-6f));
  t.update(0.6f, -0.4f, 600.0);
  CHECK(near(t.x(), 0.6f, 1e-6f));
  t.setHold(0, true, 600.0);
  t.setHold(1, true, 600.0);
  t.update(-0.9f, 0.9f, 700.0);  // the device moves: nothing changes
  CHECK(near(t.x(), 0.6f, 1e-6f) && near(t.y(), -0.4f, 1e-6f));
  t.setHold(0, false, 800.0);
  t.setHold(1, false, 800.0);
  t.update(-0.9f, 0.9f, 900.0);
  CHECK(near(t.x(), -0.15f, 0.02f));  // half way to the live value
  t.update(-0.9f, 0.9f, 1100.0);
  CHECK(near(t.x(), -0.9f, 1e-6f));
}

// v0.98.7.1: each axis on its own.
TEST(imu, axes_switch_on_their_own) {
  ui::Tilt t;
  t.update(0.6f, -0.4f, 0.0);
  t.setOn(0, false, 0.0);  // X off, Y on
  t.update(0.6f, -0.4f, 300.0);
  CHECK(t.x() == 0.0f && near(t.y(), -0.4f, 1e-6f));
  t.setHold(1, true, 300.0);  // Y held, X still off
  t.update(0.9f, 0.9f, 400.0);
  CHECK(t.x() == 0.0f && near(t.y(), -0.4f, 1e-6f));
  t.setOn(0, true, 400.0);  // X back (ramps), Y still held
  t.update(0.9f, 0.9f, 700.0);
  CHECK(near(t.x(), 0.9f, 1e-6f) && near(t.y(), -0.4f, 1e-6f));
  CHECK(t.on(0) && t.on(1) && !t.hold(0) && t.hold(1));
}

TEST(imu, filter_axes_follow_the_device) {
  ui::TiltFilter f;
  for (int i = 0; i < 300; ++i) f.step(still(20.0f, 0.0f), 0.01f);
  CHECK(near(f.x(), 20.0f, 0.2f));
  CHECK(near(f.y(), 0.0f, 0.2f));
  for (int i = 0; i < 300; ++i) f.step(still(0.0f, -15.0f), 0.01f);
  CHECK(near(f.x(), 0.0f, 0.3f));
  CHECK(near(f.y(), -15.0f, 0.3f));
  CHECK(f.shake() < 0.05f);
}

TEST(imu, filter_gyroscope_turns_and_its_sign) {
  // The device turns steadily (right side going down) at 40 degrees a second
  // and back: the gyroscope as derived (d tilt X / dt = -gx).
  for (int flip = 0; flip < 2; ++flip) {
    ui::TiltFilter f;
    for (int i = 0; i < 100; ++i) f.step(still(0.0f, 0.0f), 0.01f);
    float angle = 0.0f, worst = 0.0f;
    for (int rep = 0; rep < 6; ++rep) {
      for (int dir = 1; dir >= -1; dir -= 2) {
        for (int i = 0; i < 100; ++i) {
          angle += static_cast<float>(dir) * 40.0f * 0.01f;
          ui::ImuSample s = still(angle, 0.0f);
          s.gx = -static_cast<float>(dir) * 40.0f * kDeg * (flip ? -1.0f : 1.0f);
          f.step(s, 0.01f);
          if (rep >= 4) worst = std::max(worst, std::fabs(f.x() - angle));
        }
      }
    }
    CHECK(f.gyroSign() == (flip ? -1 : 1));
    CHECK(worst < 1.5f);  // follows the turn (once the sign is known)
  }
}

TEST(imu, filter_shake_and_bias) {
  ui::TiltFilter f;
  ui::ImuSample s = still(0.0f, 0.0f);
  s.gy = 0.02f;  // a gyroscope bias of about 1 degree a second
  for (int i = 0; i < 1000; ++i) f.step(s, 0.01f);
  CHECK(near(f.y(), 0.0f, 0.3f));  // no drift
  float most = 0.0f;
  for (int i = 0; i < 60; ++i) {
    ui::ImuSample k = s;
    k.ax += (i % 4 < 2 ? 1.0f : -1.0f) * 1.5f * kG;
    f.step(k, 0.01f);
    most = std::max(most, f.shake());
  }
  CHECK(most > 0.5f);
  for (int i = 0; i < 200; ++i) f.step(s, 0.01f);
  CHECK(f.shake() < 0.05f);
  CHECK(near(f.y(), 0.0f, 1.0f));  // the shake did not move the tilt for long
}

TEST(imu, settings_round_trip_and_defaults) {
  Settings s;
  CHECK(s.device.tiltDead == 5 && !s.device.tiltCurveExp && s.device.tiltSmooth == 1 && !s.device.padSource);
  s.device.padSource = true;
  s.device.tiltDead = 15;
  s.device.tiltCurveExp = true;
  s.device.tiltSmooth = 2;
  s.device.tiltCenterX = -7.3f;
  s.device.tiltCenterY = 1.5f;
  s.device.shakeAction = 2;
  s.device.shakeLevel = 4;
  s.device.tapeTilt = 3;
  Settings back;
  REQUIRE(settingsFromJson(settingsToJson(s), back).ok);
  CHECK(back.device == s.device);
  Settings old;  // a file from before: the defaults
  REQUIRE(settingsFromJson("{\"format\": 4, \"device\": {\"pad\": {\"sens\": 1.5}}}", old).ok);
  CHECK(old.device.tiltDead == 5 && old.device.tapeTilt == 0 && old.device.shakeAction == 0);
}

TEST(imu, app_tilt_reaches_the_screens_and_keys_switch_it) {
  UiRig r;
  r.imu(17.5f, -35.0f);  // half way right, all the way near side
  r.wait(60.0);
  // DEAD ZONE 5 %: (0.5 - 0.05) / 0.95
  const float x0 = 0.45f / 0.95f;
  CHECK(near(r.app->tilt().x(), x0, 0.01f));
  CHECK(near(r.app->tilt().y(), -1.0f, 0.01f));
  r.tap(Key::G, {Key::Fn});  // X OFF: to the centre in 0.2 s; Y goes on
  r.wait(300.0);
  CHECK(!r.app->tilt().on(0) && r.app->tilt().on(1));
  CHECK(r.app->tilt().x() == 0.0f && near(r.app->tilt().y(), -1.0f, 0.01f));
  r.tap(Key::G, {Key::Fn});
  r.wait(300.0);
  CHECK(r.app->tilt().on(0));
  r.tap(Key::V, {Key::Fn});  // Y OFF
  r.wait(300.0);
  CHECK(!r.app->tilt().on(1) && r.app->tilt().y() == 0.0f && near(r.app->tilt().x(), x0, 0.01f));
  r.tap(Key::V, {Key::Fn});
  r.wait(300.0);  // Y back from the centre
  r.tap(Key::V, {Key::Fn, Key::Shift});  // Y HOLD
  r.imu(0.0f, 0.0f);
  r.wait(300.0);
  CHECK(r.app->tilt().hold(1) && !r.app->tilt().hold(0));
  CHECK(near(r.app->tilt().y(), -1.0f, 0.01f) && near(r.app->tilt().x(), 0.0f, 0.01f));
  r.tap(Key::G, {Key::Fn, Key::Shift});  // X HOLD (at 0); Shift + fn + G never calibrates
  r.imu(17.5f, 0.0f);
  r.wait(300.0);
  CHECK(r.app->tilt().hold(0) && r.app->tilt().on(0) && near(r.app->tilt().x(), 0.0f, 0.01f));
  CHECK(r.synth.device().tiltCenterX == 0.0f);
  r.tap(Key::G, {Key::Fn, Key::Shift});
  r.tap(Key::V, {Key::Fn, Key::Shift});
  r.imu(0.0f, 0.0f);
  r.wait(300.0);
  CHECK(!r.app->tilt().hold(0) && !r.app->tilt().hold(1));
  CHECK(near(r.app->tilt().y(), 0.0f, 0.01f));
  // fn + G held 1 s: the angle now is the centre of both axes (and X not OFF).
  r.imu(10.0f, -4.0f);
  r.down(Key::Fn);
  r.down(Key::G);
  r.wait(1100.0);
  r.up(Key::G);
  r.up(Key::Fn);
  CHECK(r.app->tilt().on(0));
  CHECK(near(r.synth.device().tiltCenterX, 10.0f, 0.05f) && near(r.synth.device().tiltCenterY, -4.0f, 0.05f));
  r.wait(60.0);
  CHECK(near(r.app->tilt().x(), 0.0f, 0.01f));
}

// v0.98.7.2: SET > IMU/PAD RESET puts the centre back to the device level
// (asked first; any key but Enter cancels).
TEST(imu, set_reset_puts_the_centre_back) {
  UiRig r;
  r.imu(12.0f, -9.0f);
  r.down(Key::Fn);
  r.down(Key::G);
  r.wait(1100.0);
  r.up(Key::G);
  r.up(Key::Fn);
  REQUIRE(near(r.synth.device().tiltCenterX, 12.0f, 0.05f));
  r.toTab(ui::Tab::Set);
  r.tap(Key::X);  // KEYBOARD
  r.tap(Key::X);  // IMU/PAD
  r.tap(Key::C);  // into the rows
  for (int i = 0; i < ui::SetScreen::kPadReset; ++i) r.tap(Key::X);
  REQUIRE(r.app->setScreen().state().row[ui::SetScreen::Pad] == ui::SetScreen::kPadReset);
  r.tap(Key::Enter);
  r.tap(Key::Esc);  // cancelled
  CHECK(near(r.synth.device().tiltCenterX, 12.0f, 0.05f));
  r.tap(Key::Enter);
  r.tap(Key::Enter);
  CHECK(r.synth.device().tiltCenterX == 0.0f && r.synth.device().tiltCenterY == 0.0f);
}

TEST(imu, pad_is_an_offset_and_the_pad_alone_without_imu) {
  UiRig r;
  og::DeviceSettings d = r.synth.device();
  d.tiltDead = 0;
  r.synth.setDevice(d);
  r.imu(7.0f, 0.0f);  // 0.2
  r.app->setPad(0.3f, 0.0f);
  r.wait(60.0);
  CHECK(near(r.app->tilt().x(), 0.5f, 0.01f));
  r.platform.imu = false;  // the IMU gone: the PAD alone
  r.app->setPlatform(r.platform);
  r.wait(60.0);
  CHECK(near(r.app->tilt().x(), 0.3f, 0.01f));
}

TEST(imu, fn_r_and_fn_y_make_and_remove_routes) {
  UiRig r;
  r.synth.setSlotType(0, 0, ProcType::Filter);
  r.toTab(ui::Tab::A);
  r.tap(Key::X);  // SLOT 1
  r.tap(Key::C);  // into the rows (TYPE)
  r.tap(Key::R, {Key::Fn});
  auto count = [&](ModSource s) {
    int n = 0;
    for (const ModSlot& m : r.synth.patch().matrix) n += m.source == s ? 1 : 0;
    return n;
  };
  CHECK(count(ModSource::ImuTiltX) == 0);  // TYPE is not a destination
  r.tap(Key::X);  // CUTOFF
  r.tap(Key::R, {Key::Fn});
  r.tap(Key::Y, {Key::Fn});
  CHECK(count(ModSource::ImuTiltX) == 1 && count(ModSource::ImuTiltY) == 1);
  for (const ModSlot& m : r.synth.patch().matrix)
    if (m.source == ModSource::ImuTiltX) {
      CHECK(m.dest == ModDest::ASlot1P1 || m.dest == ModDest::ASlot1P2 || m.dest == ModDest::ASlot1P3 || m.dest == ModDest::ASlot1P4);
      CHECK(m.amount == 0.5f);
    }
  r.tap(Key::R, {Key::Fn});  // again: removed
  CHECK(count(ModSource::ImuTiltX) == 0 && count(ModSource::ImuTiltY) == 1);
}

TEST(imu, tape_tilt_slows_and_comes_back) {
  TapeStop t;
  t.prepare(kSr);
  std::vector<float> l(64), rr(64);
  auto block = [&](int blocks, float& maxStep, float& last, int64_t& n) {
    for (int b = 0; b < blocks; ++b) {
      for (int i = 0; i < 64; ++i) l[static_cast<size_t>(i)] = rr[static_cast<size_t>(i)] = 0.5f * std::sin(6.2831853f * 220.0f * static_cast<float>(n + i) / 48000.0f);
      t.process(l.data(), rr.data(), 64);
      for (int i = 0; i < 64; ++i) {
        maxStep = std::max(maxStep, std::fabs(l[static_cast<size_t>(i)] - last));
        last = l[static_cast<size_t>(i)];
      }
      n += 64;
    }
  };
  float step = 0.0f, last = 0.0f;
  int64_t n = 0;
  block(100, step, last, n);
  t.setTilt(0.5f);
  block(150, step, last, n);  // 0.2 s
  CHECK(t.phase() == TapeStop::Phase::Tilt);
  CHECK(near(t.speed(), 0.5f, 0.01f));
  t.engage();  // fn + T takes over from the speed now
  block(50, step, last, n);
  CHECK(t.phase() == TapeStop::Phase::Stopping || t.phase() == TapeStop::Phase::Stopped);
  t.release();
  t.setTilt(0.0f);
  block(1000, step, last, n);  // the start (500 ms), then level: back to the live output
  CHECK(t.phase() == TapeStop::Phase::Idle);
  step = 0.0f;
  t.setTilt(0.3f);
  block(300, step, last, n);
  t.setTilt(0.0f);
  block(300, step, last, n);
  CHECK(t.phase() == TapeStop::Phase::Idle);
  CHECK(step < 0.12f);  // no clicks in, while, or out (the hand-back crossfades)
}

TEST(imu, app_tape_tilt_and_shake_trigger) {
  UiRig r;
  og::DeviceSettings d = r.synth.device();
  d.tapeTilt = 1;  // TILT X
  d.tiltDead = 0;
  d.shakeAction = 1;  // GLITCH
  d.shakeLevel = 3;
  r.synth.setDevice(d);
  r.imu(17.5f, 0.0f);
  r.wait(300.0);
  CHECK(r.synth.tapeView().phase == ui::Synth::TapeView::Tilt);
  CHECK(near(r.synth.tapeView().speed, 0.5f, 0.02f));
  r.imu(0.0f, 0.0f);
  r.wait(300.0);
  CHECK(r.synth.tapeView().phase == ui::Synth::TapeView::Idle);
  CHECK(!r.synth.glitchHeld());
  r.imu(0.0f, 0.0f, 0.6f);  // a hard shake
  r.wait(60.0);
  CHECK(r.synth.glitchHeld());
  r.imu(0.0f, 0.0f, 0.0f);
  r.wait(600.0);  // lets go 0.3 s after
  CHECK(!r.synth.glitchHeld());
}
