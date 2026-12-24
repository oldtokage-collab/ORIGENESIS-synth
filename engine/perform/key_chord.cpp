#include "perform/key_chord.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#include "core/scales.h"

namespace og {

namespace {

int mod12(int n) { return ((n % 12) + 12) % 12; }

// Insertion sort for the few notes of a chord.
void sortSmall(int* a, int n) {
  for (int i = 1; i < n; ++i)
    for (int j = i; j > 0 && a[j - 1] > a[j]; --j) {
      const int t = a[j];
      a[j] = a[j - 1];
      a[j - 1] = t;
    }
}

// The degree (any octave, may be negative) of a note of the scale; false if
// the note is not in the scale.
bool degreeOf(int scale, int root, int note, int* degree) {
  const Scale& s = scaleAt(scale);
  const int pc = mod12(note - root);
  for (int i = 0; i < s.count; ++i)
    if (s.steps[i] == pc) {
      if (degree) *degree = (note - root - pc) / 12 * s.count + i;
      return true;
    }
  return false;
}

const char* const kNoteNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

}  // namespace

bool operator==(const KeySettings& a, const KeySettings& b) {
  return a.lock == b.lock && a.rows == b.rows && a.root == b.root && a.scale == b.scale && a.chord == b.chord &&
         a.notes == b.notes && a.type == b.type && a.voicing == b.voicing && a.voiceLeading == b.voiceLeading &&
         a.strumMs == b.strumMs && a.strumDir == b.strumDir && a.memoryCount == b.memoryCount && a.memory == b.memory;
}

void sanitize(KeySettings& s) {
  if (!isValidScaleLock(static_cast<int>(s.lock))) s.lock = ScaleLock::Off;
  if (!isValidKeyRows(static_cast<int>(s.rows))) s.rows = KeyRows::Continue;
  s.root = mod12(s.root);
  s.scale = std::clamp(s.scale, 0, kScaleCount - 1);
  if (!isValidChordMode(static_cast<int>(s.chord))) s.chord = ChordMode::Off;
  s.notes = std::clamp(s.notes, 3, 5);
  if (!isValidChordType(static_cast<int>(s.type))) s.type = ChordType::Maj;
  if (!isValidVoicing(static_cast<int>(s.voicing))) s.voicing = Voicing::Close;
  s.strumMs = std::clamp(s.strumMs, 0, kStrumMaxMs);
  if (!isValidStrumDir(static_cast<int>(s.strumDir))) s.strumDir = StrumDir::Up;
  s.memoryCount = std::clamp(s.memoryCount, 0, kChordMaxNotes);
  for (int i = 0; i < kChordMaxNotes; ++i) {
    int8_t& m = s.memory[static_cast<size_t>(i)];
    m = i < s.memoryCount ? static_cast<int8_t>(std::clamp<int>(m, 0, 48)) : 0;
  }
  if (s.memoryCount > 0) s.memory[0] = 0;
}

// --- Scale lock --------------------------------------------------------------------

bool inScale(int scale, int root, int note) { return degreeOf(scale, root, note, nullptr); }

int scaleSnap(int scale, int root, int note) {
  // Every scale has a note within 6 semitones; at the same distance the note
  // below wins.
  for (int d = 0; d <= 6; ++d) {
    if (inScale(scale, root, note - d)) return note - d;
    if (d > 0 && inScale(scale, root, note + d)) return note + d;
  }
  return note;
}

int scaleMapDegree(int scale, int root, int base, int degree) { return base + root + scaleDegreeOffset(scale, degree); }

int scaleMapKeyDegree(int scale, KeyRows rows, bool qRow, int index) {
  if (!qRow) return index;
  return rows == KeyRows::Octave ? index + scaleAt(scale).count : 9 + index;
}

int scaleMapMidi(int scale, int root, int note) {
  static const int kWhite[12] = {0, -1, 1, -1, 2, 3, -1, 4, -1, 5, -1, 6};
  const int pc = mod12(note);
  if (kWhite[pc] < 0) return -1;
  const int oct = (note - pc) / 12 - 5;  // C4 (60) = octave 0
  const int degree = oct * 7 + kWhite[pc];
  const int n = 60 + root + scaleDegreeOffset(scale, degree);
  return n >= 0 && n <= 127 ? n : -1;
}

// --- Chords ------------------------------------------------------------------------

int chordTypeShape(ChordType t, int* out) {
  static const int8_t kShapes[kChordTypeCount][5] = {
      {0, 4, 7, -1, -1},   // MAJ
      {0, 3, 7, -1, -1},   // MIN
      {0, 4, 7, 10, -1},   // 7
      {0, 4, 7, 11, -1},   // MAJ7
      {0, 3, 7, 10, -1},   // MIN7
      {0, 2, 7, -1, -1},   // SUS2
      {0, 5, 7, -1, -1},   // SUS4
      {0, 7, 12, -1, -1},  // POWER
      {0, 4, 7, 14, -1},   // ADD9
      {0, 3, 6, -1, -1},   // DIM
      {0, 4, 8, -1, -1},   // AUG
  };
  const int i = isValidChordType(static_cast<int>(t)) ? static_cast<int>(t) : 0;
  int n = 0;
  for (int k = 0; k < 5 && kShapes[i][k] >= 0; ++k) out[n++] = kShapes[i][k];
  return n;
}

int chordSize(const KeySettings& s) {
  int out[kChordMaxNotes];
  const int n = chordNotes(s, 60 + s.root, out);
  return n > 0 ? n : 1;
}

int chordNotes(const KeySettings& s, int note, int* out) {
  int n = 0;
  switch (s.chord) {
    case ChordMode::Diatonic: {
      // The degree of the note (snapped when it is outside the scale), every
      // other degree stacked on it; the shape is moved onto the note played.
      const int snapped = scaleSnap(s.scale, s.root, note);
      int d = 0;
      if (!degreeOf(s.scale, s.root, snapped, &d)) break;
      const int base = scaleDegreeOffset(s.scale, d);
      for (int k = 0; k < std::clamp(s.notes, 3, 5); ++k) out[n++] = note + scaleDegreeOffset(s.scale, d + 2 * k) - base;
      break;
    }
    case ChordMode::Fixed: {
      int shape[5];
      const int c = chordTypeShape(s.type, shape);
      for (int k = 0; k < c; ++k) out[n++] = note + shape[k];
      break;
    }
    case ChordMode::Memory:
      if (s.memoryCount < 2) {
        out[n++] = note;  // nothing learnt: the note alone
        break;
      }
      for (int k = 0; k < std::min(s.memoryCount, kChordMaxNotes); ++k) out[n++] = note + s.memory[static_cast<size_t>(k)];
      break;
    default: break;
  }
  return n;
}

void applyVoicing(Voicing v, int* notes, int count) {
  if (count < 2 || count > kChordMaxNotes) return;
  sortSmall(notes, count);
  switch (v) {
    case Voicing::Open:  // every other note above the root an octave up (R 5 3' ...)
      for (int k = 1; k < count; k += 2) notes[k] += 12;
      break;
    case Voicing::Drop2:  // the second note from the top an octave down
      if (count >= 3) notes[count - 2] -= 12;
      break;
    case Voicing::Spread:  // the root an octave down, the rest open
      notes[0] -= 12;
      for (int k = 1; k < count; k += 2) notes[k] += 12;
      break;
    default: break;
  }
  sortSmall(notes, count);
}

void leadVoices(int* notes, int count, const int* prev, int prevCount, int anchor) {
  if (count < 2 || count > kChordMaxNotes || prevCount <= 0) return;
  sortSmall(notes, count);
  int best[kChordMaxNotes];
  long bestCost = -1;
  int bestDist = 0;
  int cand[kChordMaxNotes];
  for (int inv = 0; inv < count; ++inv) {
    for (int oct = -24; oct <= 12; oct += 12) {
      // Inversion `inv`: the lowest `inv` notes an octave up; then the whole
      // chord moved by `oct`.
      for (int i = 0; i < count; ++i) cand[i] = notes[i] + (i < inv ? 12 : 0) + oct;
      sortSmall(cand, count);
      const int dist = std::abs(cand[0] - anchor);
      if (dist > 12 || cand[0] < 0 || cand[count - 1] > 127) continue;
      long cost = 0;  // every note to the nearest note of the previous chord
      for (int i = 0; i < count; ++i) {
        int m = 1000;
        for (int j = 0; j < prevCount; ++j) m = std::min(m, std::abs(cand[i] - prev[j]));
        cost += m;
      }
      if (bestCost < 0 || cost < bestCost || (cost == bestCost && dist < bestDist)) {
        bestCost = cost;
        bestDist = dist;
        std::copy(cand, cand + count, best);
      }
    }
  }
  if (bestCost >= 0) std::copy(best, best + count, notes);
}

int keyChain(const KeySettings& s, int note, uint8_t source, bool applyMidi, int keyTranspose, int maxVoices, int* out,
             int* prev, int* prevCount) {
  if (source == kNoteFromMidi && !applyMidi) {
    out[0] = note;
    return 1;
  }
  int n = note;
  if (source != kNoteFromKeys) {  // the keys come locked from the KeyRouter
    if (s.lock == ScaleLock::Snap) {
      n = scaleSnap(s.scale, s.root, n);
    } else if (s.lock == ScaleLock::Map) {
      n = scaleMapMidi(s.scale, s.root, n);
      if (n < 0) return 0;
    }
  }
  keyTranspose = source == kNoteFromKeys ? std::clamp(keyTranspose, -48, 48) : 0;
  if (s.chord == ChordMode::Off) {
    out[0] = n;
    return 1;
  }
  int c = chordNotes(s, n - keyTranspose, out);
  if (c <= 0) {
    out[0] = n;
    return 1;
  }
  for (int i = 0; i < c; ++i) out[i] += keyTranspose;
  c = std::min(c, std::max(1, maxVoices));  // the top extensions go first, the root stays
  applyVoicing(s.voicing, out, c);
  if (s.voiceLeading && prev && prevCount) leadVoices(out, c, prev, *prevCount, n);
  if (c >= 2 && prev && prevCount) {
    std::copy(out, out + c, prev);
    *prevCount = c;
  }
  return c;
}

void applyKeyField(KeySettings& s, KeyField f, int index, float value) {
  const int v = static_cast<int>(value >= 0.0f ? value + 0.5f : value - 0.5f);
  switch (f) {
    case KeyField::Lock: s.lock = static_cast<ScaleLock>(v); break;
    case KeyField::Rows: s.rows = static_cast<KeyRows>(v); break;
    case KeyField::Root: s.root = v; break;
    case KeyField::Scale: s.scale = v; break;
    case KeyField::Chord: s.chord = static_cast<ChordMode>(v); break;
    case KeyField::Notes: s.notes = v; break;
    case KeyField::Type: s.type = static_cast<ChordType>(v); break;
    case KeyField::Voicing: s.voicing = static_cast<Voicing>(v); break;
    case KeyField::VoiceLeading: s.voiceLeading = v != 0; break;
    case KeyField::StrumMs: s.strumMs = v; break;
    case KeyField::StrumDir: s.strumDir = static_cast<StrumDir>(v); break;
    case KeyField::MemoryCount: s.memoryCount = v; break;
    case KeyField::Memory:
      if (index >= 0 && index < kChordMaxNotes) s.memory[static_cast<size_t>(index)] = static_cast<int8_t>(std::clamp(v, 0, 48));
      return;  // the shape is sent note by note; its count makes it whole
  }
  sanitize(s);
}

// --- Names -------------------------------------------------------------------------

const char* scaleLockName(ScaleLock v) {
  static const char* const k[] = {"OFF", "SNAP", "MAP"};
  return k[isValidScaleLock(static_cast<int>(v)) ? static_cast<int>(v) : 0];
}
const char* keyRowsName(KeyRows v) {
  static const char* const k[] = {"CONTINUE", "OCTAVE"};
  return k[isValidKeyRows(static_cast<int>(v)) ? static_cast<int>(v) : 0];
}
const char* chordModeName(ChordMode v) {
  static const char* const k[] = {"OFF", "DIATONIC", "FIXED", "MEMORY"};
  return k[isValidChordMode(static_cast<int>(v)) ? static_cast<int>(v) : 0];
}
const char* chordTypeName(ChordType v) {
  static const char* const k[] = {"MAJ", "MIN", "7", "MAJ7", "MIN7", "SUS2", "SUS4", "POWER", "ADD9", "DIM", "AUG"};
  return k[isValidChordType(static_cast<int>(v)) ? static_cast<int>(v) : 0];
}
const char* voicingName(Voicing v) {
  static const char* const k[] = {"CLOSE", "OPEN", "DROP2", "SPREAD"};
  return k[isValidVoicing(static_cast<int>(v)) ? static_cast<int>(v) : 0];
}
const char* strumDirName(StrumDir v) {
  static const char* const k[] = {"UP", "DOWN"};
  return k[isValidStrumDir(static_cast<int>(v)) ? static_cast<int>(v) : 0];
}

void chordName(int root, const int* notes, int count, char* out, int outSize) {
  // The pitch classes above the root as a bit set.
  unsigned set = 0;
  for (int k = 0; k < count; ++k) set |= 1u << mod12(notes[k] - root);
  struct Q {
    unsigned bits;
    const char* suffix;
  };
  auto b = [](std::initializer_list<int> l) {
    unsigned r = 0;
    for (int i : l) r |= 1u << i;
    return r;
  };
  const Q kQ[] = {
      {b({0, 4, 7}), ""},          {b({0, 3, 7}), "m"},         {b({0, 3, 6}), "°"},
      {b({0, 4, 8}), "+"},         {b({0, 2, 7}), "sus2"},      {b({0, 5, 7}), "sus4"},
      {b({0, 7}), "5"},            {b({0, 4, 7, 10}), "7"},     {b({0, 4, 7, 11}), "M7"},
      {b({0, 3, 7, 10}), "m7"},    {b({0, 3, 6, 10}), "ø"},     {b({0, 3, 6, 9}), "°7"},
      {b({0, 3, 7, 11}), "mM7"},   {b({0, 4, 8, 11}), "+M7"},   {b({0, 4, 8, 10}), "+7"},
      {b({0, 2, 4, 7}), "add9"},   {b({0, 2, 4, 7, 11}), "M9"}, {b({0, 2, 3, 7, 10}), "m9"},
      {b({0, 2, 4, 7, 10}), "9"},  {b({0, 1, 3, 7, 10}), "m7b9"}, {b({0, 1, 4, 7, 10}), "7b9"},
      {b({0, 2, 3, 7, 11}), "mM9"}, {b({0, 2, 3, 6, 10}), "ø9"}, {b({0, 1, 3, 6, 10}), "øb9"},
      {b({0, 1, 4, 7, 11}), "M7b9"}, {b({0, 2, 5, 7}), "sus"},
  };
  const char* name = kNoteNames[mod12(root)];
  for (const Q& q : kQ)
    if (q.bits == set) {
      std::snprintf(out, static_cast<size_t>(outSize), "%s%s", name, q.suffix);
      return;
    }
  std::snprintf(out, static_cast<size_t>(outSize), "%s·%d", name, count);
}

}  // namespace og
