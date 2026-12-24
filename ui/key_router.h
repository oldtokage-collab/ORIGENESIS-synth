// The keys that make sound, sent to the engine as soon as they are read
// (v0.98.2, SPEC 19 #109).
//
// On the device the keys are read by their own thread (platform/zero
// key_thread): the UI thread draws and sends the screen for up to 15 ms a
// frame, and a key that came in meanwhile used to wait for it. The router runs
// where the keys are read: a key that makes sound (a note of the keyboard,
// N / M / V / B, and on PLAY Z / X and Space) goes to the engine at once,
// through the engine's own queue for this thread (Engine::postKeyEvent). Every
// key still goes on to the app, marked as routed, so the screens follow.
//
// It routes only while what the app last published says how the keys play
// (PLAY, or the keyboard mode of the edit screens), no modifier is held, and
// the app has handled every key that the router did not take: a TAB or a soft
// key changes what the next key means, so after one the router waits until
// the app has handled it (and published again). The octave and the transpose
// live here, for both threads; everything else stays the app's.
//
// Threads: route() on the key thread (or the platform's only thread, the
// simulator); publish(), processed() and the setters on the UI thread. They
// share atomics only. No allocation, no lock.
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "input/keys.h"

namespace og {
class Engine;
}

namespace og::ui {

class KeyRouter {
 public:
  enum class View : uint8_t { Off, Play, Keys };  // Keys: the edit screens' keyboard mode (UI_SPEC 5.3)
  static constexpr float kVelocity = 0.8f;

  struct Routed {
    uint32_t seq = 0;    // the key's number (processed() takes the last handled)
    bool routed = false; // the router acted on it
    int note = -1;       // the note it started (a press of a keyboard key)
  };

  // Before route() is called from another thread.
  void setEngine(og::Engine* e) { engine_ = e; }

  // --- the thread that reads the keys ---
  // One key going down or up; `keyMs` on the app's clock (Event::keyTime).
  Routed route(Key k, bool down, double keyMs);

  // --- the UI thread ---
  // What the app shows now, once it has handled its keys.
  void publish(View v) { view_.store(static_cast<uint8_t>(v), std::memory_order_release); }
  // The app has handled every key up to `seq` (and published since).
  void processed(uint32_t seq) { processed_.store(seq, std::memory_order_release); }

  // v0.98.4: the patch's scale lock (PERF > KEY): `lock` og::ScaleLock (SNAP
  // moves the piano keys' notes into the scale, MAP plays the scale's notes in
  // key order), `rows` og::KeyRows, the scale and its root. The octave and the
  // transpose come after it (the transpose moves the key).
  void setKeyboard(int lock, int rows, int scale, int root);
  int octave() const { return octave_.load(std::memory_order_relaxed); }
  int transpose() const { return transpose_.load(std::memory_order_relaxed); }
  // N / M (octave) and V / B (transpose), with the pair pressed together
  // going back to octave 4 / no transpose. Either thread, never both at once
  // (the router takes them only while the app has nothing pending).
  bool pitchKey(Key k, bool down);
  // The note of a keyboard key now (-1: not a note key).
  int noteFor(Key k) const;

 private:

  og::Engine* engine_ = nullptr;
  std::atomic<uint8_t> view_{0};
  std::atomic<uint32_t> processed_{0};
  std::atomic<int> octave_{4}, transpose_{0};
  std::atomic<int> scale_{1}, key_{0};
  std::atomic<int> lock_{0}, rows_{0};
  std::array<std::atomic<bool>, 4> pitchHeld_{};  // N, M, V, B
  // The key thread's own.
  uint32_t seq_ = 0, barrier_ = 0;  // keys numbered; the last press it did not take
  int modsHeld_ = 0;  // modifier keys down (shift, fn, sym, alt)
  bool ctrlHeld_ = false;  // v0.99.23: Ctrl held (global shortcuts; Mod-Tap)
  std::array<int8_t, static_cast<std::size_t>(Key::kCount)> keyNote_ = [] {
    std::array<int8_t, static_cast<std::size_t>(Key::kCount)> a{};
    a.fill(-1);
    return a;
  }();
  std::array<bool, static_cast<std::size_t>(Key::kCount)> took_{};  // bend / sustain / pitch keys it pressed
};

}  // namespace og::ui
