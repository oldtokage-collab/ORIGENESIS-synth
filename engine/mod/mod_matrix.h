// Modulation matrix (SPEC 7.3): 16 slots of source x amount (x via) -> dest.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "config.h"
#include "mod/mod_types.h"

namespace og {

struct ModSlot;

// Source values for one voice at one control update.
struct ModSourceValues {
  std::array<float, kModSourceCount> v{};
  const float* cc = nullptr;  // 128 CC values 0..1 (shared, engine-wide)

  float get(ModSource s, uint8_t ccNumber) const;
};

// Accumulated destination values (amount units, before scaling).
struct ModDestValues {
  std::array<float, kModDestCount> v{};
  void clear() { v.fill(0.0f); }
  float operator[](ModDest d) const { return v[static_cast<size_t>(d)]; }
};

// Pre-analysed matrix: the list of slots that can have an effect, and the
// free envelopes they need. Built off the audio thread.
struct ModMatrixPlan {
  std::array<uint8_t, config::kNumModSlots> active{};
  int numActive = 0;
  uint32_t usedEnvMask = 0;  // bit i = free envelope i is referenced
  uint32_t usedLfoMask = 0;

  void build(const std::array<ModSlot, config::kNumModSlots>& slots);
};

// Evaluate the active slots into `out` (cleared first).
void evaluateModMatrix(const std::array<ModSlot, config::kNumModSlots>& slots,
                       const ModMatrixPlan& plan, const ModSourceValues& src, ModDestValues& out);

}  // namespace og
