// GLITCH Chaos (SPEC 10.3): for the length of an event, a few sound
// parameters jump to random values and return at once when it ends.
//
// The pool comes from the modes of the enabled channels (SPEC 10.3 table);
// every item has a tier: Chaos = Ratio uses tier 1, Timbre tiers 1-2, Wild
// all tiers (MORPHASE names). The new values are chosen once at the start of
// the event from the patch values (MORPHASE REF_GLITCH 5); the voices apply
// them as the base value of the parameter (modulation stays on top) at
// their control updates. Nothing that is not in the pool is touched (voice
// count, glide, envelopes, matrix, FX).
#pragma once

#include <array>
#include <cstdint>

#include "config.h"
#include "perform/perform_types.h"

namespace og {

struct Patch;

struct ChaosOverride {
  int8_t channel = 0;
  int8_t slot = -1;    // -1 = mode parameter, 0..1 = processing slot
  int16_t param = 0;   // index in the mode / slot layout
  float value = 0.0f;
};

struct ChaosState {
  static constexpr int kMax = 4;
  int64_t start = -1, end = -1;  // absolute samples, [start, end)
  int count = 0;
  std::array<ChaosOverride, kMax> items{};
  bool activeAt(int64_t t) const { return count > 0 && t >= start && t < end; }
  void clear() {
    start = end = -1;
    count = 0;
  }
};

enum class ChaosKind : uint8_t {
  Mul,   // value x 2^(u x A x octaves)
  Lin,   // value + u x A x (max - min) / 2
  Up,    // value + r x A x (max - value) (upwards only)
  Enum,  // a different enum value, uniformly
};

// One pool entry of a mode (by parameter key).
struct ChaosPoolItem {
  const char* key;
  int tier;          // 1..3
  ChaosKind kind;
  float octaves;     // Mul only
  bool filterCutoff; // true: the "cutoff" of the channel's Filter slots
};

// Pool of a synthesis mode (SPEC 10.3 table). Returns the number of items.
int chaosPool(int mode, const ChaosPoolItem** items);

// Choose the overrides of one event: 1 + floor(A x 3) distinct items from the
// pool of the enabled channels (at most the pool size). `amount` 0..100.
// The time window is set by the caller.
void buildChaos(const Patch& patch, GlitchChaos level, int amount, uint32_t& rng, ChaosState& out);

}  // namespace og
