// An audio driver without sound (v0.98.0): a thread calls Engine::process()
// one period at a time against the clock, as a sound card would, and throws
// the samples away. The screens move (scope, meters, envelope positions),
// the header shows a CPU load and the time of every call is measured, on a
// machine whose audio output is not connected yet (the device before
// v0.98.1) or not wanted.
#pragma once

#include <atomic>
#include <thread>
#include <vector>

#include "audio_driver.h"

namespace og::platform {

class NullAudio : public AudioDriver {
 public:
  NullAudio() = default;
  ~NullAudio() override;
  NullAudio(const NullAudio&) = delete;
  NullAudio& operator=(const NullAudio&) = delete;

  const char* name() const override { return "none (engine against the clock)"; }
  bool start(og::Engine& engine, int sampleRate, int periodFrames, std::string* error) override;
  void stop() override;
  void setMic(bool) override {}
  int mic() const override { return -1; }
  float load() const override { return load_.load(std::memory_order_relaxed); }
  BlockTimes takeBlockTimes() override { return meter_.take(); }

 private:
  void run();

  og::Engine* engine_ = nullptr;
  int sampleRate_ = 48000, period_ = 256;
  std::vector<float> l_, r_;
  std::thread thread_;
  std::atomic<bool> running_{false};
  std::atomic<float> load_{0.0f};
  BlockMeter meter_;
};

}  // namespace og::platform
