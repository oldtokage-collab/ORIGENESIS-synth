// Built-in STEP arpeggiator presets (v0.99.28).
#include "perform/step_presets.h"

#include <algorithm>
#include <initializer_list>

namespace og {
namespace {

struct S {
  int note = 0;
  int oct = 0;
  int vel = 100;
  int gate = 80;
  bool tie = false;
  int prob = 100;
};

constexpr S R(int gate = 80) { return S{0, 0, 100, gate, false, 100}; }
constexpr S N(int note, int oct = 0, int vel = 100, int gate = 80, bool tie = false, int prob = 100) {
  return S{note, oct, vel, gate, tie, prob};
}

StepPattern makePat(int len, ChordWrap wrap, std::initializer_list<S> list) {
  StepPattern p;
  p.length = len;
  p.wrap = wrap;
  int i = 0;
  for (const S& s : list) {
    if (i >= kStepCount) break;
    p.steps[static_cast<size_t>(i++)] = ArpStep{s.note, s.oct, s.vel, s.gate, s.tie, s.prob};
  }
  for (; i < kStepCount; ++i) {
    p.steps[static_cast<size_t>(i)] = ArpStep{0, 0, 100, 80, false, 100};
  }
  sanitize(p);
  return p;
}

const char* const kPresetNames[kStepPresetCount] = {
    "Octave Pump",
    "Acid Slide",
    "Synco Funk",
    "Sub Pulse",
    "Classic Up",
    "Rolling Wave",
    "Synthwave 16",
    "Shimmer Cascade",
    "House Chords",
    "Trance Gate",
    "Offbeat Skank",
    "Broken Beat",
    "Poly 5",
    "Poly 7",
    "Euclid 12",
    "Drift Ambient",
};

}  // namespace

const char* stepPresetName(int index) {
  return kPresetNames[std::clamp(index, 0, kStepPresetCount - 1)];
}

StepPattern stepPreset(int index) {
  switch (std::clamp(index, 0, kStepPresetCount - 1)) {
    // --- Basslines ---
    case 0:  // Octave Pump
      return makePat(16, ChordWrap::Wrap, {
          N(1, 0, 118, 65), N(1, 1, 86, 55), N(1, 0, 108, 65), N(1, 1, 82, 55),
          N(1, 0, 116, 65), N(1, 1, 86, 55), R(),              N(1, 1, 96, 60),
          N(1, 0, 118, 65), N(1, 1, 86, 55), N(1, 0, 108, 65), N(1, 1, 82, 55),
          N(1, 0, 116, 65), N(1, 1, 86, 55), N(2, 0, 112, 65), N(1, 1, 90, 55),
      });
    case 1:  // Acid Slide (renamed from Acid 303)
      return makePat(16, ChordWrap::Octave, {
          N(1, 0, 125, 80, true),  N(1, 1, 110, 50), R(),               N(1, 0, 95, 45),
          N(2, 0, 122, 80, true),  N(1, 0, 90, 50),  R(),               N(3, 0, 115, 50),
          N(1, 0, 120, 55),        R(),              N(1, -1, 105, 80, true), N(1, 0, 100, 55),
          N(2, 0, 124, 50),        R(),              N(1, 1, 115, 50, false, 75), N(1, 0, 92, 45),
      });
    case 2:  // Synco Funk
      return makePat(16, ChordWrap::Wrap, {
          N(1, 0, 120, 80, true),  R(),              N(1, 0, 98, 55),  N(2, 0, 110, 60),
          R(),                     N(1, 0, 55, 45, false, 70), N(3, 0, 112, 60), R(),
          N(1, 0, 118, 65),        R(),              N(1, 1, 105, 55), R(),
          N(2, 0, 115, 80, true),  N(1, 0, 92, 55),  R(),              N(3, 0, 88, 50, false, 75),
      });
    case 3:  // Sub Pulse
      return makePat(8, ChordWrap::Wrap, {
          N(1, 0, 120, 90, true), N(1, 0, 100, 75), R(), N(1, 0, 108, 65),
          R(),                    N(2, 0, 115, 90, true), N(2, 0, 95, 75), R(),
      });

    // --- Arpeggios ---
    case 4:  // Classic Up
      return makePat(8, ChordWrap::Octave, {
          N(1, 0, 112, 75), N(2, 0, 94, 75), N(3, 0, 100, 75), N(4, 0, 88, 75),
          N(1, 1, 110, 75), N(2, 1, 92, 75), N(3, 1, 98, 75),  N(4, 1, 86, 75),
      });
    case 5:  // Rolling Wave
      return makePat(16, ChordWrap::Octave, {
          N(1, 0, 114, 85), N(2, 0, 92, 85), N(3, 0, 100, 85), N(2, 0, 88, 85),
          N(4, 0, 110, 85), N(3, 0, 94, 85), N(2, 0, 90, 85),  N(3, 0, 96, 85),
          N(1, 1, 116, 85), N(3, 0, 94, 85), N(4, 0, 104, 85), N(3, 0, 92, 85),
          N(2, 0, 108, 85), N(3, 0, 94, 85), N(2, 0, 88, 85),  N(1, 0, 90, 85),
      });
    case 6:  // Synthwave 16
      return makePat(16, ChordWrap::Octave, {
          N(1, 0, 118, 70), N(3, 0, 92, 70), N(2, 0, 102, 70), N(4, 0, 88, 70),
          N(1, 0, 114, 70), N(3, 0, 90, 70), N(2, 0, 100, 70), N(1, 1, 106, 75),
          N(1, 0, 118, 70), N(3, 0, 92, 70), N(2, 0, 102, 70), N(4, 0, 88, 70),
          N(2, 0, 112, 70), N(3, 0, 96, 70), N(4, 0, 104, 70), N(3, 0, 90, 70, false, 80),
      });
    case 7:  // Shimmer Cascade
      return makePat(16, ChordWrap::Octave, {
          N(1, 0, 108, 110), N(3, 0, 94, 110), N(1, 1, 102, 110), N(2, 1, 86, 110, false, 80),
          N(4, 0, 104, 110), N(2, 0, 90, 110), N(3, 1, 96, 110, false, 70), N(1, 1, 88, 110),
          N(2, 0, 106, 110), N(4, 0, 92, 110), N(1, 1, 100, 110), N(3, 1, 84, 110, false, 75),
          N(3, 0, 102, 110), N(1, 0, 92, 110), N(2, 1, 90, 110),  R(),
      });

    // --- Rhythm / Chords & Stabs ---
    case 8:  // House Chords
      return makePat(16, ChordWrap::Wrap, {
          N(1, 0, 120, 60), R(),              R(),               N(2, 0, 114, 60),
          R(),              R(),              N(3, 0, 118, 80, true), N(3, 0, 96, 55),
          R(),              R(),              N(2, 0, 112, 60),  R(),
          R(),              N(4, 0, 108, 60, false, 80), R(),    N(1, 0, 86, 50, false, 65),
      });
    case 9:  // Trance Gate
      return makePat(16, ChordWrap::Wrap, {
          N(1, 0, 118, 45), N(1, 0, 82, 45), R(),               N(2, 0, 106, 45),
          N(1, 0, 116, 45), R(),             N(3, 0, 104, 45),  N(1, 0, 84, 45),
          N(1, 0, 118, 45), N(2, 0, 88, 45), R(),               N(1, 0, 102, 45),
          N(3, 0, 114, 45), N(1, 0, 86, 45), R(),               N(2, 0, 96, 45),
      });
    case 10:  // Offbeat Skank
      return makePat(8, ChordWrap::Wrap, {
          R(), R(), N(2, 0, 115, 40), R(),
          R(), N(1, 0, 68, 40, false, 55), N(3, 0, 112, 40), R(),
      });
    case 11:  // Broken Beat
      return makePat(16, ChordWrap::Octave, {
          N(1, 0, 120, 60), R(),              N(2, 0, 96, 55, false, 80), R(),
          R(),              N(3, 0, 114, 65), R(),               N(1, 0, 104, 55),
          R(),              N(4, 0, 98, 55, false, 70), R(),     N(2, 0, 112, 80, true),
          R(),              N(1, 0, 106, 60), N(3, 0, 90, 50, false, 75), R(),
      });

    // --- Polyrhythm / Ambient ---
    case 12:  // Poly 5
      return makePat(5, ChordWrap::Octave, {
          N(1, 0, 116, 75), N(3, 0, 96, 75), N(2, 0, 104, 75), N(4, 0, 92, 75), N(1, 1, 108, 75),
      });
    case 13:  // Poly 7
      return makePat(7, ChordWrap::Octave, {
          N(1, 0, 116, 75), N(2, 0, 94, 75), R(), N(3, 0, 106, 75),
          N(1, 1, 102, 80), N(2, 0, 84, 70, false, 75), N(4, 0, 96, 75),
      });
    case 14:  // Euclid 12
      return makePat(12, ChordWrap::Octave, {
          N(1, 0, 118, 75), R(),              N(2, 0, 98, 75),  N(3, 0, 106, 75),
          R(),              N(1, 1, 112, 75), N(2, 0, 92, 75),  R(),
          N(4, 0, 110, 75), N(1, 0, 96, 75),  R(),              N(3, 0, 90, 70, false, 80),
      });
    default:  // 15: Drift Ambient
      return makePat(16, ChordWrap::Octave, {
          N(1, 0, 98, 95, true),        R(95), R(95), N(3, 0, 88, 95, true, 80),
          R(95),                        R(95), N(2, 0, 84, 95, false, 65), R(95),
          N(4, 0, 92, 95, true, 75),    R(95), R(95), N(1, 1, 82, 95, false, 60),
          R(95),                        N(2, 0, 86, 95, true, 70), R(95), R(95),
      });
  }
}

bool isEmptyStepPattern(const StepPattern& p) {
  const StepPattern none;
  return std::equal(p.steps.begin(), p.steps.end(), none.steps.begin(), sameStep) ||
         std::all_of(p.steps.begin(), p.steps.end(), [](const ArpStep& s) { return s.note == 0; });
}

bool isStepPreset(const StepPattern& p) {
  for (int i = 0; i < kStepPresetCount; ++i)
    if (samePattern(p, stepPreset(i))) return true;
  return false;
}

}  // namespace og
