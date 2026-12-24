// MIDI input of the simulator (v0.97.1; v0.98.6: a MidiTransport, every
// port): USB MIDI keyboards and controllers on the PC through the system's
// MIDI API (winmm on Windows). Elsewhere there are no ports.
//
// Every input port is opened (SET's IN PORT picks ALL or one of them, in
// og::platform::MidiInput); the list is looked at again every second, so an
// instrument plugged in while the simulator runs is opened, one pulled out
// lets go of its notes.
//
// winmm calls back on its own thread; the messages are queued here and handed
// on by read() on the simulator's only thread (fd() is -1: read() each frame).
// `wake` is called after each message so the main loop stops waiting.
//
// v0.98.6.1: MIDI out too: every output port (a USB MIDI interface, Windows'
// own GS Wavetable Synth) is a destination; read() also sends what the
// engine queued (MidiInput::pumpOut, once a frame on the simulator).
#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "midi_input.h"

namespace og::sim {

class WinmmMidi final : public og::platform::MidiTransport {
 public:
  explicit WinmmMidi(std::function<void()> wake = nullptr) : wake_(std::move(wake)) {}
  ~WinmmMidi() override;
  WinmmMidi(const WinmmMidi&) = delete;
  WinmmMidi& operator=(const WinmmMidi&) = delete;

  const char* kind() const override { return "winmm"; }
  bool open(og::platform::MidiInput& in, std::string& why) override;
  int fd() const override { return -1; }
  void read(og::platform::MidiInput& in, double nowMs) override;
  void close(og::platform::MidiInput& in) override;
  void send(int handle, const uint8_t* bytes, int n) override;

  // The input ports now (names as the system gives them).
  static std::vector<std::string> ports();

  struct Port;  // one open port (winmm's callback gets it)
  void push(int source, uint8_t status, uint8_t data1, uint8_t data2);  // the system's thread

 private:
  void scan(og::platform::MidiInput& in);
  void closePort(Port* p, og::platform::MidiInput& in);

  std::function<void()> wake_;
  std::vector<Port*> open_;
  struct OutPort {
    std::string name;
    void* handle = nullptr;
    int dest = -1;
    int id = 0;  // send()'s handle (stays as ports come and go)
  };
  std::vector<OutPort> outs_;
  int nextOutId_ = 1;
  double scannedMs_ = -1e9;
  struct Msg {
    int source;
    uint8_t status, data1, data2;
  };
  std::mutex mutex_;
  std::vector<Msg> queue_, taken_;
};

}  // namespace og::sim
