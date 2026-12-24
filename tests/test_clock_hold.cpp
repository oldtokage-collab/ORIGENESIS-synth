// --hold-clock: when the clock is held (platform/zero/clock_hold_rule.h).
#include "../platform/zero/clock_hold_rule.h"
#include "test.h"

using og::zero::ClockHoldMode;
using og::zero::ClockHoldRule;

TEST(clock_hold, only_with_a_governor_that_follows_the_load) {
  ClockHoldRule r;
  r.device("ondemand", 50.0);
  CHECK(!r.hold(0.0));  // off by default
  r.mode = ClockHoldMode::On;
  CHECK(r.hold(0.0));
  for (const char* g : {"performance", "powersave", "userspace", ""}) {
    r.device(g, 50.0);
    CHECK(!r.hold(0.0));
  }
  r.device("schedutil", 50.0);
  CHECK(r.hold(0.0));
}

TEST(clock_hold, ends_after_the_tail) {
  ClockHoldRule r;
  r.mode = ClockHoldMode::On;
  r.device("ondemand", 50.0);
  CHECK(r.hold(ClockHoldRule::kTailSec - 0.1));
  CHECK(!r.hold(ClockHoldRule::kTailSec + 0.1));
  CHECK(!r.hold(1e9));  // nothing played yet
}

TEST(clock_hold, stops_when_hot_until_it_is_cooler) {
  ClockHoldRule r;
  r.mode = ClockHoldMode::On;
  r.device("ondemand", 74.9);
  CHECK(r.hold(0.0));
  r.device("ondemand", 75.0);
  CHECK(!r.hold(0.0));
  r.device("ondemand", 71.0);
  CHECK(!r.hold(0.0));
  r.device("ondemand", 69.9);
  CHECK(r.hold(0.0));
}

TEST(clock_hold, what_counts) {
  CHECK(ClockHoldRule::counts(ClockHoldMode::On, false, true, 0.0f));
  CHECK(!ClockHoldRule::counts(ClockHoldMode::On, true, false, 0.9f));
  CHECK(!ClockHoldRule::counts(ClockHoldMode::Off, false, true, 0.9f));
  // Heavy: the blocks' time, not the sound; what started it at the lowest
  // clock goes on counting at the highest.
  CHECK(!ClockHoldRule::counts(ClockHoldMode::Heavy, false, true, 0.4f));
  CHECK(ClockHoldRule::counts(ClockHoldMode::Heavy, false, true, 0.51f));
  CHECK(ClockHoldRule::counts(ClockHoldMode::Heavy, true, true, 0.51f * 600.0f / 1000.0f));
  CHECK(!ClockHoldRule::counts(ClockHoldMode::Heavy, true, true, 0.2f));
}
