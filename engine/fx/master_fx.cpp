#include "fx/master_fx.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/dsp_util.h"

namespace og {
namespace {

enum DriveP { DDrive, DTone, DMix };
enum CrushP { CBits, CDown, CMix };
enum ChorusP { HRate, HDepth, HDelay, HMix };
enum TapeP { TWow, TFlutter, TTone, TSat, THiss, TAge, TMix };
enum CombP { MCount, MFreq, MSpread, MFb, MDamp, MMix };
enum DelayP { LTime, LSync, LBeats, LFb, LPing, LTone, LMix };
enum ReverbP { RSize, RDamp, RPre, RWidth, RMix };

inline float softClip(float x) {
  // tanh approximation, exact limits at +-3.
  if (x > 3.0f) return 1.0f;
  if (x < -3.0f) return -1.0f;
  const float x2 = x * x;
  return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

inline float onePole(double fc, double sr) { return static_cast<float>(1.0 - std::exp(-kTwoPi * fc / sr)); }

const int kRvComb[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
const int kRvAp[4] = {556, 441, 341, 225};
constexpr int kRvSpread = 23;

}  // namespace

void MasterFx::Line::init(int minSize) {
  int s = 2;
  while (s < minSize) s <<= 1;
  buf.assign(static_cast<size_t>(s), 0.0f);
  mask = s - 1;
  pos = 0;
}

void MasterFx::Line::clear() {
  std::fill(buf.begin(), buf.end(), 0.0f);
  pos = 0;
}

void MasterFx::prepare(double sampleRate) {
  sr_ = sampleRate > 1000.0 ? sampleRate : 48000.0;
  smooth_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.01 * sr_)));
  const int chorus = static_cast<int>(0.045 * sr_) + 8;
  chL_.init(chorus);
  chR_.init(chorus);
  tpL_.init(static_cast<int>(0.05 * sr_));
  tpR_.init(static_cast<int>(0.05 * sr_));
  for (Line& c : comb_) c.init(static_cast<int>(sr_ / 40.0) + 8);
  dlL_.init(static_cast<int>(2.1 * sr_));
  dlR_.init(static_cast<int>(2.1 * sr_));
  const double k = sr_ / 44100.0;
  for (int i = 0; i < 16; ++i) {
    rvCombLen_[static_cast<size_t>(i)] = static_cast<int>((kRvComb[i % 8] + (i >= 8 ? kRvSpread : 0)) * k);
    rvComb_[static_cast<size_t>(i)].init(rvCombLen_[static_cast<size_t>(i)] + 2);
  }
  for (int i = 0; i < 8; ++i) {
    rvApLen_[static_cast<size_t>(i)] = static_cast<int>((kRvAp[i % 4] + (i >= 4 ? kRvSpread : 0)) * k);
    rvAp_[static_cast<size_t>(i)].init(rvApLen_[static_cast<size_t>(i)] + 2);
  }
  rvPre_.init(static_cast<int>(0.11 * sr_));
  tape_.reset(sr_, 0x7A9E5u);
  reset();
}

void MasterFx::reset() {
  for (Unit& u : units_) u = Unit{};
  bypass_.fill(false);
  nonFinite_ = 0;
  resets_ = 0;
  for (int t = 0; t < kFxCount; ++t) clearUnit(static_cast<FxType>(t));
}

void MasterFx::requestReset() {
  for (int t = 0; t < kFxCount; ++t) {
    Unit& u = units_[static_cast<size_t>(t)];
    if (u.clearing || (u.used && !u.dirty)) {
      startClearUnit(static_cast<FxType>(t));
    } else {
      // Silent: its lines are zero, or cleared before it runs again (dirty).
      resetUnitScalars(static_cast<FxType>(t));
      u.mix = 0.0f;
    }
  }
}

bool MasterFx::clearingAny() const {
  for (const Unit& u : units_) {
    if (u.clearing) return true;
  }
  return false;
}

uint32_t MasterFx::takeNonFinite() {
  const uint32_t c = nonFinite_;
  nonFinite_ = 0;
  return c;
}

