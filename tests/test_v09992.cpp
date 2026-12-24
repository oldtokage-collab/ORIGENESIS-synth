// v0.99.9.2: the headphone socket's switch is taken once it has stayed put
// (JackDebounce, used by og_zero's HeadphoneJack).

#include "test.h"

#include "jack_debounce.h"

using og::platform::JackDebounce;

TEST(jack, a_change_counts_once_it_has_stayed_put) {
  JackDebounce d;
  d.start(false);
  CHECK(!d.state());
  CHECK(!d.settle(0.0));

  d.raw(true, 1000.0);  // plugged in
  CHECK(d.pending());
  CHECK(!d.settle(1000.0));
  CHECK(!d.settle(1499.0));
  CHECK(!d.state());  // not yet
  CHECK(d.settle(1500.0));
  CHECK(d.state());
  CHECK(!d.pending());
  CHECK(!d.settle(2000.0));  // once

  d.raw(true, 2100.0);  // the same value again: nothing
  CHECK(!d.pending());
}

TEST(jack, a_bouncing_switch_keeps_the_state_until_it_settles) {
  JackDebounce d;
  d.start(true);
  // 30 changes 100 ms apart (as seen in v0.99.1.1): nothing is taken meanwhile.
  double t = 0.0;
  bool in = true;
  for (int i = 0; i < 30; ++i) {
    in = !in;
    d.raw(in, t);
    CHECK(!d.settle(t + 50.0));
    CHECK(d.state());  // the state before
    t += 100.0;
  }
  // It ends on "in" (an even count): back where it was, taken once with no change.
  CHECK(in);
  CHECK(!d.settle(t - 100.0 + 499.0));
  CHECK(d.settle(t - 100.0 + 500.0));
  CHECK(d.state());

  const auto log = d.takeLog();
  CHECK_EQ(static_cast<int>(log.size()), 30);
  CHECK(!log.front().in);
  CHECK(log.back().in);
  CHECK(d.takeLog().empty());
}

TEST(jack, pulled_out_while_settling_counts_from_the_last_change) {
  JackDebounce d;
  d.start(false);
  d.raw(true, 0.0);
  d.raw(false, 300.0);
  d.raw(true, 600.0);
  CHECK(!d.settle(1000.0));  // 400 ms after the last change
  CHECK(d.settle(1100.0));
  CHECK(d.state());
}
