#include "null_audio.h"

#include <algorithm>
#include <chrono>

#include "core/engine.h"

namespace og::platform {

NullAudio::~NullAudio() { stop(); }

bool NullAudio::start(og::Engine& engine, int sampleRate, int periodFrames, std::string*) {
  stop();
  engine_ = &engine;
  sampleRate_ = std::max(1, sampleRate);
  period_ = std::clamp(periodFrames, 1, 8192);
  l_.assign(static_cast<size_t>(period_), 0.0f);
  r_.assign(static_cast<size_t>(period_), 0.0f);
  running_.store(true, std::memory_order_release);
  thread_ = std::thread([this] { run(); });
  return true;
}

void NullAudio::stop() {
  if (!thread_.joinable()) return;
  running_.store(false, std::memory_order_release);
  thread_.join();
}

void NullAudio::run() {
  using clock = std::chrono::steady_clock;
  const auto period = std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(static_cast<double>(period_) / sampleRate_));
  const double periodUs = 1e6 * period_ / sampleRate_;
  auto next = clock::now();
  while (running_.load(std::memory_order_acquire)) {
    const auto t0 = clock::now();
    engine_->process(l_.data(), r_.data(), period_);
    finishBlock(l_.data(), r_.data(), period_);  // v0.98.1: the peak is measured without sound too
    const double us = std::chrono::duration<double, std::micro>(clock::now() - t0).count();
    meter_.add(us, periodUs);
    const float l = static_cast<float>(us / periodUs);
    const float old = load_.load(std::memory_order_relaxed);
    load_.store(old + (l - old) * 0.05f, std::memory_order_relaxed);
    next += period;
    const auto now = clock::now();
    // Far behind (the machine slept, or a call took several periods): start
    // again from now instead of running a burst to catch up.
    if (now - next > 4 * period) next = now;
    std::this_thread::sleep_until(next);
  }
}

}  // namespace og::platform