uint32_t MasterFx::takeResets() {
  const uint32_t c = resets_;
  resets_ = 0;
  return c;
}

void MasterFx::resetUnitScalars(FxType t) {
  switch (t) {
    case FxType::Drive: drvZ_[0] = drvZ_[1] = 0.0f; break;
    case FxType::Crush: crPhase_ = 0.0f; crHold_[0] = crHold_[1] = 0.0f; break;
    case FxType::Chorus: chPhase_ = 0.0; break;
    case FxType::Tape: tape_.reset(sr_, 0x7A9E5u); break;
    case FxType::MultiComb: combLp_.fill(0.0f); break;
    case FxType::Delay:
      dlTime_ = 0.0f;
      dlLp_[0] = dlLp_[1] = 0.0f;
      break;
    case FxType::Reverb: rvCombLp_.fill(0.0f); break;
  }
}

MasterFx::Line* MasterFx::unitLine(FxType t, int idx) {
  switch (t) {
    case FxType::Drive:
    case FxType::Crush: return nullptr;
    case FxType::Chorus: return idx == 0 ? &chL_ : idx == 1 ? &chR_ : nullptr;
    case FxType::Tape: return idx == 0 ? &tpL_ : idx == 1 ? &tpR_ : nullptr;
    case FxType::MultiComb: return idx >= 0 && idx < 6 ? &comb_[static_cast<size_t>(idx)] : nullptr;
    case FxType::Delay: return idx == 0 ? &dlL_ : idx == 1 ? &dlR_ : nullptr;
    case FxType::Reverb:
      if (idx == 0) return &rvPre_;
      if (idx >= 1 && idx <= 16) return &rvComb_[static_cast<size_t>(idx - 1)];
      if (idx >= 17 && idx <= 24) return &rvAp_[static_cast<size_t>(idx - 17)];
      return nullptr;
  }
  return nullptr;
}

void MasterFx::startClearUnit(FxType t) {
  const int ti = static_cast<int>(t);
  if (!isValidFxType(ti)) return;
  Unit& u = units_[static_cast<size_t>(ti)];
  resetUnitScalars(t);
  u.mix = 0.0f;
  u.dirty = false;
  u.clearLine = 0;
  u.clearOff = 0;
  u.clearing = (unitLine(t, 0) != nullptr);
}

void MasterFx::stepClearUnit(FxType t, size_t budget) {
  const int ti = static_cast<int>(t);
  if (!isValidFxType(ti)) return;
  Unit& u = units_[static_cast<size_t>(ti)];
  while (u.clearing && budget > 0) {
    Line* ln = unitLine(t, u.clearLine);
    if (!ln) {
      u.clearing = false;
      u.used = false;
      u.clearLine = 0;
      u.clearOff = 0;
      return;
    }
    const size_t total = ln->buf.size();
    if (u.clearOff < total) {
      const size_t chunk = std::min(budget, total - u.clearOff);
      std::memset(ln->buf.data() + u.clearOff, 0, chunk * sizeof(float));
      u.clearOff += chunk;
      budget -= chunk;
    }
    if (u.clearOff >= total) {
      ln->pos = 0;
      u.clearOff = 0;
      ++u.clearLine;
    }
  }
  if (u.clearing && !unitLine(t, u.clearLine)) {
    u.clearing = false;
    u.used = false;
    u.clearLine = 0;
    u.clearOff = 0;
  }
}

void MasterFx::clearUnit(FxType t) {
  const int ti = static_cast<int>(t);
  if (!isValidFxType(ti)) return;
  resetUnitScalars(t);
  for (int idx = 0;; ++idx) {
    Line* ln = unitLine(t, idx);
    if (!ln) break;
    ln->clear();
  }
  Unit& u = units_[static_cast<size_t>(ti)];
  u.clearing = false;
  u.used = false;
  u.clearLine = 0;
  u.clearOff = 0;
}

void MasterFx::setBypass(FxType t, bool on) {
  if (isValidFxType(static_cast<int>(t))) bypass_[static_cast<size_t>(t)] = on;
}

