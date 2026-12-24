// What a platform's audio output is to the shared main loop (v0.98.0): it
// calls Engine::process() on its own thread and measures every call.
//
//   MiniaudioDriver  (audio_ma.h)    PC simulator; on the device a spare (--audio ma)
//   NullAudio        (null_audio.h)  no sound: the engine runs against the clock
//   AlsaDriver       (platform/zero/audio_alsa.h, v0.98.1)  the device's output
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace og {
class Engine;
}

namespace og::platform {

// Times of the process() calls since the last take().
struct BlockTimes {
  uint32_t blocks = 0;
  uint32_t late = 0;      // calls that took longer than their period
  double meanUs = 0.0;
  double maxUs = 0.0;     // the worst one
};

// Written by the audio thread (add), read and cleared by the UI thread
// (take). No lock; a take that races an add can lose that one call's time.
class BlockMeter {
 public:
  void add(double us, double periodUs) {
    const uint64_t ns = static_cast<uint64_t>(us * 1000.0);
    sumNs_.fetch_add(ns, std::memory_order_relaxed);
    count_.fetch_add(1, std::memory_order_relaxed);
    if (us > periodUs) late_.fetch_add(1, std::memory_order_relaxed);
    if (ns > maxNs_.load(std::memory_order_relaxed)) maxNs_.store(ns, std::memory_order_relaxed);
  }
  BlockTimes take() {
    BlockTimes t;
    t.blocks = count_.exchange(0, std::memory_order_relaxed);
    t.late = late_.exchange(0, std::memory_order_relaxed);
    const uint64_t sum = sumNs_.exchange(0, std::memory_order_relaxed);
    t.maxUs = static_cast<double>(maxNs_.exchange(0, std::memory_order_relaxed)) / 1000.0;
    t.meanUs = t.blocks ? static_cast<double>(sum) / 1000.0 / t.blocks : 0.0;
    return t;
  }

 private:
  std::atomic<uint64_t> sumNs_{0}, maxNs_{0};
  std::atomic<uint32_t> count_{0}, late_{0};
};

// v0.98.2: one long process() call, as the audio thread saw it (the device's
// --block-log). The thread's CPU time against the wall time tells a call that
// computed for long (cpu = wall) from one that was held up (preempted, or
// waiting for a page from the card: majflt).
struct BlockRecord {
  double t = 0.0;          // start, monotonic seconds
  float us = 0.0f;         // wall time of the call
  float cpuUs = 0.0f;      // CPU time of the audio thread in it
  int32_t majflt = 0, minflt = 0;
  int32_t nvcsw = 0, nivcsw = 0;  // context switches: voluntary, involuntary (preempted)
  int16_t voices = 0;      // sounding at the end of the call
  uint8_t flags = 0;       // kBlock* below
};
inline constexpr uint8_t kBlockSwap = 1, kBlockNoteOn = 2, kBlockMorph = 4, kBlockArp = 8, kBlockMic = 16;

// How long every process() call took (the device's --block-log): counts in
// steps of 32 us, apart for the calls that started notes (by how many) and
// the others (by the voices sounding). Written by the audio thread.
struct BlockSpread {
  static constexpr int kSteps = 256, kKeys = 17;
  static constexpr double kStepUs = 32.0;
  std::atomic<uint32_t> n[2][kKeys][kSteps] = {};  // [notes started][how many][time]
  void add(uint32_t started, int voices, double us) {
    const int k = std::clamp(started ? static_cast<int>(started) : voices, 0, kKeys - 1);
    const int s = std::clamp(static_cast<int>(us / kStepUs), 0, kSteps - 1);
    n[started ? 1 : 0][k][s].fetch_add(1, std::memory_order_relaxed);
  }
};

class AudioDriver {
 public:
  virtual ~AudioDriver() = default;
  virtual const char* name() const = 0;
  // Starts calling engine.process() (stereo float, `periodFrames` per call
  // where the output allows it).
  virtual bool start(og::Engine& engine, int sampleRate, int periodFrames, std::string* error) = 0;
  virtual void stop() = 0;
  // v0.98.11.5: how long start() waits for an output device another program
  // still holds (the device's ALSA card under PipeWire); 0: not at all.
  virtual void setBusyWait(int ms) { (void)ms; }
  // Whether the last failed start() failed because the device was busy.
  virtual bool lastStartBusy() const { return false; }
  // The microphone, open only while the patch listens to it (UI thread).
  virtual void setMic(bool wanted) = 0;
  // -1 = no microphone (or it did not open), 0 = closed, 1 = open.
  virtual int mic() const = 0;
  // Callback time / period time, smoothed (0..1+).
  virtual float load() const = 0;
  // The process() calls since the last call (UI thread).
  virtual BlockTimes takeBlockTimes() = 0;

  // --- v0.98.1 ---
  // Times the output ran dry (ALSA underruns) since start(); a driver that
  // cannot count them says 0.
  virtual uint32_t xruns() const { return 0; }
  // What is running, for the start-up line and the reports
  // ("alsa hw:..., S32_LE, 256 x 2, SCHED_FIFO 20").
  virtual std::string describe() const { return name(); }
  // v0.98.2: the next recorded long call (UI thread; false when none).
  // Recorded: calls over 75 % of their period, or with a major page fault.
  virtual bool popBlockRecord(BlockRecord&) { return false; }
  virtual uint32_t blockRecordsLost() const { return 0; }
  // The spread of all of them since start() (null: not kept).
  virtual const BlockSpread* blockSpread() const { return nullptr; }
  // v0.99.5: the audio thread's Linux thread id once it runs (0: not known).
  virtual int audioThreadId() const { return 0; }
  // v0.99.5: the memory the audio thread uses besides the engine's (its
  // buffers, its locked stack), as (start, bytes), for pinning (og_zero).
  // App thread, while the sound runs; it may change with each start().
  virtual void memoryRanges(std::vector<std::pair<const void*, size_t>>& out) const { (void)out; }
  // v0.99.10: an address in the heap the audio thread allocated in (the
  // sound library's data, made on the audio thread), null when not known.
  virtual const void* audioHeapProbe() const { return nullptr; }
  // The largest sample the engine handed over since the last call (1.0 =
  // 0 dBFS) (UI thread). v0.98.3.1: the speaker's (L + R) / 2 moved into the
  // engine (Engine::setSpeakerOutput), before a limiter.
  float takePeak() { return peak_.exchange(0.0f, std::memory_order_relaxed); }
  // Audio thread: every block the engine returned passes through here before
  // it goes to the output.
  void finishBlock(float* l, float* r, int n) {
    float pk = 0.0f;
    for (int i = 0; i < n; ++i) pk = std::max(pk, std::max(std::fabs(l[i]), std::fabs(r[i])));
    if (pk > peak_.load(std::memory_order_relaxed)) peak_.store(pk, std::memory_order_relaxed);
  }

 private:
  std::atomic<float> peak_{0.0f};
};

}  // namespace og::platform
