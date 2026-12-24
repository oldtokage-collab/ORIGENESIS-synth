// The device keyboard through evdev (v0.98.0): the event device of the
// TCA8418, grabbed so the desktop and the launcher do not see the keys, with
// event times on the monotonic clock (the frame clock). Keys are identified
// by MSC_SCAN (keymap.h), never by the key code.
#pragma once

#include <functional>
#include <string>

#include "input/keys.h"
#include "keymap.h"

namespace og::zero {

// The keyboard's stable device name on the Cardputer Zero.
inline constexpr const char* kKeyboardPath = "/dev/input/by-path/platform-3f804000.i2c-event";

class EvdevKeys {
 public:
  EvdevKeys() = default;
  ~EvdevKeys();
  EvdevKeys(const EvdevKeys&) = delete;
  EvdevKeys& operator=(const EvdevKeys&) = delete;

  bool open(const std::string& path, std::string* error);
  void close();
  int fd() const { return fd_; }
  // Reads the events waiting (never blocks). `on(key, down, seconds)` for
  // every key transition, with the event's monotonic time. `log`: prints
  // every raw event (scan, code, value) to stdout.
  void read(const std::function<void(ui::Key, bool, double)>& on, bool log);

 private:
  int fd_ = -1;
  ScanDecoder decoder_;
  int lastScan_ = -1;
};

}  // namespace og::zero
