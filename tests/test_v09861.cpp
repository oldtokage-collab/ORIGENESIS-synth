// v0.98.6.1 (SPEC 15): MIDI out and the clock's port. The engine's out queue
// (the keys' notes while the ARP is off, the clock, START / STOP with the ARP),
// MidiInput's sending (port, channel, GM program, the notes' offs when the out
// changes), CLOCK IN from one port only, the DIN byte reader, the settings.
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "core/engine.h"
#include "core/patch.h"
#include "midi_bytes.h"
#include "midi_input.h"
#include "midi_router.h"
#include "perform/key_chord.h"
#include "settings.h"
#include "test.h"

using namespace og;
using og::platform::MidiByteReader;
using og::platform::MidiInput;
using og::platform::MidiTransport;
using og::ui::MidiRouter;

namespace {

constexpr double kSr = 48000.0;

struct Eng {
  Engine e;
  std::vector<float> l = std::vector<float>(128), r = std::vector<float>(128);
  Eng() {
    e.prepare(kSr, 128);
    Patch p = makeInitPatch();
    p.voice.voices = 8;
    e.setPatch(p);
    run(4);
  }
  void run(int blocks) {
    for (int i = 0; i < blocks; ++i) e.process(l.data(), r.data(), 128);
  }
  std::vector<Event> out() {
    std::vector<Event> v;
    Event ev;
    while (e.popMidiOut(ev)) v.push_back(ev);
    return v;
  }
};

Event keyNote(int note, uint8_t source) {
  Event ev = Event::noteOn(note, 0.8f);
  ev.data = source;
  return ev;
}

// A transport that keeps what it is asked to send.
struct Recorder final : MidiTransport {
  std::vector<std::vector<uint8_t>> sent;
  const char* kind() const override { return "test"; }
  bool open(MidiInput&, std::string&) override { return true; }
  int fd() const override { return -1; }
  void read(MidiInput&, double) override {}
  void close(MidiInput&) override {}
  void send(int, const uint8_t* b, int n) override { sent.emplace_back(b, b + n); }
};

}  // namespace

TEST(midi_out, keys_go_out_while_the_arp_is_off_not_midi_in) {
  Eng g;
  g.e.postEvent(Event::make(EventType::MidiOutSet, 0.0f, 0, 1));
  g.e.postEvent(keyNote(60, kNoteFromKeys));
  g.e.postEvent(keyNote(64, kNoteFromMidi));  // MIDI in: not sent back
  g.run(1);
  std::vector<Event> v = g.out();
  REQUIRE(v.size() == 1u);
  CHECK(v[0].type == EventType::NoteOn);
  CHECK_EQ(v[0].note, 60);
  Event off;
  off.type = EventType::NoteOff;
  off.note = 60;
  g.e.postEvent(off);
  g.run(1);
  v = g.out();
  REQUIRE(v.size() == 1u);
  CHECK(v[0].type == EventType::NoteOff);
  // A note still on when the out is switched off gets its off.
  g.e.postEvent(keyNote(62, kNoteFromKeys));
  g.run(1);
  g.out();
  g.e.postEvent(Event::make(EventType::MidiOutSet, 0.0f, 0, 0));
  g.run(1);
  v = g.out();
  REQUIRE(v.size() == 1u);
  CHECK(v[0].type == EventType::NoteOff);
  CHECK_EQ(v[0].note, 62);
}

TEST(midi_out, clock_24_per_quarter_note_at_the_tempo) {
  Eng g;
  g.e.postEvent(Event::make(EventType::Tempo, 120.0f));
  g.e.postEvent(Event::make(EventType::MidiOutSet, 0.0f, 0, 2));
  g.run(1);
  g.out();
  // One second (375 blocks of 128): 48 clocks, 1000 samples apart at 120 BPM.
  std::vector<int64_t> at;
  for (int b = 0; b < 375; ++b) {
    g.e.process(g.l.data(), g.r.data(), 128);
    Event ev;
    while (g.e.popMidiOut(ev))
      if (ev.type == EventType::MidiClock) at.push_back(static_cast<int64_t>(b) * 128 + ev.frame);
  }
  CHECK(at.size() >= 47u && at.size() <= 49u);
  for (size_t i = 1; i < at.size(); ++i) CHECK(std::llabs(at[i] - at[i - 1] - 1000) <= 1);
}

