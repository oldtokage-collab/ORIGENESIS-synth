// Scale lock and chord mode (v0.98.4, SPEC 10.4): helpers for the player's
// hands, saved with the patch (perf.key), never part of the sound itself.
//
//   key / MIDI note -> scale lock -> chord mode -> (ARP) -> engine
//
// RULE: the enums below are stored by number in patches and cards:
// append-only, range checks through the isValid*() helpers.
#pragma once

#include <array>
#include <cstdint>

namespace og {

// OFF; SNAP = a note outside the scale moves to the nearest scale note (a tie
// goes down); MAP = the keys play the scale's notes in order.
enum class ScaleLock : uint8_t { Off = 0, Snap = 1, Map = 2 };
inline constexpr int kScaleLockCount = 3;
constexpr bool isValidScaleLock(int v) { return v >= 0 && v < kScaleLockCount; }

// MAP: how the Q row stands to the A row. CONTINUE = the Q row goes on where
// the A row ends; OCTAVE = the Q row is the A row one octave up.
enum class KeyRows : uint8_t { Continue = 0, Octave = 1 };
inline constexpr int kKeyRowsCount = 2;
constexpr bool isValidKeyRows(int v) { return v >= 0 && v < kKeyRowsCount; }

// DIATONIC = stacked from the scale (every other degree) on the note played;
// FIXED = the same shape (TYPE) on every key; MEMORY = a learnt shape.
enum class ChordMode : uint8_t { Off = 0, Diatonic = 1, Fixed = 2, Memory = 3 };
inline constexpr int kChordModeCount = 4;
constexpr bool isValidChordMode(int v) { return v >= 0 && v < kChordModeCount; }

enum class ChordType : uint8_t { Maj = 0, Min, Dom7, Maj7, Min7, Sus2, Sus4, Power, Add9, Dim, Aug };
inline constexpr int kChordTypeCount = 11;
constexpr bool isValidChordType(int v) { return v >= 0 && v < kChordTypeCount; }

enum class Voicing : uint8_t { Close = 0, Open = 1, Drop2 = 2, Spread = 3 };
inline constexpr int kVoicingCount = 4;
constexpr bool isValidVoicing(int v) { return v >= 0 && v < kVoicingCount; }

enum class StrumDir : uint8_t { Up = 0, Down = 1 };
inline constexpr int kStrumDirCount = 2;
constexpr bool isValidStrumDir(int v) { return v >= 0 && v < kStrumDirCount; }

inline constexpr int kChordMaxNotes = 8;  // a MEMORY shape holds up to 8 notes
inline constexpr int kStrumMaxMs = 100;

struct KeySettings {
  ScaleLock lock = ScaleLock::Off;
  KeyRows rows = KeyRows::Continue;
  int root = 0;   // 0..11 above C
  int scale = 1;  // scaleAt() index (1 = Major)
  ChordMode chord = ChordMode::Off;
  int notes = 3;  // DIATONIC: 3 / 4 / 5 (triad, 7th, 9th)
  ChordType type = ChordType::Maj;
  Voicing voicing = Voicing::Close;
  bool voiceLeading = false;
  int strumMs = 0;  // 0..100
  StrumDir strumDir = StrumDir::Up;
  // MEMORY: semitones above the lowest note (memory[0] == 0), memoryCount 0 = nothing learnt.
  int memoryCount = 0;
  std::array<int8_t, kChordMaxNotes> memory{};
};

// Where a NoteOn / NoteOff comes from (Event::data). Keys: the device's
// keys (the KeyRouter already applied SNAP / MAP and the octave and
// transpose, Event::transpose says by how much); Midi: MIDI in (the chain
// acts only with SET > KEYBOARD APPLY TO MIDI IN); Score: anything else
// (scores, tools, tests): the chain acts, MAP plays the degrees on the
// white keys.
inline constexpr uint8_t kNoteFromScore = 0;
inline constexpr uint8_t kNoteFromKeys = 1;
inline constexpr uint8_t kNoteFromMidi = 2;

// Edit events (EventType::KeySet): data = field, note = MEMORY index, value.
// Not stored anywhere.
enum class KeyField : uint8_t {
  Lock, Rows, Root, Scale, Chord, Notes, Type, Voicing, VoiceLeading, StrumMs, StrumDir, MemoryCount, Memory,
};
void applyKeyField(KeySettings& s, KeyField f, int index, float value);

bool operator==(const KeySettings& a, const KeySettings& b);
inline bool operator!=(const KeySettings& a, const KeySettings& b) { return !(a == b); }
void sanitize(KeySettings& s);

// --- Scale lock --------------------------------------------------------------------

// True if `note` is in the scale (any octave).
bool inScale(int scale, int root, int note);
// SNAP: the nearest note of the scale, a tie going down.
int scaleSnap(int scale, int root, int note);
// MAP from the device's keys: scale degree of a key -> note, `base` = the
// note of C of the keyboard's octave (with the transpose).
int scaleMapDegree(int scale, int root, int base, int degree);
// The degree of a MAP key: A row index 0..8, Q row index 0..9 (`qRow`).
int scaleMapKeyDegree(int scale, KeyRows rows, bool qRow, int index);
// MAP for a MIDI note: the white keys play the degrees (C4 = the root at
// octave 4), the black keys play nothing (-1).
int scaleMapMidi(int scale, int root, int note);

// --- Chords ------------------------------------------------------------------------

// The chord's notes on `note` in stacking order (root, 3rd, 5th, 7th, 9th or
// the shape's order), before the voicing. Returns the count (0 = chord off:
// the caller plays the note alone).
int chordNotes(const KeySettings& s, int note, int* out);
// The notes a key makes before the voice limit (1 with the chord mode off).
int chordSize(const KeySettings& s);
// The shape of a FIXED type, semitones above the root.
int chordTypeShape(ChordType t, int* out);
// Spread the stacked notes (CLOSE keeps them; the others raise / drop some
// by an octave). Sorted low to high afterwards.
void applyVoicing(Voicing v, int* notes, int count);

// VOICE LEADING: move the chord (sorted, after the voicing) to the
// inversion and octave closest to the previous chord, keeping its lowest
// note within an octave of `anchor` (the note played). Nothing to follow
// (prevCount 0): unchanged. Sorted afterwards.
void leadVoices(int* notes, int count, const int* prev, int prevCount, int anchor);

// The whole chain for one key (lock, chord, voice limit, voicing, voice
// leading), without the engine's own transpose. `keyTranspose`: the
// transpose already in a Keys note (DIATONIC builds in the scale before
// it). `maxVoices`: the patch's voices (a chord with more notes drops its
// top extensions first; the root stays). `prev` / `prevCount`: the last
// chord (VOICE LEADING), updated when a chord is made. Returns the count
// (0: the key plays nothing, a black key under MAP).
int keyChain(const KeySettings& s, int note, uint8_t source, bool applyMidi, int keyTranspose, int maxVoices, int* out,
             int* prev, int* prevCount);

// --- Names (the screens)-----------------------------------------------------------

const char* scaleLockName(ScaleLock v);
const char* keyRowsName(KeyRows v);
const char* chordModeName(ChordMode v);
const char* chordTypeName(ChordType v);
const char* voicingName(Voicing v);
const char* strumDirName(StrumDir v);
// A chord's name from its root and notes ("Dm7", "B°", "Csus4"; "C+3" when
// not recognised). `out` holds at least 16 characters.
void chordName(int root, const int* notes, int count, char* out, int outSize);

}  // namespace og
