// The device's MIDI input through the ALSA sequencer (v0.98.6, SPEC 15).
//
// A MidiTransport: every MIDI port the system has (a USB MIDI keyboard on
// USB-A is a kernel client with one port per cable: the Roland PCR-800 has
// three; the USB gadget's port when there is one) is connected to one input
// port of ours. The system's announce port tells of ports that come and go,
// so an instrument plugged in while og_zero runs is used at once, and one
// pulled out lets go of its notes. The sequencer is the kernel's: it works
// while PipeWire is stopped, and needs only the `audio` group.
//
// v0.98.6.1: MIDI out too. Every port that can be written to (a keyboard's
// MIDI OUT socket, a sound module) is a destination; the messages go to it
// directly from an output port of ours (`MIDI out`).
#pragma once

#include <string>
#include <vector>

#include "midi_input.h"

struct _snd_seq;
typedef struct _snd_seq snd_seq_t;

namespace og::zero {

class AlsaSeqMidi final : public og::platform::MidiTransport {
 public:
  // `through`: also the kernel's loopback port (Midi Through, 14:0), so a
  // test can send with aseqsend / aplaymidi (og_zero --midi-through).
  explicit AlsaSeqMidi(bool through = false) : through_(through) {}
  ~AlsaSeqMidi() override;

  const char* kind() const override { return "USB (ALSA sequencer)"; }
  bool open(og::platform::MidiInput& in, std::string& why) override;
  int fd() const override { return fd_; }
  void read(og::platform::MidiInput& in, double nowMs) override;
  void close(og::platform::MidiInput& in) override;
  void send(int handle, const uint8_t* bytes, int n) override;

 private:
  void consider(og::platform::MidiInput& in, int client, int port);
  void drop(og::platform::MidiInput& in, int client, int port);  // port -1: every port of the client
  int sourceOf(int client, int port) const;

  struct Port {
    int client, port, source;
    bool out = false;  // v0.98.6.1: `source` is a destination
  };
  bool through_ = false;
  snd_seq_t* seq_ = nullptr;
  int self_ = -1, port_ = -1, outPort_ = -1, fd_ = -1;
  std::vector<Port> ports_;
};

}  // namespace og::zero
