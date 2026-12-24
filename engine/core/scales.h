// Scales (SPEC 10.5, SPEC 19 decision 18) shared by Image Synth's pitch
// mapping and, later, scale lock / chord mode.
//
// The list is stored by number (registration order): APPEND ONLY, never
// reorder. Numbers 0..48 are the MORPHASE list (same numbers, categories,
// names and abbreviations; scales with the same notes are kept under both
// names), 49..56 were added in v0.5, 57 comes from the v0.4 provisional list.
//
// Selection is two-level, "category -> scale": categories are listed in
// order of first appearance, scales inside a category in registration order.
#pragma once

#include <cstdint>

namespace og {

struct Scale {
  const char* name;  // full name (also the name stored in patches)
  const char* abbr;  // short name for the screen (<= 10 characters)
  int category;      // index into the category list
  int count;         // notes per octave
  int8_t steps[12];  // semitones from the root
};

inline constexpr int kScaleCount = 58;
const Scale& scaleAt(int index);  // index clamped to the list
// Full names in list order (constant-initialized, usable in parameter tables).
extern const char* const kScaleNames[kScaleCount];

// Semitone offset of scale degree `degree` (0 = root, may exceed one octave
// or be negative).
int scaleDegreeOffset(int index, int degree);

// Categories.
int scaleCategoryCount();
const char* scaleCategoryName(int category);  // "" if out of range
// Scales of a category in registration order; returns the number written
// (at most `max`).
int scalesInCategory(int category, int* out, int max);
// Position of a scale inside its category (0-based), -1 if out of range.
int scalePositionInCategory(int index);

// Old (v0.4 provisional) or abbreviated names -> scale number, -1 if unknown.
// Used when reading patches.
int scaleFromAlias(const char* name);

}  // namespace og
