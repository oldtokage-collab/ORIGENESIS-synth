#include "core/dsp_util.h"

#include <atomic>

#include "core/types.h"

namespace og {

float gSineTable[kSineTableSize + 1];
float gModeTrimGain[16] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
static_assert(kSynthModeCount <= 16, "gModeTrimGain is too small");

void initDspTables() {
  static std::atomic<bool> done{false};
  if (done.load(std::memory_order_acquire)) return;
  for (int i = 0; i <= kSineTableSize; ++i) {
    gSineTable[i] = static_cast<float>(std::sin(kTwoPi * i / kSineTableSize));
  }
  for (int m = 0; m < kSynthModeCount; ++m) gModeTrimGain[m] = dbToGain(kModeTrimDb[m]);
  done.store(true, std::memory_order_release);
}

}  // namespace og
