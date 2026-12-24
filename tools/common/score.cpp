#include "score.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <sstream>

#include "core/lyrics.h"
#include "fx/fx_params.h"
#include "perform/looper.h"
#include "perform/perform_text.h"
#include "perform/tape_stop.h"

namespace og {
namespace {

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

bool parseDouble(const std::string& s, double& out) {
  if (s.empty()) return false;
  char* end = nullptr;
  out = std::strtod(s.c_str(), &end);
  return end && *end == '\0' && std::isfinite(out);
}

bool parseNoteList(const std::string& s, std::vector<int>& notes) {
  notes.clear();
  std::stringstream ss(s);
  std::string item;
  while (std::getline(ss, item, ',')) {
    int n = 0;
    if (!parseNoteName(item, n)) return false;
    notes.push_back(n);
  }
  return !notes.empty();
}

struct Raw {
  double t = 0.0;   // in the score unit
  int order = 0;    // line order (stable sort)
  int priority = 1; // 0 = note-off (comes first on ties)
  Event ev;
  bool isEnd = false;
  std::string patchPath;  // non-empty: patch change
  double patchMorph = 0.0;  // v0.97.1.4
  double clockBpm = 0.0;  // > 0: MIDI clock run of clockBeats beats (expanded later)
  double clockBeats = 0.0;
};

struct TempoPoint {
  double beat;
  double bpm;
};

// Seconds at `beat` for a piecewise-constant tempo map (sorted by beat).
double beatsToSeconds(double beat, const std::vector<TempoPoint>& map) {
  double sec = 0.0;
  double pos = 0.0;
  double bpm = map.front().bpm;
  for (size_t i = 1; i < map.size() && map[i].beat < beat; ++i) {
    sec += (map[i].beat - pos) * 60.0 / bpm;
    pos = map[i].beat;
    bpm = map[i].bpm;
  }
  return sec + (beat - pos) * 60.0 / bpm;
}

}  // namespace

bool parseNoteName(const std::string& in, int& note) {
  std::string s = in;
  if (s.empty()) return false;
  if (std::isdigit(static_cast<unsigned char>(s[0]))) {
    double d;
    if (!parseDouble(s, d) || d < 0 || d > 127 || d != std::floor(d)) return false;
    note = static_cast<int>(d);
    return true;
  }
  static const int kBase[7] = {9, 11, 0, 2, 4, 5, 7};  // A B C D E F G
  const char c = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
  if (c < 'A' || c > 'G') return false;
  int n = kBase[c - 'A'];
  size_t i = 1;
  while (i < s.size() && (s[i] == '#' || s[i] == 'b')) {
    n += s[i] == '#' ? 1 : -1;
    ++i;
  }
  if (i >= s.size()) return false;
  double oct;
  if (!parseDouble(s.substr(i), oct) || oct != std::floor(oct)) return false;
  const int v = n + (static_cast<int>(oct) + 1) * 12;  // C4 = 60
  if (v < 0 || v > 127) return false;
  note = v;
  return true;
}

bool parseScore(const std::string& text, Score& out, std::string& error) {
  out = Score{};
  bool beats = false;
  bool sawEvent = false;
  std::vector<Raw> raws;
  std::vector<TempoPoint> tempoMap;

  std::istringstream in(text);
  std::string line;
  int lineNo = 0;
  auto fail = [&](const std::string& msg) {
    error = "line " + std::to_string(lineNo) + ": " + msg;
    return false;
  };

  while (std::getline(in, line)) {
    ++lineNo;
    // A '#' starts a comment only at the start of the line or after
    // whitespace, so sharps in note names (F#3) are kept.
    for (size_t i = 0; i < line.size(); ++i) {
      if (line[i] == '#' && (i == 0 || std::isspace(static_cast<unsigned char>(line[i - 1])))) {
        line.resize(i);
        break;
      }
    }
    std::istringstream ls(line);
    std::vector<std::string> tok;
    std::string t;
    while (ls >> t) tok.push_back(t);
    if (tok.empty()) continue;

    const std::string head = lower(tok[0]);
    if (head == "tempo") {
      double bpm;
      if (tok.size() != 2 || !parseDouble(tok[1], bpm) || bpm < 20 || bpm > 400)
        return fail("tempo needs a BPM value 20..400");
      if (sawEvent) return fail("global 'tempo' must come before events (use '<time> tempo')");
      out.tempo = bpm;
      continue;
    }
    if (head == "lyrics") {
      // lyrics <romaji ...>: the rest of the line (v0.80).
      if (sawEvent) return fail("'lyrics' must come before events");
      std::string text;
      for (size_t i = 1; i < tok.size(); ++i) text += (i > 1 ? " " : "") + tok[i];
      if (text.size() >= static_cast<size_t>(kLyricsTextMax)) return fail("lyrics too long");
      std::array<Syllable, kMaxSyllables> syl{};
      std::vector<std::string> errs;
      parseLyrics(text.c_str(), syl, &errs);
      if (!errs.empty()) return fail("lyrics: " + errs.front());
      out.hasLyrics = true;
      out.lyrics = text;
      continue;
    }
    if (head == "lyrics_end") {
      const std::string v = tok.size() == 2 ? lower(tok[1]) : std::string();
      if (v != "loop" && v != "stop") return fail("usage: lyrics_end loop|stop");
      if (sawEvent) return fail("'lyrics_end' must come before events");
      out.lyricsEnd = static_cast<int>(v == "loop" ? LyricsEnd::Loop : LyricsEnd::Stop);
      continue;
    }
    if (head == "unit") {
      if (tok.size() != 2) return fail("unit needs 'seconds' or 'beats'");
      const std::string u = lower(tok[1]);
      if (sawEvent) return fail("'unit' must come before events");
      if (u == "seconds" || u == "sec" || u == "s") {
        beats = false;
      } else if (u == "beats" || u == "beat") {
        beats = true;
      } else {
        return fail("unknown unit '" + tok[1] + "'");
      }
      continue;
    }

    double time;
    if (!parseDouble(tok[0], time) || time < 0) return fail("expected a time or directive");
    if (tok.size() < 2) return fail("missing command");
    sawEvent = true;
    const std::string cmd = lower(tok[1]);
    auto arg = [&](size_t i) -> const std::string& {
      static const std::string empty;
      return i < tok.size() ? tok[i] : empty;
    };
    Raw r;
    r.t = time;
    r.order = static_cast<int>(raws.size());

    if (cmd == "on" || cmd == "note") {
      std::vector<int> notes;
      if (!parseNoteList(arg(2), notes)) return fail("bad note '" + arg(2) + "'");
      double vel = 100;
      if (tok.size() > 3 && (!parseDouble(arg(3), vel) || vel < 1 || vel > 127))
        return fail("velocity must be 1..127");
      double dur = -1;
      if (cmd == "note") {
        if (tok.size() != 5 || !parseDouble(arg(4), dur) || dur <= 0)
          return fail("usage: <time> note <note[,note...]> <velocity> <duration>");
      } else if (tok.size() > 4) {
        return fail("usage: <time> on <note[,note...]> [velocity]");
      }
      for (int n : notes) {
        Raw on = r;
        on.order = static_cast<int>(raws.size());
        on.ev = Event::noteOn(n, static_cast<float>(vel / 127.0));
        raws.push_back(on);
        if (dur > 0) {
          Raw off = r;
          off.t = time + dur;
          off.priority = 0;
          off.order = static_cast<int>(raws.size());
          off.ev = Event::noteOff(n);
          raws.push_back(off);
        }
      }
      continue;
    }
    if (cmd == "off") {
      std::vector<int> notes;
      if (tok.size() != 3 || !parseNoteList(arg(2), notes)) return fail("usage: <time> off <note>");
      for (int n : notes) {
        Raw off = r;
        off.priority = 0;
        off.order = static_cast<int>(raws.size());
        off.ev = Event::noteOff(n);
        raws.push_back(off);
      }
      continue;
    }
    double a = 0, b = 0;
    if (cmd == "cc") {
      if (tok.size() != 4 || !parseDouble(arg(2), a) || !parseDouble(arg(3), b) || a < 0 ||
          a > 127 || a != std::floor(a) || b < 0 || b > 127)
        return fail("usage: <time> cc <0..127> <0..127>");
      r.ev = Event::make(EventType::ControlChange, static_cast<float>(b / 127.0), 0,
                         static_cast<int>(a));
    } else if (cmd == "bend") {
      if (tok.size() != 3 || !parseDouble(arg(2), a) || a < -1 || a > 1)
        return fail("usage: <time> bend <-1..1>");
      r.ev = Event::make(EventType::PitchBend, static_cast<float>(a));
    } else if (cmd == "at") {
      if (tok.size() != 3 || !parseDouble(arg(2), a) || a < 0 || a > 127)
        return fail("usage: <time> at <0..127>");
      r.ev = Event::make(EventType::Aftertouch, static_cast<float>(a / 127.0));
    } else if (cmd == "sustain") {
      const std::string v = lower(arg(2));
      if (tok.size() != 3 || (v != "on" && v != "off")) return fail("usage: <time> sustain on|off");
      r.ev = Event::make(EventType::Sustain, v == "on" ? 1.0f : 0.0f);
    } else if (cmd == "tempo") {
      if (tok.size() != 3 || !parseDouble(arg(2), a) || a < 20 || a > 400)
        return fail("usage: <time> tempo <20..400>");
      r.ev = Event::make(EventType::Tempo, static_cast<float>(a));
      tempoMap.push_back({time, a});
    } else if (cmd == "bendrange") {
      if (tok.size() != 3 || !parseDouble(arg(2), a) || a < 0 || a > 48)
        return fail("usage: <time> bendrange <0..48>");
      r.ev = Event::make(EventType::BendRange, static_cast<float>(a));
    } else if (cmd == "porta") {
      const std::string m = lower(arg(2));
      int mode = -1;
      if (m == "off") mode = 0;
      if (m == "always") mode = 1;
      if (m == "legato") mode = 2;
      b = 100.0;
      if (mode < 0 || tok.size() < 3 || tok.size() > 4 ||
          (tok.size() == 4 && (!parseDouble(arg(3), b) || b < 0 || b > 10000)))
        return fail("usage: <time> porta off|always|legato [ms]");
      r.ev = Event::make(EventType::Portamento, static_cast<float>(b), 0, mode);
    } else if (cmd == "patch") {
      double ms = 0.0;
      if (tok.size() < 3 || tok.size() > 4 || (tok.size() == 4 && (!parseDouble(arg(3), ms) || ms < 0 || ms > 10000)))
        return fail("usage: <time> patch <file.json> [morph ms]");
      r.patchPath = arg(2);
      r.patchMorph = ms;
    } else if (cmd == "arp" || cmd == "glitch") {
      // <time> arp <key> <value> / <time> glitch <key> <value>
      const PerformKey* pk = cmd == "arp" ? findArpKey(lower(arg(2))) : findGlitchKey(lower(arg(2)));
      float v = 0.0f;
      if (tok.size() != 4 || !pk) return fail("usage: <time> " + cmd + " <key> <value> (unknown key '" + arg(2) + "')");
      if (!parsePerformValue(*pk, lower(arg(3)), v)) return fail("bad value '" + arg(3) + "' for " + cmd + " " + arg(2));
      r.ev = Event::make(cmd == "arp" ? EventType::ArpParam : EventType::GlitchParam, v, 0, pk->id);
    } else if (cmd == "step") {
      // <time> step <1..16> <note 0..8> <oct -2..2> <vel 1..127> <gate 10..200>
      double f[5];
      bool ok = tok.size() == 7;
      for (int i = 0; ok && i < 5; ++i) ok = parseDouble(arg(2 + static_cast<size_t>(i)), f[i]);
      if (!ok || f[0] < 1 || f[0] > 16 || f[1] < 0 || f[1] > 8 || f[2] < -2 || f[2] > 2 || f[3] < 1 ||
          f[3] > 127 || f[4] < 10 || f[4] > 200)
        return fail("usage: <time> step <1..16> <note 0..8> <oct -2..2> <vel 1..127> <gate 10..200>");
      for (int k = 0; k < 4; ++k) {
        Raw s = r;
        s.order = static_cast<int>(raws.size());
        s.ev = Event::make(EventType::ArpStep, static_cast<float>(f[1 + k]), 0, k);
        s.ev.note = static_cast<uint8_t>(f[0] - 1);
        raws.push_back(s);
      }
      continue;
    } else if (cmd == "bypass") {
      // <time> bypass <fx name> on|off  (FX shortcut, v0.6)
      int t = -1;
      for (int k = 0; k < kFxCount; ++k) {
        if (lower(arg(2)) == fxName(static_cast<FxType>(k))) t = k;
      }
      const std::string v = lower(arg(3));
      if (tok.size() != 4 || t < 0 || (v != "on" && v != "off"))
        return fail("usage: <time> bypass drive|crush|chorus|tape|multicomb|delay|reverb on|off");
      r.ev = Event::make(EventType::FxBypass, v == "on" ? 1.0f : 0.0f, 0, t);
    } else if (cmd == "tapestop") {  // v0.98.5: <time> tapestop on|off (fn + T down / up)
      const std::string v = lower(arg(2));
      if (tok.size() != 3 || (v != "on" && v != "off")) return fail("usage: <time> tapestop on|off");
      r.ev = Event::make(EventType::TapeStop, v == "on" ? 1.0f : 0.0f);
    } else if (cmd == "tape") {
      // v0.98.5: <time> tape mode stop|brake|spinback / stop_ms <50..4000> / start_ms <0..4000> / curve <0..100>
      const std::string k = lower(arg(2)), v = lower(arg(3));
      int field = -1;
      double x = 0.0;
      if (tok.size() == 4 && k == "mode") {
        field = static_cast<int>(TapeField::Mode);
        x = v == "stop" ? 0 : v == "brake" ? 1 : v == "spinback" ? 2 : -1;
      } else if (tok.size() == 4 && parseDouble(arg(3), x)) {
        if (k == "stop_ms" && x >= kTapeStopMinMs && x <= kTapeStopMaxMs) field = static_cast<int>(TapeField::StopMs);
        if (k == "start_ms" && x >= 0 && x <= kTapeStopMaxMs) field = static_cast<int>(TapeField::StartMs);
        if (k == "curve" && x >= 0 && x <= 100) field = static_cast<int>(TapeField::Curve);
      }
      if (field < 0 || x < 0)
        return fail("usage: <time> tape mode stop|brake|spinback | stop_ms <50..4000> | start_ms <0..4000> | curve <0..100>");
      r.ev = Event::make(EventType::TapeSet, static_cast<float>(x), 0, field);
    } else if (cmd == "loop") {
      // v0.98.9: <time> loop trigger|stop|undo|clear
      //          <time> loop source synth|mic|synth_mic | length 1|2|4|8|free | quantize off|beat|bar | feedback <0..100> | level <0..100> | mute on|off
      const std::string sub = lower(arg(2));
      if (tok.size() == 3) {
        int c = sub == "trigger" || sub == "rec" || sub == "dub" ? static_cast<int>(LooperCommand::Trigger)
                : sub == "stop" || sub == "playstop"             ? static_cast<int>(LooperCommand::PlayStop)
                : sub == "undo"                                  ? static_cast<int>(LooperCommand::Undo)
                : sub == "clear"                                 ? static_cast<int>(LooperCommand::Clear)
                                                                 : -1;
        if (c < 0) return fail("usage: <time> loop trigger|stop|undo|clear");
        r.ev = Event::make(EventType::LooperCmd, 0.0f, 0, c);
      } else if (tok.size() == 4) {
        const std::string val = lower(arg(3));
        int field = -1;
        double x = -1.0;
        if (sub == "panel") {
          if (val != "on" && val != "off") return fail("usage: <time> loop panel on|off");
          r.ev = Event::make(EventType::LoopPanel, val == "on" ? 1.0f : 0.0f);
          raws.push_back(r);
          continue;
        }
        if (sub == "source") {
          field = static_cast<int>(LooperField::Source);
          x = val == "synth" ? 0 : val == "mic" ? 1 : val == "synth_mic" ? 2 : -1;
        } else if (sub == "length") {
          field = static_cast<int>(LooperField::Length);
          x = val == "1" || val == "1_bar" ? 0 : val == "2" || val == "2_bars" ? 1 : val == "4" || val == "4_bars" ? 2 : val == "8" || val == "8_bars" ? 3 : val == "free" ? 4 : -1;
        } else if (sub == "quantize") {
          field = static_cast<int>(LooperField::Quantize);
          x = val == "off" ? 0 : val == "beat" ? 1 : val == "bar" ? 2 : -1;
        } else if (sub == "click") {
          field = static_cast<int>(LooperField::Click);
          x = val == "off" ? 0 : val == "rec" ? 1 : val == "on" ? 2 : -1;
        } else if (sub == "count_in" || sub == "countin") {
          field = static_cast<int>(LooperField::CountIn);
          x = val == "off" ? 0 : (val == "1" || val == "1_bar") ? 1 : -1;
        } else if (sub == "mute") {
          field = static_cast<int>(LooperField::Mute);
          x = val == "on" ? 1 : val == "off" ? 0 : -1;
        } else if (parseDouble(arg(3), x) && x >= 0 && x <= 100) {
          if (sub == "feedback") field = static_cast<int>(LooperField::Feedback);
          if (sub == "level") field = static_cast<int>(LooperField::Level);
          if (sub == "click_level") field = static_cast<int>(LooperField::ClickLevel);
        }
        if (field < 0 || x < 0)
          return fail("usage: <time> loop source|length|quantize|click|click_level|count_in|feedback|level|mute <value>");
        r.ev = Event::make(EventType::LooperSet, static_cast<float>(x), 0, field);
      } else {
        return fail("usage: <time> loop trigger|stop|undo|clear | <field> <value>");
      }
    } else if (cmd == "hold" || cmd == "glitchkey") {
      const std::string v = lower(arg(2));
      if (tok.size() != 3 || (v != "on" && v != "off")) return fail("usage: <time> " + cmd + " on|off");
      r.ev = Event::make(cmd == "hold" ? EventType::NoteHold : EventType::GlitchHold, v == "on" ? 1.0f : 0.0f);
    } else if (cmd == "transpose") {
      if (tok.size() != 3 || !parseDouble(arg(2), a) || a < -48 || a > 48 || a != std::floor(a))
        return fail("usage: <time> transpose <-48..48>");
      r.ev = Event::make(EventType::KeyTranspose, static_cast<float>(a));
    } else if (cmd == "clock") {
      if (tok.size() != 4 || !parseDouble(arg(2), a) || !parseDouble(arg(3), b) || a < 20 || a > 400 || b <= 0 ||
          b > 1000)
        return fail("usage: <time> clock <bpm 20..400> <beats>");
      r.clockBpm = a;
      r.clockBeats = b;
    } else if (cmd == "start" || cmd == "continue" || cmd == "stop") {
      if (tok.size() != 2) return fail("usage: <time> " + cmd);
      r.ev = Event::make(cmd == "start" ? EventType::MidiStart
                                        : (cmd == "continue" ? EventType::MidiContinue : EventType::MidiStop),
                         0.0f);
    } else if (cmd == "lyrics_reset") {
      if (tok.size() != 2) return fail("usage: <time> lyrics_reset");
      r.ev = Event::make(EventType::LyricsReset, 0.0f);
    } else if (cmd == "freeze") {
      // v0.96.4: VOCODER FREEZE on every VOCODER channel (the engine event VocoderFreeze).
      if (tok.size() != 3 || (lower(arg(2)) != "on" && lower(arg(2)) != "off")) return fail("usage: <time> freeze on|off");
      r.ev = Event::make(EventType::VocoderFreeze, lower(arg(2)) == "on" ? 1.0f : 0.0f, 0, 127);
    } else if (cmd == "alloff") {
      r.ev = Event::make(EventType::AllNotesOff, 0.0f);
    } else if (cmd == "end") {
      if (tok.size() != 2) return fail("usage: <time> end");
      r.isEnd = true;
    } else {
      return fail("unknown command '" + tok[1] + "'");
    }
    raws.push_back(r);
  }

  // Convert times to seconds.
  std::vector<TempoPoint> map;
  map.push_back({0.0, out.tempo});
  std::stable_sort(tempoMap.begin(), tempoMap.end(),
                   [](const TempoPoint& x, const TempoPoint& y) { return x.beat < y.beat; });
  for (const TempoPoint& p : tempoMap) map.push_back(p);
  auto toSec = [&](double t) { return beats ? beatsToSeconds(t, map) : t; };

  std::stable_sort(raws.begin(), raws.end(), [](const Raw& x, const Raw& y) {
    if (x.t != y.t) return x.t < y.t;
    if (x.priority != y.priority) return x.priority < y.priority;
    return x.order < y.order;
  });
  for (const Raw& r : raws) {
    if (r.isEnd) {
      out.endTime = toSec(r.t);
      continue;
    }
    if (!r.patchPath.empty()) {
      out.patchChanges.push_back({toSec(r.t), r.patchPath, r.patchMorph});
      continue;
    }
    if (r.clockBpm > 0.0) {
      // MIDI clock: 24 ticks per beat at clockBpm (seconds, independent of
      // the score tempo), starting at the event time.
      const double t0 = toSec(r.t);
      const int ticks = static_cast<int>(std::lround(r.clockBeats * 24.0));
      for (int k = 0; k < ticks; ++k) {
        out.events.push_back({t0 + k * 60.0 / r.clockBpm / 24.0, Event::make(EventType::MidiClock, 0.0f)});
      }
      continue;
    }
    out.events.push_back({toSec(r.t), r.ev});
  }
  // Clock runs interleave with later events.
  std::stable_sort(out.events.begin(), out.events.end(),
                   [](const ScoreEvent& x, const ScoreEvent& y) { return x.time < y.time; });
  return true;
}

}  // namespace og
