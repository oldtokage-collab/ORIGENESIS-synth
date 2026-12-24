// Image develop (SPEC 11.1, v0.76): non-destructive, Lightroom-style edits of
// an image slot. The settings are stored in the patch; the image file is never
// changed. Developing runs off the audio thread on the ImageGrid planes
// (kRows rows, up to kMaxCols columns) and its result reaches the engine by
// pointer, like every other resource (SPEC 4.3). It can be run repeatedly
// (e.g. 30 times per second for future modulation) without reloading the file.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "core/resources.h"

namespace og {

// Direction of sharpening and blur (stored in patches: append only).
enum class DevelopDirection : uint8_t {
  Both = 0,
  Horizontal = 1,  // along the time axis
  Vertical = 2,    // along the frequency axis
};
inline constexpr int kDevelopDirectionCount = 3;
constexpr bool isValidDevelopDirection(int v) { return v >= 0 && v < kDevelopDirectionCount; }

// Point curve point, input / output 0..255 as in Lightroom.
struct CurvePoint {
  float x = 0.0f;
  float y = 0.0f;
};
inline constexpr int kToneCurveMaxPoints = 16;

// Ranges and defaults follow the Lightroom Develop module (SPEC 11.1).
struct DevelopSettings {
  // Basic
  float temp = 0.0f;        // -100..100
  float tint = 0.0f;        // -100..100
  float exposure = 0.0f;    // -5..5 EV
  float contrast = 0.0f;    // -100..100
  float highlights = 0.0f;  // -100..100
  float shadows = 0.0f;     // -100..100
  float whites = 0.0f;      // -100..100
  float blacks = 0.0f;      // -100..100
  float texture = 0.0f;     // -100..100
  float clarity = 0.0f;     // -100..100
  float dehaze = 0.0f;      // -100..100
  float vibrance = 0.0f;    // -100..100
  float saturation = 0.0f;  // -100..100
  // Tone curve (RGB): 2..16 points, sorted by x; default: straight line.
  int curvePoints = 2;
  std::array<CurvePoint, kToneCurveMaxPoints> curve{{{0.0f, 0.0f}, {255.0f, 255.0f}}};
  // Detail
  float sharpenAmount = 0.0f;   // 0..150
  float sharpenRadius = 1.0f;   // 0.5..3
  float sharpenDetail = 25.0f;  // 0..100
  float sharpenMasking = 0.0f;  // 0..100
  DevelopDirection sharpenDirection = DevelopDirection::Both;
  float noiseLuminance = 0.0f;  // 0..100
  float noiseColor = 0.0f;      // 0..100
  // Effects
  float vignetteAmount = 0.0f;     // -100..100
  float vignetteMidpoint = 50.0f;  // 0..100
  float vignetteFeather = 50.0f;   // 0..100
  float grainAmount = 0.0f;        // 0..100
  float grainSize = 25.0f;         // 0..100
  float grainRoughness = 50.0f;    // 0..100
  // Crop and transform
  float cropLeft = 0.0f;  // 0..100 % of the width / height cut from each side
  float cropRight = 0.0f;
  float cropTop = 0.0f;
  float cropBottom = 0.0f;
  bool flipHorizontal = false;  // reverse playback
  bool flipVertical = false;    // pitch inverted
  float blur = 0.0f;            // 0..100 (ORIGENESIS)
  DevelopDirection blurDirection = DevelopDirection::Both;

  bool operator==(const DevelopSettings& o) const;
  bool operator!=(const DevelopSettings& o) const { return !(*this == o); }
};

// Clamps every value to its range, sorts the curve and keeps 2..16 points.
void sanitize(DevelopSettings& d);
// True when the curve maps every input to itself.
bool toneCurveIsIdentity(const DevelopSettings& d);
// True when no setting changes the image. The develop step is then skipped
// and the image is bit-identical to an undeveloped one (SPEC 11.1).
bool isIdentity(const DevelopSettings& d);
// v0.97: the tone curve over 0..1 as the develop step applies it (1025
// entries, 0..1), for drawing it (the IMG screen).
void toneCurveTable(const DevelopSettings& d, std::array<float, 1025>& lut);

// v0.99.4: what the crop / flip step keeps of an undeveloped grid of
// `srcCols` columns: the kept columns x0 .. x1 and rows y0 .. y1 (grid units,
// at least one of each) and the flips. ImageDeveloper::run() uses it; the
// Web PAINT maps the sounding picture back onto the painted one with it.
struct DevelopFrame {
  float x0 = 0.0f, x1 = 0.0f, y0 = 0.0f, y1 = 0.0f;
  bool flipH = false, flipV = false;
  bool cropped = false;
};
DevelopFrame developFrame(const DevelopSettings& d, int srcCols);

// Runs the develop pipeline (SPEC 11.1 order): crop / flip -> white balance
// -> exposure -> tone -> tone curve -> texture / clarity / dehaze ->
// vibrance / saturation -> noise reduction -> sharpening -> blur ->
// vignette -> grain. Keeps its work buffers, so repeated runs on images of
// the same size do not allocate. Off the audio thread only.
class ImageDeveloper {
 public:
  // `source` holds the undeveloped red / green / blue planes; `seed` makes
  // the grain repeatable (same patch, same grain). `out` may not be `source`.
  void run(const ImageGrid& source, const DevelopSettings& d, uint32_t seed, ImageGrid& out);

 private:
  std::array<std::vector<float>, 3> rgb_;
  std::vector<float> luma_, a_, b_, tmp_;
  std::vector<float> kernel_;
};

// Seed of an image slot's grain: the patch seed and the slot number.
uint32_t developSeed(uint32_t patchSeed, int slot);

}  // namespace og
