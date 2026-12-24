// v0.98.8.3 (SPEC 6.7, 16, SPEC 19 #127): tape sets saved on their own,
// `Tapes/<name>.json`, and what makes one from a folder of WAVs (AUTO: the
// note in each file's name). A patch copies a set into one of its sample
// groups (it never refers to the file: #124 Q8). App layer.
//
//   { "format": 1, "name": "Flute",
//     "tapes": [ {"source": "Tapes/flute_043.wav", "root": 43, "low": 0, "high": 44,
//                 "fine": 0, "gain_db": 0}, ... ] }
//
// The keys of a tape are those of a patch's "samples" entry.
#pragma once

#include <atomic>
#include <string>
#include <vector>

namespace og {

inline constexpr int kTapeSetFormat = 1;

struct TapeEntry {
  std::string source;  // "Tapes/flute_043.wav" (relative to the data folder)
  int root = 60, low = 0, high = 127;
  float fine = 0.0f, gainDb = 0.0f;
};

struct TapeSet {
  std::string name;
  std::vector<TapeEntry> tapes;
};

std::string tapeSetToJson(const TapeSet& s);
bool tapeSetFromJson(const std::string& text, TapeSet& out, std::string* error = nullptr);
// `dataDir`/Tapes/<name>.json, written safely (a temporary file renamed).
// `name`: letters, digits, '_' and '-' (validMaterialName).
bool saveTapeSet(const std::string& dataDir, const TapeSet& s, std::string* rel = nullptr, std::string* error = nullptr);
bool loadTapeSet(const std::string& dataDir, const std::string& rel, TapeSet& out, std::string* error = nullptr);
std::string tapeSetRel(const std::string& name);  // "Tapes/<name>.json"

struct TapeSetFile {
  std::string rel, name;
  int count = 0;  // tapes
};
// The sets of `dataDir`/Tapes, by name (files that are not sets are left out).
std::vector<TapeSetFile> listTapeSets(const std::string& dataDir);

// The note a file name ends with: "C4", "C#4", "Db3", "cs2", "Bb-1",
// "flute_C#4", "strings-c3", or a MIDI number 21 .. 108 ("flute_043", "60";
// "REC_001" names none); -1 when it names none. C4 = 60.
int noteFromName(const std::string& stem);

// AUTO: the WAVs of Tapes/ whose names end with a note, grouped
// by what comes before the note ("flute_*"), and the folders under Tapes/
// ("Tapes/Flute/C4.wav"; v0.98.8.3.1: whatever comes before the note,
// "Tapes/MK2 Flute/MK2Flute-C4.wav"); two files or more each. The set's
// name is one SAVE takes (letters, digits, '_', '-').
struct TapeFolder {
  std::string label;  // "Tapes/flute_*", "Tapes/Flute/"
  std::string name;   // a name for the set ("flute", "Flute")
  std::vector<TapeEntry> tapes;  // by root, the ranges split
};
std::vector<TapeFolder> autoTapeFolders(const std::string& dataDir);

// The ranges split half way between the roots (taken in root order; tapes
// with the same root share a range). The order of `tapes` is kept.
void splitTapeRanges(std::vector<TapeEntry>& tapes);

// v0.98.8.6 (SPEC 19 #132): AUTO's check of the octave. The pitch of up to
// `count` of the tapes named G#2 .. B4 (kOctaveCheckLow .. High: an octave
// up or down stays within the pitch detection's 50 .. 1000 Hz; spread over
// the roots) against the notes their names give. `shift` (semitones, a
// multiple of 12, 0 = nothing to fix) is set only when every pitched one
// sounds the same whole number of octaves away from its name (within a
// semitone) and at least two were pitched. `stop` (may be null) is read
// between files.
inline constexpr int kOctaveCheckLow = 44;   // G#2, 104 Hz
inline constexpr int kOctaveCheckHigh = 71;  // B4, 494 Hz
struct OctaveCheck {
  int shift = 0;
  int checked = 0;  // files looked at
  int pitched = 0;  // with a pitch found
  float levelDb = 0.0f;  // v0.98.11.8: AUTO's gain for every tape of the set (autoTapeLevel)
};
OctaveCheck checkTapeOctaves(const std::string& dataDir, const std::vector<TapeEntry>& tapes, int count = 5,
                             const std::atomic<bool>* stop = nullptr);
// The roots moved by `shift` semitones (kept in 0..127) and the ranges split again.
void shiftTapeRoots(std::vector<TapeEntry>& tapes, int shift);

// v0.98.11.8 (SPEC 19 #148): AUTO's level. One gain for the whole set (the
// differences between its tapes, part of the instrument, are kept), only
// when AUTO makes the set: LOAD, a saved set and GAIN set by hand are left as
// they are. The set's level is the median of its tapes' levels (each the RMS
// of the 50 ms windows of its first 2 s within 20 dB of the loudest of them,
// what a chord mostly plays: a tape that swells later is not cut for its end;
// the peak is taken over the first 4 s; up to `count` tapes spread over the
// roots). Cut down to kTapeLevelTargetDb
// freely (at most kTapeLevelMaxCutDb); raised at most kTapeLevelMaxRaiseDb and
// only while the loudest peak of the tapes looked at stays at or below
// kTapeLevelPeakDb, so a chord's limiter does not work harder than with the
// factory flute. Rounded to 0.5 dB; under 1 dB is left at 0.
inline constexpr float kTapeLevelTargetDb = -10.0f;
inline constexpr float kTapeLevelPeakDb = -3.0f;
inline constexpr float kTapeLevelMaxCutDb = -12.0f;
inline constexpr float kTapeLevelMaxRaiseDb = 6.0f;
struct TapeLevel {
  float levelDb = -240.0f;  // the set's level (dBFS)
  float peakDb = -240.0f;   // the loudest peak (dBFS)
  int measured = 0;         // tapes read
  float gainDb = 0.0f;      // tapeLevelGain()
};
float tapeLevelGain(float levelDb, float peakDb);
inline constexpr double kTapeLevelSeconds = 2.0;  // the level's part of a tape
// One file's level (its first kTapeLevelSeconds) and peak (all of `samples`),
// dBFS, from `samples` [channel][frame]; false when that part is silent.
bool measureTapeSamples(const std::vector<std::vector<float>>& samples, int sampleRate, float& levelDb, float& peakDb);
TapeLevel autoTapeLevel(const std::string& dataDir, const std::vector<TapeEntry>& tapes, int count = 12,
                        const std::atomic<bool>* stop = nullptr);

}  // namespace og
