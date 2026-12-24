// Built-in STEP arpeggiator presets (v0.99.28).
// 16 musical patterns spanning Basslines, Arpeggios, Rhythm/Chords, and
// Polyrhythm/Ambient, showcasing length, wrap, octave, velocity, gate, TIE, and PROB.
#pragma once

#include "perform/perform_types.h"

namespace og {

inline constexpr int kStepPresetCount = 16;

// Human-readable name of preset `index` (0..kStepPresetCount-1).
const char* stepPresetName(int index);

// Returns a copy of preset `index` (clamped to valid range).
StepPattern stepPreset(int index);

// v0.99.30 (audit R14): nothing in it: the default steps (a new slot, CLEAR;
// any length and wrap) or only rests.
bool isEmptyStepPattern(const StepPattern& p);
// One of the presets just as it is.
bool isStepPreset(const StepPattern& p);

}  // namespace og
