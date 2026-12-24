// Modulation sources and destinations (SPEC 7.3).
//
// RULE: append-only enums (stored by number in patches). Use the lookup
// helpers below for every range check or classification.
#pragma once

#include <cstdint>

namespace og {

enum class ModSource : uint8_t {
  None = 0,
  Env1, Env2, Env3, Env4, Env5, Env6, Env7, Env8,
  Env9, Env10, Env11, Env12, Env13, Env14, Env15, Env16,  // = 16
  Lfo1, Lfo2, Lfo3, Lfo4,                                 // = 20
  Velocity,          // 21  0..1
  NoteNumber,        // 22  (note - 60) / 64, bipolar
  Aftertouch,        // 23  0..1
  ModWheel,          // 24  0..1
  PitchBend,         // 25  -1..1
  MidiCC,            // 26  0..1, CC number stored in the slot
  ImuTiltX,          // 27  -1..1
  ImuTiltY,          // 28  -1..1
  ImuShake,          // 29  0..1
  CameraBrightness,  // 30  0..1
  CameraHue,         // 31  0..1
  CameraMotion,      // 32  0..1
  MicLevel,          // 33  0..1
  RandomPerNote,     // 34  -1..1, fixed for the life of a note
  Sustain,           // 35  0 / 1: the sustain pedal (CC 64) or HOLD down (v0.99.18)
  // append new sources here
};
inline constexpr int kModSourceCount = 36;

enum class ModDest : uint8_t {
  None = 0,
  Pitch,       // 1  all channels, +-1 = +-24 semitones
  ChALevel,    // 2
  ChAPan,      // 3
  ChAPitch,    // 4
  ChAFine,     // 5
  ChBLevel,    // 6
  ChBPan,      // 7
  ChBPitch,    // 8
  ChBFine,     // 9
  ChCLevel,    // 10
  ChCPan,      // 11
  ChCPitch,    // 12
  ChCFine,     // 13
  Level,       // 14 all channels
  Pan,         // 15 all channels
  // v0.2: generic targets. "Mode k" is the k-th modulation target of the
  // channel's synthesis mode, "Slot s Pk" the k-th target of processing slot
  // s; each mode / slot type defines what they mean (ParamLayout::targets).
  AMode1, AMode2, AMode3, AMode4, AMode5, AMode6, AMode7, AMode8,      // 16..23
  ASlot1P1, ASlot1P2, ASlot1P3, ASlot1P4,                              // 24..27
  ASlot2P1, ASlot2P2, ASlot2P3, ASlot2P4,                              // 28..31
  BMode1, BMode2, BMode3, BMode4, BMode5, BMode6, BMode7, BMode8,      // 32..39
  BSlot1P1, BSlot1P2, BSlot1P3, BSlot1P4,                              // 40..43
  BSlot2P1, BSlot2P2, BSlot2P3, BSlot2P4,                              // 44..47
  CMode1, CMode2, CMode3, CMode4, CMode5, CMode6, CMode7, CMode8,      // 48..55
  CSlot1P1, CSlot1P2, CSlot1P3, CSlot1P4,                              // 56..59
  CSlot2P1, CSlot2P2, CSlot2P3, CSlot2P4,                              // 60..63
  GlitchProb,  // 64 (v0.5) GLITCH probability, global sources only (SPEC 10.3)
  // v0.7: master FX targets (the k-th target of each FX unit, FxType order;
  // global sources only, SPEC 19 decision 24) and LFO rates (x 2^(3 x amount)).
  FxDriveP1, FxDriveP2, FxDriveP3, FxDriveP4,  // 65..68
  FxCrushP1, FxCrushP2, FxCrushP3, FxCrushP4,  // 69..72
  FxChorusP1, FxChorusP2, FxChorusP3, FxChorusP4,  // 73..76
  FxTapeP1, FxTapeP2, FxTapeP3, FxTapeP4,  // 77..80
  FxMultiCombP1, FxMultiCombP2, FxMultiCombP3, FxMultiCombP4,  // 81..84
  FxDelayP1, FxDelayP2, FxDelayP3, FxDelayP4,  // 85..88
  FxReverbP1, FxReverbP2, FxReverbP3, FxReverbP4,  // 89..92
  Lfo1Rate, Lfo2Rate, Lfo3Rate, Lfo4Rate,  // 93..96
  AMode9, BMode9, CMode9,                  // 97..99 (v0.99.11: 9th mode target, e.g. Granular SPEED)
  // append new destinations here
};
inline constexpr int kModDestCount = 100;

// Which per-channel quantity a destination drives.
enum class ChannelParam : uint8_t { None, Level, Pan, Pitch, Fine, ModeTarget, Slot1Target, Slot2Target };

// External (non-MIDI, non-voice) sources fed by the app layer.
enum class ExternalSource : uint8_t {
  ImuTiltX = 0,
  ImuTiltY,
  ImuShake,
  CameraBrightness,
  CameraHue,
  CameraMotion,
  MicLevel,
};
inline constexpr int kExternalSourceCount = 7;

struct ModSourceInfo {
  const char* name;
  bool bipolar;
};

struct ModDestInfo {
  const char* name;
  int8_t channel;        // 0..2, or -1 for "all channels" / none
  ChannelParam param;
  float scale;           // amount 1.0 maps to this many units
  int8_t target = -1;    // ModeTarget / SlotNTarget: target index (0-based)
};

constexpr bool isValidModSource(int v) { return v >= 0 && v < kModSourceCount; }
constexpr bool isValidModDest(int v) { return v >= 0 && v < kModDestCount; }
constexpr bool isValidExternalSource(int v) { return v >= 0 && v < kExternalSourceCount; }

const ModSourceInfo& modSourceInfo(ModSource s);
const ModDestInfo& modDestInfo(ModDest d);

// Matrix destination for channel `ch` (0..2) mode target `target` (0..8).
constexpr ModDest modDestForModeTarget(int ch, int target) {
  if (ch < 0 || ch > 2 || target < 0 || target >= 9) return ModDest::None;
  if (target < 8) return static_cast<ModDest>(static_cast<int>(ModDest::AMode1) + ch * 16 + target);
  return static_cast<ModDest>(static_cast<int>(ModDest::AMode9) + ch);
}

// Returns 0..15 for Env1..Env16, otherwise -1.
int modSourceEnvIndex(ModSource s);
// Returns 0..3 for Lfo1..Lfo4, otherwise -1.
int modSourceLfoIndex(ModSource s);
// Returns the external source for IMU / camera / mic sources, otherwise -1.
int modSourceExternalIndex(ModSource s);
// True for sources whose value is the same for every voice (MIDI controls,
// IMU, camera, mic). LFOs are global only when their mode is Mono, which the
// caller checks (modSourceLfoIndex). Envelopes, velocity, note and the
// per-note random value are per voice.
bool isGlobalModSource(ModSource s);
// FX target destinations: unit (FxType) and target 0..3; false otherwise.
bool modDestFxTarget(ModDest d, int& unit, int& target);
// LFO rate destinations: 0..3, otherwise -1.
int modDestLfoRate(ModDest d);
// Octaves per amount 1 of the LFO rate destinations.
inline constexpr float kLfoRateModOctaves = 3.0f;

// Lookup by name (case-sensitive). Returns false if unknown.
bool modSourceFromName(const char* name, ModSource& out);
bool modDestFromName(const char* name, ModDest& out);

}  // namespace og
