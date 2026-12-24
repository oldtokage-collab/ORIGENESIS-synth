// The screen's sleep (v0.98.3, SET > DISPLAY SCREEN OFF): after the set time
// without a key the backlight goes off (the sound goes on); the next key
// brings it back and does nothing else (its press and its release are
// swallowed before the KeyRouter, so it plays no note either).
//
// filter() runs on the thread that reads the keys (the key thread, or the
// UI thread with --no-key-thread); the flags are atomics the UI thread sets
// and reads.
#pragma once

#include <array>
#include <atomic>

#include "input/keys.h"

namespace og::zero {

class ScreenSleep {
 public:
  // True when the key is swallowed: a press while asleep (it wakes the
  // screen), or the release of such a press.
  bool filter(ui::Key k, bool down) {
    const size_t i = static_cast<size_t>(k);
    if (i >= swallowed_.size()) return false;
    if (down && asleep_.load(std::memory_order_acquire)) {
      swallowed_[i] = true;
      wake_.store(true, std::memory_order_release);
      return true;
    }
    if (!down && swallowed_[i]) {
      swallowed_[i] = false;
      return true;
    }
    return false;
  }
  // UI thread.
  void sleep() { asleep_.store(true, std::memory_order_release); }
  bool asleep() const { return asleep_.load(std::memory_order_acquire); }
  // v0.98.6: awake again for something else than a key (a MIDI note).
  void wake() { asleep_.store(false, std::memory_order_release); }
  // A key asked to wake up: the screen is awake again from here.
  bool takeWake() {
    if (!wake_.exchange(false, std::memory_order_acq_rel)) return false;
    asleep_.store(false, std::memory_order_release);
    return true;
  }

 private:
  std::atomic<bool> asleep_{false}, wake_{false};
  std::array<bool, static_cast<size_t>(ui::Key::kCount)> swallowed_{};  // the key thread's only
};

}  // namespace og::zero
