#include "mod/mod_types.h"

#include <cstring>

namespace og {
namespace {

const ModSourceInfo kSourceInfo[kModSourceCount] = {
    {"none", false},
    {"env1", false},  {"env2", false},  {"env3", false},  {"env4", false},
    {"env5", false},  {"env6", false},  {"env7", false},  {"env8", false},
    {"env9", false},  {"env10", false}, {"env11", false}, {"env12", false},
    {"env13", false}, {"env14", false}, {"env15", false}, {"env16", false},
    {"lfo1", true},   {"lfo2", true},   {"lfo3", true},   {"lfo4", true},
    {"velocity", false},
    {"note", true},
    {"aftertouch", false},
    {"modwheel", false},
    {"pitchbend", true},
    {"cc", false},
    {"imu_tilt_x", true},
    {"imu_tilt_y", true},
    {"imu_shake", false},
    {"cam_brightness", false},
    {"cam_hue", false},
    {"cam_motion", false},
    {"mic_level", false},
    {"random", true},
    {"sustain", false},  // v0.99.18
};

const ModDestInfo kDestInfo[kModDestCount] = {
    {"none", -1, ChannelParam::None, 0.0f},
    {"pitch", -1, ChannelParam::Pitch, 24.0f},
    {"a_level", 0, ChannelParam::Level, 1.0f},
    {"a_pan", 0, ChannelParam::Pan, 1.0f},
    {"a_pitch", 0, ChannelParam::Pitch, 24.0f},
    {"a_fine", 0, ChannelParam::Fine, 100.0f},
    {"b_level", 1, ChannelParam::Level, 1.0f},
    {"b_pan", 1, ChannelParam::Pan, 1.0f},
    {"b_pitch", 1, ChannelParam::Pitch, 24.0f},
    {"b_fine", 1, ChannelParam::Fine, 100.0f},
    {"c_level", 2, ChannelParam::Level, 1.0f},
    {"c_pan", 2, ChannelParam::Pan, 1.0f},
    {"c_pitch", 2, ChannelParam::Pitch, 24.0f},
    {"c_fine", 2, ChannelParam::Fine, 100.0f},
    {"level", -1, ChannelParam::Level, 1.0f},
    {"pan", -1, ChannelParam::Pan, 1.0f},
#define OG_CH_TARGETS(c, idx)                                                       \
  {c "_mode1", idx, ChannelParam::ModeTarget, 1.0f, 0},                             \
  {c "_mode2", idx, ChannelParam::ModeTarget, 1.0f, 1},                             \
  {c "_mode3", idx, ChannelParam::ModeTarget, 1.0f, 2},                             \
  {c "_mode4", idx, ChannelParam::ModeTarget, 1.0f, 3},                             \
  {c "_mode5", idx, ChannelParam::ModeTarget, 1.0f, 4},                             \
  {c "_mode6", idx, ChannelParam::ModeTarget, 1.0f, 5},                             \
  {c "_mode7", idx, ChannelParam::ModeTarget, 1.0f, 6},                             \
  {c "_mode8", idx, ChannelParam::ModeTarget, 1.0f, 7},                             \
  {c "_slot1_p1", idx, ChannelParam::Slot1Target, 1.0f, 0},                         \
  {c "_slot1_p2", idx, ChannelParam::Slot1Target, 1.0f, 1},                         \
  {c "_slot1_p3", idx, ChannelParam::Slot1Target, 1.0f, 2},                         \
  {c "_slot1_p4", idx, ChannelParam::Slot1Target, 1.0f, 3},                         \
  {c "_slot2_p1", idx, ChannelParam::Slot2Target, 1.0f, 0},                         \
  {c "_slot2_p2", idx, ChannelParam::Slot2Target, 1.0f, 1},                         \
  {c "_slot2_p3", idx, ChannelParam::Slot2Target, 1.0f, 2},                         \
  {c "_slot2_p4", idx, ChannelParam::Slot2Target, 1.0f, 3}
    OG_CH_TARGETS("a", 0),
    OG_CH_TARGETS("b", 1),
    OG_CH_TARGETS("c", 2),
#undef OG_CH_TARGETS
    // v0.5: GLITCH probability (SPEC 10.3). Evaluated by the engine from the
    // global sources only; +1 adds 100 %.
    {"glitch_prob", -1, ChannelParam::None, 1.0f},
    // v0.7
    {"fx_drive_p1", -1, ChannelParam::None, 1.0f, 0}, {"fx_drive_p2", -1, ChannelParam::None, 1.0f, 1},
    {"fx_drive_p3", -1, ChannelParam::None, 1.0f, 2}, {"fx_drive_p4", -1, ChannelParam::None, 1.0f, 3},
    {"fx_crush_p1", -1, ChannelParam::None, 1.0f, 0}, {"fx_crush_p2", -1, ChannelParam::None, 1.0f, 1},
    {"fx_crush_p3", -1, ChannelParam::None, 1.0f, 2}, {"fx_crush_p4", -1, ChannelParam::None, 1.0f, 3},
    {"fx_chorus_p1", -1, ChannelParam::None, 1.0f, 0}, {"fx_chorus_p2", -1, ChannelParam::None, 1.0f, 1},
    {"fx_chorus_p3", -1, ChannelParam::None, 1.0f, 2}, {"fx_chorus_p4", -1, ChannelParam::None, 1.0f, 3},
    {"fx_tape_p1", -1, ChannelParam::None, 1.0f, 0}, {"fx_tape_p2", -1, ChannelParam::None, 1.0f, 1},
    {"fx_tape_p3", -1, ChannelParam::None, 1.0f, 2}, {"fx_tape_p4", -1, ChannelParam::None, 1.0f, 3},
    {"fx_multicomb_p1", -1, ChannelParam::None, 1.0f, 0}, {"fx_multicomb_p2", -1, ChannelParam::None, 1.0f, 1},
    {"fx_multicomb_p3", -1, ChannelParam::None, 1.0f, 2}, {"fx_multicomb_p4", -1, ChannelParam::None, 1.0f, 3},
    {"fx_delay_p1", -1, ChannelParam::None, 1.0f, 0}, {"fx_delay_p2", -1, ChannelParam::None, 1.0f, 1},
    {"fx_delay_p3", -1, ChannelParam::None, 1.0f, 2}, {"fx_delay_p4", -1, ChannelParam::None, 1.0f, 3},
    {"fx_reverb_p1", -1, ChannelParam::None, 1.0f, 0}, {"fx_reverb_p2", -1, ChannelParam::None, 1.0f, 1},
    {"fx_reverb_p3", -1, ChannelParam::None, 1.0f, 2}, {"fx_reverb_p4", -1, ChannelParam::None, 1.0f, 3},
    {"lfo1_rate", -1, ChannelParam::None, 3.0f}, {"lfo2_rate", -1, ChannelParam::None, 3.0f},
    {"lfo3_rate", -1, ChannelParam::None, 3.0f}, {"lfo4_rate", -1, ChannelParam::None, 3.0f},
    {"a_mode9", 0, ChannelParam::ModeTarget, 1.0f, 8},
    {"b_mode9", 1, ChannelParam::ModeTarget, 1.0f, 8},
    {"c_mode9", 2, ChannelParam::ModeTarget, 1.0f, 8},
};

// External sources in the order of ExternalSource.
const ModSource kExternalOrder[kExternalSourceCount] = {
    ModSource::ImuTiltX,        ModSource::ImuTiltY,  ModSource::ImuShake,
    ModSource::CameraBrightness, ModSource::CameraHue, ModSource::CameraMotion,
    ModSource::MicLevel,
};

}  // namespace

const ModSourceInfo& modSourceInfo(ModSource s) {
  const int v = static_cast<int>(s);
  return isValidModSource(v) ? kSourceInfo[v] : kSourceInfo[0];
}

const ModDestInfo& modDestInfo(ModDest d) {
  const int v = static_cast<int>(d);
  return isValidModDest(v) ? kDestInfo[v] : kDestInfo[0];
}

int modSourceEnvIndex(ModSource s) {
  static_assert(static_cast<int>(ModSource::Env16) - static_cast<int>(ModSource::Env1) == 15,
                "envelope sources must be contiguous");
  const int v = static_cast<int>(s) - static_cast<int>(ModSource::Env1);
  return (v >= 0 && v < 16) ? v : -1;
}

int modSourceLfoIndex(ModSource s) {
  const int v = static_cast<int>(s) - static_cast<int>(ModSource::Lfo1);
  return (v >= 0 && v < 4) ? v : -1;
}

int modSourceExternalIndex(ModSource s) {
  for (int i = 0; i < kExternalSourceCount; ++i) {
    if (kExternalOrder[i] == s) return i;
  }
  return -1;
}

bool modSourceFromName(const char* name, ModSource& out) {
  for (int i = 0; i < kModSourceCount; ++i) {
    if (std::strcmp(kSourceInfo[i].name, name) == 0) {
      out = static_cast<ModSource>(i);
      return true;
    }
  }
  return false;
}

bool modDestFromName(const char* name, ModDest& out) {
  for (int i = 0; i < kModDestCount; ++i) {
    if (std::strcmp(kDestInfo[i].name, name) == 0) {
      out = static_cast<ModDest>(i);
      return true;
    }
  }
  return false;
}

bool isGlobalModSource(ModSource s) {
  switch (s) {
    case ModSource::Aftertouch:
    case ModSource::ModWheel:
    case ModSource::PitchBend:
    case ModSource::MidiCC:
    case ModSource::Sustain:  // v0.99.18
      return true;
    default:
      return modSourceExternalIndex(s) >= 0;
  }
}

bool modDestFxTarget(ModDest d, int& unit, int& target) {
  const int i = static_cast<int>(d) - static_cast<int>(ModDest::FxDriveP1);
  if (i < 0 || i >= 28) return false;
  unit = i / 4;
  target = i % 4;
  return true;
}

int modDestLfoRate(ModDest d) {
  const int i = static_cast<int>(d) - static_cast<int>(ModDest::Lfo1Rate);
  return (i >= 0 && i < 4) ? i : -1;
}

}  // namespace og
