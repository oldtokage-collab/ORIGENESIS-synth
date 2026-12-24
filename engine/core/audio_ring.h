// v0.99.10: a ring of recorded audio (GLITCH, Tape Stop, the live input)
// whose stored samples are float or 16-bit and whose length in use (the
// window, a power of two up to its room) can change while the sound runs.
//
// Why (devdocs rt-code-pin): the rings were written all the time over their
// whole length, so every page of them was touched every few seconds and had
// to be pinned (7 MiB of the 8 MiB the device allows). Now
//   - only the window is written and read, so only its pages are touched;
//   - the room is allocated untouched (pages come when a window first uses
//     them), and the app thread fills and pins the pages of a larger window
//     before the audio thread is given it (the audio thread never allocates,
//     never waits);
//   - 16-bit samples halve what is left (Engine::setRingSamples16).
//
// Threads: allocate(), growTo(), requestWindow() and the window/room queries
// belong to the app thread; beginBlock(), write(), read() and readAt()
// to the audio thread. A window change reaches the audio thread at its next
// beginBlock(). The samples written before it keep their positions of the
// old window and are read there (readAt()) for as long as neither window has
// written over them: no gap in what a reader hears when the window changes.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace og {

class AudioRing {
 public:
  // App thread, before the sound (or with the audio thread stopped): room
  // for `roomFrames` (a power of two) frames of `channels` (1 or 2), float
  // or 16-bit (`fullScale`: the level stored as full scale; louder samples
  // are clipped there and counted). Nothing of it is touched; the window is
  // `windowFrames` (a power of two, at most the room), its pages filled
  // unless `touch` is false (then growTo() must come before any sample is
  // written: the live input, filled when it is switched on).
  void allocate(int channels, int64_t roomFrames, bool samples16, float fullScale, int64_t windowFrames,
                bool touch = true);
  void release();

  bool empty() const { return room_ == 0; }
  bool samples16() const { return s16_; }
  int64_t room() const { return room_; }
  int channels() const { return channels_; }
  size_t bytesPerFrame() const { return static_cast<size_t>(channels_) * (s16_ ? 2u : 4u); }

  // App thread. The window the audio thread has been given (the published
  // one) and the one it uses now (equal once it has taken it).
  int64_t window() const { return published_.load(std::memory_order_relaxed); }
  int64_t windowInUse() const { return inUse_.load(std::memory_order_acquire); }
  // App thread: makes the pages of the first `frames` (clamped to the room,
  // rounded up to a power of two) present and zero, if they were not yet.
  // Call before giving the audio thread a window that large.
  void growTo(int64_t frames);
  // App thread: the audio thread uses `frames` (a power of two, at most what
  // growTo() made present) from its next block.
  void publishWindow(int64_t frames);
  // App thread: how much of the room the engine's memory ranges cover (what
  // is pinned / locked): a larger window is covered before it is published,
  // a smaller one once the audio thread has taken it.
  int64_t cover() const { return cover_; }
  void setCover(int64_t frames) { cover_ = frames; }
  // App thread: the memory of the first `frames` frames, per channel
  // (pointer, bytes), for pinning / locking.
  template <typename F>
  void eachRange(int64_t frames, F&& f) const {
    if (room_ == 0 || frames <= 0) return;
    const size_t bytes = static_cast<size_t>(frames < room_ ? frames : room_) * (s16_ ? 2u : 4u);
    for (int c = 0; c < channels_; ++c) f(static_cast<const void*>(plane(c)), bytes);
  }

  // Audio thread: at the start of each block; true if the window changed.
  // What the old window wrote stays readable at its old positions (one
  // change back; what an earlier window wrote reads as silence).
  bool beginBlock(int64_t written) {
    const int64_t w = published_.load(std::memory_order_acquire);
    if (w == window_) return false;
    prevFrom_ = switchAt_ > validFrom_ ? switchAt_ : validFrom_;
    prevMask_ = mask_;
    prevWindow_ = window_;
    switchAt_ = written;
    window_ = w;
    mask_ = w - 1;
    inUse_.store(w, std::memory_order_release);
    return true;
  }
  int64_t mask() const { return mask_; }
  int64_t windowFrames() const { return window_; }
  // Forget the history (a reset): readable again from `written` on.
  void invalidate(int64_t written) { validFrom_ = switchAt_ = prevFrom_ = written; }
  // Audio thread: the sample at absolute `index` with `written` samples
  // written so far; silence where nothing readable is (before the history,
  // or written over). Readers keep within the window themselves.
  float readAt(int c, int64_t index, int64_t written) const {
    if (index >= switchAt_) return index >= validFrom_ ? at(c, index & mask_) : 0.0f;
    const int64_t keep = prevWindow_ < window_ ? prevWindow_ : window_;
    if (index >= prevFrom_ && index >= written - keep) return at(c, index & prevMask_);
    return 0.0f;
  }

  void write(int64_t index, float l, float r) {
    const size_t i = static_cast<size_t>(index & mask_);
    if (s16_) {
      i16_[0][i] = toI16(l);
      if (channels_ > 1) i16_[1][i] = toI16(r);
    } else {
      f_[0][i] = l;
      if (channels_ > 1) f_[1][i] = r;
    }
  }
  void write(int64_t index, float m) {
    const size_t i = static_cast<size_t>(index & mask_);
    if (s16_) i16_[0][i] = toI16(m);
    else f_[0][i] = m;
  }
  // The sample at `index` in the current window's positions (the live input:
  // its window never changes while it is written).
  float read(int c, int64_t index) const { return at(c, index & mask_); }
  // Samples clipped at the full scale (16-bit) since allocate().
  uint32_t clipped() const { return clipped_.load(std::memory_order_relaxed); }

 private:
  int16_t toI16(float x) {
    float v = x * scale_;
    if (!(v < 32767.0f)) {  // also NaN
      if (v == v) clipped_.fetch_add(1, std::memory_order_relaxed);
      v = v == v ? 32767.0f : 0.0f;
    } else if (v < -32767.0f) {
      clipped_.fetch_add(1, std::memory_order_relaxed);
      v = -32767.0f;
    }
    return static_cast<int16_t>(v >= 0.0f ? v + 0.5f : v - 0.5f);
  }
  float at(int c, int64_t slot) const {
    const size_t i = static_cast<size_t>(slot);
    return s16_ ? static_cast<float>(i16_[c][i]) * inv_ : f_[c][i];
  }
  const void* plane(int c) const { return s16_ ? static_cast<const void*>(i16_[c]) : static_cast<const void*>(f_[c]); }

  std::unique_ptr<unsigned char[]> mem_[2];
  float* f_[2] = {nullptr, nullptr};
  int16_t* i16_[2] = {nullptr, nullptr};
  bool s16_ = false;
  int channels_ = 0;
  int64_t room_ = 0;
  float scale_ = 32767.0f, inv_ = 1.0f / 32767.0f;
  int64_t filled_ = 0;  // app thread: frames whose pages are present
  int64_t cover_ = 0;   // app thread
  std::atomic<int64_t> published_{0};
  std::atomic<int64_t> inUse_{0};
  // Audio thread.
  int64_t window_ = 0, mask_ = 0, validFrom_ = 0;
  int64_t switchAt_ = 0, prevFrom_ = 0, prevMask_ = 0, prevWindow_ = 0;  // the window before
  std::atomic<uint32_t> clipped_{0};
};

// The smallest power of two >= n (n >= 1), at most `cap`.
int64_t ringWindowFor(int64_t frames, int64_t cap);

}  // namespace og
