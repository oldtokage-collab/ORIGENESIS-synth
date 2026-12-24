// The camera as the UI sees it (v0.98.10.1, SPEC 11, UI_SPEC 11, 13; SPEC 19 #139).
//
// The platform gives the app a Camera (App::setCamera): on the device the
// og_camera program (platform/zero/camera_process.h), none in the simulator
// (machines without a camera show no camera keys, UI_SPEC 13). StillCamera
// shows one picture as if it were the camera (og_uishot --camera-mock, the
// tests).
//
// The camera runs only while the finder (IMG > CAMERA) is open: start() /
// stop(). Nothing here blocks the UI thread.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "file_util.h"

namespace og::ui {

struct CameraFrame {
  int width = 0, height = 0;
  std::vector<uint8_t> rgb;  // R, G, B bytes, row after row
  uint32_t serial = 0;       // counts the frames seen
  bool empty() const { return width <= 0 || height <= 0; }
};

// What a frame says, for the finder's meters (and, v0.98.10.2, the
// modulation sources CAM BRT / CAM HUE / CAM MOV, SPEC 7.3, 11): the mean
// brightness 0..1, the mean hue 0..1 weighted by saturation (`hueValid`
// false when the picture has almost no colour: keep the last hue), and the
// motion 0..1 (the mean brightness change from `prev`).
struct CameraStats {
  float brightness = 0.0f, hue = 0.0f, saturation = 0.0f, motion = 0.0f;
  bool hueValid = false;
};
CameraStats analyseFrame(const CameraFrame& f, const CameraFrame* prev);

// Smooths CameraStats over ~0.1 s for the modulation sources CAM BRT / CAM HUE
// / CAM MOV (v0.98.10.2, SPEC 7.3, 11). Hue is smoothed as a unit vector on the
// colour circle so crossing 0 <-> 1 (red) never jumps the long way round; low
// saturation frames keep the last hue.
class CameraSmoother {
 public:
  static constexpr double kTauSec = 0.1;
  void reset();
  CameraStats update(const CameraStats& raw, double ms);
  const CameraStats& value() const { return out_; }
  float hue() const { return out_.hue; }
  bool active() const { return started_; }

 private:
  CameraStats out_;
  float hx_ = 1.0f, hy_ = 0.0f;
  bool started_ = false;
  bool hasHue_ = false;
  double lastMs_ = 0.0;
};

// The next free photo name in `dir` (CAM_001.jpg, CAM_002.jpg ...): one more
// than the highest CAM_<number>.jpg there (any case), at least 3 digits.
std::string nextCameraName(const std::string& dir);

class Camera {
 public:
  enum class State { Off, Starting, Live, Error };
  // The result of shoot(), taken once by takeShot().
  struct Shot {
    bool done = false, ok = false;
    std::string path, error;  // `error`: for the log
    og::WriteFault fault = og::WriteFault::None;  // v0.99.29: why it is not on the disk, when known
    int width = 0, height = 0;
    long bytes = 0;
  };
  virtual ~Camera() = default;
  // There is a camera (found at the start; the finder can be opened).
  virtual bool present() const = 0;
  virtual std::string model() const { return {}; }
  virtual void start() = 0;  // opens the camera (the finder)
  virtual void stop() = 0;   // closes it; its memory and threads go
  virtual void update() {}   // the UI thread, every screen frame: reads what came
  virtual State state() const = 0;
  virtual std::string error() const { return {}; }
  // The newest frame into `f` when it is newer than f.serial; false otherwise.
  virtual bool frame(CameraFrame& f) = 0;
  // A photo as JPEG to `path` (absolute); the result comes in takeShot().
  virtual void shoot(const std::string& path) = 0;
  // The photo's result once it is there (then cleared).
  virtual bool takeShot(Shot& s) = 0;
};

// One picture shown as the camera (og_uishot --camera-mock, the tests):
// frames of the picture scaled to 160 x 120, shoot() copies the file.
class StillCamera : public Camera {
 public:
  explicit StillCamera(std::string file) : file_(std::move(file)) {}
  bool present() const override { return true; }
  std::string model() const override { return "still"; }
  void start() override;
  void stop() override {
    state_ = State::Off;
    ++stops;
  }
  State state() const override { return state_; }
  bool frame(CameraFrame& f) override;
  void shoot(const std::string& path) override;
  bool takeShot(Shot& s) override;
  // Tests: a shot that fails / is not finished yet.
  bool failShots = false, holdShots = false;
  int starts = 0, stops = 0;

 private:
  std::string file_;
  State state_ = State::Off;
  CameraFrame still_;
  uint32_t serial_ = 0;
  Shot shot_;
  bool pending_ = false;
};

}  // namespace og::ui
