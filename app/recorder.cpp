#include "recorder.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

#include "wav.h"

namespace og {

Recorder::~Recorder() {
  if (worker_.joinable()) {
    cancel_.store(true, std::memory_order_release);
    worker_.join();
  }
}

bool Recorder::start(const Take& t, std::string* error) {
  if (busy()) {
    if (error) *error = "a take is running";
    return false;
  }
  if (worker_.joinable()) worker_.join();
  take_ = t;
  rate_ = static_cast<int>(std::lround(e_.sampleRate()));
  kept_.store(0, std::memory_order_release);
  limit_.store(false, std::memory_order_release);
  cancel_.store(false, std::memory_order_release);
  stopSent_ = false;  // the take below is not stopped yet
  error_.clear();
  fault_ = WriteFault::None;
  dropped_ = 0;
  // The previous take has ended: whatever is left in the ring is not ours.
  e_.recordRing().clear();
  droppedAtStart_ = e_.recordRing().dropped();
  takeId_ = e_.takesArmed() + 1;
  state_.store(State::Waiting, std::memory_order_release);
  e_.recordArm(t.source, t.start, t.bars);
  worker_ = std::thread([this] { run(); });
  return true;
}

void Recorder::stop() {
  if (!busy()) return;
  if (!stopSent_) e_.recordStopTake();
  stopSent_ = true;
  if (state() == State::Recording || state() == State::Waiting) state_.store(State::Finishing, std::memory_order_release);
}

void Recorder::cancel() {
  // v0.98.8.5.1 (Gemini's review #1): the engine's take is stopped whatever
  // the writer's state (a take whose file could not be opened was Failed and
  // joined already, and the engine went on filling the ring).
  if (!stopSent_) e_.recordStopTake();
  stopSent_ = true;
  if (busy() || worker_.joinable()) {
    cancel_.store(true, std::memory_order_release);
    if (worker_.joinable()) worker_.join();
  }
  if (!take_.path.empty()) std::remove(take_.path.c_str());
  kept_.store(0, std::memory_order_release);
  state_.store(State::Idle, std::memory_order_release);
}

void Recorder::reset() {
  if (busy()) return;
  if (worker_.joinable()) worker_.join();
  state_.store(State::Idle, std::memory_order_release);
}

bool Recorder::update() {
  bool changed = false;
  if (limit_.load(std::memory_order_acquire) && !stopSent_) {
    e_.recordStopTake();
    stopSent_ = true;
    changed = true;
  }
  const State s = state();
  if (s == State::Failed && !stopSent_) {  // v0.98.8.5.1 (review #1): the file could not be opened
    e_.recordStopTake();
    stopSent_ = true;
  }
  if ((s == State::Done || s == State::Failed) && worker_.joinable()) {
    worker_.join();
    changed = true;
  }
  return changed;
}

void Recorder::run() {
  const int ch = channels();
  const uint32_t unit = static_cast<uint32_t>(ch);
  WavStreamWriter w;
  clearWriteFault();
  if (!w.open(take_.path, ch, rate_, &error_)) {
    fault_ = writeFault();
    // The take runs on in the engine until it is stopped; nothing is kept.
    e_.recordRing().clear();
    state_.store(State::Failed, std::memory_order_release);
    return;
  }
  const bool gated = take_.gateDb > -200.0f;
  const float gate = gated ? std::pow(10.0f, take_.gateDb / 20.0f) : 0.0f;
  const float quiet = 0.001f;  // -60 dBFS: the trailing silence
  const int64_t maxFrames = static_cast<int64_t>(take_.maxSeconds * rate_);
  const size_t preFrames = gated ? static_cast<size_t>(std::max(0.0, take_.preRollMs) * rate_ / 1000.0) : 0;
  std::vector<float> pre(preFrames * unit);  // the frames before the gate opened (circular)
  size_t preAt = 0, preN = 0;
  bool open = !gated;
  int64_t written = 0, lastLoud = -1;
  std::vector<float> buf(4096 * 2);
  auto keep = [&](const float* f, int64_t frames) {
    frames = std::min(frames, maxFrames - written);
    if (frames <= 0) {
      limit_.store(true, std::memory_order_release);
      return;
    }
    for (int64_t i = 0; i < frames; ++i)
      for (int c = 0; c < ch; ++c)
        if (std::fabs(f[i * ch + c]) > quiet) lastLoud = written + i;
    if (!w.write(f, static_cast<size_t>(frames))) error_ = "cannot write " + take_.path;
    written += frames;
    kept_.store(written, std::memory_order_release);
    if (state() == State::Waiting) state_.store(State::Recording, std::memory_order_release);
    if (written >= maxFrames) limit_.store(true, std::memory_order_release);
  };
  RecordRing& ring = e_.recordRing();
  for (;;) {
    const uint32_t n = ring.read(buf.data(), static_cast<uint32_t>(buf.size()), unit);
    if (n == 0) {
      if (cancel_.load(std::memory_order_acquire)) break;
      const bool ended = static_cast<int32_t>(e_.takesEnded() - takeId_) >= 0;
      if (ended && ring.available() < unit) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      continue;
    }
    const int64_t frames = n / unit;
    const float* f = buf.data();
    if (!open) {
      int64_t at = -1;
      for (int64_t i = 0; i < frames && at < 0; ++i)
        for (int c = 0; c < ch; ++c)
          if (std::fabs(f[i * ch + c]) >= gate) at = i;
      const int64_t upto = at < 0 ? frames : at;
      for (int64_t i = 0; i < upto && preFrames > 0; ++i) {  // remember the last preFrames
        std::copy_n(f + i * ch, ch, pre.data() + preAt * unit);
        preAt = (preAt + 1) % preFrames;
        preN = std::min(preN + 1, preFrames);
      }
      if (at < 0) continue;
      open = true;
      std::vector<float> lead(preN * unit);
      for (size_t i = 0; i < preN; ++i)
        std::copy_n(pre.data() + ((preAt + preFrames - preN + i) % preFrames) * unit, ch, lead.data() + i * unit);
      if (preN > 0) keep(lead.data(), static_cast<int64_t>(preN));
      keep(f + at * ch, frames - at);
      continue;
    }
    if (!limit_.load(std::memory_order_relaxed)) keep(f, frames);
  }
  int64_t keepFrames = written;
  if (take_.trimTail) keepFrames = lastLoud < 0 ? 0 : std::min(written, lastLoud + 1 + rate_ / 50);  // + 20 ms
  if (!w.close(keepFrames) && error_.empty()) error_ = "cannot write " + take_.path;
  fault_ = writeFault();
  kept_.store(keepFrames, std::memory_order_release);
  dropped_ = ring.dropped() - droppedAtStart_;
  if (cancel_.load(std::memory_order_acquire)) return;  // cancel() deletes the file
  state_.store(error_.empty() ? State::Done : State::Failed, std::memory_order_release);
}

}  // namespace og
