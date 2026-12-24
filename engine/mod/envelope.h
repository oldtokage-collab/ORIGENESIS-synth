// Multi-point breakpoint envelope (SPEC 7.1).
//
// Point 0 is the start value (its time is ignored). Every following point i
// has `time` = duration of the segment from point i-1 to point i, and
// `level` = the value reached at the end of that segment.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

#include "config.h"
#include "core/types.h"

namespace og {

struct EnvPoint {
  float time = 0.0f;   // ms, or beats when the envelope unit is Beats
  float level = 0.0f;  // 0..1 (unipolar) or -1..1 (bipolar)
  CurveType curve = CurveType::Slope;
  float slope = 0.0f;  // -1..1: 0 = linear, >0 = fast start, <0 = slow start
  AdsrGroup group = AdsrGroup::None;
  float velTime = 0.0f;   // -1..1: >0 makes harder notes shorter
  float velLevel = 0.0f;  // -1..1: >0 makes softer notes lower
};

struct EnvelopeDef {
  std::array<EnvPoint, config::kMaxEnvPoints> points{};
  int numPoints = 1;
  int sustainPoint = -1;  // -1 = none
  LoopMode loopMode = LoopMode::Off;
  int loopStart = 0;      // loop jumps back to this point ...
  int loopEnd = 0;        // ... when this point is reached (start < end)
  TimeUnit unit = TimeUnit::Milliseconds;
  bool bipolar = false;
};

// Patch-wide master ADSR (SPEC 7.1). Scales the points by group:
//   Attack  : time x attack
//   Decay   : time x decay
//   Sustain : time x decay, level x sustain
//   Release : time x release
struct MasterAdsr {
  float attack = 1.0f;
  float decay = 1.0f;
  float sustain = 1.0f;
  float release = 1.0f;
};

// Limits used when sanitizing.
inline constexpr float kEnvMaxTimeMs = 600000.0f;   // 10 minutes
inline constexpr float kEnvMaxTimeBeats = 1024.0f;
inline constexpr float kMasterAdsrMaxTime = 16.0f;
inline constexpr float kMasterAdsrMaxSustain = 4.0f;

// Clamp every field into a valid range. Returns true if anything changed.
bool sanitize(EnvelopeDef& env);
bool sanitize(MasterAdsr& adsr);

// Curve shape for x in [0,1].
float envCurve(float x, float slope);

// Effective segment duration (ms) and level of point i for a note.
float envPointTimeMs(const EnvelopeDef& env, int i, float velocity, double tempo,
                     const MasterAdsr& adsr);
float envPointLevel(const EnvelopeDef& env, int i, float velocity, const MasterAdsr& adsr);

// Templates ------------------------------------------------------------------
EnvelopeDef envAdsr(float attackMs, float decayMs, float sustain, float releaseMs);
EnvelopeDef envPercussive(float attackMs, float decayMs);
EnvelopeDef envSwell(float attackMs, float releaseMs);
// 16-bit step mask (bit 0 = first step), `steps` 1..16, step length in beats.
// Loops while held.
EnvelopeDef envGatePattern(uint32_t mask, int steps, float stepBeats);
// Random step values in 0..1 (or -1..1 if bipolar), loops always.
EnvelopeDef envRandomSteps(int steps, float stepBeats, uint32_t seed, bool bipolar);
EnvelopeDef envConstant(float level);

// Runtime state of one envelope in one voice. Real-time safe.
class EnvelopeRunner {
 public:
  struct Context {
    double sampleRate = config::kDefaultSampleRate;
    double tempo = config::kDefaultTempo;
    float velocity = 1.0f;
    const MasterAdsr* adsr = nullptr;
  };

  // Start the envelope. If fromCurrent is true the first segment begins at
  // the current value instead of point 0 (used for retrigger / legato).
  //
  // ampMode (amp envelopes, SPEC 19 decision 3): key-up always leads to the
  // end. An "always" loop is left at key-up (the envelope continues after
  // the loop end or the sustain point), and when the last point is reached
  // with a non-zero value the envelope fades to zero over
  // kAmpEndFadeMs x master ADSR release instead of stopping abruptly.
  void start(const EnvelopeDef& env, const Context& ctx, bool fromCurrent, bool ampMode = false);
  void release(const EnvelopeDef& env, const Context& ctx);
  // Advance by `samples` and return the value at the end.
  float advance(const EnvelopeDef& env, const Context& ctx, int samples);
  // Force to the finished state.
  void reset(float value = 0.0f);

  float value() const { return value_; }
  bool done() const { return state_ == State::Done; }
  bool sustaining() const { return state_ == State::Sustaining; }
  bool held() const { return held_; }
  int segment() const { return seg_; }
  // v0.91 (the screen): how far through the current segment, 0..1.
  float fraction() const { return len_ > 0.0 ? static_cast<float>(std::min(1.0, pos_ / len_)) : 1.0f; }

 private:
  enum class State : uint8_t { Running, Sustaining, Done };

  void reachPoint(const EnvelopeDef& env, const Context& ctx, int i);
  void enterSegment(const EnvelopeDef& env, const Context& ctx, int i);
  void startEndFade(const Context& ctx);
  int releaseIndex(const EnvelopeDef& env) const;

  State state_ = State::Done;
  bool held_ = false;
  int seg_ = 0;          // index of the point the current segment moves to
  double pos_ = 0.0;     // samples into the segment
  double len_ = 0.0;     // segment length in samples
  float start_ = 0.0f;
  float target_ = 0.0f;
  float slope_ = 0.0f;
  CurveType curve_ = CurveType::Slope;
  float value_ = 0.0f;
  int guard_ = 0;        // protects against zero-length loops
  bool amp_ = false;     // ampMode (see start())
  bool exitLoop_ = false;
  bool endFade_ = false; // in the final fade to zero
};

// Base time of the amp end fade (scaled by the master ADSR release).
inline constexpr float kAmpEndFadeMs = 300.0f;

}  // namespace og
