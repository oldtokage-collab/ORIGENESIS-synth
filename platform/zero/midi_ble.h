// BLE-MIDI (v0.98.6.3, SPEC 15): the device's Bluetooth as a BLE-MIDI
// peripheral (an iPhone's GarageBand and the like connect to it).
//
// A MidiTransport that SET switches (SET > MIDI > BLE, BLE MIDI ON / OFF).
// While on, og_zero talks to BlueZ over the system D-Bus (libdbus, no sudo:
// the default policy lets a user send to org.bluez):
//   - a GATT application: the MIDI service (03b80e5a-...) with its I/O
//     characteristic (7772e5db-...; read, write without response, notify).
//     v0.98.6.3.1: not encrypted (no pairing, as MORPHASE) and at fixed
//     handles (0x0200-0x0203), so nothing a phone remembers goes stale,
//   - an advertisement ("ORIGENESIS", the MIDI service) while nothing is
//     connected (one device at a time); 20-30 ms for 30 s, then 152.5-211 ms,
//   - an agent with no input or output (Just Works), should anything ask.
// BlueZ needs two settings for a phone not to be asked to pair or dropped
// (scripts/zero/origenesis-ble-setup, installed by those who use BLE-MIDI);
// SET says when they are missing. A restarted bluetoothd is noticed
// (NameOwnerChanged) and everything is registered again.
// What the phone writes comes through a socket BlueZ hands over
// (AcquireWrite; WriteValue too), what we send goes out the same way
// (AcquireNotify; StartNotify and PropertiesChanged too), packed per
// thread wake-up (service()). The connected device is one port both ways:
// "BLE" (v0.98.6.3.1; its name or address is in SET's state line). Switched off or at the end: the device is disconnected,
// everything registered goes with the D-Bus connection.
// PipeWire's own BLE-MIDI server is not used (it is stopped while og_zero
// runs: run.sh).
#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "ble_midi.h"
#include "midi_input.h"

struct DBusConnection;
struct DBusMessage;
struct DBusPendingCall;
struct DBusMessageIter;

namespace og::zero {

class BleMidi final : public og::platform::MidiTransport {
 public:
  BleMidi() = default;
  ~BleMidi() override;
  const char* kind() const override { return "BLE"; }
  bool wanted(const og::platform::MidiInput& in) const override { return in.ble(); }
  bool open(og::platform::MidiInput& in, std::string& why) override;
  int fd() const override { return epoll_; }
  void read(og::platform::MidiInput& in, double nowMs) override;
  void close(og::platform::MidiInput& in) override;
  void send(int handle, const uint8_t* bytes, int n) override;
  void service(og::platform::MidiInput& in, double nowMs) override;

  // Called from libdbus (the object path handler, pending call replies).
  int handle(DBusMessage* m);
  void replied(int what, DBusMessage* reply);
  static bool connRunning();  // v0.98.12.1: origenesis-ble-conn is active

 private:
  struct Device {
    std::string name;
    bool connected = false, paired = false;
  };
  void start();                          // connects to BlueZ and registers (async)
  void registerApp();
  void tellLatency(bool low);            // v0.98.6.3.1: for origenesis-ble-conn
  static std::string setupMissing();     // the BlueZ settings (origenesis-ble-setup), or why not
  void fail(const std::string& error);   // SET says why; tried again in 5 s
  void stop(bool disconnect);            // the D-Bus connection goes (and with it all we registered)
  void dropPeer();
  void dispatch();
  void call(DBusMessage* m, int what);  // async; replied(what, ...)
  void deviceProps(const std::string& path, DBusMessageIter* dict);
  void bluezObjects(DBusMessage* reply);
  void interfacesAdded(DBusMessage* m);
  void interfacesRemoved(DBusMessage* m);
  void propertiesChanged(DBusMessage* m);
  void update();  // the peer (one), the advertising, the state SET shows
  void peerData(const uint8_t* p, int n);
  void flush();
  void closeSocket(int& fd);
  void publish();

  og::platform::MidiInput* in_ = nullptr;
  DBusConnection* bus_ = nullptr;
  int epoll_ = -1, busFd_ = -1;
  int writeFd_ = -1, notifyFd_ = -1;  // our ends of AcquireWrite / AcquireNotify
  bool notifying_ = false;             // StartNotify (no socket)
  bool advertising_ = false, advBusy_ = false;
  bool advFast_ = true;           // v0.98.6.3.1: the short interval (the first 30 s)
  double advSinceMs_ = 0.0;
  bool fixedHandles_ = true;      // v0.98.6.3.1: false when BlueZ refused them
  bool restartDue_ = false;       // v0.98.6.3.1: bluetoothd restarted
  double restartAtMs_ = 0.0;
  std::string warning_;           // the BlueZ settings are missing
  bool bleConn_ = false;          // v0.98.12.1: origenesis-ble-conn is active
  int latencyTold_ = -1;          // v0.98.6.3.1: BLE LATENCY last written (1 LOW, 0 STABLE)
  double retryAtMs_ = 0.0;
  bool appRegistered_ = false;
  std::map<std::string, Device> devices_;  // BlueZ's devices (object path)
  std::string peer_;                       // the connected device's path
  int source_ = -1, dest_ = -1;
  og::platform::BleMidiReader reader_;
  og::platform::BleMidiWriter writer_;
  double nowMs_ = 0.0;
  double sentMs_ = 0.0;  // when something last went to the phone (Active Sensing after 250 ms)
  og::platform::BleStatus::State state_ = og::platform::BleStatus::Off;
  std::string error_;
  std::string published_;  // what SET was told last (to tell only changes)
  og::platform::BleStatus::State publishedState_ = og::platform::BleStatus::None;
};

}  // namespace og::zero
