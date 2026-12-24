// The MIDI messages that make sound, sent to the engine as soon as they are
// read (v0.98.6, SPEC 15).
//
// Every way in (USB through ALSA, later the USB gadget, BLE-MIDI and DIN on
// the Grove port; winmm on the simulator) is a transport that hands its
// messages to og::platform::MidiInput, which calls route() on the one thread
// that reads MIDI. Like the KeyRouter (v0.98.2), what makes sound goes to the
// engine at once through its own queue (Engine::postMidiEvent): notes, pitch
// bend, channel pressure, the CCs (the matrix's MIDI CC sources, the sustain
// pedal) and the clock. Every message still goes on to the app, marked as
// routed, for what only the app does (program changes, MIDI Learn, KEY >
// LEARN, the screens).
//
// While SET waits to learn, the CCs are not routed (they are learnt only,
// MORPHASE B.2). Messages on another channel than SET's are not routed (the
// app ignores them too; --log-midi still shows them).
//
// It remembers the notes each source holds, so a source that goes away
// (unplugged) lets go of its notes (released, with their tails), the sustain
// pedal and the bend: nothing keeps sounding.
//
// Threads: route() and release() on the MIDI thread; the setters on the UI
// thread. They share atomics only. No allocation, no lock.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>

namespace og {
class Engine;
struct Event;
}  // namespace og

namespace og::ui {

class MidiRouter {
 public:
  static constexpr int kMaxSources = 32;

  // Before route() is called from another thread.
  void setEngine(og::Engine* e) { engine_ = e; }

  // --- the UI thread ---
  void setChannel(int channel) { channel_.store(channel, std::memory_order_relaxed); }  // 0 = omni, 1..16
  void setLearning(bool on) { learning_.store(on, std::memory_order_release); }

  // --- the MIDI thread ---
  // false: not a MIDI message (dropped); else it
  // goes on to the app, `routed` telling whether it reached the engine here.
  bool route(int source, uint8_t status, uint8_t data1, uint8_t data2, double keyMs, bool& routed);
  // The source has gone: its notes off, then the pedal up, the bend and the
  // pressure back (the HOLD / LATCH / ARP states stay as they are).
  void release(int source);
  // Forget what a source held (a new source takes its number).
  void reset(int source);

 private:
  void post(const og::Event& e);
  struct Held {
    std::array<uint64_t, 2> notes{};  // the notes this source holds (bits)
    bool pedal = false, bend = false, pressure = false;
  };
  og::Engine* engine_ = nullptr;
  std::atomic<int> channel_{0};
  std::atomic<bool> learning_{false};
  std::array<Held, kMaxSources> held_{};
};

}  // namespace og::ui
