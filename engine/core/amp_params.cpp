#include "core/amp_params.h"

#include "core/patch.h"
#include "mod/envelope.h"

namespace og {

namespace {

const ParamDesc kParams[kAmpParamCount] = {
    labelled(pFloat("level", 0.0f, 1.0f, 0.8f), "LEVEL", ParamUnit::Percent),
    labelled(pFloat("pan", -1.0f, 1.0f, 0.0f), "PAN", ParamUnit::None, 0.05f, 0.25f),
    labelled(pFloat("vel_sens", 0.0f, 1.0f, 0.5f), "VEL SENS", ParamUnit::Percent),
    labelled(pFloat("amp_pan", -1.0f, 1.0f, 0.0f), "AMP PAN", ParamUnit::None, 0.05f, 0.25f),
    labelled(pInt("transpose", -48.0f, 48.0f, 0.0f), "TRANSPOSE", ParamUnit::Semi),
    labelled(pFloat("fine", -100.0f, 100.0f, 0.0f), "FINE", ParamUnit::Cent),
    labelled(pFloat("adsr_attack", 0.0f, kMasterAdsrMaxTime, 1.0f), "ALL ATTACK", ParamUnit::Ratio, 0.05f, 0.5f),
    labelled(pFloat("adsr_decay", 0.0f, kMasterAdsrMaxTime, 1.0f), "ALL DECAY", ParamUnit::Ratio, 0.05f, 0.5f),
    labelled(pFloat("adsr_sustain", 0.0f, kMasterAdsrMaxSustain, 1.0f), "ALL SUSTAIN", ParamUnit::Ratio, 0.05f, 0.25f),
    labelled(pFloat("adsr_release", 0.0f, kMasterAdsrMaxTime, 1.0f), "ALL RELEASE", ParamUnit::Ratio, 0.05f, 0.5f),
};
const ParamLayout kLayout = {kParams, kAmpParamCount, {-1, -1, -1, -1, -1, -1, -1, -1, -1}};

}  // namespace

const ParamLayout& ampLayout() { return kLayout; }

float ampParam(const Patch& p, int ch, int i) {
  if (ch < 0 || ch >= config::kNumChannels || i < 0 || i >= kAmpParamCount) return 0.0f;
  const ChannelPatch& c = p.channels[static_cast<size_t>(ch)];
  switch (static_cast<AmpParam>(i)) {
    case AmpParam::Level: return c.level;
    case AmpParam::Pan: return c.pan;
    case AmpParam::VelSens: return c.amp.velSens;
    case AmpParam::AmpPan: return c.amp.pan;
    case AmpParam::Transpose: return static_cast<float>(c.transpose);
    case AmpParam::Fine: return c.fine;
    case AmpParam::AdsrA: return p.masterAdsr.attack;
    case AmpParam::AdsrD: return p.masterAdsr.decay;
    case AmpParam::AdsrS: return p.masterAdsr.sustain;
    case AmpParam::AdsrR: return p.masterAdsr.release;
    case AmpParam::kCount: break;
  }
  return 0.0f;
}

bool setAmpParam(Patch& p, int ch, int i, float v) {
  if (ch < 0 || ch >= config::kNumChannels || i < 0 || i >= kAmpParamCount) return false;
  v = kLayout.clampValue(i, v);
  ChannelPatch& c = p.channels[static_cast<size_t>(ch)];
  switch (static_cast<AmpParam>(i)) {
    case AmpParam::Level: c.level = v; break;
    case AmpParam::Pan: c.pan = v; break;
    case AmpParam::VelSens: c.amp.velSens = v; break;
    case AmpParam::AmpPan: c.amp.pan = v; break;
    case AmpParam::Transpose: c.transpose = static_cast<int>(v); break;
    case AmpParam::Fine: c.fine = v; break;
    case AmpParam::AdsrA: p.masterAdsr.attack = v; break;
    case AmpParam::AdsrD: p.masterAdsr.decay = v; break;
    case AmpParam::AdsrS: p.masterAdsr.sustain = v; break;
    case AmpParam::AdsrR: p.masterAdsr.release = v; break;
    case AmpParam::kCount: return false;
  }
  return true;
}

namespace {

const ParamDesc kSplitParams[kSplitParamCount] = {
    labelled(pBool("key_track", 1.0f), "KEY TRACK"),
    labelled(pInt("fixed_note", 0.0f, 127.0f, 60.0f), "FIXED NOTE", ParamUnit::Note, 1.0f, 12.0f),
    labelled(pInt("key_low", 0.0f, 127.0f, 0.0f), "KEY LO", ParamUnit::Note, 1.0f, 12.0f),
    labelled(pInt("key_high", 0.0f, 127.0f, 127.0f), "KEY HI", ParamUnit::Note, 1.0f, 12.0f),
    labelled(pInt("key_fade_lo", 0.0f, 24.0f, 0.0f), "KEY FADE LO", ParamUnit::Semi, 1.0f, 4.0f),
    labelled(pInt("key_fade_hi", 0.0f, 24.0f, 0.0f), "KEY FADE HI", ParamUnit::Semi, 1.0f, 4.0f),
    labelled(pInt("vel_low", 1.0f, 127.0f, 1.0f), "VEL LO", ParamUnit::None, 1.0f, 16.0f),
    labelled(pInt("vel_high", 1.0f, 127.0f, 127.0f), "VEL HI", ParamUnit::None, 1.0f, 16.0f),
    labelled(pInt("vel_fade_lo", 0.0f, 64.0f, 0.0f), "VEL FADE LO", ParamUnit::None, 1.0f, 8.0f),
    labelled(pInt("vel_fade_hi", 0.0f, 64.0f, 0.0f), "VEL FADE HI", ParamUnit::None, 1.0f, 8.0f),
};
const ParamLayout kSplitLayout = {kSplitParams, kSplitParamCount, {-1, -1, -1, -1, -1, -1, -1, -1, -1}};

}  // namespace

const ParamLayout& splitLayout() { return kSplitLayout; }

float splitParam(const Patch& p, int ch, int i) {
  if (ch < 0 || ch >= config::kNumChannels || i < 0 || i >= kSplitParamCount) return 0.0f;
  const ChannelPatch& c = p.channels[static_cast<size_t>(ch)];
  switch (static_cast<SplitParam>(i)) {
    case SplitParam::KeyTrack: return c.keyTrack ? 1.0f : 0.0f;
    case SplitParam::FixedNote: return static_cast<float>(c.fixedNote);
    case SplitParam::KeyLow: return static_cast<float>(c.keyLow);
    case SplitParam::KeyHigh: return static_cast<float>(c.keyHigh);
    case SplitParam::KeyFadeLo: return static_cast<float>(c.keyFadeLo);
    case SplitParam::KeyFadeHi: return static_cast<float>(c.keyFadeHi);
    case SplitParam::VelLow: return static_cast<float>(c.velLow);
    case SplitParam::VelHigh: return static_cast<float>(c.velHigh);
    case SplitParam::VelFadeLo: return static_cast<float>(c.velFadeLo);
    case SplitParam::VelFadeHi: return static_cast<float>(c.velFadeHi);
    case SplitParam::kCount: break;
  }
  return 0.0f;
}

bool setSplitParam(Patch& p, int ch, int i, float v) {
  if (ch < 0 || ch >= config::kNumChannels || i < 0 || i >= kSplitParamCount) return false;
  v = kSplitLayout.clampValue(i, v);
  ChannelPatch& c = p.channels[static_cast<size_t>(ch)];
  switch (static_cast<SplitParam>(i)) {
    case SplitParam::KeyTrack: c.keyTrack = v >= 0.5f; break;
    case SplitParam::FixedNote: c.fixedNote = static_cast<uint8_t>(v); break;
    case SplitParam::KeyLow:
      c.keyLow = static_cast<uint8_t>(v);
      if (c.keyLow > c.keyHigh) c.keyHigh = c.keyLow;
      break;
    case SplitParam::KeyHigh:
      c.keyHigh = static_cast<uint8_t>(v);
      if (c.keyHigh < c.keyLow) c.keyLow = c.keyHigh;
      break;
    case SplitParam::KeyFadeLo: c.keyFadeLo = static_cast<uint8_t>(v); break;
    case SplitParam::KeyFadeHi: c.keyFadeHi = static_cast<uint8_t>(v); break;
    case SplitParam::VelLow:
      c.velLow = static_cast<uint8_t>(v);
      if (c.velLow > c.velHigh) c.velHigh = c.velLow;
      break;
    case SplitParam::VelHigh:
      c.velHigh = static_cast<uint8_t>(v);
      if (c.velHigh < c.velLow) c.velLow = c.velHigh;
      break;
    case SplitParam::VelFadeLo: c.velFadeLo = static_cast<uint8_t>(v); break;
    case SplitParam::VelFadeHi: c.velFadeHi = static_cast<uint8_t>(v); break;
    case SplitParam::kCount: return false;
  }
  return true;
}

}  // namespace og
