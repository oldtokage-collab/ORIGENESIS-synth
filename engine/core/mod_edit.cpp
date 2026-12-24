#include "core/mod_edit.h"

#include <algorithm>
#include <cmath>

#include "core/patch.h"
#include "mod/envelope.h"
#include "mod/lfo.h"

namespace og {

EnvelopeDef* envelopeById(Patch& p, int id) {
  if (id >= 0 && id < config::kNumFreeEnvelopes) return &p.envelopes[static_cast<size_t>(id)];
  if (id >= kAmpEnvId && id < kAmpEnvId + config::kNumChannels) return &p.channels[static_cast<size_t>(id - kAmpEnvId)].amp.env;
  return nullptr;
}

const EnvelopeDef* envelopeById(const Patch& p, int id) { return envelopeById(const_cast<Patch&>(p), id); }

float envField(const EnvelopeDef& e, int point, EnvField f) {
  if (point < 0 || point >= e.numPoints) return 0.0f;
  const EnvPoint& pt = e.points[static_cast<size_t>(point)];
  switch (f) {
    case EnvField::Time: return pt.time;
    case EnvField::Level: return pt.level;
    case EnvField::Slope: return pt.slope;
    case EnvField::Curve: return static_cast<float>(pt.curve);
    case EnvField::Group: return static_cast<float>(pt.group);
    case EnvField::VelTime: return pt.velTime;
    case EnvField::VelLevel: return pt.velLevel;
    case EnvField::kCount: break;
  }
  return 0.0f;
}

bool setEnvField(EnvelopeDef& e, int point, EnvField f, float v) {
  if (point < 0 || point >= e.numPoints || !std::isfinite(v)) return false;
  EnvPoint& pt = e.points[static_cast<size_t>(point)];
  switch (f) {
    case EnvField::Time: pt.time = v; break;
    case EnvField::Level: pt.level = v; break;
    case EnvField::Slope: pt.slope = v; break;
    case EnvField::Curve: pt.curve = static_cast<CurveType>(std::clamp(static_cast<int>(std::lround(v)), 0, kCurveTypeCount - 1)); break;
    case EnvField::Group: pt.group = static_cast<AdsrGroup>(std::clamp(static_cast<int>(std::lround(v)), 0, kAdsrGroupCount - 1)); break;
    case EnvField::VelTime: pt.velTime = v; break;
    case EnvField::VelLevel: pt.velLevel = v; break;
    case EnvField::kCount: return false;
  }
  sanitize(e);  // the ranges (no allocation: safe on the audio thread)
  return true;
}

namespace {

const char* const kWaveNames[kLfoWaveCount] = {"sine", "tri", "saw", "square", "s&h", "smooth", "user"};  // screen names
const ParamDesc kLfoParams[kLfoFieldCount] = {
    labelled(pEnum("wave", kWaveNames, kLfoWaveCount, 0.0f), "WAVE"),
    labelled(pWaveRef("user_wave"), "USER WAVE"),
    labelled(pFloat("rate", 0.01f, 50.0f, 2.0f, ParamScale::Log), "RATE", ParamUnit::Hz),
    labelled(pBool("sync", 0.0f), "SYNC"),
    labelled(pFloat("sync_beats", 0.0625f, 64.0f, 1.0f, ParamScale::Log), "BEATS", ParamUnit::None),
    labelled(pFloat("phase", 0.0f, 1.0f, 0.0f), "PHASE", ParamUnit::Percent),
    labelled(pBool("key_restart", 1.0f), "RESTART"),
    labelled(pFloat("fade_ms", 0.0f, 10000.0f, 0.0f), "FADE IN", ParamUnit::Ms),
    labelled(pBool("poly", 1.0f), "POLY"),
};
const ParamLayout kLfoLayout = {kLfoParams, kLfoFieldCount, {-1, -1, -1, -1, -1, -1, -1, -1, -1}};

}  // namespace

const ParamLayout& lfoLayout() { return kLfoLayout; }

float lfoField(const LfoPatch& l, LfoField f) {
  switch (f) {
    case LfoField::Wave: return static_cast<float>(l.wave);
    case LfoField::UserWave: return static_cast<float>(l.userWave);
    case LfoField::Rate: return l.rateHz;
    case LfoField::Sync: return l.sync ? 1.0f : 0.0f;
    case LfoField::SyncBeats: return l.syncBeats;
    case LfoField::Phase: return l.phase;
    case LfoField::KeyRestart: return l.keyRestart ? 1.0f : 0.0f;
    case LfoField::Fade: return l.fadeMs;
    case LfoField::Poly: return l.poly ? 1.0f : 0.0f;
    case LfoField::kCount: break;
  }
  return 0.0f;
}

void setLfoField(LfoPatch& l, LfoField f, float v) {
  if (!std::isfinite(v)) return;
  switch (f) {
    case LfoField::Wave: l.wave = static_cast<LfoWave>(std::clamp(static_cast<int>(std::lround(v)), 0, kLfoWaveCount - 1)); break;
    case LfoField::UserWave: l.userWave = static_cast<int>(std::lround(v)); break;
    case LfoField::Rate: l.rateHz = v; break;
    case LfoField::Sync: l.sync = v >= 0.5f; break;
    case LfoField::SyncBeats: l.syncBeats = v; break;
    case LfoField::Phase: l.phase = v; break;
    case LfoField::KeyRestart: l.keyRestart = v >= 0.5f; break;
    case LfoField::Fade: l.fadeMs = v; break;
    case LfoField::Poly: l.poly = v >= 0.5f; break;
    case LfoField::kCount: return;
  }
  sanitize(l);
}

bool setMatrixAmount(Patch& p, int slot, float amount) {
  if (slot < 0 || slot >= config::kNumModSlots || !std::isfinite(amount)) return false;
  p.matrix[static_cast<size_t>(slot)].amount = std::clamp(amount, -1.0f, 1.0f);
  return true;
}

}  // namespace og
