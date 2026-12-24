#include "core/patch.h"
#include "fx/master_fx.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/cpu_cost.h"
#include "mod/mod_matrix.h"
#include "modes/mode.h"
#include "modes/grand.h"
#include "modes/vocoder.h"
#include "modes/west.h"
#include "proc/proc.h"

namespace og {
namespace {

inline float clampf(float v, float lo, float hi, float fallback) {
  if (!std::isfinite(v)) return fallback;
  return v < lo ? lo : (v > hi ? hi : v);
}

}  // namespace

std::array<float, kMaxModeParams> defaultModeParams(SynthMode m) {
  std::array<float, kMaxModeParams> a{};
  modeOps(m).layout->defaults(a.data(), kMaxModeParams);
  return a;
}

void ProcSlotPatch::setType(ProcType t) {
  type = isValidProcType(static_cast<int>(t)) ? t : ProcType::Off;
  procOps(type).layout->defaults(params.data(), kMaxProcParams);
  curve = SlotCurve{};
}

void ChannelPatch::setMode(SynthMode m) {
  mode = isValidSynthMode(static_cast<int>(m)) ? m : SynthMode::VA;
  params = defaultModeParams(mode);
}

bool ChannelPatch::setParam(const char* key, float value) {
  const ParamLayout& l = *modeOps(mode).layout;
  const int i = l.find(key);
  if (i < 0) return false;
  params[static_cast<size_t>(i)] = l.clampValue(i, value);
  return true;
}

float ChannelPatch::param(const char* key) const {
  const int i = modeOps(mode).layout->find(key);
  return i < 0 ? 0.0f : params[static_cast<size_t>(i)];
}

bool ChannelPatch::setSlotParam(int slot, const char* key, float value) {
  if (slot < 0 || slot >= config::kNumProcSlots) return false;
  ProcSlotPatch& s = slots[static_cast<size_t>(slot)];
  const ParamLayout& l = *procOps(s.type).layout;
  const int i = l.find(key);
  if (i < 0) return false;
  s.params[static_cast<size_t>(i)] = l.clampValue(i, value);
  return true;
}

bool SampleSlot::set(const char* s) {
  source.fill('\0');
  if (!s) return true;
  if (std::strlen(s) >= static_cast<size_t>(kWaveSourceMax)) return false;  // v0.99.8: never cut (another file)
  std::strncpy(source.data(), s, kWaveSourceMax - 1);
  return true;
}

bool ImageSlot::set(const char* s) {
  source.fill('\0');
  if (!s) return true;
  if (std::strlen(s) >= static_cast<size_t>(kWaveSourceMax)) return false;  // v0.99.8: never cut (another file)
  std::strncpy(source.data(), s, kWaveSourceMax - 1);
  return true;
}

bool TableSlot::set(const char* s) {
  source.fill('\0');
  if (!s) return true;
  if (std::strlen(s) >= static_cast<size_t>(kWaveSourceMax)) return false;  // v0.99.8: never cut (another file)
  std::strncpy(source.data(), s, kWaveSourceMax - 1);
  return true;
}

bool WaveSlot::set(const char* s) {
  source.fill('\0');
  if (!s) return true;
  if (std::strlen(s) >= static_cast<size_t>(kWaveSourceMax)) return false;  // v0.99.8: never cut (another file)
  std::strncpy(source.data(), s, kWaveSourceMax - 1);
  return true;
}

namespace {

// Copies at most `maxBytes` bytes of UTF-8 text into `dst` without splitting a
// multi-byte UTF-8 character, always null-terminating `dst` (which must have
// capacity >= maxBytes + 1). Allocation-free.
void copyUtf8Safe(char* dst, size_t maxBytes, const char* s) {
  if (!s || maxBytes == 0) return;
  size_t len = 0;
  while (s[len] != '\0' && len < maxBytes) ++len;
  // If we truncated before the NUL terminator, ensure we do not cut through a
  // multi-byte UTF-8 sequence.
  if (s[len] != '\0' && len > 0) {
    // Walk back over any UTF-8 continuation bytes (10xxxxxx).
    size_t pos = len;
    while (pos > 0 && (static_cast<unsigned char>(s[pos - 1]) & 0xC0u) == 0x80u) --pos;
    if (pos > 0) {
      const unsigned char lead = static_cast<unsigned char>(s[pos - 1]);
      size_t need = 1;
      if ((lead & 0xE0u) == 0xC0u) need = 2;
      else if ((lead & 0xF0u) == 0xE0u) need = 3;
      else if ((lead & 0xF8u) == 0xF0u) need = 4;
      if ((pos - 1) + need > len) len = pos - 1;
    } else {
      len = 0;
    }
  }
  if (len > 0) std::memcpy(dst, s, len);
  dst[len] = '\0';
}

}  // namespace

void Patch::setName(const char* s) {
  name.fill('\0');
  if (!s) return;
  copyUtf8Safe(name.data(), static_cast<size_t>(kPatchNameMax - 1), s);
}

void Patch::setGroupName(int group, const char* s) {
  if (group < 0 || group >= kNumSampleGroups) return;
  auto& g = groupNames[static_cast<size_t>(group)];
  g.fill('\0');
  if (s) copyUtf8Safe(g.data(), static_cast<size_t>(kGroupNameMax - 1), s);
}

std::string Patch::groupName(int group) const {
  if (group < 0 || group >= kNumSampleGroups) return "";
  return std::string(groupNames[static_cast<size_t>(group)].data());
}

Patch makeInitPatch() {
  Patch p;
  p.setName("INIT");
  p.channels[0].enabled = true;
  return p;
}

const char* synthModeName(SynthMode m) {
  return isValidSynthMode(static_cast<int>(m)) ? modeOps(m).name : "?";
}

bool synthModeFromName(const char* name, SynthMode& out) {
  for (int i = 0; i < kSynthModeCount; ++i) {
    if (std::strcmp(modeOps(static_cast<SynthMode>(i)).name, name) == 0) {
      out = static_cast<SynthMode>(i);
      return true;
    }
  }
  return false;
}

const char* procTypeName(ProcType t) {
  return isValidProcType(static_cast<int>(t)) ? procOps(t).name : "?";
}

bool procTypeFromName(const char* name, ProcType& out) {
  for (int i = 0; i < kProcTypeCount; ++i) {
    if (std::strcmp(procOps(static_cast<ProcType>(i)).name, name) == 0) {
      out = static_cast<ProcType>(i);
      return true;
    }
  }
  return false;
}

static_assert(sizeof(cost::kNoteOnNs) / sizeof(cost::kNoteOnNs[0]) == kSynthModeCount, "a note-on cost per mode");

VoiceEstimate estimateVoices(const Patch& p, double sampleRate, const PatchResources* res) {
  VoiceEstimate e;
  e.idleNs = cost::kIdleNs + MasterFx::cpuCost(p.fx);  // master FX: once, not per voice
  // Free envelopes and LFOs in use (matrix sources and EnvRef parameters).
  ModMatrixPlan plan;
  plan.build(p.matrix);
  uint32_t envMask = plan.usedEnvMask;
  float voice = cost::kVoiceBaseNs;
  auto envRefs = [&envMask](const ParamLayout& l, const float* params) {
    for (int i = 0; i < l.count; ++i) {
      if (l.params[i].kind != ParamKind::EnvRef) continue;
      const int r = static_cast<int>(params[i]);
      if (r >= 1 && r <= 16) envMask |= 1u << (r - 1);
    }
  };
  for (const ChannelPatch& ch : p.channels) {
    if (!ch.enabled) continue;
    const ModeOps& mo = modeOps(ch.mode);
    voice += mo.cpuCost(ch.params.data(), res);
    e.noteOnNs += cost::kNoteOnNs[static_cast<size_t>(ch.mode)];  // v0.98.2
    if (ch.mode == SynthMode::Voice && !p.lyrics.empty()) voice += cost::kVoiceLyricsNs;  // v0.86
    if (ch.mode == SynthMode::West) {
      // v0.96.2: FM (mode3) or AM (mode6) moved by the matrix runs the MOD
      // OSC while it sounds: counted like a set one, unless already counted.
      const ParamLayout& l = *mo.layout;
      const int c = static_cast<int>(&ch - p.channels.data());
      if (ch.params[static_cast<size_t>(l.find("fm"))] <= 0.0f && ch.params[static_cast<size_t>(l.find("am"))] <= 0.0f) {
        for (const ModSlot& m : p.matrix) {
          const int d = static_cast<int>(m.dest) - (static_cast<int>(ModDest::AMode1) + 16 * c);
          if ((d == 2 || d == 5) && m.source != ModSource::None && m.amount != 0.0f) {
            voice += kWestModNs;
            break;
          }
        }
      }
    }
    const bool isVoc = ch.mode == SynthMode::Vocoder;
    if (isVoc) e.channelNs += vocoder::stageCost(ch.params.data());  // v0.96.4: once per channel
    const bool isGrand = ch.mode == SynthMode::Grand;
    if (isGrand) e.channelNs += grand::kStageNs;  // the soundboard, and both slots once, in stereo
    if (ch.mode == SynthMode::VA) {
      // v0.96.1: a SHAPE the matrix moves (mode1 = OSC1, mode6 = OSC2) leaves
      // 50 % while it sounds: counted like a set one, unless already counted.
      const ParamLayout& l = *mo.layout;
      const int c = static_cast<int>(&ch - p.channels.data());
      const float uni = std::max(1.0f, ch.params[static_cast<size_t>(l.find("unison"))]);
      for (int t : {0, 5}) {
        const int pw = l.find(t == 0 ? "main_pw" : "mod_pw");
        if (ch.params[static_cast<size_t>(pw)] != 0.5f) continue;  // cpuCost() has it (or it is a pulse / noise)
        const ModDest d = static_cast<ModDest>(static_cast<int>(ModDest::AMode1) + 16 * c + t);
        for (const ModSlot& m : p.matrix)
          if (m.dest == d && m.source != ModSource::None && m.amount != 0.0f) {
            voice += uni * cost::kShapeNs;
            break;
          }
      }
    }
    envRefs(*mo.layout, ch.params.data());
    const float slotFactor = mo.stereoOut(ch.params.data(), res) ? 2.0f : 1.0f;
    for (const ProcSlotPatch& sp : ch.slots) {
      const ProcOps& po = procOps(sp.type);
      if (isChannelLevelProc(sp.type) || isVoc || isGrand) {  // v0.96.4: a VOCODER channel runs its slots once, mono
        e.channelNs += (isGrand && !isChannelLevelProc(sp.type) ? 2.0f : 1.0f) * po.cpuCost(sp.params.data());
      } else {
        voice += slotFactor * po.cpuCost(sp.params.data());
        envRefs(*po.layout, sp.params.data());
      }
    }
  }
  int envs = 0, lfos = 0;
  for (uint32_t m = envMask; m; m &= m - 1) ++envs;
  for (uint32_t m = plan.usedLfoMask; m; m &= m - 1) ++lfos;
  voice += cost::kPerEnvelopeNs * static_cast<float>(envs) + cost::kPerLfoNs * static_cast<float>(lfos);
  e.voiceNs = voice * cost::kModelMargin;
  e.channelNs *= cost::kModelMargin;
  e.budgetNs = static_cast<float>(config::kCpuBudget * (1e9 / sampleRate) / config::kCm0SlowdownFactor);
  e.noteOnNs *= cost::kModelMargin;
  float avail = e.budgetNs - e.idleNs - e.channelNs;
  for (const ChannelPatch& ch : p.channels)  // GRAND: the voices its old notes fade out on sound too
    if (ch.enabled && ch.mode == SynthMode::Grand) {
      avail -= static_cast<float>(grand::kSpareVoices) * e.voiceNs;
      break;
    }
  e.fitSteady = e.voiceNs > 0.0f ? static_cast<int>(std::floor(std::max(0.0f, avail) / e.voiceNs)) : config::kMaxVoices;
  // v0.98.2: every voice starting in one call of kOnsetFrames.
  const float onset = e.voiceNs * static_cast<float>(cost::kOnsetFrames) + e.noteOnNs;
  e.fitOnset = onset > 0.0f ? static_cast<int>(std::floor(std::max(0.0f, avail) * static_cast<float>(cost::kOnsetFrames) / onset))
                            : config::kMaxVoices;
  e.fit = std::min(e.fitSteady, e.fitOnset);
  int cap = std::min(std::clamp(p.voice.voices, 1, config::kMaxVoices), config::kMaxVoices);
  for (const ChannelPatch& ch : p.channels)
    if (ch.enabled && ch.mode == SynthMode::Grand) cap = std::min(cap, grand::kMaxVoices);
  e.voices = std::max(1, std::min(e.fit, cap));
  return e;
}

int effectiveVoiceCount(const Patch& p, double sampleRate, const PatchResources* res) {
  return estimateVoices(p, sampleRate, res).voices;
}

bool usesLiveInput(const Patch& p) {
  for (const ChannelPatch& ch : p.channels) {
    if (!ch.enabled) continue;
    if (ch.mode == SynthMode::Vocoder && static_cast<int>(ch.params[static_cast<size_t>(vocoder::sourceParam())]) == vocoder::kMic)
      return true;
    if (ch.mode == SynthMode::Granular) {
      const int i = modeOps(ch.mode).layout->find("source");
      if (i >= 0 && ch.params[static_cast<size_t>(i)] >= 0.5f) return true;
    }
  }
  return false;
}

bool usesMicLevel(const Patch& p) {
  for (const ModSlot& m : p.matrix) {
    if (m.dest == ModDest::None || m.amount == 0.0f) continue;
    if (m.source == ModSource::MicLevel || m.via == ModSource::MicLevel) return true;
  }
  return false;
}

void sanitize(Patch& p) {
  sanitize(p.key);  // v0.98.4
  for (int t = 0; t < kFxCount; ++t) {
    const ParamLayout& l = fxLayout(static_cast<FxType>(t));
    float* prm = p.fx.units[static_cast<size_t>(t)].params.data();
    for (int k = 0; k < kMaxFxParams; ++k) prm[k] = k < l.count ? l.clampValue(k, prm[k]) : 0.0f;
  }
  p.format = config::kPatchFormat;
  p.name[kPatchNameMax - 1] = '\0';

  VoicePatch& v = p.voice;
  v.voices = std::clamp(v.voices, 1, config::kMaxVoices);
  if (!isValidMonoMode(static_cast<int>(v.monoMode))) v.monoMode = MonoMode::Legato;

  sanitize(p.masterAdsr);

  for (ChannelPatch& ch : p.channels) {
    if (!isValidSynthMode(static_cast<int>(ch.mode))) ch.setMode(SynthMode::VA);
    const ParamLayout& ml = *modeOps(ch.mode).layout;
    for (int i = 0; i < kMaxModeParams; ++i) {
      ch.params[static_cast<size_t>(i)] = i < ml.count ? ml.clampValue(i, ch.params[static_cast<size_t>(i)]) : 0.0f;
    }
    ch.level = clampf(ch.level, 0.0f, 1.0f, 0.8f);
    ch.pan = clampf(ch.pan, -1.0f, 1.0f, 0.0f);
    ch.transpose = std::clamp(ch.transpose, -48, 48);
    ch.fine = clampf(ch.fine, -100.0f, 100.0f, 0.0f);
    ch.keyLow = std::min<uint8_t>(ch.keyLow, 127);
    ch.keyHigh = std::min<uint8_t>(ch.keyHigh, 127);
    if (ch.keyLow > ch.keyHigh) ch.keyHigh = ch.keyLow;
    ch.keyFadeLo = std::min<uint8_t>(ch.keyFadeLo, 24);
    ch.keyFadeHi = std::min<uint8_t>(ch.keyFadeHi, 24);
    ch.velLow = std::clamp<uint8_t>(ch.velLow, 1, 127);
    ch.velHigh = std::clamp<uint8_t>(ch.velHigh, 1, 127);
    if (ch.velLow > ch.velHigh) ch.velHigh = ch.velLow;
    ch.velFadeLo = std::min<uint8_t>(ch.velFadeLo, 64);
    ch.velFadeHi = std::min<uint8_t>(ch.velFadeHi, 64);
    ch.fixedNote = std::min<uint8_t>(ch.fixedNote, 127);
    for (ProcSlotPatch& s : ch.slots) {
      if (!isValidProcType(static_cast<int>(s.type))) s.setType(ProcType::Off);
      const ParamLayout& pl = *procOps(s.type).layout;
      for (int i = 0; i < kMaxProcParams; ++i) {
        s.params[static_cast<size_t>(i)] = i < pl.count ? pl.clampValue(i, s.params[static_cast<size_t>(i)]) : 0.0f;
      }
      sanitizeCurve(s.curve);  // v0.99.7
    }
    ch.amp.env.bipolar = false;  // amplitude is unipolar
    sanitize(ch.amp.env);
    ch.amp.velSens = clampf(ch.amp.velSens, 0.0f, 1.0f, 0.5f);
    ch.amp.pan = clampf(ch.amp.pan, -1.0f, 1.0f, 0.0f);
  }
  for (EnvelopeDef& e : p.envelopes) sanitize(e);
  for (LfoPatch& l : p.lfos) sanitize(l);
  for (ModSlot& m : p.matrix) {
    if (!isValidModSource(static_cast<int>(m.source))) m.source = ModSource::None;
    if (!isValidModSource(static_cast<int>(m.via))) m.via = ModSource::None;
    if (!isValidModDest(static_cast<int>(m.dest))) m.dest = ModDest::None;
    m.amount = clampf(m.amount, -1.0f, 1.0f, 0.0f);
    if (m.sourceCc > 127) m.sourceCc = 127;
    if (m.viaCc > 127) m.viaCc = 127;
  }
  for (WaveSlot& w : p.waves) w.source[kWaveSourceMax - 1] = '\0';
  for (SampleSlot& z : p.samples) {
    z.source[kWaveSourceMax - 1] = '\0';
    z.root = std::min<uint8_t>(z.root, 127);
    z.lowKey = std::min<uint8_t>(z.lowKey, 127);
    z.highKey = std::min<uint8_t>(z.highKey, 127);
    z.lowVel = std::clamp<uint8_t>(z.lowVel, 1, 127);
    z.highVel = std::clamp<uint8_t>(z.highVel, 1, 127);
    z.group = std::min<uint8_t>(z.group, kNumSampleGroups - 1);
    z.fine = clampf(z.fine, -100.0f, 100.0f, 0.0f);
    z.gainDb = clampf(z.gainDb, -60.0f, 12.0f, 0.0f);
  }
  for (ImageSlot& im : p.images) {
    im.source[kWaveSourceMax - 1] = '\0';
    sanitize(im.develop);
  }
  for (TableSlot& t : p.tables) {
    t.source[kWaveSourceMax - 1] = '\0';
    t.rows = std::clamp(t.rows, 1, WavetableData::kMaxFrames);
    if (!isValidTableNormalize(static_cast<int>(t.normalize))) t.normalize = TableNormalize::Row;
  }
  p.gainDb = clampf(p.gainDb, -60.0f, 12.0f, 0.0f);
  updateLyrics(p.lyrics);
}

namespace {

// Inward equal-power fade over `fadeLo` / `fadeHi` steps inside [lo, hi].
// Domain edges (lo == domMin, hi == domMax) are exempt from fading so full-range
// ends remain at unity gain.
float zoneGain1D(int v, int lo, int hi, int fadeLo, int fadeHi, int domMin, int domMax) {
  if (lo > hi || v < lo || v > hi) return 0.0f;
  float g = 1.0f;
  constexpr float kHalfPi = 1.57079632679489661923f;
  if (fadeLo > 0 && lo > domMin) {
    const int d = v - lo + 1;  // 1 at lo .. fadeLo at lo + fadeLo - 1
    if (d <= fadeLo) {
      const float t = static_cast<float>(d) / static_cast<float>(fadeLo + 1);
      g *= std::sin(t * kHalfPi);
    }
  }
  if (fadeHi > 0 && hi < domMax) {
    const int d = hi - v + 1;
    if (d <= fadeHi) {
      const float t = static_cast<float>(d) / static_cast<float>(fadeHi + 1);
      g *= std::sin(t * kHalfPi);
    }
  }
  return g;
}

}  // namespace

float channelKeyGain(const ChannelPatch& ch, int note) {
  return zoneGain1D(note, ch.keyLow, ch.keyHigh, ch.keyFadeLo, ch.keyFadeHi, 0, 127);
}

float channelVelGain(const ChannelPatch& ch, int vel127) {
  return zoneGain1D(vel127, ch.velLow, ch.velHigh, ch.velFadeLo, ch.velFadeHi, 1, 127);
}

float channelSplitGain(const ChannelPatch& ch, int note, float velocity) {
  const float kg = channelKeyGain(ch, note);
  if (kg <= 0.0f) return 0.0f;
  const int vel127 = std::clamp(static_cast<int>(std::lround(velocity * 127.0f)), 1, 127);
  return kg * channelVelGain(ch, vel127);
}

ModDest remapModDestChannel(ModDest d, int dstChannel) {
  if (dstChannel < 0 || dstChannel >= config::kNumChannels) return ModDest::None;
  const ModDestInfo& info = modDestInfo(d);
  if (info.channel < 0) return d;
  switch (info.param) {
    case ChannelParam::Level: return static_cast<ModDest>(static_cast<int>(ModDest::ChALevel) + dstChannel * 4);
    case ChannelParam::Pan: return static_cast<ModDest>(static_cast<int>(ModDest::ChAPan) + dstChannel * 4);
    case ChannelParam::Pitch: return static_cast<ModDest>(static_cast<int>(ModDest::ChAPitch) + dstChannel * 4);
    case ChannelParam::Fine: return static_cast<ModDest>(static_cast<int>(ModDest::ChAFine) + dstChannel * 4);
    case ChannelParam::ModeTarget: return modDestForModeTarget(dstChannel, info.target);
    case ChannelParam::Slot1Target:
      return static_cast<ModDest>(static_cast<int>(ModDest::ASlot1P1) + dstChannel * 16 + info.target);
    case ChannelParam::Slot2Target:
      return static_cast<ModDest>(static_cast<int>(ModDest::ASlot2P1) + dstChannel * 16 + info.target);
    default: return ModDest::None;
  }
}

ChannelCopyResult copyChannel(Patch& p, int srcChannel, int dstChannel) {
  ChannelCopyResult res;
  if (srcChannel < 0 || srcChannel >= config::kNumChannels || dstChannel < 0 || dstChannel >= config::kNumChannels ||
      srcChannel == dstChannel) {
    return res;
  }
  p.channels[static_cast<size_t>(dstChannel)] = p.channels[static_cast<size_t>(srcChannel)];

  // Collect matrix routes targeting srcChannel before touching the matrix.
  std::vector<ModSlot> srcRoutes;
  for (const ModSlot& m : p.matrix) {
    if (m.source == ModSource::None || m.dest == ModDest::None) continue;
    if (modDestInfo(m.dest).channel == srcChannel) srcRoutes.push_back(m);
  }
  // Clear existing routes targeting dstChannel so stale routes do not remain.
  for (ModSlot& m : p.matrix) {
    if (m.dest != ModDest::None && modDestInfo(m.dest).channel == dstChannel) m = ModSlot{};
  }
  // Insert retargeted copies into free slots.
  for (const ModSlot& src : srcRoutes) {
    int freeSlot = -1;
    for (int i = 0; i < config::kNumModSlots; ++i) {
      const ModSlot& m = p.matrix[static_cast<size_t>(i)];
      if (m.source == ModSource::None && m.dest == ModDest::None) {
        freeSlot = i;
        break;
      }
    }
    if (freeSlot < 0) {
      ++res.modSkipped;
      continue;
    }
    ModSlot copy = src;
    copy.dest = remapModDestChannel(src.dest, dstChannel);
    if (copy.dest != ModDest::None) {
      p.matrix[static_cast<size_t>(freeSlot)] = copy;
      ++res.modCopied;
    }
  }
  res.copied = true;
  return res;
}

}  // namespace og