TEST(midi_out, start_with_the_arp_and_stop) {
  Eng g;
  g.e.postEvent(Event::make(EventType::Tempo, 120.0f));
  g.e.postEvent(Event::make(EventType::MidiOutSet, 0.0f, 0, 2));
  ArpSettings s;
  s.on = true;
  s.midiOut = true;
  g.e.setArpSettings(s);
  g.run(2);
  g.out();
  g.e.postEvent(keyNote(60, kNoteFromKeys));
  g.run(40);
  std::vector<Event> v = g.out();
  int starts = 0, ons = 0, firstStart = -1, firstOn = -1;
  for (size_t i = 0; i < v.size(); ++i) {
    if (v[i].type == EventType::MidiStart && firstStart < 0) firstStart = static_cast<int>(i);
    if (v[i].type == EventType::NoteOn && firstOn < 0) firstOn = static_cast<int>(i);
    starts += v[i].type == EventType::MidiStart;
    ons += v[i].type == EventType::NoteOn;
  }
  CHECK_EQ(starts, 1);
  CHECK(ons >= 1);
  CHECK(firstStart >= 0 && firstStart < firstOn);  // START before the ARP's first note
  s.on = false;
  g.e.setArpSettings(s);
  g.run(20);
  int stops = 0;
  for (const Event& ev : g.out()) stops += ev.type == EventType::MidiStop;
  CHECK_EQ(stops, 1);
}

TEST(midi_out, port_channel_program_and_offs_when_it_changes) {
  MidiRouter r;
  MidiInput in(r);
  Recorder a, b;
  std::vector<Event> queued;
  in.setOutSource([&](Event& e) {
    if (queued.empty()) return false;
    e = queued.front();
    queued.erase(queued.begin());
    return true;
  });
  const int da = in.addDestination("A", "A out", &a, 0);
  in.addDestination("B", "B out", &b, 0);
  CHECK(da >= 0);
  CHECK_EQ(in.outPorts().size(), size_t{2});
  in.setOut(true, "A out", 2, 5);  // channel 2, GM program 5
  in.pumpOut();
  REQUIRE(a.sent.size() == 1u);
  CHECK_EQ(a.sent[0][0], 0xC1);
  CHECK_EQ(a.sent[0][1], 4);
  CHECK(b.sent.empty());
  queued.push_back(Event::noteOn(60, 1.0f));
  Event clock;
  clock.type = EventType::MidiClock;
  queued.push_back(clock);
  in.pumpOut();
  REQUIRE(a.sent.size() == 3u);
  CHECK_EQ(a.sent[1][0], 0x91);
  CHECK_EQ(a.sent[1][2], 127);
  CHECK_EQ(a.sent[2][0], 0xF8);
  // To ALL on channel 1: A gets the note's off first (channel 2), then both the program.
  in.setOut(true, "", 1, 5);
  in.pumpOut();
  REQUIRE(a.sent.size() == 5u);
  CHECK_EQ(a.sent[3][0], 0x81);
  CHECK_EQ(a.sent[3][1], 60);
  CHECK_EQ(a.sent[4][0], 0xC0);
  REQUIRE(b.sent.size() == 1u);
  CHECK_EQ(b.sent[0][0], 0xC0);
  // A port that comes gets the program.
  Recorder c;
  in.addDestination("C", "C out", &c, 0);
  REQUIRE(c.sent.size() == 1u);
  CHECK_EQ(c.sent[0][0], 0xC0);
  // Off: nothing more goes out.
  in.setOut(false, "", 1, 5);
  in.pumpOut();
  queued.push_back(Event::noteOn(62, 1.0f));
  in.pumpOut();
  CHECK_EQ(b.sent.size(), size_t{1});
}

