// A MIDI byte stream read into messages (v0.98.6.1): DIN on the Grove port
// (and later BLE-MIDI's payload). Running status; real-time bytes (clock,
// start, stop) anywhere, even inside another message; SysEx skipped; system
// common messages read and dropped (they clear the running status).
#pragma once

#include <cstdint>

namespace og::platform {

class MidiByteReader {
 public:
  // One byte; true when a message is complete (status / data1 / data2 hold it).
  bool feed(uint8_t b) {
    if (b >= 0xF8) {  // real time: alone, the running status stays
      status = b;
      data1 = data2 = 0;
      return true;
    }
    if (b & 0x80) {
      have_ = 0;
      sysex_ = b == 0xF0;
      // System common (and SysEx, its end) clear the running status.
      running_ = b < 0xF0 ? b : (need(b) > 0 ? b : 0);
      return false;
    }
    if (sysex_ || running_ == 0) return false;  // SysEx data, or data without a status
    d_[have_++] = b;
    const int n = need(running_);
    if (have_ < n) return false;
    have_ = 0;
    if (running_ >= 0xF0) {  // system common: read, dropped, no running status
      running_ = 0;
      return false;
    }
    status = running_;
    data1 = d_[0];
    data2 = n > 1 ? d_[1] : 0;
    return true;
  }
  void reset() {
    running_ = 0;
    have_ = 0;
    sysex_ = false;
  }

  uint8_t status = 0, data1 = 0, data2 = 0;

 private:
  static int need(uint8_t s) {
    switch (s & 0xF0) {
      case 0xC0:
      case 0xD0: return 1;
      case 0xF0: return s == 0xF2 ? 2 : (s == 0xF1 || s == 0xF3) ? 1 : 0;
      default: return 2;
    }
  }
  uint8_t running_ = 0;
  uint8_t d_[2] = {0, 0};
  int have_ = 0;
  bool sysex_ = false;
};

}  // namespace og::platform
