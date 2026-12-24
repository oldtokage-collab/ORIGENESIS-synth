// Performance data ("score") for og_render. See docs/score_format.md.
#pragma once

#include <string>
#include <vector>

#include "core/event.h"

namespace og {

struct ScoreEvent {
  double time = 0.0;  // seconds
  Event event;        // Event::frame is unused here
};

struct ScorePatchChange {
  double time = 0.0;  // seconds
  std::string path;   // as written (relative paths: relative to the score file)
  double morphMs = 0.0;  // v0.97.1.4: > 0 = a patch morph over this many ms
};

struct Score {
  double tempo = 120.0;           // initial tempo (BPM)
  std::vector<ScoreEvent> events; // sorted by time (note-offs first on ties)
  double endTime = -1.0;          // explicit end (seconds), -1 = automatic
  std::vector<ScorePatchChange> patchChanges;  // sorted by time
  // v0.80: 'lyrics' / 'lyrics_end' at the head replace the lyrics of the
  // patches (VOICE, SPEC 6.10).
  bool hasLyrics = false;
  std::string lyrics;             // romaji as written
  int lyricsEnd = -1;             // LyricsEnd, -1 = keep the patch's
  double lastEventTime() const {
    double t = events.empty() ? 0.0 : events.back().time;
    if (!patchChanges.empty() && patchChanges.back().time > t) t = patchChanges.back().time;
    return t;
  }
};

// Parse note names (C4 = 60, C#4 / Db4, C-1 = 0) or plain numbers 0..127.
bool parseNoteName(const std::string& s, int& note);

bool parseScore(const std::string& text, Score& out, std::string& error);

}  // namespace og
