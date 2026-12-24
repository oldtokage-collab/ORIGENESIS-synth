// DIN MIDI through the Grove port (v0.98.6.1, SPEC 15): the M5Stack Unit
// MIDI (SAM2695 GM sound module, DIN IN / OUT) on the Cardputer Zero's Grove
// port (HY2.0-4P: G14 UART TX, G15 UART RX; the mini UART, /dev/ttyS0).
//
// A MidiTransport that SET switches (SET > MIDI > OUT: GROVE DIN): while on,
// the Grove port's 5 V is switched on (the M5 IO expander's grove_5v_out,
// the `gpio` group) and /dev/ttyS0 is opened at 31250 bps, 8N1 (the `dialout`
// group); when switched off, or when og_zero ends, the port is closed and the
// 5 V put back as it was. No sudo.
//
// The unit can not be detected: while on, one port "DIN (Grove)" is there,
// both ways. The Unit MIDI's switch decides what reaches what:
//   BYPASS:   what we send goes to the SAM2695 only; its DIN IN comes to us
//             (and goes on to its DIN OUT).
//   SEPARATE: what we send goes to the SAM2695 and DIN OUT; nothing comes in.
#pragma once

#include <string>
#include <vector>

#include "midi_bytes.h"
#include "midi_input.h"

namespace og::zero {

class GroveDinMidi final : public og::platform::MidiTransport {
 public:
  explicit GroveDinMidi(std::string device = "/dev/ttyS0", std::string power = "/sys/class/leds/grove_5v_out/brightness")
      : device_(std::move(device)), power_(std::move(power)) {}
  ~GroveDinMidi() override;

  const char* kind() const override { return "DIN (Grove)"; }
  bool wanted(const og::platform::MidiInput& in) const override { return in.groveDin(); }
  bool open(og::platform::MidiInput& in, std::string& why) override;
  int fd() const override { return fd_; }
  void read(og::platform::MidiInput& in, double nowMs) override;
  void close(og::platform::MidiInput& in) override;
  void send(int handle, const uint8_t* bytes, int n) override;

 private:
  void setPower(int v);
  std::string device_, power_;
  int fd_ = -1;
  int powerWas_ = -1;  // the 5 V as it was before (-1: not changed)
  int source_ = -1, dest_ = -1;
  og::platform::MidiByteReader reader_;  // running status, real time anywhere, SysEx skipped
};

}  // namespace og::zero
