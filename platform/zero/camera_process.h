// The device's camera for the app: og_camera started as a program of its own
// (v0.98.10.1, SPEC 11, 19 #139; platform/zero/og_camera.cpp).
//
// probe() runs `og_camera --probe` once on a thread of its own at the start
// (libcamera takes a moment): present() is false until it has found a camera,
// and stays false on a machine without one (the Lite model, or libcamera
// missing). start() starts og_camera with the preview going to shared memory
// (camera_shm.h) and commands on its stdin; stop() asks it to end and leaves
// the waiting to a thread of its own (killed after 2 s), so the UI never
// waits. Everything else is called from the UI thread, never blocks, and the
// audio thread never sees any of it.
#pragma once

#include <sys/types.h>

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

#include "camera.h"
#include "camera_shm.h"

namespace og::zero {

class CameraProcess : public og::ui::Camera {
 public:
  // `program`: og_camera's path; `avoidCpu`: the audio thread's core.
  CameraProcess(std::string program, int avoidCpu);
  ~CameraProcess() override;
  // Once, early. `wait`: here, not on a thread of its own; `warmup`: then
  // the camera streams a moment and stops (og_camera --warmup: the kernel
  // makes room for its buffers now, before the sound starts). v0.98.10.1.
  void probe(bool wait = false, bool warmup = false);
  // og_camera --lean (fewer buffers) for every start.
  void setLean(bool on) { lean_ = on; }

  bool present() const override { return present_.load(std::memory_order_acquire); }
  std::string model() const override;
  void start() override;
  void stop() override;
  void update() override;
  State state() const override { return state_; }
  std::string error() const override { return error_; }
  bool frame(og::ui::CameraFrame& f) override;
  void shoot(const std::string& path) override;
  bool takeShot(Shot& s) override;

  pid_t pid() const { return pid_; }  // og_camera while it runs (reports), else -1
  std::string describe() const;       // for the log

 private:
  bool spawn();
  void pollStopping();
  void fail(const std::string& why);
  void handleLine(const std::string& line);
  void sendLine(const std::string& line);

  std::string program_;
  int avoidCpu_ = 3;
  bool lean_ = false;
  std::thread probeThread_;
  std::atomic<bool> present_{false}, probed_{false};
  mutable std::mutex modelMutex_;
  std::string model_, probeWhy_;

  State state_ = State::Off;
  std::string error_;
  pid_t pid_ = -1;
  pid_t stoppingPid_ = -1;         // v0.98.10.2: previous og_camera exiting; waited before next spawn
  double stoppingDeadline_ = 0.0;
  bool stoppingPhoto_ = false;  // v0.99.29: it is still saving a photo
  bool startPending_ = false;
  int toChild_ = -1, fromChild_ = -1;  // og_camera's stdin / stdout
  int memfd_ = -1;
  og::camera::Shm* shm_ = nullptr;
  uint32_t lastSeq_ = 0;
  std::string pending_;  // a line not finished yet
  Shot shot_;
  bool shotReady_ = false;
};

}  // namespace og::zero
