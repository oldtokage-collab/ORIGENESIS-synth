#include "core/scales.h"

#include <cctype>
#include <cstring>

namespace og {
namespace {
// Category names, in order of first appearance in the scale list.
const char* const kCategories[] = {
    "Chromatic",
    "Classical",
    "Symmetrical",
    "Pentatonic",
    "Japan",
    "China",
    "India",
    "Middle East",
    "Europe",
    "Jazz",
    "Other",
    "Indonesia",
};
constexpr int kCategoryCount = static_cast<int>(sizeof(kCategories) / sizeof(kCategories[0]));

// Registration order = stored number. 0..48: MORPHASE (devdocs/reference/
// MORPHASE_SCALES.md, same numbers, categories, names and abbreviations);
// 49..56: added in v0.5 (SPEC 19 decision 18); 57: from the v0.4 provisional
// list (no other scale has its notes). APPEND ONLY.
const Scale kScales[kScaleCount] = {
    {"Chromatic", "Chromatic", 0, 12, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}},  // 0
    {"Major", "Major", 1, 7, {0, 2, 4, 5, 7, 9, 11}},  // 1
    {"Natural Minor", "Minor", 1, 7, {0, 2, 3, 5, 7, 8, 10}},  // 2
    {"Dorian", "Dorian", 1, 7, {0, 2, 3, 5, 7, 9, 10}},  // 3
    {"Phrygian", "Phrygian", 1, 7, {0, 1, 3, 5, 7, 8, 10}},  // 4
    {"Lydian", "Lydian", 1, 7, {0, 2, 4, 6, 7, 9, 11}},  // 5
    {"Mixolydian", "Mixolydian", 1, 7, {0, 2, 4, 5, 7, 9, 10}},  // 6
    {"Locrian", "Locrian", 1, 7, {0, 1, 3, 5, 6, 8, 10}},  // 7
    {"Harmonic Minor", "HarmMinor", 1, 7, {0, 2, 3, 5, 7, 8, 11}},  // 8
    {"Melodic Minor", "MelMinor", 1, 7, {0, 2, 3, 5, 7, 9, 11}},  // 9
    {"Whole Tone", "WholeTone", 2, 6, {0, 2, 4, 6, 8, 10}},  // 10
    {"Diminished (W-H)", "Dim W-H", 2, 8, {0, 2, 3, 5, 6, 8, 9, 11}},  // 11
    {"Diminished (H-W)", "Dim H-W", 2, 8, {0, 1, 3, 4, 6, 7, 9, 10}},  // 12
    {"Augmented", "Augmented", 2, 6, {0, 3, 4, 7, 8, 11}},  // 13
    {"Major Pentatonic", "MajPenta", 3, 5, {0, 2, 4, 7, 9}},  // 14
    {"Minor Pentatonic", "MinPenta", 3, 5, {0, 3, 5, 7, 10}},  // 15
    {"Blues", "Blues", 3, 6, {0, 3, 5, 6, 7, 10}},  // 16
    {"Egyptian (Sus)", "Egyptian", 3, 5, {0, 2, 5, 7, 10}},  // 17
    {"Hirajoshi", "Hirajoshi", 4, 5, {0, 2, 3, 7, 8}},  // 18
    {"In Sen", "In Sen", 4, 5, {0, 1, 5, 7, 10}},  // 19
    {"Iwato", "Iwato", 4, 5, {0, 1, 5, 6, 10}},  // 20
    {"Kumoi", "Kumoi", 4, 5, {0, 2, 3, 7, 9}},  // 21
    {"Yo Scale", "Yo", 4, 5, {0, 2, 5, 7, 9}},  // 22
    {"Ryukyu (Okinawa)", "Ryukyu", 4, 5, {0, 4, 5, 7, 11}},  // 23
    {"Shang Mode", "Shang", 5, 5, {0, 2, 5, 7, 10}},  // 24
    {"Jue Mode", "Jue", 5, 5, {0, 3, 5, 8, 10}},  // 25
    {"Zhi Mode", "Zhi", 5, 5, {0, 2, 5, 7, 9}},  // 26
    {"Bhairav", "Bhairav", 6, 7, {0, 1, 4, 5, 7, 8, 11}},  // 27
    {"Todi", "Todi", 6, 7, {0, 1, 3, 6, 7, 8, 11}},  // 28
    {"Hijaz", "Hijaz", 7, 7, {0, 1, 4, 5, 7, 8, 10}},  // 29
    {"Double Harmonic", "DblHarm", 7, 7, {0, 1, 4, 5, 7, 8, 11}},  // 30
    {"Hungarian Minor", "HungMinor", 8, 7, {0, 2, 3, 6, 7, 8, 11}},  // 31
    {"Neapolitan Minor", "NeapMinor", 8, 7, {0, 1, 3, 5, 7, 8, 11}},  // 32
    {"Harmonic Major", "HarmMajor", 1, 7, {0, 2, 4, 5, 7, 8, 11}},  // 33
    {"Neapolitan Major", "NeapMajor", 1, 7, {0, 1, 3, 5, 7, 9, 11}},  // 34
    {"Lydian Augmented", "LydAug", 1, 7, {0, 2, 4, 6, 8, 9, 11}},  // 35
    {"Lydian Dominant", "LydDom", 1, 7, {0, 2, 4, 6, 7, 9, 10}},  // 36
    {"Messiaen Mode 3", "Messiaen3", 2, 9, {0, 2, 3, 4, 6, 7, 8, 10, 11}},  // 37
    {"Messiaen Mode 6", "Messiaen6", 2, 8, {0, 2, 4, 5, 6, 8, 10, 11}},  // 38
    {"Major b6 Pent.", "MajB6Pent", 3, 5, {0, 2, 4, 7, 8}},  // 39
    {"Pentatonic b5", "PentaB5", 3, 5, {0, 3, 5, 6, 10}},  // 40
    {"Ahir Bhairav", "AhirBhrv", 6, 7, {0, 1, 4, 5, 7, 9, 10}},  // 41
    {"Marva", "Marva", 6, 7, {0, 1, 4, 6, 7, 9, 11}},  // 42
    {"Purvi", "Purvi", 6, 7, {0, 1, 4, 6, 7, 8, 11}},  // 43
    {"Charukeshi", "Charukeshi", 6, 7, {0, 2, 4, 5, 7, 8, 10}},  // 44
    {"Nikriz", "Nikriz", 7, 7, {0, 2, 3, 6, 7, 9, 10}},  // 45
    {"Persian", "Persian", 7, 7, {0, 1, 4, 5, 6, 8, 11}},  // 46
    {"Romanian Minor", "RomMinor", 8, 7, {0, 2, 3, 6, 7, 9, 10}},  // 47
    {"Hungarian Major", "HungMajor", 8, 7, {0, 3, 4, 6, 7, 9, 10}},  // 48
    {"Altered (Super Locrian)", "Altered", 9, 7, {0, 1, 3, 4, 6, 8, 10}},  // 49
    {"Bebop Dominant", "BebopDom", 9, 8, {0, 2, 4, 5, 7, 9, 10, 11}},  // 50
    {"Bebop Major", "BebopMaj", 9, 8, {0, 2, 4, 5, 7, 8, 9, 11}},  // 51
    {"Major Blues", "MajBlues", 3, 6, {0, 2, 3, 4, 7, 9}},  // 52
    {"Spanish 8-Tone", "Spanish8", 8, 8, {0, 1, 3, 4, 5, 6, 8, 10}},  // 53
    {"Enigmatic", "Enigmatic", 8, 7, {0, 1, 4, 6, 8, 10, 11}},  // 54
    {"Prometheus", "Prometheus", 10, 6, {0, 2, 4, 6, 9, 10}},  // 55
    {"Pelog (approx.)", "Pelog", 11, 5, {0, 1, 3, 7, 8}},  // 56
    {"In", "In", 4, 5, {0, 1, 5, 7, 8}},  // 57
};

// Lower-case letters and digits only ("Minor Pentatonic" == "minor_pentatonic").
void normalize(const char* in, char* out, int max) {
  int n = 0;
  for (; *in && n < max - 1; ++in) {
    const unsigned char c = static_cast<unsigned char>(*in);
    if (std::isalnum(c)) out[n++] = static_cast<char>(std::tolower(c));
  }
  out[n] = '\0';
}

}  // namespace

