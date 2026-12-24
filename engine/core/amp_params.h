// The AMP page's values (v0.91, UI_SPEC 7.6): a channel's level, pan,
// transpose, fine tune, the amp envelope's velocity sensitivity and pan, and
// the patch-wide master ADSR (SPEC 5.1, 5.4, 7.1).
//
// They are fields of the patch (ChannelPatch, AmpPatch, MasterAdsr), not a
// mode's parameters; this table gives them one description (range, default,
// label, unit) for the screen and one setter for the UI's copy of the patch
// and the engine (EventType::AmpSet). The index is never stored in a patch,
// but it travels in events: append only.
#pragma once

#include "core/params.h"

namespace og {

struct Patch;

enum class AmpParam : uint8_t {
  Level,      // channel level 0..1
  Pan,        // channel pan -1..1
  VelSens,    // amp envelope: velocity sensitivity 0..1
  AmpPan,     // amp: pan added to the channel's -1..1
  Transpose,  // semitones -48..48
  Fine,       // cents -100..100
  AdsrA,      // master ADSR (the whole patch): attack time x 0..16
  AdsrD,      //   decay time x 0..16
  AdsrS,      //   sustain level x 0..4
  AdsrR,      //   release time x 0..16
  kCount
};
inline constexpr int kAmpParamCount = static_cast<int>(AmpParam::kCount);

const ParamLayout& ampLayout();
// Value of AMP parameter `i` of channel `ch` (the master ADSR: the patch's).
float ampParam(const Patch& p, int ch, int i);
// Clamped to the range; false if `ch` / `i` is out of range.
bool setAmpParam(Patch& p, int ch, int i, float v);

// v0.99.13: per-channel key / velocity split and fixed pitch (EventType::ChanSplitSet).
// Append only.
enum class SplitParam : uint8_t {
  KeyTrack,   // bool 0..1 (default 1 = on)
  FixedNote,  // int 0..127 (default 60 = C4)
  KeyLow,     // int 0..127 (default 0)
  KeyHigh,    // int 0..127 (default 127)
  KeyFadeLo,  // int 0..24 (default 0)
  KeyFadeHi,  // int 0..24 (default 0)
  VelLow,     // int 1..127 (default 1)
  VelHigh,    // int 1..127 (default 127)
  VelFadeLo,  // int 0..64 (default 0)
  VelFadeHi,  // int 0..64 (default 0)
  kCount
};
inline constexpr int kSplitParamCount = static_cast<int>(SplitParam::kCount);

const ParamLayout& splitLayout();
float splitParam(const Patch& p, int ch, int i);
bool setSplitParam(Patch& p, int ch, int i, float v);

}  // namespace og