bool MasterFx::changed(Unit& u, const float* p) {
  if (u.valid && std::memcmp(u.cache.data(), p, sizeof(float) * kMaxFxParams) == 0) return false;
  std::memcpy(u.cache.data(), p, sizeof(float) * kMaxFxParams);
  u.valid = true;
  return true;
}

void MasterFx::process(const FxPatch& fx, double tempo, float* l, float* r, int n, int from, int to) {
  from = std::clamp(from, 0, kFxCount);
  to = std::clamp(to, from, kFxCount);
  if (n <= 0 || from >= to) return;

  // Entry safety net: never allow NaN/Inf into any FX unit's feedback state.
  for (int i = 0; i < n; ++i) {
    if (!std::isfinite(l[i]) || !std::isfinite(r[i])) {
      l[i] = r[i] = 0.0f;
      ++nonFinite_;
    }
  }

  // Per-call chunk budget for progressive buffer zeroing (~1024 floats per 32-sample
  // sub-chunk = 16 KB per 128-sample block, <10 us on Cardputer Zero).
  const size_t clearBudget = std::max<size_t>(256u, static_cast<size_t>(n) * 32u);

  const size_t tFrom = static_cast<size_t>(from);
  const size_t tTo = static_cast<size_t>(to);
  for (size_t ti = tFrom; ti < tTo; ++ti) {
    const FxType type = static_cast<FxType>(ti);
    Unit& u = units_[ti];
    if (u.clearing) {
      // Hold this FX unit's wet output at 0 while its buffers finish zeroing.
      u.mix = 0.0f;
      stepClearUnit(type, clearBudget);
      continue;
    }
    const float* p = fx.units[ti].params.data();
    const float mixT = p[fxMixIndex(type)];
    const bool tail = type == FxType::Delay || type == FxType::Reverb;
    // Skip the unit when it is silent: mix 0, or (Drive..MultiComb) bypassed
    // with the fade finished. Delay / Reverb keep running while bypassed
    // (their input is closed, the tail dies away).
    const bool byp = bypass_[ti];
    bool silent;
    if (tail) {
      silent = mixT <= 0.0f && u.mix < 1e-5f;
      if (silent) u.mix = 0.0f;
    } else if (byp && u.gate <= 0.0f) {
      silent = true;
      u.mix = mixT;  // only the shortcut fade runs on resume
    } else {
      silent = mixT <= 0.0f && u.mix < 1e-5f;
      if (silent) u.mix = 0.0f;
    }
    if (silent) {
      u.gate = byp ? 0.0f : 1.0f;
      u.dirty = true;
      continue;
    }
    if (u.dirty) {
      clearUnit(type);
      u.dirty = false;
    }
    u.used = true;
    switch (type) {
      case FxType::Drive: runDrive(u, p, l, r, n); break;
      case FxType::Crush: runCrush(u, p, l, r, n); break;
      case FxType::Chorus: runChorus(u, p, l, r, n); break;
      case FxType::Tape: runTape(u, p, l, r, n); break;
      case FxType::MultiComb: runComb(u, p, l, r, n); break;
      case FxType::Delay: runDelay(u, p, tempo, l, r, n); break;
      case FxType::Reverb: runReverb(u, p, l, r, n); break;
    }
    // Post-unit safety net: if this unit ever emits NaN/Inf, zero those samples
    // and trigger a progressive reset of the contaminated unit immediately.
    bool unitBad = false;
    for (int i = 0; i < n; ++i) {
      if (!std::isfinite(l[i]) || !std::isfinite(r[i])) {
        l[i] = r[i] = 0.0f;
        ++nonFinite_;
        unitBad = true;
      }
    }
    if (unitBad) {
      startClearUnit(type);
      stepClearUnit(type, clearBudget);
      ++resets_;
    }
  }
}

