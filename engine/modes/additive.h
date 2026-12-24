// Additive partials for the screen (v0.90, UI_SPEC 7.2: the partial bar
// graph). The DSP is in additive.cpp.
#pragma once

namespace og {

inline constexpr int kAdditiveMaxPartials = 64;

// Amplitudes of partials 1..n (n = the patch's partial count, returned) for
// `params` (the Additive layout) at morph `morph` 0..1: spectra A and B
// blended, then the global tilt and odd / even balance. `out` holds
// kAdditiveMaxPartials values; the loudest is 1.
int additivePartials(const float* params, float morph, float* out);

}  // namespace og
