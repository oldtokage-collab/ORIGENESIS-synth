// The preview frames og_camera hands to og_zero (v0.98.10.1, SPEC 11, 19 #139).
//
// og_zero creates the memory (memfd), og_camera inherits it as a file
// descriptor and writes every preview frame into it; the UI thread copies the
// newest one. One frame with a sequence lock: the writer makes `seq` odd,
// writes, makes it even; a reader that saw an odd value or a change retries
// (or skips the frame). No locks, no waiting on either side.
//
// Pixels are R, G, B bytes, row after row, `width` x `height` (at most
// kMaxWidth x kMaxHeight).
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace og::camera {

inline constexpr uint32_t kShmMagic = 0x4F47434Du;  // "OGCM"
inline constexpr int kMaxWidth = 320, kMaxHeight = 240;
inline constexpr int kPreviewWidth = 160, kPreviewHeight = 120;  // what og_zero asks for (4:3)

struct Shm {
  uint32_t magic = 0;
  uint32_t width = 0, height = 0;
  std::atomic<uint32_t> seq{0};    // odd while a frame is written; frames written = seq / 2
  uint8_t rgb[kMaxWidth * kMaxHeight * 3];
};
static_assert(std::atomic<uint32_t>::is_always_lock_free, "the frame lock must work between processes");

// og_camera: one frame.
inline void writeFrame(Shm& s, const uint8_t* rgb, uint32_t w, uint32_t h) {
  const uint32_t q = s.seq.load(std::memory_order_relaxed);
  s.seq.store(q + 1, std::memory_order_relaxed);
  std::atomic_thread_fence(std::memory_order_release);
  s.width = w;
  s.height = h;
  std::memcpy(s.rgb, rgb, static_cast<size_t>(w) * h * 3);
  std::atomic_thread_fence(std::memory_order_release);
  s.seq.store(q + 2, std::memory_order_release);
}

// og_zero: copies the newest frame into `out` (kMaxWidth * kMaxHeight * 3
// bytes) when it is newer than `lastSeq`; false when there is none or it was
// being written (try again on the next screen frame).
inline bool readFrame(const Shm& s, uint32_t& lastSeq, uint8_t* out, uint32_t& w, uint32_t& h) {
  const uint32_t a = s.seq.load(std::memory_order_acquire);
  if ((a & 1u) || a == lastSeq || a == 0) return false;
  w = s.width;
  h = s.height;
  if (w == 0 || h == 0 || w > static_cast<uint32_t>(kMaxWidth) || h > static_cast<uint32_t>(kMaxHeight)) return false;
  std::memcpy(out, s.rgb, static_cast<size_t>(w) * h * 3);
  std::atomic_thread_fence(std::memory_order_acquire);
  if (s.seq.load(std::memory_order_relaxed) != a) return false;
  lastSeq = a;
  return true;
}

}  // namespace og::camera