TEST(midi_in, the_clock_only_from_clock_in_s_port) {
  Eng g;
  MidiRouter r;
  r.setEngine(&g.e);
  MidiInput in(r);
  const int pcr = in.addSource("PCR", "PCR MIDI 2");
  const int daw = in.addSource("DAW", "DAW");
  auto routedClocks = [&] {
    int n = 0;
    og::platform::MidiInputEvent e;
    while (in.pop(e))
      if (e.type == og::platform::MidiInputEvent::Type::Message && e.status == 0xF8) ++n;
    return n;
  };
  routedClocks();
  in.message(pcr, 0xF8, 0, 0, 0.0);  // CLOCK IN OFF (the default): none
  in.message(daw, 0xF8, 0, 0, 0.0);
  CHECK_EQ(routedClocks(), 0);
  in.setClockSource(true, "DAW");
  in.message(pcr, 0xF8, 0, 0, 0.0);
  in.message(daw, 0xF8, 0, 0, 0.0);
  in.message(daw, 0xFA, 0, 0, 0.0);
  CHECK_EQ(routedClocks(), 1);
  in.setClockSource(true, "");  // ALL
  in.message(pcr, 0xF8, 0, 0, 0.0);
  CHECK_EQ(routedClocks(), 1);
  in.setClockSource(true, "Later");  // a port that comes later
  const int later = in.addSource("Later", "Later");
  in.message(later, 0xF8, 0, 0, 0.0);
  CHECK_EQ(routedClocks(), 1);
  // Notes still come from IN PORT (ALL).
  in.message(pcr, 0x90, 60, 100, 0.0);
  g.run(1);
  CHECK_EQ(g.e.stats().activeVoices, 1);
}

TEST(midi_bytes, running_status_real_time_sysex) {
  MidiByteReader rd;
  std::vector<std::vector<int>> got;
  const uint8_t in[] = {0x90, 60, 100, 64, 0xF8, 90,  // running status, a clock inside a note
                        0xF0, 1, 2, 3, 0xF7, 50, 60,  // SysEx skipped, no running status after it
                        0xB2, 1, 0x40, 0xC3, 7, 8,    // CC, program change twice (running)
                        0xF2, 1, 2, 70, 0xE0, 0, 0x40};
  for (uint8_t b : in)
    if (rd.feed(b)) got.push_back({rd.status, rd.data1, rd.data2});
  const std::vector<std::vector<int>> want = {{0x90, 60, 100}, {0xF8, 0, 0}, {0x90, 64, 90},  {0xB2, 1, 0x40},
                                              {0xC3, 7, 0},    {0xC3, 8, 0}, {0xE0, 0, 0x40}};
  REQUIRE(got.size() == want.size());
  for (size_t i = 0; i < want.size(); ++i) CHECK(got[i] == want[i]);
}

TEST(settings, midi_out_and_clock_in_saved) {
  const std::string dir = (std::filesystem::temp_directory_path() / "og_test_v09861_settings").string();
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  Settings s;
  s.device.clockInOn = true;
  s.device.clockInPort = "DAW";
  s.device.outOn = true;
  s.device.outPort = "";
  s.device.outChannel = 10;
  s.device.outKeys = true;
  s.device.outProgram = 81;
  s.device.clockOut = true;
  s.device.groveDin = true;
  REQUIRE(saveSettingsFile(dir + "/settings.json", s));
  Settings t;
  REQUIRE(loadSettingsFile(dir + "/settings.json", t).ok);
  CHECK(t.device == s.device);
  CHECK(t.device.clockInOn && t.device.clockInPort == "DAW");
  CHECK(t.device.outOn && t.device.outPort.empty());
  // Defaults: everything off (a settings.json from v0.98.6).
  Settings d;
  CHECK(!d.device.clockInOn && !d.device.outOn && !d.device.groveDin && d.device.outChannel == 1);
}