extern const char* const kScaleNames[kScaleCount] = {
    "Chromatic",
    "Major",
    "Natural Minor",
    "Dorian",
    "Phrygian",
    "Lydian",
    "Mixolydian",
    "Locrian",
    "Harmonic Minor",
    "Melodic Minor",
    "Whole Tone",
    "Diminished (W-H)",
    "Diminished (H-W)",
    "Augmented",
    "Major Pentatonic",
    "Minor Pentatonic",
    "Blues",
    "Egyptian (Sus)",
    "Hirajoshi",
    "In Sen",
    "Iwato",
    "Kumoi",
    "Yo Scale",
    "Ryukyu (Okinawa)",
    "Shang Mode",
    "Jue Mode",
    "Zhi Mode",
    "Bhairav",
    "Todi",
    "Hijaz",
    "Double Harmonic",
    "Hungarian Minor",
    "Neapolitan Minor",
    "Harmonic Major",
    "Neapolitan Major",
    "Lydian Augmented",
    "Lydian Dominant",
    "Messiaen Mode 3",
    "Messiaen Mode 6",
    "Major b6 Pent.",
    "Pentatonic b5",
    "Ahir Bhairav",
    "Marva",
    "Purvi",
    "Charukeshi",
    "Nikriz",
    "Persian",
    "Romanian Minor",
    "Hungarian Major",
    "Altered (Super Locrian)",
    "Bebop Dominant",
    "Bebop Major",
    "Major Blues",
    "Spanish 8-Tone",
    "Enigmatic",
    "Prometheus",
    "Pelog (approx.)",
    "In",
};

