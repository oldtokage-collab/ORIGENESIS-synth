// Mode registry: one entry per SynthMode, in enum order.
//
// To add a mode, implement it in its own file (see docs/adding_a_mode.md),
// declare its ModeOps below and add its table entry. Keep one line
// per mode so parallel work on different modes does not conflict.
#include "modes/mode.h"

namespace og {

extern const ModeOps kVaModeOps;
extern const ModeOps kFmModeOps;
extern const ModeOps kWavetableModeOps;
extern const ModeOps kGranularModeOps;
extern const ModeOps kSamplerModeOps;
extern const ModeOps kTapeModeOps;
extern const ModeOps kAdditiveModeOps;
extern const ModeOps kImageSynthModeOps;
extern const ModeOps kVoiceModeOps;
extern const ModeOps kVectorModeOps;
extern const ModeOps kWestModeOps;
extern const ModeOps kModalModeOps;
extern const ModeOps kVocoderModeOps;
extern const ModeOps kGrandModeOps;

namespace {

// Function-local static: safe from static-initialization order problems.
// initDspTables() calls modeOps() once off the audio thread, so the audio
// thread only ever sees an initialized table.
const ModeOps* table() {
  static const ModeOps kModes[kSynthModeCount] = {
    kVaModeOps,                                   // 0 VA          (v0.2)
    kFmModeOps,                                   // 1 FM          (v0.2)
    kWavetableModeOps,                            // 2 Wavetable   (v0.3)
    kAdditiveModeOps,                             // 3 Additive    (v0.4)
    kGranularModeOps,                             // 4 Granular    (v0.3)
    kSamplerModeOps,                              // 5 Sampler     (v0.3)
    kTapeModeOps,                                 // 6 Tape        (v0.3)
    kImageSynthModeOps,                           // 7 Image Synth (v0.4)
    kVoiceModeOps,                                // 8 VOICE       (v0.79)
    kVectorModeOps,                               // 9 VECTOR      (v0.96.1)
    kWestModeOps,                                 // 10 WEST       (v0.96.2)
    kModalModeOps,                                // 11 MODAL      (v0.96.3)
    kVocoderModeOps,                              // 12 VOCODER    (v0.96.4)
    kGrandModeOps,                                // 13 GRAND
  };
  return kModes;
}

}  // namespace

const SampleZone* PatchResources::findZone(int group, int key, int velocity) const {
  const SampleZone* best = nullptr;
  int bestDist = 1000;
  bool bestInRange = false;
  for (const SampleZone& z : samples) {
    if (!z.data || z.group != group) continue;
    if (velocity < z.lowVel || velocity > z.highVel) continue;
    const bool inRange = key >= z.lowKey && key <= z.highKey;
    const int dist = key > z.root ? key - z.root : z.root - key;
    if ((inRange && !bestInRange) || (inRange == bestInRange && dist < bestDist)) {
      best = &z;
      bestDist = dist;
      bestInRange = inRange;
    }
  }
  return best;
}

const ModeOps& modeOps(SynthMode m) {
  const int i = static_cast<int>(m);
  return isValidSynthMode(i) ? table()[i] : table()[0];
}

}  // namespace og
