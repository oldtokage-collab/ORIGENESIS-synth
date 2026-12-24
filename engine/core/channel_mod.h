// Per-channel modulation offsets gathered from the matrix destinations.
// Shared by the voices (per-voice matrix) and the engine (global matrix for
// channel-level slots and the GLITCH probability).
#pragma once

#include <array>

#include "config.h"
#include "core/params.h"
#include "mod/mod_matrix.h"

namespace og {

struct ChannelMod {
  float level = 0.0f;  // added to the channel level (0..1)
  float pan = 0.0f;    // added to the pan (-1..1)
  float pitch = 0.0f;  // semitones
  std::array<float, kModeTargets> mode{};
  std::array<std::array<float, kProcTargets>, config::kNumProcSlots> slot{};
};

void gatherChannelMods(const ModDestValues& mod, std::array<ChannelMod, config::kNumChannels>& out);

}  // namespace og
