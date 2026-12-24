// v0.73: standard MIDI files as og_render performance data.
#include <cmath>
#include <string>
#include <vector>

#include "midi_file.h"
#include "offline_render.h"
#include "core/patch.h"
#include "test.h"

using namespace og;

namespace {

void be(std::vector<uint8_t>& v, uint32_t x, int n) {
  for (int i = n - 1; i >= 0; --i) v.push_back(static_cast<uint8_t>(x >> (8 * i)));
}
void track(std::vector<uint8_t>& f, const std::vector<uint8_t>& body) {
  f.insert(f.end(), {'M', 'T', 'r', 'k'});
  be(f, static_cast<uint32_t>(body.size()), 4);
  f.insert(f.end(), body.begin(), body.end());
}
std::vector<uint8_t> header(int format, int tracks, int ppq) {
  std::vector<uint8_t> f = {'M', 'T', 'h', 'd'};
  be(f, 6, 4);
  be(f, static_cast<uint32_t>(format), 2);
  be(f, static_cast<uint32_t>(tracks), 2);
  be(f, static_cast<uint32_t>(ppq), 2);
  return f;
}

}  // namespace

TEST(score, midi_file_format1_tempo_map) {
  // Track 1: tempo 120, at tick 480 tempo 60. Track 2: notes, CC, bend
  // (running status, note-off as velocity 0), a program change (skipped).
  std::vector<uint8_t> f = header(1, 2, 480);
  track(f, {0x00, 0xFF, 0x51, 0x03, 0x07, 0xA1, 0x20,         // 500000 us = 120 BPM
            0x83, 0x60, 0xFF, 0x51, 0x03, 0x0F, 0x42, 0x40,   // +480: 1000000 us = 60 BPM
            0x00, 0xFF, 0x2F, 0x00});
  track(f, {0x00, 0xC0, 0x05,                                  // program change
            0x00, 0x90, 60, 100,                               // C4 on at 0 s
            0x00, 0xB0, 0x01, 64,                              // mod wheel
            0x83, 0x60, 0x90, 60, 0x00,                        // +480: C4 off (vel 0, running status) at 0.5 s
            0x00, 0x40, 90,                                    // E4 on (running status) at 0.5 s
            0x83, 0x60, 0xE0, 0x00, 0x60,                      // +480: bend at 1.5 s
            0x00, 0x80, 64, 0x40,                              // E4 off at 1.5 s
            0x00, 0xFF, 0x2F, 0x00});
  Score s;
  std::string err;
  REQUIRE(parseMidiFile(f, s, err));
  CHECK_NEAR(s.tempo, 120.0, 1e-9);
  std::vector<ScoreEvent> notes;
  int tempos = 0, ccs = 0, bends = 0;
  for (const ScoreEvent& e : s.events) {
    if (e.event.type == EventType::NoteOn || e.event.type == EventType::NoteOff) notes.push_back(e);
    tempos += e.event.type == EventType::Tempo;
    ccs += e.event.type == EventType::ControlChange;
    if (e.event.type == EventType::PitchBend) {
      ++bends;
      CHECK_NEAR(e.time, 1.5, 1e-9);
      CHECK_NEAR(e.event.value, (0x60 * 128 - 8192) / 8192.0, 1e-6);
    }
  }
  CHECK_EQ(tempos, 2);
  CHECK_EQ(ccs, 1);
  CHECK_EQ(bends, 1);
  REQUIRE(notes.size() == 4u);
  CHECK(notes[0].event.type == EventType::NoteOn && notes[0].event.note == 60 && notes[0].time == 0.0);
  CHECK_NEAR(notes[0].event.value, 100.0 / 127.0, 1e-6);
  CHECK(notes[1].event.type == EventType::NoteOff && notes[1].event.note == 60);  // off before on at a tie
  CHECK_NEAR(notes[1].time, 0.5, 1e-9);
  CHECK(notes[2].event.type == EventType::NoteOn && notes[2].event.note == 64);
  CHECK(notes[3].event.type == EventType::NoteOff);
  CHECK_NEAR(notes[3].time, 1.5, 1e-9);  // 0.5 s + 480 ticks at 60 BPM
  // Renders.
  RenderResult rr;
  CHECK(renderOffline(makeInitPatch(), s, RenderOptions{}, rr, err));
  CHECK(rr.left.size() > 48000u);
  CHECK(isMidiFilePath("song.MID") && isMidiFilePath("a.midi") && !isMidiFilePath("a.txt"));
}

TEST(score, midi_file_format0_and_errors) {
  std::vector<uint8_t> f = header(0, 1, 96);
  track(f, {0x00, 0x91, 67, 127, 0x60, 0x81, 67, 0x00, 0x00, 0xFF, 0x2F, 0x00});  // channel 2, 96 ticks
  Score s;
  std::string err;
  REQUIRE(parseMidiFile(f, s, err));
  REQUIRE(s.events.size() == 2u);
  CHECK_NEAR(s.events[1].time, 0.5, 1e-9);  // default 120 BPM
  std::vector<uint8_t> f2 = header(2, 1, 96);
  track(f2, {0x00, 0xFF, 0x2F, 0x00});
  CHECK(!parseMidiFile(f2, s, err));
  CHECK(!parseMidiFile(std::vector<uint8_t>{1, 2, 3}, s, err));
  std::vector<uint8_t> f3 = header(0, 1, 96);
  track(f3, {0x00, 0x90, 60});  // truncated
  CHECK(!parseMidiFile(f3, s, err));
}
