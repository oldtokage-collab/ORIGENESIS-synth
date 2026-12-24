#include "perform/glitch.h"

#include <algorithm>
#include <cmath>

#include "core/patch.h"

namespace og {

namespace {
// The read range of a buffer event stays clear of the writing: D + D/N
// within this (MORPHASE: 550 ms of a 600 ms line).
constexpr double kGuardSeconds = 2.0;
// Beyond D + D/N: the crossfades and a margin.
constexpr int64_t kNeedMargin = 2 * Glitch::kXfade + 256;
}  // namespace

void Glitch::prepare(double sampleRate, bool samples16) {
  sampleRate_ = sampleRate > 1000.0 ? sampleRate : 48000.0;
  // v0.99.10: the room is what the longest event needs (it was 4 s, more than
  // the 2 s guard ever let an event read); 16-bit samples with 6 dB of
  // headroom (the master before the limiter).
  const int64_t room = static_cast<int64_t>(kGuardSeconds * sampleRate_) + kNeedMargin;
  ring_.allocate(2, room, samples16, 2.0f, std::max<int64_t>(ringNeed(set_, tempo_, sampleRate_), 1024));
  reset();
}

// v0.99.10: what the longest LENGTH with the fewest pieces (AMOUNT 0: D + D/2)
// reads back at `tempo`, whatever BUFFER, LENGTH and AMOUNT are now (the
// author's choice): a recording always holds what any setting may read at
// once, so a setting changed just before the GLITCH key sounds as before
// v0.99.10. Only the tempo changes it. `in` is not used (kept for the call).
int64_t Glitch::ringNeed(const GlitchSettings& in, double tempo, double sampleRate) {
  (void)in;
  const double t = std::clamp(tempo, 20.0, 400.0);
  double longest = 0.0;
  for (int l = 0; l < kGlitchLengthCount; ++l) longest = std::max(longest, glitchLengthBeats(static_cast<GlitchLength>(l)));
  double d = longest * 60.0 / t * sampleRate;
  const int n = segments(0);
  const double guard = kGuardSeconds * sampleRate;
  if (d + d / n > guard) d = guard * n / (n + 1);
  return static_cast<int64_t>(std::ceil(d + d / n)) + kNeedMargin;
}

int64_t Glitch::tapeEventFrames(const GlitchSettings& in, double tempo, double sampleRate) {
  if (in.buffer != GlitchBuffer::TapeStop) return 0;
  const double t = std::clamp(tempo, 20.0, 400.0);
  double d = glitchLengthBeats(in.length) * 60.0 / t * sampleRate;
  const int n = segments(in.amount);
  const double guard = kGuardSeconds * sampleRate;
  if (d + d / n > guard) d = guard * n / (n + 1);
  return std::max<int64_t>(4 * kXfade, static_cast<int64_t>(d));
}

void Glitch::publishNeed() {
  audioNeed_.store(ringNeed(set_, tempo_, sampleRate_), std::memory_order_relaxed);
  tempoPub_.store(tempo_, std::memory_order_relaxed);
}

void Glitch::reset() {
  written_ = 0;
  ring_.invalidate(0);
  bufType_ = GlitchBuffer::Off;
  held_ = false;
  events_ = 0;
  lastTick_ = 0.0;
  nextTick_ = 60.0 / tempo_ * glitchRateBeats(set_.rate) * sampleRate_;
}

void Glitch::setSettings(const GlitchSettings& in, int64_t now) {
  GlitchSettings s = in;
  sanitize(s);
  const bool rateChanged = s.rate != set_.rate;
  set_ = s;
  if (rateChanged) setTempo(tempo_, now);
  publishNeed();
}

void Glitch::setTempo(double bpm, int64_t now) {
  tempo_ = std::clamp(bpm, 20.0, 400.0);
  const double len = std::max(64.0, 60.0 / tempo_ * glitchRateBeats(set_.rate) * sampleRate_);
  nextTick_ = std::max(lastTick_ + len, static_cast<double>(now));
  publishNeed();
}

void Glitch::restartGrid(int64_t now) {
  lastTick_ = static_cast<double>(now);
  nextTick_ = static_cast<double>(now);  // a grid point right at the start
}

float Glitch::baseProbability() const {
  const int p = held_ ? set_.holdProb : (set_.on ? set_.prob : 0);
  return static_cast<float>(p) / 100.0f;
}

int64_t Glitch::nextTickTime() const { return static_cast<int64_t>(std::ceil(nextTick_ - 1e-9)); }

int Glitch::segments(int amount) {
  if (amount < 20) return 2;
  if (amount < 40) return 3;
  if (amount < 60) return 4;
  if (amount < 80) return 6;
  return 8;
}

double Glitch::eventLength() const { return glitchLengthBeats(set_.length) * 60.0 / tempo_ * sampleRate_; }

bool Glitch::tick(int64_t t, bool sounding, float probability, const Patch& patch, ChaosState& chaos) {
  // Advance the grid first (the position is independent of events).
  lastTick_ = nextTick_;
  nextTick_ = lastTick_ + std::max(64.0, 60.0 / tempo_ * glitchRateBeats(set_.rate) * sampleRate_);
  if (nextTick_ <= static_cast<double>(t)) nextTick_ = static_cast<double>(t + 1);

  if (busy(t, chaos) || !sounding || probability <= 0.0f) return false;
  ring_.beginBlock(written_);  // v0.99.10: an event's length within the window given by now
  const bool hasBuf = set_.buffer != GlitchBuffer::Off;
  const bool hasChaos = set_.chaos != GlitchChaos::Off;
  if (!hasBuf && !hasChaos) return false;
  if (!(rand01(rng_) < probability)) return false;
  const bool useBuffer = hasBuf && (!hasChaos || rand01(rng_) < 0.5f);
  ++events_;
  if (!useBuffer) {
    buildChaos(patch, set_.chaos, set_.amount, rng_, chaos);
    chaos.start = t;
    chaos.end = t + std::max<int64_t>(1, static_cast<int64_t>(std::llround(eventLength())));
    return true;
  }
  GlitchBuffer type = set_.buffer;
  if (type == GlitchBuffer::Random) type = static_cast<GlitchBuffer>(1 + xorshift32(rng_) % 3u);
  const int n = segments(set_.amount);
  double d = eventLength();
  if (type != GlitchBuffer::Gate) {
    // Keep the read range clear of the writing (MORPHASE: D + D/N <= 550 ms
    // of a 600 ms line; here 2 s of a 4 s recording).
    // v0.99.10: and within the window in use (smaller only while the app
    // thread has not yet grown it to new settings or a slower tempo). TAPE
    // STOP reads the Tape Stop's recording, not this one.
    double guard = kGuardSeconds * sampleRate_;
    if (type != GlitchBuffer::TapeStop) guard = std::min(guard, static_cast<double>(ring_.windowFrames() - kNeedMargin));
    if (d + d / n > guard) d = std::max(0.0, guard * n / (n + 1));
  }
  if (type == GlitchBuffer::TapeStop) {  // v0.98.5: the Tape Stop works the event (the engine)
    bufType_ = type;
    evLen_ = std::max<int64_t>(4 * kXfade, static_cast<int64_t>(d));
    evStart_ = written_;
    evPos_ = 0;
    tapeLen_ = evLen_;
    return true;
  }
  int64_t f = static_cast<int64_t>(d / n);
  if (f < 2 * kXfade) f = 2 * kXfade;
  bufType_ = type;
  frag_ = f;
  evLen_ = f * n;
  evStart_ = written_;
  evPos_ = 0;
  gateGain_ = 1.0f;
  return true;
}

void Glitch::process(float* l, float* r, int n) {
  if (ring_.empty()) return;
  ring_.beginBlock(written_);
  for (int i = 0; i < n; ++i) {
    const float dl = l[i], dr = r[i];
    ring_.write(written_, dl, dr);
    ++written_;
    if (bufType_ == GlitchBuffer::Off) continue;
    if (bufType_ == GlitchBuffer::TapeStop) {  // v0.98.5: the sound is left alone here
      if (++evPos_ >= evLen_) bufType_ = GlitchBuffer::Off;
      continue;
    }

    const int64_t k = evPos_ / frag_;
    const int64_t j = evPos_ % frag_;
    float ol, orr;
    if (bufType_ == GlitchBuffer::Gate) {
      const float target = (k % 2 == 0 || evPos_ >= evLen_ - kXfade) ? 1.0f : 0.0f;
      const float step = 1.0f / kXfade;
      if (gateGain_ < target) gateGain_ = std::min(target, gateGain_ + step);
      if (gateGain_ > target) gateGain_ = std::max(target, gateGain_ - step);
      ol = dl * gateGain_;
      orr = dr * gateGain_;
    } else {
      const bool fwd = bufType_ == GlitchBuffer::Stutter;
      const int64_t src = fwd ? evStart_ - frag_ + j : evStart_ - 1 - j;
      ol = tapeAt(0, src);
      orr = tapeAt(1, src);
      if (k >= 1 && j < kXfade) {
        // Joint: from where the previous repetition would have continued.
        const int64_t cont = fwd ? evStart_ + j : evStart_ - frag_ - 1 - j;
        const float cl = tapeAt(0, cont);
        const float cr = tapeAt(1, cont);
        const float t = static_cast<float>(j) / kXfade;
        ol = cl + t * (ol - cl);
        orr = cr + t * (orr - cr);
      }
      if (evPos_ < kXfade) {  // event start: dry -> fragment
        const float t = static_cast<float>(evPos_) / kXfade;
        ol = dl + t * (ol - dl);
        orr = dr + t * (orr - dr);
      }
      if (evPos_ >= evLen_ - kXfade) {  // event end: fragment -> dry
        const float t = static_cast<float>(evPos_ - (evLen_ - kXfade) + 1) / kXfade;
        ol = ol + t * (dl - ol);
        orr = orr + t * (dr - orr);
      }
    }
    l[i] = ol;
    r[i] = orr;
    if (++evPos_ >= evLen_) bufType_ = GlitchBuffer::Off;
  }
}

}  // namespace og
