// MIDI input, shared by the simulator and the device (v0.98.6, SPEC 15).
//
// A way in is a MidiTransport: the device's ALSA sequencer (USB MIDI, and the
// USB gadget's port when there is one), the simulator's winmm; later BLE-MIDI
// and DIN on the Grove port. A transport only finds its ports and turns what
// it reads into MIDI messages; everything else is here and in
// og::ui::MidiRouter, so a new way in is one new transport.
//
//   transport ──addSource / message / removeSource──▶ MidiInput
//        MidiInput ── what makes sound ──▶ MidiRouter ──▶ engine (at once)
//        MidiInput ── every message, ports come and gone ──▶ queue ──▶ UI thread
//
// v0.98.6.1: MIDI out the other way. A transport also announces the ports it
// can send to (addDestination); the thread that reads MIDI takes what the
// engine queued (the ARP's notes, the keys' notes, the clock: setOutSource)
// and sends it to SET's OUT PORT (pumpOut). A port SET takes the MIDI clock
// from (CLOCK IN) is chosen here too: the clock and START / STOP of other
// ports never reach the engine.
//
// Threads: the transports and the input side (addSource, message,
// removeSource) run on one thread, the device's MIDI thread or the
// simulator's only thread; pop(), setWanted() and ports() on the UI thread.
// Messages go through a lock-free queue; the table of ports (names, which
// ports are listened to) is under a mutex, which the audio thread never
// touches.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "core/event.h"
#include "core/spsc_queue.h"
#include "midi_router.h"

namespace og::platform {

class MidiInput;

class MidiTransport {
 public:
  virtual ~MidiTransport() = default;
  // A short name for the log ("USB", later "BLE", "DIN").
  virtual const char* kind() const = 0;
  // v0.98.6.1: whether it should be open now (a transport SET switches, as
  // the Grove DIN; the thread opens and closes it as this changes).
  virtual bool wanted(const MidiInput& in) const {
    (void)in;
    return true;
  }
  // v0.98.6.1: sends one message to one of its ports (`handle`: what it
  // gave addDestination). On the thread that reads MIDI.
  virtual void send(int handle, const uint8_t* bytes, int n) {
    (void)handle;
    (void)bytes;
    (void)n;
  }
  // v0.98.6.3: each time the thread wakes, after what the engine queued was
  // sent (a transport that packs what it sends sends it now: BLE-MIDI), and
  // for what the UI asked of it.
  virtual void service(MidiInput& in, double nowMs) {
    (void)in;
    (void)nowMs;
  }
  // Starts; announces the ports already there (MidiInput::addSource). False
  // when this way in is not available (said in `why`).
  virtual bool open(MidiInput& in, std::string& why) = 0;
  // Readable when there is something to read; -1: read() is called about
  // every 20 ms instead (the simulator: every frame).
  virtual int fd() const = 0;
  // Everything waiting: messages, ports that came or went.
  virtual void read(MidiInput& in, double nowMs) = 0;
  // Ends; its ports go (MidiInput::removeSource).
  virtual void close(MidiInput& in) = 0;
};

// v0.98.6.3: what the BLE-MIDI transport tells SET (SET > MIDI > BLE).
struct BleStatus {
  enum State : int8_t { None = -1, Off = 0, Starting, Waiting, Connected, Failed };
  State state = None;     // None: no BLE-MIDI here (the simulator)
  std::string peer;       // the connected device's name (Connected)
  std::string error;      // why it could not start (Failed)
  std::string warning;    // v0.98.6.3.1: the BlueZ settings BLE-MIDI needs are missing
  bool bleConn = false;   // v0.98.12.1: origenesis-ble-conn is running (BLE LATENCY works)
};

struct MidiInputEvent {
  enum class Type : uint8_t { Message, Added, Removed, Outputs };  // Outputs: the output ports changed (v0.98.6.1)
  Type type = Type::Message;
  uint8_t status = 0, data1 = 0, data2 = 0;
  bool routed = false;  // the router sent it to the engine already
  int source = -1;
  double ms = 0.0;      // when it was read (the app's clock)
};

class MidiInput {
 public:
  static constexpr int kMaxSources = og::ui::MidiRouter::kMaxSources;

  explicit MidiInput(og::ui::MidiRouter& router) : router_(router) {}

  // Called on the input thread after something was queued that the UI must
  // handle at once (not after what the router played: that waits for the frame).
  void setWake(std::function<void()> wake) { wake_ = std::move(wake); }

  // --- the input thread ---
  // A port came: `device` (the instrument: "PCR") and `port` (what SET lists:
  // "PCR MIDI 1"). Its number, or -1 when the table is full.
  int addSource(const std::string& device, const std::string& port);
  // The port went: its notes are let go (the router), the app is told.
  void removeSource(int source);
  // One MIDI message from a port (channel messages, the clock).
  void message(int source, uint8_t status, uint8_t data1, uint8_t data2, double ms);
  // Each time the input thread wakes: lets go of the notes of ports SET no
  // longer listens to (the router is the input thread's).
  void service();
  // v0.98.6.1: a port that can be sent to came / went (`t` sends to it).
  int addDestination(const std::string& device, const std::string& port, MidiTransport* t, int handle);
  void removeDestination(int dest);
  // Takes what the engine queued and sends it; SET's out changes (the notes
  // sent out get their offs first) and the GM program. Each time the input
  // thread wakes (about every millisecond while sending: outActive()).
  void pumpOut();
  bool outActive() const { return outOn_.load(std::memory_order_relaxed); }
  // Sends to every destination SET's OUT PORT names (also a test's).
  void sendOut(const uint8_t* bytes, int n);
  // Before the transports close (og_zero ends): the notes sent out get their
  // offs, and All Notes Off on the out channel.
  void endOut();
  // Where the engine's MIDI out comes from (Engine::popMidiOut), before the thread starts.
  void setOutSource(std::function<bool(og::Event&)> pull) { pull_ = std::move(pull); }
  bool groveDin() const { return grove_.load(std::memory_order_relaxed); }

