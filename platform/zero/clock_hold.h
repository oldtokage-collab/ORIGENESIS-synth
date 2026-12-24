// The CPU clock held up while the sound runs (SET > AUDIO CLOCK HOLD, or
// --hold-clock, which goes before the setting), with no right
// and no setting changed: the ondemand governor (as delivered) gives all four
// cores the clock the busiest one asks for, 1000 MHz once a core is busy for
// about 88 % of its 8 ms window. The audio thread alone never is, so a chord
// after a quiet moment is computed at 600 - 700 MHz. A thread of the lowest
// priority (SCHED_IDLE, never on the audio core) keeps one core "busy" for
// kDutyPercent of the time, waiting in WFE: the core rests, the governor
// counts it as in use. Anything else that wants the core takes it at once.
//
//   on     while there is sound, and kTailSec after it
//   heavy  only while process() takes much of its period (and kTailSec after)
//
// Off by itself: in silence (asleep, woken by the audio thread's first sounding
// block), above kHotC, and under a governor that does not follow the load.
#pragma once

#include <semaphore.h>

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>

#include "clock_hold_rule.h"

namespace og::zero {

class ClockHold {
 public:
  static constexpr int kDutyPercent = 92, kSliceUs = 8000;

  ~ClockHold() { stop(); }
  // audioCpu: the core to stay away from (-1: not known).
  bool start(ClockHoldMode mode, int audioCpu);
  void stop();
  // The setting changed while it runs: off = it sleeps as in silence.
  void enable(bool on) { enabled_.store(on, std::memory_order_seq_cst); }
  // Audio thread, after each block: its time as a part of the period. No
  // lock and no wait; a system call only for the block that wakes the hold.
  void block(float load, bool sounding);

  bool running() const { return thread_.joinable(); }
  bool holding() const { return holding_.load(std::memory_order_relaxed); }
  const char* state() const;  // "off", "holding", "resting", "too hot", "not needed (governor)"
  std::string describe() const;  // after start(): how it runs; after stop(): what it did

 private:
  void run();

  ClockHoldMode mode_ = ClockHoldMode::Off;
  int cpu_ = -1;
  std::thread thread_;
  sem_t wake_{};
  std::atomic<bool> enabled_{true};
  std::atomic<bool> running_{false}, holding_{false}, asleep_{false}, hot_{false}, follows_{true};
  std::atomic<int64_t> lastNs_{INT64_MIN / 2};
  double heldSec_ = 0.0, cpuSec_ = 0.0, startSec_ = 0.0, totalSec_ = 0.0;
  int starts_ = 0, hotStops_ = 0;
  bool idlePriority_ = false;
};

}  // namespace og::zero
