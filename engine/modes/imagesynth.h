// Image Synth pitch and level helpers shared with the spectrogram export
// (SPEC 6.8, 11.2), so an exported picture uses exactly the rows Image Synth
// plays.
#pragma once

#include <cmath>

namespace og {

inline constexpr int kImageSynthRowCounts[4] = {32, 64, 96, 128};

// The pitch settings of Image Synth (same meaning as its parameters).
struct ImageSynthPitch {
  int rows = 64;          // 32 / 64 / 96 / 128
  int mapping = 0;        // 0 continuous, 1 semitone, 2 scale
  int scale = 1;          // scale number (mapping = scale)
  float lowHz = 55.0f;    // continuous
  float highHz = 7040.0f;
  float lowNote = 36.0f;  // semitone / scale: bottom row
  float spread = 1.0f;
};

// Frequency (Hz, at the base key) of row b counted from the bottom (0 = lowest).
double imageSynthRowFrequency(const ImageSynthPitch& p, int b);

// Level of one row at full brightness: a column with every row lit has an
// RMS of about 1 (random phases).
inline float imageSynthRowNorm(int rows) { return 1.4f / std::sqrt(static_cast<float>(rows)); }

}  // namespace og