  // --- the UI thread ---
  // The port SET listens to ("" = every port).
  void setWanted(const std::string& port);
  // v0.98.6.1: where the clock comes from (off, every port "", one port).
  void setClockSource(bool on, const std::string& port);
  // v0.98.6.1: SET's OUT PORT (off, every port "", one port), its channel
  // 1..16 and the GM program (0 none, 1..128; sent when it changes and to a
  // port that comes).
  void setOut(bool on, const std::string& port, int channel, int program);
  void setGroveDin(bool on) { grove_.store(on, std::memory_order_relaxed); }
  // v0.98.6.3: BLE-MIDI (SET > MIDI > BLE): on / off, its state.
  void setBle(bool on) { ble_.store(on, std::memory_order_relaxed); }
  // v0.98.6.3.1: BLE LATENCY LOW (true) / STABLE; the transport tells origenesis-ble-conn.
  void setBleLowLatency(bool low) { bleLow_.store(low, std::memory_order_relaxed); }
  bool bleLowLatency() const { return bleLow_.load(std::memory_order_relaxed); }
  BleStatus bleStatus() const;
  uint32_t bleVersion() const { return bleVersion_.load(std::memory_order_acquire); }
  // --- the BLE transport (the input thread) ---
  bool ble() const { return ble_.load(std::memory_order_relaxed); }
  void setBleStatus(const BleStatus& s);
  std::vector<std::string> outPorts() const;
  bool pop(MidiInputEvent& out) { return queue_.pop(out); }
  // After a Removed event: the port's place is free again (its names were read).
  void forget(int source);
  // The ports there now, in the order they came; a port's and its device's name.
  std::vector<std::string> ports() const;
  std::string portName(int source) const;
  std::string deviceName(int source) const;
  // How many ports of `device` are there now.
  int devicePorts(const std::string& device) const;
  uint32_t dropped() const { return dropped_.load(std::memory_order_relaxed); }

 private:
  void push(const MidiInputEvent& e);
  bool listens(const std::string& port) const { return wanted_.empty() || wanted_ == port; }
  bool clockFrom(const std::string& port) const { return clockOn_ && (clockPort_.empty() || clockPort_ == port); }
  bool sendsTo(const std::string& port) const { return outCfg_.on && (outCfg_.port.empty() || outCfg_.port == port); }
  void sendTo(int dest, const uint8_t* bytes, int n);
  void notesOff();  // the notes sent out and still on, to every destination sent to

  og::ui::MidiRouter& router_;
  std::function<void()> wake_;
  og::SpscQueue<MidiInputEvent, 1024> queue_;
  std::atomic<uint32_t> dropped_{0};
  std::array<std::atomic<bool>, kMaxSources> on_{};       // listened to (SET's port, or all)
  std::array<std::atomic<bool>, kMaxSources> releaseDue_{};  // no longer listened to: let go (service())
  std::array<std::atomic<bool>, kMaxSources> clock_{};       // v0.98.6.1: its clock reaches the engine
  mutable std::mutex mutex_;                          // the table below
  struct Source {
    bool used = false;
    bool gone = false;  // removed, until the UI has read its names (forget())
    uint32_t order = 0;
    std::string device, port;
  };
  std::array<Source, kMaxSources> sources_{};
  uint32_t order_ = 0;
  std::string wanted_;
  bool clockOn_ = false;
  std::string clockPort_;
  // --- out (v0.98.6.1) ---
  struct OutConfig {
    bool on = false;
    std::string port;
    int channel = 1, program = 0;
  };
  struct Dest {
    bool used = false;
    bool sending = false;  // SET's OUT PORT names it (the input thread's)
    uint32_t order = 0;
    std::string device, port;
    MidiTransport* transport = nullptr;
    int handle = -1;
  };
  std::array<Dest, kMaxSources> dests_{};  // under mutex_ (names); `sending` the input thread's
  OutConfig outCfg_;                      // under mutex_: what SET asks for
  OutConfig outNow_;                      // the input thread's: what it sends with now
  std::atomic<bool> outDirty_{false}, outOn_{false}, grove_{false};
  std::atomic<bool> ble_{false};          // v0.98.6.3
  std::atomic<bool> bleLow_{false};       // v0.98.6.3.1
  std::atomic<uint32_t> bleVersion_{0};
  BleStatus bleStatus_;                   // under mutex_
  std::function<bool(og::Event&)> pull_;
  std::array<uint64_t, 2> outHeld_{};     // notes on sent out (the input thread's)
};

}  // namespace og::platform
