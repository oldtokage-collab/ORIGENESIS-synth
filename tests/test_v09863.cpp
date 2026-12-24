// v0.98.6.3 (SPEC 15): BLE-MIDI. The packets (timestamps, running status,
// several messages, SysEx across packets, real time), the packing of what
// is sent, MidiInput's BLE state and FORGET, the setting.
#include <filesystem>
#include <string>
#include <vector>

#include "ble_midi.h"
#include "midi_input.h"
#include "midi_router.h"
#include "settings.h"
#include "test.h"

using namespace og;
using og::platform::BleMidiReader;
using og::platform::BleMidiWriter;
using og::platform::BleStatus;
using og::platform::MidiInputEvent;
using og::platform::MidiTransport;
using og::platform::MidiInput;
using og::ui::MidiRouter;

namespace {

struct Msg {
  uint8_t s, a, b;
  bool operator==(const Msg& o) const { return s == o.s && a == o.a && b == o.b; }
};

std::vector<Msg> read(BleMidiReader& r, std::vector<uint8_t> p) {
  std::vector<Msg> out;
  r.packet(p.data(), static_cast<int>(p.size()), [&](uint8_t s, uint8_t a, uint8_t b) { out.push_back({s, a, b}); });
  return out;
}

}  // namespace

TEST(ble_midi, one_message_and_several_with_timestamps) {
  BleMidiReader r;
  // header, ts, note on
  std::vector<Msg> m = read(r, {0x80, 0x80, 0x90, 60, 100});
  REQUIRE(m.size() == 1u);
  CHECK((m[0] == Msg{0x90, 60, 100}));
  // two messages, each with its timestamp and status
  m = read(r, {0x81, 0x85, 0x90, 64, 90, 0x86, 0xB0, 74, 33});
  REQUIRE(m.size() == 2u);
  CHECK((m[0] == Msg{0x90, 64, 90}));
  CHECK((m[1] == Msg{0xB0, 74, 33}));
}

TEST(ble_midi, running_status_with_and_without_a_new_timestamp) {
  BleMidiReader r;
  // ts, note on 60; then data only (running status); then ts + data
  const std::vector<Msg> m = read(r, {0x80, 0x81, 0x90, 60, 100, 62, 101, 0x82, 64, 0});
  REQUIRE(m.size() == 3u);
  CHECK((m[1] == Msg{0x90, 62, 101}));
  CHECK((m[2] == Msg{0x90, 64, 0}));
}

TEST(ble_midi, sysex_across_packets_is_skipped_real_time_kept) {
  BleMidiReader r;
  CHECK(read(r, {0x80, 0x80, 0xF0, 0x7E, 0x00, 0x06}).empty());
  CHECK(read(r, {0x80, 0x01, 0x02, 0x03}).empty());          // continuation: no timestamp
  std::vector<Msg> m = read(r, {0x80, 0x04, 0x81, 0xF7, 0x82, 0xF8, 0x83, 0x80, 60, 0});
  REQUIRE(m.size() == 2u);
  CHECK(m[0].s == 0xF8);
  CHECK((m[1] == Msg{0x80, 60, 0}));
  // Program change: one data byte.
  m = read(r, {0x80, 0x80, 0xC3, 5});
  REQUIRE(m.size() == 1u);
  CHECK((m[0] == Msg{0xC3, 5, 0}));
  // Not a BLE-MIDI header: nothing.
  CHECK(read(r, {0x40, 0x80, 0x90, 60, 100}).empty());
  CHECK(read(r, {0x80}).empty());
}

