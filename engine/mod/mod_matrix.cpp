#include "mod/mod_matrix.h"

#include "core/patch.h"

namespace og {

float ModSourceValues::get(ModSource s, uint8_t ccNumber) const {
  if (s == ModSource::MidiCC) return cc ? cc[ccNumber & 127] : 0.0f;
  const int i = static_cast<int>(s);
  return isValidModSource(i) ? v[static_cast<size_t>(i)] : 0.0f;
}

void ModMatrixPlan::build(const std::array<ModSlot, config::kNumModSlots>& slots) {
  numActive = 0;
  usedEnvMask = 0;
  usedLfoMask = 0;
  auto mark = [this](ModSource s) {
    const int e = modSourceEnvIndex(s);
    if (e >= 0) usedEnvMask |= 1u << e;
    const int l = modSourceLfoIndex(s);
    if (l >= 0) usedLfoMask |= 1u << l;
  };
  for (int i = 0; i < config::kNumModSlots; ++i) {
    const ModSlot& m = slots[i];
    if (m.source == ModSource::None || m.dest == ModDest::None || m.amount == 0.0f) continue;
    if (!isValidModSource(static_cast<int>(m.source)) ||
        !isValidModSource(static_cast<int>(m.via)) || !isValidModDest(static_cast<int>(m.dest))) {
      continue;
    }
    active[numActive++] = static_cast<uint8_t>(i);
    mark(m.source);
    mark(m.via);
  }
}

void evaluateModMatrix(const std::array<ModSlot, config::kNumModSlots>& slots,
                       const ModMatrixPlan& plan, const ModSourceValues& src, ModDestValues& out) {
  out.clear();
  for (int k = 0; k < plan.numActive; ++k) {
    const ModSlot& m = slots[plan.active[k]];
    float x = src.get(m.source, m.sourceCc) * m.amount;
    if (m.via != ModSource::None) x *= src.get(m.via, m.viaCc);
    out.v[static_cast<size_t>(m.dest)] += x;
  }
}

}  // namespace og
