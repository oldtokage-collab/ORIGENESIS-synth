// Editing the modulation while the notes sound (v0.92, UI_SPEC 8): the
// fields of an envelope point, of an LFO and a matrix slot's amount. One
// setter for the UI's copy of the patch and for the playing patch on the
// audio thread (EventType::EnvSet / LfoSet / MatrixSet), the way
// core/amp_params.h does it for the AMP values.
//
// What changes the structure (an envelope's points, sustain, loop or unit,
// a matrix slot's source / destination / via, a slot switched on or off)
// hands the whole patch over instead (the voices' envelope runners and the
// matrix plan depend on it).
//
// The field numbers travel in events, never in patches: append only.
#pragma once

#include <cstdint>

#include "core/params.h"

namespace og {

struct Patch;
struct EnvelopeDef;
struct LfoPatch;

// Envelopes by id: 0..15 the free envelopes, 16..18 the amp envelopes of
// channels A..C.
inline constexpr int kAmpEnvId = 16;
inline constexpr int kEnvIdCount = 19;
EnvelopeDef* envelopeById(Patch& p, int id);
const EnvelopeDef* envelopeById(const Patch& p, int id);

enum class EnvField : uint8_t { Time, Level, Slope, Curve, Group, VelTime, VelLevel, kCount };
inline constexpr int kEnvFieldCount = static_cast<int>(EnvField::kCount);
float envField(const EnvelopeDef& e, int point, EnvField f);
// Clamped (time to the unit's range, level to 0..1 or -1..1); false if the
// point or field is out of range.
bool setEnvField(EnvelopeDef& e, int point, EnvField f, float v);
// EventType::EnvSet: data = id | field << 5, note = point.
constexpr uint8_t envSetData(int id, EnvField f) {
  return static_cast<uint8_t>((id & 31) | (static_cast<int>(f) << 5));
}

enum class LfoField : uint8_t { Wave, UserWave, Rate, Sync, SyncBeats, Phase, KeyRestart, Fade, Poly, kCount };
inline constexpr int kLfoFieldCount = static_cast<int>(LfoField::kCount);
// Range, default, label and unit of each field (the screen's rows).
const ParamLayout& lfoLayout();
float lfoField(const LfoPatch& l, LfoField f);
void setLfoField(LfoPatch& l, LfoField f, float v);  // clamped (sanitize)

// The amount of a matrix slot, -1..1 (EventType::MatrixSet: data = slot).
bool setMatrixAmount(Patch& p, int slot, float amount);

}  // namespace og
