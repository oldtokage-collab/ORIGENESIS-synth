#include "perform/tape_stop.h"

#include <algorithm>
#include <cmath>

namespace og {

const char* tapeStopModeName(TapeStopMode m) {
  switch (m) {
    case TapeStopMode::Brake: return "BRAKE";
    case TapeStopMode::Spinback: return "SPINBACK";
    default: return "STOP";
  }
}

void applyTapeField(TapeStopSettings& s, TapeField f, float v) {
  const int i = static_cast<int>(std::lround(v));
  switch (f) {
    case TapeField::Mode:
      if (isValidTapeStopMode(i)) s.mode = static_cast<TapeStopMode>(i);
      break;
    case TapeField::StopMs: s.stopMs = std::clamp(i, kTapeStopMinMs, kTapeStopMaxMs); break;
    case TapeField::StartMs: s.startMs = std::clamp(i, 0, kTapeStopMaxMs); break;
    case TapeField::Curve: s.curve = std::clamp(i, 0, 100); break;
  }
}

int tapeStopDurationMs(const TapeStopSettings& s) {
  const int ms = std::clamp(s.stopMs, kTapeStopMinMs, kTapeStopMaxMs);
  return s.mode == TapeStopMode::Brake ? std::max(kTapeStopMinMs, ms / 4) : ms;
}

namespace {
// 1 -> 0 over x = 0 .. 1; CURVE 0 = straight, 100 = slow first, sudden last.
float fall(float x, int curve) {
  const float p = 1.0f + 4.0f * static_cast<float>(std::clamp(curve, 0, 100)) / 100.0f;
  return 1.0f - std::pow(std::clamp(x, 0.0f, 1.0f), p);
}
}  // namespace

float tapeStopSpeed(const TapeStopSettings& s, float x) {
  x = std::clamp(x, 0.0f, 1.0f);
  switch (s.mode) {
    case TapeStopMode::Brake: {  // a hand on the platter: the most at first
      constexpr float k = 5.0f;
      const float e = std::exp(-k);
      return (std::exp(-k * x) - e) / (1.0f - e);
    }
    case TapeStopMode::Spinback: {  // pulled back: to -3 in the first quarter, then to rest
      constexpr float q = 0.25f;
      if (x < q) {
        const float u = x / q;
        const float sm = u * u * (3.0f - 2.0f * u);
        return 1.0f + (kTapeSpinbackSpeed - 1.0f) * sm;
      }
      return kTapeSpinbackSpeed * fall((x - q) / (1.0f - q), s.curve);
    }
    default: return fall(x, s.curve);
  }
}

float tapeStartSpeed(const TapeStopSettings& s, float x) {
  return fall(1.0f - std::clamp(x, 0.0f, 1.0f), s.curve);
}

float tapeSpeedGain(float speed) {
  const float u = std::clamp(std::fabs(speed) / 0.25f, 0.0f, 1.0f);
  return u * u * (3.0f - 2.0f * u);
}

// --- The processor ------------------------------------------------------------

void TapeStop::prepare(double sampleRate, bool samples16) {
  sampleRate_ = sampleRate;
  tiltCoef_ = static_cast<float>(1.0 - std::exp(-1.0 / (kTiltSmoothMs * 0.001 * sampleRate)));
  ring_.allocate(2, int64_t{1} << kBufferBits, samples16, 2.0f, ringNeed(set_, tilt_ > 0.0f, 0, sampleRate_));
  publishNeed();
  reset();
}

namespace {
// How far behind the writer the reader falls per frame of a stop, the stop's
// curve from full speed: 1 - speed while the tape runs backwards, else at
// most 1 (a stop engaged from below full speed falls behind up to that).
double stopLagFactor(const TapeStopSettings& s) {
  constexpr int kSteps = 64;
  double sum = 0.0;
  for (int i = 0; i < kSteps; ++i) {
    const float v = tapeStopSpeed(s, (static_cast<float>(i) + 0.5f) / kSteps);
    sum += v >= 0.0f ? 1.0 : 1.0 - static_cast<double>(v);
  }
  return sum / kSteps;
}
}  // namespace

int64_t TapeStop::ringNeed(const TapeStopSettings& s, bool tilt, int64_t glitchStopFrames, double sampleRate) {
  if (tilt) return int64_t{1} << kBufferBits;
  const double f = stopLagFactor(s);
  const double stop = tapeStopDurationMs(s) * 0.001 * sampleRate * f;
  const double start = std::clamp(s.startMs, 0, kTapeStopMaxMs) * 0.001 * sampleRate *
                       (s.mode == TapeStopMode::Spinback ? 1.0 - static_cast<double>(kTapeSpinbackSpeed) : 1.0);
  const double glitch = static_cast<double>(glitchStopFrames) * f + kGlitchXfade;
  return static_cast<int64_t>(std::ceil(std::max(stop + start, glitch) + 16.0 + 0.05 * sampleRate));
}

void TapeStop::publishNeed() {
  settingsNeed_ = ringNeed(set_, tilt_ > 0.0f, 0, sampleRate_);
  audioNeed_.store(phase_ == Phase::Idle ? settingsNeed_ : std::max(settingsNeed_, ring_.windowFrames()),
                   std::memory_order_relaxed);
}

void TapeStop::setSettings(const TapeStopSettings& s) {
  set_ = s;
  publishNeed();
}

void TapeStop::setTilt(float amount) {
  const bool was = tilt_ > 0.0f;
  tilt_ = amount > 0.0f ? (amount < 1.0f ? amount : 1.0f) : 0.0f;
  if ((tilt_ > 0.0f) != was) publishNeed();
}

void TapeStop::reset() {
  written_ = 0;
  ring_.invalidate(0);
  read_ = 0.0;
  phase_ = Phase::Idle;
  pos_ = len_ = endXf_ = 0;
  from_ = speed_ = 1.0f;
  inXf_ = 0;
  engaged_ = glitch_ = aa_ = false;
}

namespace {
inline float hermite4(float xm1, float x0, float x1, float x2, float t) {
  const float c1 = 0.5f * (x1 - xm1);
  const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
  const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
  return ((c3 * t + c2) * t + c1) * t + x0;
}
}  // namespace

float TapeStop::readL(double p) const {
  const int64_t i = static_cast<int64_t>(std::floor(p));
  const float t = static_cast<float>(p - static_cast<double>(i));
  return hermite4(tapeAt(0, i - 1), tapeAt(0, i), tapeAt(0, i + 1), tapeAt(0, i + 2), t);
}

float TapeStop::readR(double p) const {
  const int64_t i = static_cast<int64_t>(std::floor(p));
  const float t = static_cast<float>(p - static_cast<double>(i));
  return hermite4(tapeAt(1, i - 1), tapeAt(1, i), tapeAt(1, i + 1), tapeAt(1, i + 2), t);
}

void TapeStop::begin(Phase p, int64_t len) {
  phase_ = p;
  pos_ = 0;
  len_ = std::max<int64_t>(1, len);
}

void TapeStop::startReturn(int64_t len) {
  from_ = speed_;
  begin(Phase::Return, len);
}

void TapeStop::engage() {
  if (ring_.empty()) return;
  engaged_ = true;
  glitch_ = false;  // a GLITCH stop running goes on as the key's
  if (phase_ == Phase::Stopping || phase_ == Phase::Stopped) return;
  const bool fromIdle = phase_ == Phase::Idle;
  if (fromIdle) {
    // The reader starts where the output is (3 frames back for the
    // interpolation's look-ahead), crossfaded in from the live output.
    read_ = static_cast<double>(written_ - 4);
    speed_ = 1.0f;
    inXf_ = kGlitchXfade;
    lpL1_ = lpL2_ = lpR1_ = lpR2_ = 0.0f;
    aa_ = false;
  }
  from_ = speed_;
  aa_ = aa_ || set_.mode == TapeStopMode::Spinback;
  const double ms = static_cast<double>(tapeStopDurationMs(set_)) *
                    (set_.mode == TapeStopMode::Spinback ? 1.0 : std::clamp(static_cast<double>(from_), 0.02, 1.0));
  begin(Phase::Stopping, static_cast<int64_t>(ms * 0.001 * sampleRate_));
}

void TapeStop::release() {
  engaged_ = false;
  if (glitch_) return;  // a GLITCH stop ends by itself
  if (phase_ != Phase::Stopping && phase_ != Phase::Stopped) return;
  const bool stopped = phase_ == Phase::Stopped;
  const int64_t jump = static_cast<int64_t>(kJumpMs * 0.001 * sampleRate_);
  if (set_.startMs <= 0) {
    if (stopped) {  // silent: straight back to the live output
      phase_ = Phase::Idle;
      speed_ = 1.0f;
      inXf_ = 0;
      return;
    }
    startReturn(jump);
    return;
  }
  if (stopped) {
    // Silent (speed 0): spin up from the sound playing now.
    read_ = static_cast<double>(written_ - 4);
    speed_ = 0.0f;
  }
  from_ = speed_;
  const double share = from_ >= 0.0f ? 1.0 - static_cast<double>(from_) : 1.0;
  const int64_t len = static_cast<int64_t>(set_.startMs * 0.001 * sampleRate_ * std::max(share, 0.02));
  begin(Phase::Starting, len);
  endXf_ = std::min<int64_t>(len_, std::clamp<int64_t>(len_ / 5, static_cast<int64_t>(0.010 * sampleRate_),
                                                       static_cast<int64_t>(0.100 * sampleRate_)));
}

void TapeStop::glitchEvent(int64_t length) {
  if (ring_.empty() || phase_ != Phase::Idle) return;
  read_ = static_cast<double>(written_ - 4);
  speed_ = from_ = 1.0f;
  inXf_ = kGlitchXfade;
  lpL1_ = lpL2_ = lpR1_ = lpR2_ = 0.0f;
  aa_ = set_.mode == TapeStopMode::Spinback;
  glitch_ = true;
  begin(Phase::Stopping, std::max<int64_t>(1, length - kGlitchXfade));
}

void TapeStop::cancel() {
  engaged_ = false;
  glitch_ = false;
  if (phase_ == Phase::Idle || phase_ == Phase::Return) return;
  startReturn(static_cast<int64_t>(kJumpMs * 0.001 * sampleRate_));
}

float TapeStop::speedNow() const {
  const float x = static_cast<float>(pos_) / static_cast<float>(len_);
  switch (phase_) {
    case Phase::Stopping: return from_ * tapeStopSpeed(set_, x);
    case Phase::Stopped: return 0.0f;
    case Phase::Starting: return from_ + (1.0f - from_) * tapeStartSpeed(set_, x);
    case Phase::Return: return from_;
    default: return 1.0f;
  }
}

void TapeStop::process(float* l, float* r, int n) {
  if (ring_.empty()) return;
  ring_.beginBlock(written_);
  // v0.99.10: a stop running keeps the window it has (the app thread shrinks
  // it only once the tape is idle again).
  const int64_t need = phase_ == Phase::Idle ? settingsNeed_ : std::max(settingsNeed_, ring_.windowFrames());
  if (need != audioNeed_.load(std::memory_order_relaxed)) audioNeed_.store(need, std::memory_order_relaxed);
  const int64_t size = ring_.windowFrames();
  for (int i = 0; i < n; ++i) {
    const float dl = l[i], dr = r[i];
    ring_.write(written_, dl, dr);
    ++written_;
    if (phase_ == Phase::Idle) {
      if (tilt_ < kTiltOn) continue;  // the output is the input
      // v0.98.7: the tilt takes the tape from the output now (as a stop
      // does, crossfaded in from the live output).
      read_ = static_cast<double>(written_ - 4);
      speed_ = from_ = 1.0f;
      inXf_ = kGlitchXfade;
      lpL1_ = lpL2_ = lpR1_ = lpR2_ = 0.0f;
      aa_ = false;
      begin(Phase::Tilt, 1);
    }

    if (phase_ == Phase::Tilt) {
      // The speed follows the tilt; level again and back at 1x, the tape
      // hands back to the live output (it is behind it by what it lost).
      speed_ += tiltCoef_ * ((1.0f - tilt_) - speed_);
      if (tilt_ < kTiltOn && speed_ > 0.995f) {
        speed_ = 1.0f;
        startReturn(static_cast<int64_t>(kTiltBackMs * 0.001 * sampleRate_));
      }
    } else {
      speed_ = speedNow();
    }
    // Never past the newest frame the interpolation can use, never older
    // than the buffer holds.
    // (v0.99.10: before the window's history begins, a window just changed,
    // the tape reads silence, as the cleared buffer gave.)
    read_ = std::clamp(read_, static_cast<double>(written_ - size + 8), static_cast<double>(written_ - 4));
    float ol = 0.0f, orr = 0.0f;
    const float g = tapeSpeedGain(speed_);
    if (g > 0.0f) {
      ol = readL(read_);
      orr = readR(read_);
      if (aa_) {  // SPINBACK above 1x: two one-pole low-passes at 0.42 fs / speed
        const float s = std::max(1.0f, std::fabs(speed_));
        const float a = 1.0f - std::exp(-6.2831853f * 0.42f / s);
        lpL1_ += a * (ol - lpL1_);
        lpL2_ += a * (lpL1_ - lpL2_);
        lpR1_ += a * (orr - lpR1_);
        lpR2_ += a * (lpR1_ - lpR2_);
        ol = lpL2_;
        orr = lpR2_;
      }
      ol *= g;
      orr *= g;
    }
    read_ += static_cast<double>(speed_);

    if (inXf_ > 0) {  // from the live output into the tape
      const float t = 1.0f - static_cast<float>(inXf_) / static_cast<float>(kGlitchXfade);
      ol = dl + t * (ol - dl);
      orr = dr + t * (orr - dr);
      --inXf_;
    }
    if (phase_ == Phase::Starting && pos_ >= len_ - endXf_) {  // into the live output (equal power)
      const float t = static_cast<float>(pos_ - (len_ - endXf_) + 1) / static_cast<float>(endXf_);
      const float a = std::cos(1.5707963f * t), b = std::sin(1.5707963f * t);
      ol = a * ol + b * dl;
      orr = a * orr + b * dr;
    } else if (phase_ == Phase::Return) {
      const float t = static_cast<float>(pos_ + 1) / static_cast<float>(len_);
      ol = ol + t * (dl - ol);
      orr = orr + t * (dr - orr);
    }
    l[i] = ol;
    r[i] = orr;

    if (phase_ == Phase::Stopped || phase_ == Phase::Tilt) continue;  // until released / level again
    if (++pos_ < len_) continue;
    switch (phase_) {
      case Phase::Stopping:
        speed_ = 0.0f;
        if (glitch_) startReturn(kGlitchXfade);
        else begin(Phase::Stopped, 1);
        break;
      case Phase::Starting:
      case Phase::Return:
        phase_ = Phase::Idle;
        speed_ = 1.0f;
        glitch_ = false;
        aa_ = false;
        pos_ = len_ = 0;
        break;
      default: break;
    }
  }
}

}  // namespace og
