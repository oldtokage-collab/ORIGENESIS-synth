// Offline rendering of one note of a synthesis mode, without the engine
// (off the audio thread; allocates). Used to export Image Synth images as
// samples (SPEC 6.8 "書き出し") so Sampler / Tape / Granular can play them.
#pragma once

#include "core/resources.h"
#include "core/types.h"
#include "modes/mode.h"

namespace og {

// Renders `seconds` of `mode` at `pitch` (semitones) with the given live
// parameters (layout order). The output is stereo if the mode is stereo.
bool renderModeNote(SynthMode mode, const float* params, const PatchResources& res, double pitch,
                    double seconds, double sampleRate, AudioData& out);

}  // namespace og
