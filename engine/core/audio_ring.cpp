#include "core/audio_ring.h"

#include <algorithm>
#include <cstring>

namespace og {

int64_t ringWindowFor(int64_t frames, int64_t cap) {
  int64_t w = 1;
  while (w < frames && w < cap) w <<= 1;
  return std::min(w, cap);
}

void AudioRing::allocate(int channels, int64_t roomFrames, bool samples16, float fullScale, int64_t windowFrames,
                         bool touch) {
  release();
  channels_ = channels < 2 ? 1 : 2;
  room_ = ringWindowFor(std::max<int64_t>(roomFrames, 1), roomFrames < 1 ? 1 : roomFrames * 2);
  s16_ = samples16;
  scale_ = 32767.0f / (fullScale > 0.0f ? fullScale : 1.0f);
  inv_ = 1.0f / scale_;
  const size_t bytes = static_cast<size_t>(room_) * (s16_ ? 2u : 4u);
  for (int c = 0; c < channels_; ++c) {
    // Not initialised: a large allocation is fresh mapped memory, its pages
    // come on first use (growTo() makes the window's present).
    mem_[c].reset(new unsigned char[bytes]);
    f_[c] = reinterpret_cast<float*>(mem_[c].get());
    i16_[c] = reinterpret_cast<int16_t*>(mem_[c].get());
  }
  filled_ = 0;
  clipped_.store(0, std::memory_order_relaxed);
  const int64_t w = ringWindowFor(std::max<int64_t>(windowFrames, 1), room_);
  if (touch) growTo(w);
  cover_ = touch ? w : 0;
  published_.store(w, std::memory_order_relaxed);
  inUse_.store(w, std::memory_order_relaxed);
  window_ = prevWindow_ = w;
  mask_ = prevMask_ = w - 1;
  validFrom_ = switchAt_ = prevFrom_ = 0;
}

void AudioRing::release() {
  for (int c = 0; c < 2; ++c) {
    mem_[c].reset();
    f_[c] = nullptr;
    i16_[c] = nullptr;
  }
  room_ = 0;
  channels_ = 0;
  filled_ = 0;
  cover_ = 0;
  published_.store(0, std::memory_order_relaxed);
  inUse_.store(0, std::memory_order_relaxed);
  window_ = mask_ = validFrom_ = 0;
  switchAt_ = prevFrom_ = prevMask_ = prevWindow_ = 0;
}

void AudioRing::growTo(int64_t frames) {
  if (room_ == 0) return;
  const int64_t w = ringWindowFor(std::max<int64_t>(frames, 1), room_);
  if (w <= filled_) return;
  const size_t sz = s16_ ? 2u : 4u;
  for (int c = 0; c < channels_; ++c)
    std::memset(mem_[c].get() + static_cast<size_t>(filled_) * sz, 0, static_cast<size_t>(w - filled_) * sz);
  filled_ = w;
}

void AudioRing::publishWindow(int64_t frames) {
  if (room_ == 0) return;
  const int64_t w = ringWindowFor(std::max<int64_t>(frames, 1), std::min(room_, filled_));
  published_.store(w, std::memory_order_release);
}

}  // namespace og
