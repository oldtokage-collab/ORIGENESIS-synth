#include "midi_file.h"

#include <algorithm>
#include <cctype>
#include <fstream>

namespace og {
namespace {

struct Raw {
  uint64_t tick;
  int priority;  // 0 = note-off (first on ties), 1 = others
  int order;
  bool tempo;
  double usPerQuarter;
  Event ev;
};

struct Reader {
  const std::vector<uint8_t>& d;
  size_t pos;
  size_t end;
  bool ok = true;
  uint8_t byte() {
    if (pos >= end) {
      ok = false;
      return 0;
    }
    return d[pos++];
  }
  uint32_t be(int n) {
    uint32_t v = 0;
    for (int i = 0; i < n; ++i) v = (v << 8) | byte();
    return v;
  }
  uint32_t vlq() {
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
      const uint8_t b = byte();
      v = (v << 7) | (b & 0x7F);
      if (!(b & 0x80)) return v;
    }
    ok = false;
    return v;
  }
};

}  // namespace

bool isMidiFilePath(const std::string& path) {
  std::string ext;
  const size_t dot = path.find_last_of('.');
  if (dot != std::string::npos) ext = path.substr(dot + 1);
  for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return ext == "mid" || ext == "midi";
}

bool parseMidiFile(const std::vector<uint8_t>& data, Score& out, std::string& error) {
  Reader r{data, 0, data.size()};
  if (r.be(4) != 0x4D546864u) {  // "MThd"
    error = "not a standard MIDI file (no MThd)";
    return false;
  }
  const uint32_t hlen = r.be(4);
  const int format = static_cast<int>(r.be(2));
  const int tracks = static_cast<int>(r.be(2));
  const int division = static_cast<int>(r.be(2));
  if (!r.ok || hlen < 6) {
    error = "bad MIDI header";
    return false;
  }
  r.pos = 8 + hlen;
  if (format != 0 && format != 1) {
    error = "MIDI format " + std::to_string(format) + " is not supported (only 0 and 1)";
    return false;
  }
  // Ticks per quarter, or SMPTE (negative frames per second x ticks per frame).
  double smpteTicksPerSec = 0.0;
  int ppq = division;
  if (division & 0x8000) {
    const int fps = -static_cast<int8_t>(division >> 8);
    smpteTicksPerSec = (fps == 29 ? 29.97 : fps) * (division & 0xFF);
    ppq = 0;
  } else if (ppq <= 0) {
    error = "bad MIDI division";
    return false;
  }

  std::vector<Raw> raws;
  for (int t = 0; t < tracks && r.pos + 8 <= data.size(); ++t) {
    const uint32_t id = r.be(4);
    const uint32_t len = r.be(4);
    const size_t start = r.pos;
    const size_t end = std::min(data.size(), start + len);
    if (id != 0x4D54726Bu) {  // not "MTrk": skip the chunk
      r.pos = end;
      --t;
      continue;
    }
    Reader tr{data, start, end};
    uint64_t tick = 0;
    uint8_t status = 0;
    while (tr.ok && tr.pos < end) {
      tick += tr.vlq();
      uint8_t b = tr.byte();
      if (b == 0xFF) {  // meta
        const uint8_t type = tr.byte();
        const uint32_t n = tr.vlq();
        if (type == 0x51 && n == 3) {
          const double us = static_cast<double>(tr.be(3));
          if (us > 0.0) raws.push_back(Raw{tick, 1, static_cast<int>(raws.size()), true, us, Event{}});
        } else {
          tr.pos += n;
        }
        if (type == 0x2F) break;  // end of track
        continue;
      }
      if (b == 0xF0 || b == 0xF7) {  // SysEx
        tr.pos += tr.vlq();
        continue;
      }
      if (b & 0x80) {
        status = b;
        b = tr.byte();
      } else if (!status) {
        error = "MIDI running status without a status byte";
        return false;
      }
      const uint8_t kind = status & 0xF0;
      const uint8_t d1 = b & 0x7F;
      auto push = [&](const Event& e, int prio) { raws.push_back(Raw{tick, prio, static_cast<int>(raws.size()), false, 0.0, e}); };
      switch (kind) {
        case 0x80: tr.byte(); push(Event::noteOff(d1), 0); break;
        case 0x90: {
          const uint8_t v = tr.byte() & 0x7F;
          if (v == 0) {
            push(Event::noteOff(d1), 0);
          } else {
            push(Event::noteOn(d1, static_cast<float>(v) / 127.0f), 1);
          }
          break;
        }
        case 0xA0: tr.byte(); break;  // poly pressure: skipped
        case 0xB0: push(Event::make(EventType::ControlChange, static_cast<float>(tr.byte() & 0x7F) / 127.0f, 0, d1), 1); break;
        case 0xC0: break;  // program change: skipped (one byte)
        case 0xD0: push(Event::make(EventType::Aftertouch, static_cast<float>(d1) / 127.0f), 1); break;
        case 0xE0: {
          const int v = d1 | ((tr.byte() & 0x7F) << 7);
          push(Event::make(EventType::PitchBend, std::max(-1.0f, static_cast<float>(v - 8192) / 8192.0f)), 1);
          break;
        }
        default: break;
      }
    }
    if (!tr.ok) {
      error = "MIDI track " + std::to_string(t + 1) + " is truncated";
      return false;
    }
    r.pos = end;
  }

  // Merge the tracks: by tick, note-offs first, then file order.
  std::stable_sort(raws.begin(), raws.end(), [](const Raw& a, const Raw& b) {
    if (a.tick != b.tick) return a.tick < b.tick;
    if (a.priority != b.priority) return a.priority < b.priority;
    return a.order < b.order;
  });
  Score s;
  double us = 500000.0;  // 120 BPM until the first tempo event
  bool firstTempo = true;
  uint64_t lastTick = 0;
  double seconds = 0.0;
  for (const Raw& x : raws) {
    if (smpteTicksPerSec > 0.0) {
      seconds = static_cast<double>(x.tick) / smpteTicksPerSec;
    } else {
      seconds += static_cast<double>(x.tick - lastTick) * us / 1e6 / ppq;
    }
    lastTick = x.tick;
    if (x.tempo) {
      us = x.usPerQuarter;
      const double bpm = std::clamp(60e6 / us, 20.0, 400.0);
      if (firstTempo && x.tick == 0) s.tempo = bpm;
      firstTempo = false;
      s.events.push_back({seconds, Event::make(EventType::Tempo, static_cast<float>(bpm))});
      continue;
    }
    s.events.push_back({seconds, x.ev});
  }
  out = s;
  return true;
}

bool loadMidiFile(const std::string& path, Score& out, std::string& error) {
  std::ifstream f(path, std::ios::binary);
  if (!f) {
    error = "cannot open " + path;
    return false;
  }
  std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  return parseMidiFile(data, out, error);
}

}  // namespace og