// Per-sample smoothing of the mix and the shortcut fade; returns the wet
// amount for Drive..MultiComb (mix x gate).
#define OG_FX_STEP(u, mixT, byp)                                                  \
  u.mix += ((mixT) - u.mix) * smooth_;                                           \
  if (byp) {                                                                      \
    u.gate = std::max(0.0f, u.gate - 1.0f / kBypassFade);                         \
  } else {                                                                        \
    u.gate = std::min(1.0f, u.gate + 1.0f / kBypassFade);                         \
  }

void MasterFx::runDrive(Unit& u, const float* p, float* l, float* r, int n) {
  if (changed(u, p)) {
    const float d = clampf(p[DDrive], 0.0f, 1.0f);
    drvG_ = 1.0f + 24.0f * d * d;
    drvComp_ = 1.0f / std::sqrt(drvG_);
    drvLp_ = onePole(1000.0 * std::pow(18.0, static_cast<double>(p[DTone])), sr_);
  }
  const bool byp = bypass_[static_cast<size_t>(FxType::Drive)];
  for (int i = 0; i < n; ++i) {
    OG_FX_STEP(u, p[DMix], byp)
    const float w = u.mix * u.gate;
    float* io[2] = {l + i, r + i};
    for (int c = 0; c < 2; ++c) {
      const float x = *io[c];
      const float y = softClip(drvG_ * x) * drvComp_;
      drvZ_[c] += drvLp_ * (y - drvZ_[c]);
      *io[c] = x + w * (drvZ_[c] - x);
    }
  }
}

void MasterFx::runCrush(Unit& u, const float* p, float* l, float* r, int n) {
  if (changed(u, p)) {
    crStep_ = 2.0f / std::exp2(clampf(p[CBits], 2.0f, 16.0f));
    crDs_ = clampf(p[CDown], 1.0f, 32.0f);
  }
  const bool byp = bypass_[static_cast<size_t>(FxType::Crush)];
  for (int i = 0; i < n; ++i) {
    OG_FX_STEP(u, p[CMix], byp)
    const float w = u.mix * u.gate;
    crPhase_ += 1.0f;
    if (crPhase_ >= crDs_) {
      crPhase_ -= crDs_;
      crHold_[0] = std::round(l[i] / crStep_) * crStep_;
      crHold_[1] = std::round(r[i] / crStep_) * crStep_;
    }
    l[i] += w * (crHold_[0] - l[i]);
    r[i] += w * (crHold_[1] - r[i]);
  }
}

void MasterFx::runChorus(Unit& u, const float* p, float* l, float* r, int n) {
  const bool byp = bypass_[static_cast<size_t>(FxType::Chorus)];
  const double inc = p[HRate] / sr_;
  const float base = p[HDelay] * static_cast<float>(sr_) / 1000.0f;
  const float depth = clampf(p[HDepth], 0.0f, 1.0f) * 3.0f * static_cast<float>(sr_) / 1000.0f;
  for (int i = 0; i < n; ++i) {
    OG_FX_STEP(u, p[HMix], byp)
    const float w = u.mix * u.gate;
    chPhase_ += inc;
    if (chPhase_ >= 1.0) chPhase_ -= 1.0;
    const double q = chPhase_ + 0.25 >= 1.0 ? chPhase_ - 0.75 : chPhase_ + 0.25;
    const float sl = sineLookup(chPhase_), sr = sineLookup(q);
    chL_.push(l[i]);
    chR_.push(r[i]);
    const float wl = chL_.tapFrac(base + depth * (1.0f + sl) * 0.5f);
    const float wr = chR_.tapFrac(base + depth * (1.0f + sr) * 0.5f);
    l[i] += w * (wl - l[i]);
    r[i] += w * (wr - r[i]);
  }
}

