#include "fx/fx_params.h"

#include <cstddef>

namespace og {
namespace {

// Drive: soft clipping (the only distortion tool besides Tape saturation).
constexpr ParamDesc kDrive[] = {
    pFloat("drive", 0.0f, 1.0f, 0.5f, ParamScale::Linear, 1.0f),
    pFloat("tone", 0.0f, 1.0f, 0.7f, ParamScale::Linear, 1.0f),
    pFloat("mix", 0.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f),
};
constexpr ParamDesc kCrush[] = {
    pFloat("bits", 2.0f, 16.0f, 8.0f, ParamScale::Linear, 14.0f),
    pFloat("downsample", 1.0f, 32.0f, 4.0f, ParamScale::Log, 5.0f),
    pFloat("mix", 0.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f),
};
constexpr ParamDesc kChorus[] = {
    pFloat("rate", 0.05f, 5.0f, 0.6f, ParamScale::Log, 4.0f),
    pFloat("depth", 0.0f, 1.0f, 0.5f, ParamScale::Linear, 1.0f),
    pFloat("delay_ms", 2.0f, 30.0f, 8.0f),
    pFloat("mix", 0.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f),
};
constexpr ParamDesc kTape[] = {
    pFloat("wow", 0.0f, 1.0f, 0.3f, ParamScale::Linear, 1.0f),
    pFloat("flutter", 0.0f, 1.0f, 0.3f, ParamScale::Linear, 1.0f),
    pFloat("tone", 0.0f, 1.0f, 0.6f),
    pFloat("saturation", 0.0f, 1.0f, 0.3f),
    pFloat("hiss", 0.0f, 1.0f, 0.1f),
    pFloat("age", 0.0f, 1.0f, 0.2f, ParamScale::Linear, 1.0f),
    pFloat("mix", 0.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f),
};
constexpr ParamDesc kMultiComb[] = {
    pInt("count", 1.0f, 6.0f, 4.0f),
    pFloat("freq", 40.0f, 2000.0f, 220.0f, ParamScale::Log, 4.0f),
    pFloat("spread", 1.0f, 3.0f, 1.5f),
    pFloat("feedback", 0.0f, 0.97f, 0.8f, ParamScale::Linear, 0.97f),
    pFloat("damping", 0.0f, 1.0f, 0.3f, ParamScale::Linear, 1.0f),
    pFloat("mix", 0.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f),
};
constexpr ParamDesc kDelay[] = {
    pFloat("time_ms", 10.0f, 2000.0f, 375.0f, ParamScale::Log, 2.0f),
    pBool("sync", 0.0f),
    pFloat("beats", 0.125f, 4.0f, 0.75f),
    pFloat("feedback", 0.0f, 0.95f, 0.4f, ParamScale::Linear, 0.95f),
    pBool("pingpong", 0.0f),
    pFloat("tone", 0.0f, 1.0f, 0.6f, ParamScale::Linear, 1.0f),
    pFloat("mix", 0.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f),
};
constexpr ParamDesc kReverb[] = {
    pFloat("size", 0.0f, 1.0f, 0.6f, ParamScale::Linear, 1.0f),
    pFloat("damping", 0.0f, 1.0f, 0.4f, ParamScale::Linear, 1.0f),
    pFloat("predelay_ms", 0.0f, 100.0f, 10.0f),
    pFloat("width", 0.0f, 1.0f, 1.0f),
    pFloat("mix", 0.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f),
};

template <size_t N>
constexpr ParamLayout layoutOf(const ParamDesc (&a)[N], int8_t t0, int8_t t1, int8_t t2, int8_t t3) {
  return ParamLayout{a, static_cast<int>(N), {t0, t1, t2, t3, -1, -1, -1, -1, -1}};
}
// Modulation targets p1..p4 (matrix destinations fx_<unit>_p1..p4, v0.7):
// global sources only (SPEC 19 decision 24).
constexpr ParamLayout kLayouts[kFxCount] = {
    layoutOf(kDrive, 0, 1, 2, -1),     // drive, tone, mix
    layoutOf(kCrush, 0, 1, 2, -1),     // bits, downsample, mix
    layoutOf(kChorus, 0, 1, 3, -1),    // rate, depth, mix
    layoutOf(kTape, 0, 1, 5, 6),       // wow, flutter, age, mix
    layoutOf(kMultiComb, 1, 3, 4, 5),  // freq, feedback, damping, mix
    layoutOf(kDelay, 0, 3, 5, 6),      // time_ms, feedback, tone, mix
    layoutOf(kReverb, 0, 1, 4, -1),    // size, damping, mix
};
const char* const kNames[kFxCount] = {"drive", "crush", "chorus", "tape", "multicomb", "delay", "reverb"};

}  // namespace

const ParamLayout& fxLayout(FxType t) {
  const int i = static_cast<int>(t);
  return kLayouts[isValidFxType(i) ? i : 0];
}
const char* fxName(FxType t) {
  const int i = static_cast<int>(t);
  return isValidFxType(i) ? kNames[i] : "?";
}
int fxMixIndex(FxType t) { return fxLayout(t).find("mix"); }

FxPatch::FxPatch() {
  for (int i = 0; i < kFxCount; ++i) fxLayout(static_cast<FxType>(i)).defaults(units[static_cast<size_t>(i)].params.data(), kMaxFxParams);
}

float FxPatch::param(FxType t, const char* key) const {
  const int i = fxLayout(t).find(key);
  return i < 0 ? 0.0f : units[static_cast<size_t>(t)].params[static_cast<size_t>(i)];
}

void FxPatch::setParam(FxType t, const char* key, float v) {
  const ParamLayout& l = fxLayout(t);
  const int i = l.find(key);
  if (i >= 0) units[static_cast<size_t>(t)].params[static_cast<size_t>(i)] = l.clampValue(i, v);
}

}  // namespace og
