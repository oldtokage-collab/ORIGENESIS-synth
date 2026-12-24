// Output limiter (SPEC 9): gain only, never bends the waveform, always on.
//
// Look-ahead peak limiter: the required gain min(1, ceiling/|x|) is
// min-filtered over the look-ahead window, held, released slowly, and then
// smoothed with a moving average of the same window. This guarantees that
// |output| <= ceiling while the gain curve stays smooth. Below the ceiling
// the output is bit-identical to the delayed input.
#pragma once

#include <cstdint>
#include <vector>

namespace og {

class Limiter {
 public:
  // Allocates; call off the audio thread.
  void prepare(double sampleRate, float ceilingDb, double lookaheadMs, double holdMs,
               double releaseMs);
  void reset();
  // Copies the look-ahead delay and envelope state of another identically prepared limiter (real-time safe).
  void copyStateFrom(const Limiter& src);
  // In-place stereo processing. Real-time safe.
  void process(float* l, float* r, int n);

  int latency() const { return window_ - 1; }
  float ceiling() const { return ceiling_; }
  // Lowest gain applied since the last call (1 = no reduction).
  float takeMinGain();
  // Non-finite input samples replaced by silence since the last call.
  uint32_t takeNonFinite();
  // v0.98.3.1: samples output with more than 1 dB of reduction since the
  // last call (how long the limiter works, not only how deep).
  uint32_t takeReduced() {
    const uint32_t r = reduced_;
    reduced_ = 0;
    return r;
  }

  // v0.98.8.6: its buffers, f(pointer, bytes) (Engine::memoryRanges(): what locking the engine's data takes).
  template <typename F>
  void eachBuffer(F&& f) const {
    if (delayL_.capacity()) f(static_cast<const void*>(delayL_.data()), delayL_.capacity() * sizeof(float));
    if (delayR_.capacity()) f(static_cast<const void*>(delayR_.data()), delayR_.capacity() * sizeof(float));
    if (req_.capacity()) f(static_cast<const void*>(req_.data()), req_.capacity() * sizeof(float));
    if (held_.capacity()) f(static_cast<const void*>(held_.data()), held_.capacity() * sizeof(float));
    if (dqIndex_.capacity()) f(static_cast<const void*>(dqIndex_.data()), dqIndex_.capacity() * sizeof(int64_t));
  }

 private:
  int window_ = 1;
  int mask_ = 0;
  float ceiling_ = 1.0f;
  int holdSamples_ = 0;
  float releaseCoef_ = 0.0f;

  std::vector<float> delayL_, delayR_;
  std::vector<float> req_;      // required gains, ring buffer
  std::vector<int64_t> dqIndex_;  // monotonic deque (sample numbers) for the window min
  std::vector<float> held_;     // held/released gains, ring for the average
  int64_t dqHead_ = 0, dqTail_ = 0;  // deque positions (mod mask)
  int64_t n_ = 0;               // sample counter
  double sum_ = 0.0;            // sum of held_ over the window
  int onesRun_ = 0;             // consecutive held gains equal to 1
  float cur_ = 1.0f;            // hold / release state
  int holdLeft_ = 0;
  float minGain_ = 1.0f;
  uint32_t nonFinite_ = 0;
  uint32_t reduced_ = 0;
};

}  // namespace og
