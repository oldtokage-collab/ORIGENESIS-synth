// The keyboard read by its own thread (v0.98.2, SPEC 19 #109).
//
// Until v0.98.1 the UI thread read the keys between frames, so a key that came
// while it drew and sent the screen (PLAY: up to about 15 ms) waited for it.
// This thread sleeps on the keyboard's device, runs every key through the
// KeyRouter at once (the keys that make sound go to the engine from here),
// and hands every key to the UI thread through a lock-free queue, waking it
// with an eventfd. SCHED_FIFO 10 when the system allows it (below the audio
// thread's 20 and the microphone's 19).
#pragma once

#include <atomic>
#include <string>
#include <thread>

#include "core/spsc_queue.h"
#include "key_router.h"
#include "keys_evdev.h"
#include "screen_sleep.h"

namespace og::zero {

struct KeyMsg {
  ui::Key key = ui::Key::None;
  bool down = false;
  double eventSec = 0.0;  // the kernel's time of the key event (monotonic)
  double readSec = 0.0;   // when this thread routed it (monotonic)
  ui::KeyRouter::Routed routed;
};

class KeyThread {
 public:
  ~KeyThread() { stop(); }
  // `keys` is open; `t0` is the app's clock origin (monotonic s, for the
  // notes' key times). `log`: print every raw event (--log-keys).
  // v0.98.3: `sleep` (may be null) swallows the key that wakes the screen.
  bool start(EvdevKeys& keys, ui::KeyRouter& router, double t0, bool log, ScreenSleep* sleep = nullptr);
  void stop();
  bool running() const { return thread_.joinable(); }
  // Readable while keys wait (poll it); pop() empties it.
  int wakeFd() const { return wake_; }
  // UI thread.
  bool pop(KeyMsg& out);
  const std::string& sched() const { return sched_; }

 private:
  void run();

  EvdevKeys* keys_ = nullptr;
  ui::KeyRouter* router_ = nullptr;
  ScreenSleep* sleep_ = nullptr;
  double t0_ = 0.0;
  bool log_ = false;
  int wake_ = -1, stopFd_ = -1;
  std::thread thread_;
  og::SpscQueue<KeyMsg, 256> queue_;
  std::string sched_;
};

}  // namespace og::zero
