// Audio through miniaudio (UI_SPEC 16.2): Engine::process() plays on
// miniaudio's own thread; the CPU load of the callback is measured for the
// header. The simulator's output; on the device its first sound (v0.98.1,
// miniaudio's ALSA backend) and since then a spare next to the ALSA driver
// (og_zero --audio ma). Moved here from platform/sdl in v0.98.0.
#pragma once

#include <atomic>
#include <memory>
#include <string>

#include "audio_driver.h"

namespace og::platform {

class MiniaudioDriver : public AudioDriver {
 public:
  MiniaudioDriver();
  ~MiniaudioDriver() override;
  MiniaudioDriver(const MiniaudioDriver&) = delete;
  MiniaudioDriver& operator=(const MiniaudioDriver&) = delete;

  const char* name() const override { return "miniaudio"; }
  // v0.98.1 (the device, --audio ma): before start(), an ALSA device by name
  // ("hw:CARD=ES8389Audio,DEV=0") through miniaudio's ALSA backend alone, with
  // `periods` periods in its buffer. Without a name: the default device, as
  // in the simulator.
  void setAlsaDevice(const std::string& name, int periods) {
    alsaDevice_ = name;
    periods_ = periods < 2 ? 2 : periods;
  }
  std::string describe() const override;
  // Opens the default output at `sampleRate` (stereo float) and starts it.
  bool start(og::Engine& engine, int sampleRate, int periodFrames, std::string* error) override;
  void stop() override;
  // v0.96.4: opens the default microphone while `wanted` (the patch uses the
  // live input) and closes it otherwise; the playback goes on untouched. The
  // samples reach Engine::process(). Call from the main thread.
  void setMic(bool wanted) override;
  int mic() const override { return mic_; }
  float load() const override { return load_.load(std::memory_order_relaxed); }
  BlockTimes takeBlockTimes() override { return meter_.take(); }

  struct Impl;

 private:
  std::unique_ptr<Impl> impl_;
  std::atomic<float> load_{0.0f};
  BlockMeter meter_;
  int mic_ = 0;
  std::string alsaDevice_;
  int periods_ = 2;
};

}  // namespace og::platform