const Scale& scaleAt(int index) {
  if (index < 0) index = 0;
  if (index >= kScaleCount) index = kScaleCount - 1;
  return kScales[index];
}

int scaleDegreeOffset(int index, int degree) {
  const Scale& s = scaleAt(index);
  int oct = degree / s.count;
  int d = degree % s.count;
  if (d < 0) {
    d += s.count;
    --oct;
  }
  return oct * 12 + s.steps[d];
}

int scaleCategoryCount() { return kCategoryCount; }

const char* scaleCategoryName(int category) {
  return category >= 0 && category < kCategoryCount ? kCategories[category] : "";
}

int scalesInCategory(int category, int* out, int max) {
  int n = 0;
  for (int i = 0; i < kScaleCount && n < max; ++i) {
    if (kScales[i].category == category) out[n++] = i;
  }
  return n;
}

int scalePositionInCategory(int index) {
  if (index < 0 || index >= kScaleCount) return -1;
  int pos = 0;
  for (int i = 0; i < index; ++i) {
    if (kScales[i].category == kScales[index].category) ++pos;
  }
  return pos;
}

int scaleFromAlias(const char* name) {
  char key[48], other[48];
  normalize(name, key, sizeof key);
  if (!key[0]) return -1;
  for (int i = 0; i < kScaleCount; ++i) {
    normalize(kScales[i].name, other, sizeof other);
    if (std::strcmp(key, other) == 0) return i;
  }
  for (int i = 0; i < kScaleCount; ++i) {
    normalize(kScales[i].abbr, other, sizeof other);
    if (std::strcmp(key, other) == 0) return i;
  }
  // v0.4 provisional names that match neither form.
  if (std::strcmp(key, "diminished") == 0) return 11;
  return -1;
}

}  // namespace og