void MasterFx::runTape(Unit& u, const float* p, float* l, float* r, int n) {
  if (changed(u, p)) {
    TapeColorParams c;
    c.wow = p[TWow];
    c.flutter = p[TFlutter];
    c.tone = p[TTone];
    c.saturation = p[TSat];
    c.hiss = p[THiss];
    c.age = p[TAge];
    tape_.setParams(c);
  }
  const bool byp = bypass_[static_cast<size_t>(FxType::Tape)];
  // The speed wobble of the tape becomes a modulated delay (pitch wobble).
  const float base = 0.015f * static_cast<float>(sr_);
  const float depth = 0.5f * static_cast<float>(sr_);
  const float maxD = static_cast<float>(tpL_.mask - 4);
  for (int i = 0; i < n; ++i) {
    OG_FX_STEP(u, p[TMix], byp)
    const float w = u.mix * u.gate;
    const float speed = tape_.tick();
    const float d = clampf(base + (speed - 1.0f) * depth, 2.0f, maxD);
    tpL_.push(l[i]);
    tpR_.push(r[i]);
    const float wl = tape_.color(tpL_.tapFrac(d), 0);
    const float wr = tape_.color(tpR_.tapFrac(d), 1);
    l[i] += w * (wl - l[i]);
    r[i] += w * (wr - r[i]);
  }
}

void MasterFx::runComb(Unit& u, const float* p, float* l, float* r, int n) {
  if (changed(u, p)) {
    combN_ = std::clamp(static_cast<int>(p[MCount]), 1, 6);
    combFb_ = clampf(p[MFb], 0.0f, 0.97f);
    combDamp_ = clampf(p[MDamp], 0.0f, 1.0f) * 0.9f;
    const float maxD = static_cast<float>(comb_[0].mask - 4);
    for (int k = 0; k < combN_; ++k) {
      const float f = p[MFreq] * (1.0f + (p[MSpread] - 1.0f) * static_cast<float>(k) / std::max(1, combN_ - 1));
      combDelay_[static_cast<size_t>(k)] = clampf(static_cast<float>(sr_) / f, 2.0f, maxD);
    }
    const int perSide = combN_ == 1 ? 1 : (combN_ + 1) / 2;
    combNorm_ = std::sqrt(1.0f - combFb_ * combFb_) / std::sqrt(static_cast<float>(perSide));
  }
  const bool byp = bypass_[static_cast<size_t>(FxType::MultiComb)];
  for (int i = 0; i < n; ++i) {
    OG_FX_STEP(u, p[MMix], byp)
    const float w = u.mix * u.gate;
    const float in = 0.5f * (l[i] + r[i]);
    float wl = 0.0f, wr = 0.0f;
    for (int k = 0; k < combN_; ++k) {
      Line& c = comb_[static_cast<size_t>(k)];
      const float del = c.tapFrac(combDelay_[static_cast<size_t>(k)] - 1.0f);
      float& lp = combLp_[static_cast<size_t>(k)];
      lp = del + combDamp_ * (lp - del);
      const float y = in + combFb_ * lp;
      c.push(y);
      if (combN_ == 1) {
        wl += y;
        wr += y;
      } else if (k % 2 == 0) {
        wl += y;
      } else {
        wr += y;
      }
    }
    l[i] += w * (wl * combNorm_ - l[i]);
    r[i] += w * (wr * combNorm_ - r[i]);
  }
}

void MasterFx::runDelay(Unit& u, const float* p, double tempo, float* l, float* r, int n) {
  if (changed(u, p)) dlTone_ = onePole(800.0 * std::pow(20.0, static_cast<double>(p[LTone])), sr_);
  const bool byp = bypass_[static_cast<size_t>(FxType::Delay)];
  const double sec = p[LSync] >= 0.5f ? p[LBeats] * 60.0 / std::max(20.0, tempo) : p[LTime] / 1000.0;
  const float target = clampf(static_cast<float>(sec * sr_), 2.0f, static_cast<float>(dlL_.mask - 4));
  if (dlTime_ <= 0.0f) dlTime_ = target;
  const float tSmooth = static_cast<float>(1.0 - std::exp(-1.0 / (0.05 * sr_)));
  const float fb = clampf(p[LFb], 0.0f, 0.95f);
  const bool ping = p[LPing] >= 0.5f;
  for (int i = 0; i < n; ++i) {
    OG_FX_STEP(u, p[LMix], byp)
    dlTime_ += (target - dlTime_) * tSmooth;
    const float yl = dlL_.tapFrac(dlTime_ - 1.0f);
    const float yr = dlR_.tapFrac(dlTime_ - 1.0f);
    dlLp_[0] += dlTone_ * (yl - dlLp_[0]);
    dlLp_[1] += dlTone_ * (yr - dlLp_[1]);
    // The shortcut closes the input only: the echoes die away.
    const float inL = l[i] * u.gate, inR = r[i] * u.gate;
    if (ping) {
      dlL_.push(0.5f * (inL + inR) + fb * dlLp_[1]);
      dlR_.push(fb * dlLp_[0]);
    } else {
      dlL_.push(inL + fb * dlLp_[0]);
      dlR_.push(inR + fb * dlLp_[1]);
    }
    l[i] += u.mix * (yl - l[i]);
    r[i] += u.mix * (yr - r[i]);
  }
}

