// Offset of the read position of a sample player (Sampler / Tape "position",
// a GLITCH Chaos target, SPEC 10.3). Small changes (modulation) are ramped
// over the control period; jumps are crossfaded over kXfade samples so they
// do not click. Trivially copyable (lives in the mode state).
#pragma once

#include <cmath>

namespace og {

struct PlayOffset {
  static constexpr int kXfade = 64;
  double cur = 0.0;   // offset in frames (level 0)
  double dcur = 0.0;  // per-sample ramp
  double prev = 0.0;  // offset faded out during a crossfade
  int xf = 0;         // samples left of the crossfade

  void control(double target, int period, bool fresh) {
    if (fresh) {
      cur = target;
      dcur = 0.0;
      xf = 0;
      return;
    }
    const double d = target - cur;
    if (std::fabs(d) <= 2.0 * period) {
      dcur = d / period;
    } else {
      prev = cur;
      cur = target;
      dcur = 0.0;
      xf = kXfade;
    }
  }
  // Weight of `cur` for this sample (1 outside a crossfade); call step() after.
  float weight() const { return xf > 0 ? 1.0f - static_cast<float>(xf) / kXfade : 1.0f; }
  void step() {
    cur += dcur;
    if (xf > 0) --xf;
  }
};

// x wrapped into [s, e).
inline double wrapInRange(double x, double s, double e) {
  const double len = e - s;
  if (len <= 0.0) return s;
  double r = std::fmod(x - s, len);
  if (r < 0.0) r += len;
  return s + r;
}

}  // namespace og
