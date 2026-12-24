// LFOs (SPEC 7.2): 4 per patch, each per voice (Poly) or global (Mono).
#pragma once

#include <cstdint>

#include "core/types.h"

namespace og {

class MipWave;

// Append-only (stored in patches).
enum class LfoWave : uint8_t {
  Sine = 0,
  Triangle,
  Saw,
  Square,
  SampleHold,
  SmoothRandom,
  User,  // shared wave table
};
inline constexpr int kLfoWaveCount = 7;
constexpr bool isValidLfoWave(int v) { return v >= 0 && v < kLfoWaveCount; }
const char* lfoWaveName(LfoWave w);
bool lfoWaveFromName(const char* name, LfoWave& out);

struct LfoPatch {
  LfoWave wave = LfoWave::Sine;
  int userWave = 0;          // 1..8 when wave == User
  float rateHz = 2.0f;       // 0.01..50
  bool sync = false;         // tempo sync: one cycle = syncBeats
  float syncBeats = 1.0f;    // 1/16 .. 64 beats
  float phase = 0.0f;        // start phase 0..1
  bool keyRestart = true;    // restart at note-on (Poly: per voice; Mono: when no key is held)
  float fadeMs = 0.0f;       // fade-in after note-on, 0..10000
  bool poly = true;          // per voice (true) or one global LFO (false)
};

void sanitize(LfoPatch& l);

// Cycles per second for the current tempo.
double lfoRate(const LfoPatch& l, double tempo);

// Value -1..1 at an absolute phase (cycles; the integer part selects the
// random step for S&H / smooth random). `salt` decorrelates LFOs / voices.
float lfoValue(const LfoPatch& l, double phase, uint32_t salt, const MipWave* user);

}  // namespace og
