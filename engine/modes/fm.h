// FM algorithms for the screen (v0.89, UI_SPEC 7.2): the routing of each
// algorithm, so the CH screen can draw the diagram. The DSP is in fm.cpp.
#pragma once

#include <array>
#include <cstdint>

namespace og {

inline constexpr int kFmOps = 6;
inline constexpr int kFmOpParams = 10;  // parameters per operator (op1_morph .. op1_env, then op2_...)

struct FmAlgoInfo {
  std::array<uint8_t, kFmOps> mods{};  // bit j of mods[k]: OP(j+1) modulates OP(k+1)
  uint8_t carriers = 0;                // bit k: OP(k+1) is heard
  uint8_t feedback = 0;                // bit k: OP(k+1) has the feedback
  const char* name = "";
  uint8_t active() const;              // operators the algorithm uses
};

int fmAlgoCount();
FmAlgoInfo fmAlgo(int index);  // index clamped

}  // namespace og
