// BLE-MIDI packets (v0.98.6.3, SPEC 15): the payload of the MIDI I/O
// characteristic (Apple's "MIDI over Bluetooth LE", the MMA's BLE-MIDI).
//
//   packet  = header, then messages
//   header  = 1 0 t12..t7          (the high 6 bits of a 13-bit ms timestamp)
//   message = 1 t6..t0, status, data...   (a timestamp byte, then the message)
//           | data...                     (running status: no timestamp)
//           | 1 t6..t0, data...           (running status with a new time)
//   SysEx may span packets: a continuation packet's bytes follow the header
//   with no timestamp; its F7 has a timestamp byte before it.
//
// Reading plays at once (the timestamps are read and dropped: SPEC 15, the
// author's H4, no jitter buffer), through MidiByteReader (running status,
// real time, SysEx skipped). Writing packs whole messages, each with its
// timestamp byte, into packets of at most `max` bytes.
#pragma once

#include <cstdint>
#include <vector>

#include "midi_bytes.h"

namespace og::platform {

class BleMidiReader {
 public:
  // One packet; `out(status, data1, data2)` for each message in it.
  template <typename F>
  void packet(const uint8_t* p, int n, F&& out) {
    if (n < 2 || !(p[0] & 0x80) || (p[0] & 0x40)) return;  // not a BLE-MIDI header
    int i = 1;
    while (i < n) {
      if (p[i] & 0x80) {  // a timestamp; a status (or running status data) follows
        if (++i >= n) break;
        if (p[i] & 0x80) {
          if (bytes_.feed(p[i])) out(bytes_.status, bytes_.data1, bytes_.data2);
          ++i;
        }
      }
      for (; i < n && !(p[i] & 0x80); ++i)
        if (bytes_.feed(p[i])) out(bytes_.status, bytes_.data1, bytes_.data2);
    }
  }
  void reset() { bytes_.reset(); }

 private:
  MidiByteReader bytes_;
};

class BleMidiWriter {
 public:
  // `max`: the largest packet (the ATT MTU - 3; 20 with the smallest MTU).
  void setMax(int max) { max_ = max < 5 ? 5 : max > 512 ? 512 : max; }
  int max() const { return max_; }
  // Adds one whole message (1..3 bytes) at `ms`. False when it does not fit
  // in the packet being made: take() it, then add again.
  bool add(const uint8_t* bytes, int n, double ms) {
    if (n <= 0 || n > 3) return true;  // nothing to send (SysEx is not sent)
    const uint32_t t = static_cast<uint32_t>(ms < 0.0 ? 0.0 : ms) & 0x1FFFu;
    const int need = (buf_.empty() ? 1 : 0) + 1 + n;
    if (static_cast<int>(buf_.size()) + need > max_) return false;
    if (buf_.empty()) buf_.push_back(static_cast<uint8_t>(0x80 | ((t >> 7) & 0x3F)));
    buf_.push_back(static_cast<uint8_t>(0x80 | (t & 0x7F)));
    buf_.insert(buf_.end(), bytes, bytes + n);
    return true;
  }
  bool empty() const { return buf_.empty(); }
  // The packet made so far; the writer starts a new one.
  std::vector<uint8_t> take() {
    std::vector<uint8_t> p;
    p.swap(buf_);
    return p;
  }

 private:
  std::vector<uint8_t> buf_;
  int max_ = 20;
};

}  // namespace og::platform
