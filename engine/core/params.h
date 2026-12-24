// Parameter descriptors shared by every synthesis mode and processing slot.
//
// A mode (or slot type) describes its parameters once in a ParamLayout. The
// engine, the patch reader / writer, sanitizing and the modulation matrix
// all work from that table, so a new mode only has to provide the table and
// its DSP code.
//
// The parameter *index* inside a layout is internal (never stored): patches
// store parameters by `key`. Enum *values* of Enum parameters are stored by
// number, so their name lists are append-only.
#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace og {

inline constexpr int kMaxModeParams = 96;  // per channel
inline constexpr int kMaxProcParams = 16;  // per processing slot
inline constexpr int kModeTargets = 9;     // matrix destinations "mode1..mode9"
inline constexpr int kProcTargets = 4;     // matrix destinations "slotN_p1..p4"

enum class ParamKind : uint8_t {
  Float,
  Int,
  Enum,    // integer index into `names`
  Bool,    // 0 / 1
  EnvRef,  // 0 = none, 1..16 = free envelope
  WaveRef, // 0 = none / built-in default, 1..8 = shared wave table slot
};

enum class ParamScale : uint8_t {
  Linear,  // modulation adds amount * modRange units
  Log,     // modulation multiplies by 2^(amount * modRange)  (octaves)
};

// How a parameter is shown and stepped on the screen (v0.89, UI_SPEC 5.3 /
// 7.2). Not stored; never used by the DSP.
enum class ParamUnit : uint8_t {
  None,     // plain number
  Hz,       // "440 Hz", "1.20 kHz"
  Ms,       // "250 ms", "1.20 s"
  Semi,     // semitones, "+7 st"
  Cent,     // "-12 ct"
  Db,       // "-6.0 dB"
  Percent,  // the value x 100, "50 %"
  Ratio,    // "x1.50"
  Number1,  // v0.98.8.5: a number shown from 1 (stored from 0): GROUP 0 .. 3 -> "1" .. "4"
  Note,     // v0.99.13: MIDI note 0 .. 127 -> "C-1" .. "G9"
};

struct ParamDesc {
  const char* key = "";
  ParamKind kind = ParamKind::Float;
  float min = 0.0f;
  float max = 1.0f;
  float def = 0.0f;
  ParamScale scale = ParamScale::Linear;
  float modRange = 0.0f;
  const char* const* names = nullptr;  // Enum value names (append-only)
  int nameCount = 0;
  bool chaos = false;  // candidate for the GLITCH Chaos pool (SPEC 10.3)
  // Enum: extra names accepted when reading (old / short names), -1 = unknown.
  int (*alias)(const char* name) = nullptr;
  // Screen (v0.89): short name (nullptr: the key in capitals), unit, and the
  // small / large step of the arrow keys (0: automatic, see stepParam()).
  const char* label = nullptr;
  ParamUnit unit = ParamUnit::None;
  float step = 0.0f;
  float bigStep = 0.0f;
  // v0.96.4: a performance state, not written to patches or cards and
  // ignored when read (the VOCODER's FREEZE).
  bool transient = false;
  // v0.96.7: 0 is a setting of its own shown by this name (the Tape REWIND's
  // INSTANT); the other values start at `zeroGap`.
  const char* zeroName = nullptr;
  float zeroGap = 0.0f;
};

constexpr ParamDesc zeroNamed(ParamDesc d, const char* name, float gap) {
  d.zeroName = name;
  d.zeroGap = gap;
  return d;
}

constexpr ParamDesc transient(ParamDesc d) {
  d.transient = true;
  return d;
}

// Adds the screen information to a parameter (v0.89).
constexpr ParamDesc labelled(ParamDesc d, const char* label, ParamUnit unit = ParamUnit::None, float step = 0.0f,
                       float bigStep = 0.0f) {
  d.label = label;
  d.unit = unit;
  d.step = step;
  d.bigStep = bigStep;
  return d;
}

