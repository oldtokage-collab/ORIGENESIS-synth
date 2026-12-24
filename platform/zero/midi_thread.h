// MIDI read by its own thread (v0.98.6, SPEC 15), as the keys are (v0.98.2).
//
// The thread opens the transports (the ALSA sequencer; later BLE-MIDI and DIN
// on the Grove port), sleeps on their descriptors and hands what they read to
// og::platform::MidiInput, whose router sends the notes, bend, pressure, CCs
// and clock to the engine at once (they never wait for the screen). Every
// message also goes to the UI thread, woken through an eventfd.
// SCHED_FIFO 10 when the system allows it (as the key thread, below the
// audio thread's 20).
#pragma once

#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "midi_input.h"

namespace og::zero {

class MidiThread {
 public:
  ~MidiThread() { stop(); }
  // Takes the transports; they are opened, read and closed on the thread.
  // `t0`: the app's clock origin (monotonic s), for the messages' times.
  bool start(og::platform::MidiInput& in, std::vector<std::unique_ptr<og::platform::MidiTransport>> transports, double t0);
  void stop();
  bool running() const { return thread_.joinable(); }
  // Readable while messages wait for the UI thread; clearWake() before taking them.
  int wakeFd() const { return wake_; }
  void clearWake();
  // What the start said (each transport open, or why not), once the thread has opened them.
  std::string report() const;

 private:
  void run();
  og::platform::MidiInput* in_ = nullptr;
  double t0Ms_ = 0.0;
  std::vector<std::unique_ptr<og::platform::MidiTransport>> transports_;
  int wake_ = -1, stopFd_ = -1, openedFd_ = -1;
  std::thread thread_;
  std::string report_;
};

}  // namespace og::zero
