// Master FX parameters (SPEC 9), stored in the patch ("fx" in JSON). The
// chain order is fixed: Drive -> Crush -> Chorus -> Tape -> MultiComb ->
// Delay -> Reverb -> (GLITCH, post) -> Limiter. Every unit has a mix; mix 0
// passes the signal through untouched (all defaults are 0).
#pragma once

#include <array>
#include <cstdint>

#include "core/params.h"

namespace og {

// Chain position; also the order of the "fx" object. APPEND ONLY.
enum class FxType : uint8_t { Drive = 0, Crush = 1, Chorus = 2, Tape = 3, MultiComb = 4, Delay = 5, Reverb = 6 };
inline constexpr int kFxCount = 7;
constexpr bool isValidFxType(int v) { return v >= 0 && v < kFxCount; }
inline constexpr int kMaxFxParams = 16;

const ParamLayout& fxLayout(FxType t);
const char* fxName(FxType t);  // "drive", "crush", ...
int fxMixIndex(FxType t);      // index of the "mix" parameter

struct FxUnitPatch {
  std::array<float, kMaxFxParams> params{};
};

struct FxPatch {
  std::array<FxUnitPatch, kFxCount> units{};
  FxPatch();  // defaults from the layouts
  float param(FxType t, const char* key) const;
  void setParam(FxType t, const char* key, float v);
};

}  // namespace og
