// The order in which the synthesis modes are shown: MODE's left / right and
// knob, the filter of the patch list, the lists of the Web Editor (which gets
// it from the server) and docs/parameters.md. This is the only place it is
// written.
//
// Only for showing. Patches, cards and settings store the numbers of SynthMode,
// and RANDOM, Chaos, MORPH and MIDI work with those; none of them looks here,
// so this table can be reordered freely.
#pragma once

#include <array>

#include "core/types.h"

namespace og {

inline constexpr std::array<SynthMode, kSynthModeCount> kModeOrder = {
    SynthMode::VA,       SynthMode::FM,       SynthMode::Wavetable, SynthMode::Additive, SynthMode::Vector,
    SynthMode::West,     SynthMode::Modal,    SynthMode::Grand,     SynthMode::Voice,    SynthMode::Vocoder,
    SynthMode::Sampler,  SynthMode::Tape,     SynthMode::Granular,  SynthMode::ImageSynth,
};

// Every mode once: a mode added to SynthMode and forgotten here stops the build
// (the array's empty places are VA, which is then there twice).
constexpr bool modeOrderComplete() {
  for (int m = 0; m < kSynthModeCount; ++m) {
    int n = 0;
    for (int i = 0; i < kSynthModeCount; ++i) n += static_cast<int>(kModeOrder[static_cast<size_t>(i)]) == m ? 1 : 0;
    if (n != 1) return false;
  }
  return true;
}
static_assert(modeOrderComplete(), "kModeOrder must hold every SynthMode once: add the new mode where it is to be shown");

// The place of a mode in the order (0 ..); kSynthModeCount for a number that is no mode.
constexpr int modePlace(SynthMode m) {
  for (int i = 0; i < kSynthModeCount; ++i)
    if (kModeOrder[static_cast<size_t>(i)] == m) return i;
  return kSynthModeCount;
}

}  // namespace og
