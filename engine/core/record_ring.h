// v0.98.8 (SPEC 8.1 / 8.3): the recording ring. The audio thread copies
// what is recorded (the engine output after the limiter, or the microphone
// input) into it; one reader (the app's writer thread) takes it out and
// writes the file. Single writer, single reader, no lock, no allocation
// after allocate(). Frames are interleaved (`channels` floats each); the
// channel count of a take is the reader's to know (it asked for it).
//
// Shared by the v0.98.9 looper: the same ring, another reader.
#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <vector>

namespace og {

class RecordRing {
 public:
  // Before any thread uses it. `floats`: a power of two.
  void allocate(uint32_t floats) {
    buf_.assign(floats, 0.0f);
    w_.store(0, std::memory_order_relaxed);
    r_.store(0, std::memory_order_relaxed);
  }
  uint32_t capacity() const { return static_cast<uint32_t>(buf_.size()); }
  const std::vector<float>& storage() const { return buf_; }

  // Writer (the audio thread): `n` floats, whole frames of `unit` floats;
  // what does not fit is dropped (whole frames) and counted (the reader
  // fell behind).
  void write(const float* in, uint32_t n, uint32_t unit = 1) {
    if (buf_.empty()) return;
    const uint32_t mask = capacity() - 1;
    const uint32_t w = w_.load(std::memory_order_relaxed);
    const uint32_t r = r_.load(std::memory_order_acquire);
    const uint32_t room = capacity() - (w - r);
    const uint32_t take = std::min(n, room) / unit * unit;
    for (uint32_t i = 0; i < take; ++i) buf_[(w + i) & mask] = in[i];
    w_.store(w + take, std::memory_order_release);
    if (take < n) dropped_.fetch_add(n - take, std::memory_order_relaxed);
  }
  // Reader: up to `max` floats into `out`, whole frames of `unit` floats;
  // returns how many.
  uint32_t read(float* out, uint32_t max, uint32_t unit = 1) {
    if (buf_.empty()) return 0;
    const uint32_t mask = capacity() - 1;
    const uint32_t r = r_.load(std::memory_order_relaxed);
    const uint32_t w = w_.load(std::memory_order_acquire);
    const uint32_t n = std::min(max, w - r) / unit * unit;
    for (uint32_t i = 0; i < n; ++i) out[i] = buf_[(r + i) & mask];
    r_.store(r + n, std::memory_order_release);
    return n;
  }
  uint32_t available() const { return w_.load(std::memory_order_acquire) - r_.load(std::memory_order_relaxed); }
  // Reader: forgets what is there (before a new take; the writer is idle).
  void clear() { r_.store(w_.load(std::memory_order_acquire), std::memory_order_release); }
  // Floats dropped because the ring was full (since the start).
  uint64_t dropped() const { return dropped_.load(std::memory_order_relaxed); }

 private:
  std::vector<float> buf_;
  std::atomic<uint32_t> w_{0}, r_{0};
  std::atomic<uint64_t> dropped_{0};
};

}  // namespace og
