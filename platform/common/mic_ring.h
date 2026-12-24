// The microphone's way from its capture thread to the output thread
// (v0.96.4; taken out of audio_ma.cpp in v0.98.1 so the ALSA driver uses the
// same one). Single writer, single reader, no lock.
//
// The reader waits for one output period of margin before it starts (and
// again after the ring ran dry) and skips ahead when the ring holds more than
// four periods, so the delay stays between one and four periods.
#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace og::platform {

class MicRing {
 public:
  // Before any thread runs. `frames`: a power of two.
  void allocate(uint32_t frames = 32768) { ring_.assign(frames, 0.0f); }
  // v0.99.5: its memory (start, bytes), for pinning.
  std::pair<const void*, size_t> memory() const { return {ring_.data(), ring_.capacity() * sizeof(float)}; }
  // Before a capture starts: what is in the ring is forgotten.
  void restart(int periodFrames) {
    period_ = static_cast<uint32_t>(std::max(1, periodFrames));
    r_.store(w_.load(std::memory_order_relaxed), std::memory_order_relaxed);
  }
  // Capture thread. `in` null: silence.
  void write(const float* in, uint32_t frames, int stride = 1) {
    const uint32_t mask = static_cast<uint32_t>(ring_.size()) - 1;
    const uint32_t w = w_.load(std::memory_order_relaxed);
    for (uint32_t i = 0; i < frames; ++i) ring_[(w + i) & mask] = in ? in[i * static_cast<uint32_t>(stride)] : 0.0f;
    w_.store(w + frames, std::memory_order_release);
  }
  // Output thread: `n` samples, or silence while the margin builds up.
  void read(float* out, int n) {
    const uint32_t mask = static_cast<uint32_t>(ring_.size()) - 1;
    const uint32_t w = w_.load(std::memory_order_acquire);
    uint32_t r = r_.load(std::memory_order_relaxed);
    uint32_t avail = w - r;
    const uint32_t un = static_cast<uint32_t>(n);
    if (avail > ring_.size() || avail > un + 4 * period_) {
      r = w - (un + period_);
      avail = un + period_;
    }
    if (!primed_ && avail >= un + period_) primed_ = true;
    if (!primed_ || avail < un) {
      std::fill_n(out, n, 0.0f);
      primed_ = false;
      r_.store(r, std::memory_order_relaxed);
      return;
    }
    for (int i = 0; i < n; ++i) out[i] = ring_[(r + static_cast<uint32_t>(i)) & mask];
    r_.store(r + un, std::memory_order_relaxed);
  }
  // Output thread, while the microphone is off: the next read builds its
  // margin again.
  void unprime() { primed_ = false; }

 private:
  std::vector<float> ring_;
  std::atomic<uint32_t> w_{0}, r_{0};
  uint32_t period_ = 256;
  bool primed_ = false;  // output thread only
};

}  // namespace og::platform
