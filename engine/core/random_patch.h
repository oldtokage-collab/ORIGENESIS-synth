// Musical random patch generator (v0.99.28).
//
// Generates self-contained patches (and single-channel layers) using only
// material-free synthesis modes (VA, FM, Wavetable built-in tables, Additive,
// Vector, West, Modal, Voice) and built-in shared waves. Runs strictly off the
// audio thread (UI thread or offline tools).
#pragma once

#include <cstdint>

#include "core/patch.h"

namespace og {

enum class RandomArchetype : uint8_t {
  Pluck = 0,
  Lead = 1,
  Pad = 2,
  Bass = 3,
};

inline constexpr int kRandomArchetypeCount = 4;

const char* randomArchetypeName(RandomArchetype a);

// True if SynthMode works without external files or live microphone input.
bool isRandomizableMode(SynthMode m);

struct RandomPatchResult {
  Patch patch;
  RandomArchetype archetype = RandomArchetype::Lead;
  int activeChannels = 1;
};

// Generate a complete musical random patch from `seed`. `serial` (1..99, 0 =
// derived from seed) is appended to the patch name ("Rand Pluck #01", ...).
RandomPatchResult makeRandomPatch(uint32_t seed, int serial = 0);

struct RandomChannelResult {
  bool ok = false;
  SynthMode mode = SynthMode::VA;
  int modAdded = 0;
};

// Randomize only one channel (`channel` in 0..2) in `p`: enables the channel,
// sets its synthesis mode (keeping the current mode when `keepMode` is true and
// the channel is already enabled with a material-free mode), randomizes mode
// params, processing slots, amp envelope/level/pan, and replaces only matrix
// routes targeting `channel`. Other channels and master FX stay untouched.
// A GRAND channel with `keepMode`: only the seven knobs move, mildly.
RandomChannelResult randomizeChannel(Patch& p, int channel, bool keepMode, uint32_t seed);

}  // namespace og
