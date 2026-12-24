#include "mod/envelope.h"

#include <algorithm>
#include <cmath>

namespace og {
namespace {

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

inline bool finite(float v) { return std::isfinite(v); }

// Maximum exponent used by the slope curve. slope = +-1 gives a very strong
// exponential shape (about -52 dB in the first 10% of a decay).
constexpr float kSlopeK = 6.0f;

}  // namespace

bool sanitize(EnvelopeDef& env) {
  bool changed = false;
  auto fix = [&changed](auto& field, auto value) {
    if (field != value) {
      field = value;
      changed = true;
    }
  };
  if (!isValidTimeUnit(static_cast<int>(env.unit))) fix(env.unit, TimeUnit::Milliseconds);
  if (!isValidLoopMode(static_cast<int>(env.loopMode))) fix(env.loopMode, LoopMode::Off);
  fix(env.numPoints, std::clamp(env.numPoints, 1, config::kMaxEnvPoints));
  const float maxTime = env.unit == TimeUnit::Beats ? kEnvMaxTimeBeats : kEnvMaxTimeMs;
  const float lo = env.bipolar ? -1.0f : 0.0f;
  for (int i = 0; i < config::kMaxEnvPoints; ++i) {
    EnvPoint& p = env.points[i];
    if (i >= env.numPoints) {
      if (!(p.time == 0.0f && p.level == 0.0f)) {
        p = EnvPoint{};
        changed = true;
      }
      continue;
    }
    fix(p.time, finite(p.time) ? clampf(p.time, 0.0f, maxTime) : 0.0f);
    if (i == 0) fix(p.time, 0.0f);
    fix(p.level, finite(p.level) ? clampf(p.level, lo, 1.0f) : 0.0f);
    fix(p.slope, finite(p.slope) ? clampf(p.slope, -1.0f, 1.0f) : 0.0f);
    fix(p.velTime, finite(p.velTime) ? clampf(p.velTime, -1.0f, 1.0f) : 0.0f);
    fix(p.velLevel, finite(p.velLevel) ? clampf(p.velLevel, -1.0f, 1.0f) : 0.0f);
    if (!isValidCurveType(static_cast<int>(p.curve))) fix(p.curve, CurveType::Slope);
    if (!isValidAdsrGroup(static_cast<int>(p.group))) fix(p.group, AdsrGroup::None);
  }
  if (env.sustainPoint < -1 || env.sustainPoint >= env.numPoints) fix(env.sustainPoint, -1);
  if (env.loopMode != LoopMode::Off) {
    const bool ok = env.loopStart >= 0 && env.loopEnd < env.numPoints &&
                    env.loopStart < env.loopEnd;
    if (!ok) {
      fix(env.loopMode, LoopMode::Off);
      fix(env.loopStart, 0);
      fix(env.loopEnd, 0);
    }
  }
  return changed;
}

bool sanitize(MasterAdsr& a) {
  MasterAdsr before = a;
  auto t = [](float v) { return finite(v) ? clampf(v, 0.0f, kMasterAdsrMaxTime) : 1.0f; };
  a.attack = t(a.attack);
  a.decay = t(a.decay);
  a.release = t(a.release);
  a.sustain = finite(a.sustain) ? clampf(a.sustain, 0.0f, kMasterAdsrMaxSustain) : 1.0f;
  return before.attack != a.attack || before.decay != a.decay || before.sustain != a.sustain ||
         before.release != a.release;
}

float envCurve(float x, float slope) {
  x = clampf(x, 0.0f, 1.0f);
  if (std::fabs(slope) < 1e-4f) return x;
  const float k = slope * kSlopeK;
  // (1 - e^{-kx}) / (1 - e^{-k}): k > 0 rises fast first, k < 0 rises slowly.
  return (1.0f - std::exp(-k * x)) / (1.0f - std::exp(-k));
}

float envPointTimeMs(const EnvelopeDef& env, int i, float velocity, double tempo,
                     const MasterAdsr& adsr) {
  const EnvPoint& p = env.points[i];
  double ms = p.time;
  if (env.unit == TimeUnit::Beats) {
    const double bpm = tempo > 1.0 ? tempo : 1.0;
    ms = p.time * 60000.0 / bpm;
  }
  if (p.velTime != 0.0f) {
    ms *= std::exp2(-p.velTime * 4.0f * (velocity - 0.5f));
  }
  switch (p.group) {
    case AdsrGroup::Attack: ms *= adsr.attack; break;
    case AdsrGroup::Decay:
    case AdsrGroup::Sustain: ms *= adsr.decay; break;
    case AdsrGroup::Release: ms *= adsr.release; break;
    case AdsrGroup::None: break;
  }
  return static_cast<float>(ms);
}

float envPointLevel(const EnvelopeDef& env, int i, float velocity, const MasterAdsr& adsr) {
  const EnvPoint& p = env.points[i];
  float level = p.level;
  const float a = p.velLevel;
  if (a > 0.0f) {
    level *= 1.0f - a + a * velocity;
  } else if (a < 0.0f) {
    level *= 1.0f + a * velocity;
  }
  if (p.group == AdsrGroup::Sustain) level *= adsr.sustain;
  return clampf(level, env.bipolar ? -1.0f : 0.0f, 1.0f);
}

// --- Templates --------------------------------------------------------------

EnvelopeDef envConstant(float level) {
  EnvelopeDef e;
  e.numPoints = 1;
  e.points[0].level = level;
  return e;
}

EnvelopeDef envAdsr(float a, float d, float s, float r) {
  EnvelopeDef e;
  e.numPoints = 4;
  e.points[0] = EnvPoint{0.0f, 0.0f};
  e.points[1] = EnvPoint{a, 1.0f, CurveType::Slope, 0.2f, AdsrGroup::Attack};
  e.points[2] = EnvPoint{d, s, CurveType::Slope, 0.7f, AdsrGroup::Sustain};
  e.points[3] = EnvPoint{r, 0.0f, CurveType::Slope, 0.7f, AdsrGroup::Release};
  e.sustainPoint = 2;
  return e;
}

EnvelopeDef envPercussive(float a, float d) {
  EnvelopeDef e;
  e.numPoints = 3;
  e.points[0] = EnvPoint{0.0f, 0.0f};
  e.points[1] = EnvPoint{a, 1.0f, CurveType::Slope, 0.0f, AdsrGroup::Attack};
  e.points[2] = EnvPoint{d, 0.0f, CurveType::Slope, 0.8f, AdsrGroup::Decay};
  return e;
}

EnvelopeDef envSwell(float a, float r) {
  EnvelopeDef e;
  e.numPoints = 3;
  e.points[0] = EnvPoint{0.0f, 0.0f};
  e.points[1] = EnvPoint{a, 1.0f, CurveType::Slope, -0.5f, AdsrGroup::Attack};
  e.points[2] = EnvPoint{r, 0.0f, CurveType::Slope, 0.6f, AdsrGroup::Release};
  e.sustainPoint = 1;
  return e;
}

EnvelopeDef envGatePattern(uint32_t mask, int steps, float stepBeats) {
  steps = std::clamp(steps, 1, 16);
  if (!(stepBeats > 0.0f)) stepBeats = 0.25f;
  // Two points per step: a short ramp to the step level, then a hold.
  const float ramp = std::min(stepBeats * 0.08f, 0.01f);
  EnvelopeDef e;
  e.unit = TimeUnit::Beats;
  int n = 0;
  e.points[n++] = EnvPoint{0.0f, 0.0f};
  for (int s = 0; s < steps; ++s) {
    const float lv = (mask >> s) & 1u ? 1.0f : 0.0f;
    e.points[n++] = EnvPoint{ramp, lv};
    e.points[n++] = EnvPoint{stepBeats - ramp, lv};
  }
  e.loopMode = LoopMode::WhileHeld;
  e.loopStart = 0;
  e.loopEnd = n - 1;
  e.points[n++] = EnvPoint{ramp * 2.0f, 0.0f, CurveType::Slope, 0.5f, AdsrGroup::Release};
  e.numPoints = n;
  return e;
}

EnvelopeDef envRandomSteps(int steps, float stepBeats, uint32_t seed, bool bipolar) {
  steps = std::clamp(steps, 1, config::kMaxEnvPoints - 1);
  if (!(stepBeats > 0.0f)) stepBeats = 0.25f;
  EnvelopeDef e;
  e.unit = TimeUnit::Beats;
  e.bipolar = bipolar;
  uint32_t x = seed ? seed : 0x9E3779B9u;
  auto next = [&x]() {
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return static_cast<float>(x & 0xFFFFFF) / static_cast<float>(0xFFFFFF);
  };
  int n = 0;
  e.points[n++] = EnvPoint{0.0f, 0.0f};
  for (int s = 0; s < steps; ++s) {
    const float r = next();
    e.points[n++] = EnvPoint{stepBeats, bipolar ? r * 2.0f - 1.0f : r, CurveType::Step};
  }
  e.numPoints = n;
  e.loopMode = steps > 1 ? LoopMode::Always : LoopMode::Off;
  e.loopStart = 0;
  e.loopEnd = n - 1;
  return e;
}

// --- Runner -----------------------------------------------------------------

void EnvelopeRunner::reset(float value) {
  state_ = State::Done;
  held_ = false;
  exitLoop_ = endFade_ = false;
  seg_ = 0;
  pos_ = len_ = 0.0;
  value_ = start_ = target_ = value;
}

int EnvelopeRunner::releaseIndex(const EnvelopeDef& env) const {
  if (env.sustainPoint >= 0) return env.sustainPoint;
  if (env.loopMode == LoopMode::WhileHeld) return env.loopEnd;
  if (amp_ && env.loopMode == LoopMode::Always) return env.loopEnd;
  return -1;
}

void EnvelopeRunner::start(const EnvelopeDef& env, const Context& ctx, bool fromCurrent,
                           bool ampMode) {
  held_ = true;
  guard_ = 0;
  amp_ = ampMode;
  exitLoop_ = false;
  endFade_ = false;
  if (!fromCurrent) {
    MasterAdsr def;
    value_ = envPointLevel(env, 0, ctx.velocity, ctx.adsr ? *ctx.adsr : def);
  }
  start_ = target_ = value_;
  state_ = State::Running;
  seg_ = 0;
  reachPoint(env, ctx, 0);
}

void EnvelopeRunner::release(const EnvelopeDef& env, const Context& ctx) {
  if (!held_) return;
  held_ = false;
  if (state_ == State::Done) return;
  if (amp_) exitLoop_ = true;
  if (endFade_) return;
  const int r = releaseIndex(env);
  guard_ = 0;
  if (r < 0) {
    // One-shot: the key-up does not change the envelope. (A frozen
    // zero-length loop of an amp envelope is ended here.)
    if (amp_ && state_ == State::Sustaining) startEndFade(ctx);
    return;
  }
  if (state_ == State::Sustaining || seg_ <= r) {
    state_ = State::Running;
    if (r >= env.numPoints - 1) {
      if (amp_) {
        startEndFade(ctx);
      } else {
        state_ = State::Done;
      }
    } else {
      enterSegment(env, ctx, r + 1);
    }
  }
}

void EnvelopeRunner::startEndFade(const Context& ctx) {
  const float rel = ctx.adsr ? ctx.adsr->release : 1.0f;
  endFade_ = true;
  state_ = State::Running;
  start_ = value_;
  target_ = 0.0f;
  curve_ = CurveType::Slope;
  slope_ = 0.5f;
  pos_ = 0.0;
  len_ = std::max(1.0, static_cast<double>(kAmpEndFadeMs * rel) * ctx.sampleRate / 1000.0);
  if (std::fabs(value_) < 1e-5f) {
    value_ = 0.0f;
    state_ = State::Done;
  }
}

void EnvelopeRunner::reachPoint(const EnvelopeDef& env, const Context& ctx, int i) {
  if (endFade_) {
    value_ = 0.0f;
    state_ = State::Done;
    return;
  }
  if (held_ && i == env.sustainPoint) {
    state_ = State::Sustaining;
    return;
  }
  const bool looping = !exitLoop_ && (env.loopMode == LoopMode::Always ||
                                      (env.loopMode == LoopMode::WhileHeld && held_));
  if (looping && i == env.loopEnd) {
    enterSegment(env, ctx, env.loopStart + 1);
    return;
  }
  if (i >= env.numPoints - 1) {
    if (amp_ && std::fabs(value_) > 1e-5f) {
      startEndFade(ctx);
    } else {
      state_ = State::Done;
    }
    return;
  }
  enterSegment(env, ctx, i + 1);
}

void EnvelopeRunner::enterSegment(const EnvelopeDef& env, const Context& ctx, int i) {
  MasterAdsr def;
  const MasterAdsr& adsr = ctx.adsr ? *ctx.adsr : def;
  seg_ = i;
  start_ = value_;
  target_ = envPointLevel(env, i, ctx.velocity, adsr);
  len_ = envPointTimeMs(env, i, ctx.velocity, ctx.tempo, adsr) * ctx.sampleRate / 1000.0;
  pos_ = 0.0;
  curve_ = env.points[i].curve;
  slope_ = env.points[i].slope;
  if (curve_ == CurveType::Step) value_ = target_;
  if (len_ < 0.5) {
    // Zero-length segment: arrive immediately. Guard against loops whose
    // total length is zero.
    value_ = target_;
    if (++guard_ > 2 * config::kMaxEnvPoints) {
      state_ = State::Sustaining;  // freeze rather than spin
      return;
    }
    reachPoint(env, ctx, i);
  }
}

float EnvelopeRunner::advance(const EnvelopeDef& env, const Context& ctx, int samples) {
  guard_ = 0;
  if (state_ == State::Sustaining && held_ && !endFade_ && seg_ == env.sustainPoint && seg_ < env.numPoints) {
    // v0.92: a held note follows its sustain point's level when it is edited
    // (MOD screen, EventType::EnvSet / AmpSet), over ~5 ms. Unedited, the
    // level is the one reached, so nothing changes.
    MasterAdsr def;
    const float t = envPointLevel(env, seg_, ctx.velocity, ctx.adsr ? *ctx.adsr : def);
    if (t != value_) {
      const float k = 1.0f - static_cast<float>(std::exp(-samples / (0.005 * ctx.sampleRate)));
      value_ += (t - value_) * k;
      if (std::fabs(t - value_) < 1e-6f) value_ = t;
      target_ = t;
    }
    return value_;
  }
  double remaining = samples;
  while (remaining > 0.0 && state_ == State::Running) {
    const double step = std::min(remaining, len_ - pos_);
    pos_ += step;
    remaining -= step;
    if (pos_ >= len_ - 1e-9) {
      value_ = target_;
      reachPoint(env, ctx, seg_);
    } else if (curve_ == CurveType::Step) {
      value_ = target_;
    } else {
      const float x = static_cast<float>(pos_ / len_);
      const float c = curve_ == CurveType::Quadratic ? 1.0f - (1.0f - x) * (1.0f - x) : envCurve(x, slope_);
      value_ = start_ + (target_ - start_) * c;
    }
  }
  return value_;
}

}  // namespace og