// Builders for readable parameter tables.
constexpr ParamDesc pFloat(const char* key, float min, float max, float def,
                           ParamScale scale = ParamScale::Linear, float modRange = 0.0f,
                           bool chaos = false) {
  ParamDesc d;
  d.key = key;
  d.kind = ParamKind::Float;
  d.min = min;
  d.max = max;
  d.def = def;
  d.scale = scale;
  d.modRange = modRange;
  d.chaos = chaos;
  return d;
}
constexpr ParamDesc pInt(const char* key, float min, float max, float def) {
  ParamDesc d;
  d.key = key;
  d.kind = ParamKind::Int;
  d.min = min;
  d.max = max;
  d.def = def;
  return d;
}
constexpr ParamDesc pEnum(const char* key, const char* const* names, int count, float def,
                          bool chaos = false, int (*alias)(const char*) = nullptr) {
  ParamDesc d;
  d.key = key;
  d.kind = ParamKind::Enum;
  d.min = 0.0f;
  d.max = static_cast<float>(count - 1);
  d.def = def;
  d.names = names;
  d.nameCount = count;
  d.chaos = chaos;
  d.alias = alias;
  return d;
}
constexpr ParamDesc pBool(const char* key, float def) {
  ParamDesc d;
  d.key = key;
  d.kind = ParamKind::Bool;
  d.max = 1.0f;
  d.def = def;
  return d;
}
constexpr ParamDesc pEnvRef(const char* key) {
  ParamDesc d;
  d.key = key;
  d.kind = ParamKind::EnvRef;
  d.max = 16.0f;
  return d;
}
constexpr ParamDesc pWaveRef(const char* key) {
  ParamDesc d;
  d.key = key;
  d.kind = ParamKind::WaveRef;
  d.max = 8.0f;
  return d;
}

struct ParamLayout {
  const ParamDesc* params = nullptr;
  int count = 0;
  // Matrix target k (mode1..mode9 / p1..p4) -> parameter index, -1 = unused.
  std::array<int8_t, kModeTargets> targets{-1, -1, -1, -1, -1, -1, -1, -1, -1};
  // v0.96.2 (SPEC 19 #86): one target may move another parameter while a
  // switch parameter is on (WEST: mode4 = MOD RATIO, MOD FREQ with TRACK
  // FIXED). -1 = none.
  int8_t altTarget = -1;  // the target k this applies to
  int8_t altParam = -1;   // the parameter it moves instead ...
  int8_t altWhen = -1;    // ... while this parameter is >= 0.5

  // Target k -> parameter index for these (unmodulated) parameters.
  int target(int k, const float* p) const {
    if (k == altTarget && p && p[altWhen] >= 0.5f) return altParam;
    return targets[static_cast<size_t>(k)];
  }

  int find(const char* key) const;  // -1 if unknown
  // Clamp / round a value for parameter i (non-finite -> default).
  float clampValue(int i, float v) const;
  // Fill `out[0..count)` with the defaults and zero the rest of `n` values.
  void defaults(float* out, int n) const;
  // Apply a modulation amount (sum of matrix contributions) to a base value.
  float modulate(int i, float base, float amount) const;
  // Enum name lookup; returns false if unknown.
  bool enumFromName(int i, const char* name, float& out) const;
};

// Screen helpers (v0.89; app / UI thread, they allocate strings).
// v0.90: the unit, from the key or the range when the parameter has no
// screen label (see params.cpp).
ParamUnit paramUnit(const ParamDesc& d);
// The short name: `label`, or the key in capitals with spaces.
std::string paramLabel(const ParamDesc& d);
// The value with its unit: "440 Hz", "SAW", "ON", "ENV 3", "-12 ct".
std::string formatParam(const ParamDesc& d, float v);
// The value `dir` (+1 / -1) steps away, clamped: whole steps for Int / Enum
// / Bool / references; `step` / `bigStep` when given; otherwise a semitone /
// half an octave for Hz, ms and ratios (multiplied), 1 % / 10 % of the range
// for the rest.
float stepParam(const ParamDesc& d, float v, int dir, bool big);

}  // namespace og
