// When --hold-clock holds the CPU clock (clock_hold.h).
#pragma once

#include <cstring>

namespace og::zero {

enum class ClockHoldMode { Off, On, Heavy };

// Whether to hold, from the times and the device's state (no clock, no files: tested on the PC).
struct ClockHoldRule {
  static constexpr double kTailSec = 5.0;
  static constexpr double kHotC = 75.0, kCoolC = 70.0;  // stops at, goes on again below
  // Heavy: a block over kHeavyOn of its period starts it, one over kHeavyKeep
  // keeps it. A block of kHeavyOn at 600 MHz is 0.30 at 1000 MHz, above
  // kHeavyKeep: holding the clock does not end the hold.
  static constexpr float kHeavyOn = 0.50f, kHeavyKeep = 0.25f;

  ClockHoldMode mode = ClockHoldMode::Off;
  bool follows = false;  // the governor follows the load
  bool hot = false;

  void device(const char* governor, double tempC) {
    follows = !std::strcmp(governor, "ondemand") || !std::strcmp(governor, "schedutil") || !std::strcmp(governor, "conservative");
    if (tempC >= kHotC)
      hot = true;
    else if (tempC < kCoolC)
      hot = false;
  }
  bool allowed() const { return mode != ClockHoldMode::Off && follows && !hot; }
  // `since`: seconds since the last block that counts (counts()).
  bool hold(double since) const { return allowed() && since < kTailSec; }
  static bool counts(ClockHoldMode mode, bool holding, bool sounding, float load) {
    if (mode == ClockHoldMode::On) return sounding;
    return mode == ClockHoldMode::Heavy && load > (holding ? kHeavyKeep : kHeavyOn);
  }
};

}  // namespace og::zero
