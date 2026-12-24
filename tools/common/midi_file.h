// Standard MIDI files (format 0 and 1) as og_render performance data
// (SPEC 19 decision 31). All tracks and channels are merged into one
// performance; see docs/score_format.md.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "score.h"

namespace og {

// Parse SMF bytes into a Score (times in seconds, tempo map applied).
// Note on / off, velocity, pitch bend, CC (mod wheel, sustain, all notes off
// ...), channel pressure and tempo changes are used; program change, poly
// pressure, SysEx and other meta events are skipped.
bool parseMidiFile(const std::vector<uint8_t>& data, Score& out, std::string& error);
bool loadMidiFile(const std::string& path, Score& out, std::string& error);
// True for ".mid" / ".midi" (case-insensitive).
bool isMidiFilePath(const std::string& path);

}  // namespace og