void MasterFx::runReverb(Unit& u, const float* p, float* l, float* r, int n) {
  if (changed(u, p)) {
    rvFb_ = 0.7f + 0.28f * clampf(p[RSize], 0.0f, 1.0f);
    rvDamp_ = 0.4f * clampf(p[RDamp], 0.0f, 1.0f);
    const float width = clampf(p[RWidth], 0.0f, 1.0f);
    rvWet1_ = 0.5f * width + 0.5f;
    rvWet2_ = 0.5f * (1.0f - width);
    rvPreLen_ = std::clamp(static_cast<int>(p[RPre] * sr_ / 1000.0), 0, rvPre_.mask - 2);
  }
  const bool byp = bypass_[static_cast<size_t>(FxType::Reverb)];
  for (int i = 0; i < n; ++i) {
    OG_FX_STEP(u, p[RMix], byp)
    rvPre_.push((l[i] + r[i]) * 0.015f * u.gate);  // the shortcut closes the input only
    const float in = rvPre_.tap(rvPreLen_);
    float out[2] = {0.0f, 0.0f};
    for (int c = 0; c < 2; ++c) {
      float acc = 0.0f;
      for (int k = 0; k < 8; ++k) {
        const size_t j = static_cast<size_t>(c * 8 + k);
        Line& cb = rvComb_[j];
        const float y = cb.tap(rvCombLen_[j] - 1);
        rvCombLp_[j] = y + rvDamp_ * (rvCombLp_[j] - y);
        cb.push(in + rvFb_ * rvCombLp_[j]);
        acc += y;
      }
      for (int k = 0; k < 4; ++k) {
        const size_t j = static_cast<size_t>(c * 4 + k);
        Line& ap = rvAp_[j];
        const float b = ap.tap(rvApLen_[j] - 1);
        ap.push(acc + 0.5f * b);
        acc = b - acc;
      }
      out[c] = acc;
    }
    const float wl = 3.0f * (out[0] * rvWet1_ + out[1] * rvWet2_);
    const float wr = 3.0f * (out[1] * rvWet1_ + out[0] * rvWet2_);
    l[i] += u.mix * (wl - l[i]);
    r[i] += u.mix * (wr - r[i]);
  }
}

#undef OG_FX_STEP

float MasterFx::cpuCost(const FxPatch& fx) {
  // og_bench --calibrate "FX <unit> (mix 0.5)" minus without (ns per sample,
  // stereo), on the CardputerZero, governor performance, v0.98.2.
  // MultiComb: 73.7 + 62.7 per comb.
  static const float kCost[kFxCount] = {149.0f, 75.4f, 132.1f, 610.4f, 0.0f, 142.7f, 920.4f};
  float c = 0.0f;
  for (int t = 0; t < kFxCount; ++t) {
    const FxType type = static_cast<FxType>(t);
    const float* p = fx.units[static_cast<size_t>(t)].params.data();
    if (p[fxMixIndex(type)] <= 0.0f) continue;
    c += type == FxType::MultiComb ? 73.7f + 62.7f * std::clamp(p[MCount], 1.0f, 6.0f) : kCost[t];
  }
  return c;
}

}  // namespace og
