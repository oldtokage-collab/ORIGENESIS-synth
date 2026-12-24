// v0.99.9.2: the headphone socket's switch, taken only once it has stayed put.
//
// The socket's switch (SW_HEADPHONE_INSERT) was seen going in and out more
// than 30 times in a short while with nothing touched (v0.99.1.1). Each change
// switched the speaker and the microphone input. Here a change counts only
// after the raw switch has been in one state for kSettleMs; while it keeps
// changing, the state before stays.
#pragma once

#include <vector>

namespace og::platform {

class JackDebounce {
 public:
  static constexpr double kSettleMs = 500.0;

  struct RawChange {
    double ms;
    bool in;
  };

  // The state when the socket was opened (no wait).
  void start(bool in) {
    raw_ = state_ = in;
    pending_ = false;
  }
  // A raw switch value read at `ms` (repeats of the same value are ignored).
  void raw(bool in, double ms) {
    if (in == raw_) return;
    raw_ = in;
    changedAt_ = ms;
    pending_ = true;
    log_.push_back({ms, in});
  }
  // True once, when the raw switch has stayed for kSettleMs after a change:
  // then state() is that value (it may be the one before, after a bounce).
  bool settle(double ms) {
    if (!pending_ || ms - changedAt_ < kSettleMs) return false;
    pending_ = false;
    state_ = raw_;
    return true;
  }
  bool state() const { return state_; }
  bool pending() const { return pending_; }
  // The raw changes since the last call (for the block log).
  std::vector<RawChange> takeLog() {
    std::vector<RawChange> out;
    out.swap(log_);
    return out;
  }

 private:
  bool raw_ = false, state_ = false, pending_ = false;
  double changedAt_ = 0.0;
  std::vector<RawChange> log_;
};

}  // namespace og::platform