TEST(ble_midi, writer_packs_messages_and_reads_back) {
  BleMidiWriter w;
  w.setMax(20);  // the smallest MTU
  const uint8_t on[3] = {0x90, 60, 100};
  const uint8_t clk[1] = {0xF8};
  CHECK(w.add(on, 3, 1000.0));
  CHECK(w.add(clk, 1, 1001.0));
  std::vector<uint8_t> p = w.take();
  // header (1000 >> 7 = 7), ts 1000 & 127 = 104, msg, ts 105, clock
  CHECK(p.size() == 7u);
  CHECK(p[0] == (0x80 | 7));
  CHECK(p[1] == (0x80 | 104));
  CHECK(p[5] == (0x80 | 105));
  BleMidiReader r;
  std::vector<Msg> m = read(r, p);
  REQUIRE(m.size() == 2u);
  CHECK((m[0] == Msg{0x90, 60, 100}));
  CHECK(m[1].s == 0xF8);
  // Full: 1 + 4 * 4 = 17, a fifth note does not fit in 20.
  for (int i = 0; i < 4; ++i) CHECK(w.add(on, 3, 2000.0));
  CHECK(!w.add(on, 3, 2000.0));
  CHECK(w.take().size() == 17u);
  CHECK(w.empty());
  CHECK(w.add(on, 3, 2000.0));
  // 13-bit time wraps.
  (void)w.take();
  CHECK(w.add(on, 3, 8192.0 + 3.0));
  p = w.take();
  CHECK(p[0] == 0x80);
  CHECK(p[1] == (0x80 | 3));
}

TEST(ble_midi, status_through_midi_input) {
  MidiRouter router;
  MidiInput in(router);
  CHECK(in.bleStatus().state == BleStatus::None);
  CHECK(!in.ble());
  in.setBle(true);
  CHECK(in.ble());
  const uint32_t v = in.bleVersion();
  BleStatus s;
  s.state = BleStatus::Connected;
  s.peer = "iPhone";
  s.warning = "settings missing";
  in.setBleStatus(s);
  CHECK(in.bleVersion() != v);
  CHECK(in.bleStatus().peer == "iPhone");
  CHECK(in.bleStatus().warning == "settings missing");
}

// v0.98.6.3.1: the BLE port is "BLE" whoever connects; IN / OUT PORT naming it
// still match when a phone comes back with another address.
TEST(ble_midi, one_port_named_ble_both_ways) {
  struct Fake final : MidiTransport {
    const char* kind() const override { return "BLE"; }
    bool open(MidiInput&, std::string&) override { return true; }
    int fd() const override { return -1; }
    void read(MidiInput&, double) override {}
    void close(MidiInput&) override {}
    void send(int, const uint8_t* b, int n) override { sent.insert(sent.end(), b, b + n); }
    std::vector<uint8_t> sent;
  } t;
  MidiRouter router;
  MidiInput in(router);
  in.setOut(true, "BLE", 1, 0);
  for (int round = 0; round < 2; ++round) {  // connects, goes, connects again
    const int src = in.addSource("BLE", "BLE");
    const int dst = in.addDestination("BLE", "BLE", &t, 0);
    REQUIRE(src >= 0);
    REQUIRE(dst >= 0);
    in.pumpOut();
    t.sent.clear();
    const uint8_t on[3] = {0x90, 60, 100};
    in.sendOut(on, 3);
    CHECK(t.sent.size() == 3u);
    CHECK(in.portName(src) == "BLE");
    in.removeSource(src);
    in.removeDestination(dst);
    MidiInputEvent e;
    while (in.pop(e))
      if (e.type == MidiInputEvent::Type::Removed) in.forget(e.source);
  }
}

TEST(settings, ble_saved_off_by_default) {
  const std::string dir = (std::filesystem::temp_directory_path() / "og_test_v09863_settings").string();
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  Settings d;
  CHECK(!d.device.ble);
  CHECK(!d.device.bleLowLatency);  // v0.98.6.3.1: STABLE by default
  Settings s;
  s.device.ble = true;
  s.device.bleLowLatency = true;
  REQUIRE(saveSettingsFile(dir + "/settings.json", s));
  Settings t;
  REQUIRE(loadSettingsFile(dir + "/settings.json", t).ok);
  CHECK(t.device.ble);
  CHECK(t.device.bleLowLatency);
  CHECK(t.device == s.device);
}
