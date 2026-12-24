// The device's sound (v0.98.1, SPEC 4.5): ALSA called directly, no sound
// server in between. One thread of its own calls Engine::process() and writes
// S32_LE to the codec, with a real-time priority and a core to itself where
// the system allows it; every underrun is counted. The microphone is the same
// card's capture side, open only while the patch listens to it.
//
//   output:  process() -> peak / mono fold -> S32_LE -> snd_pcm_writei (blocking)
//   buffer:  `periods` periods of `period` frames; the stream starts when the
//            first period is written, so between periods-1 and periods periods
//            are queued and a block may take up to (periods-1) periods
#pragma once

#include <memory>
#include <string>

#include "audio_driver.h"

namespace og::zero {

class ClockHold;

inline constexpr const char* kAlsaDevice = "hw:CARD=ES8389Audio,DEV=0";

struct AlsaConfig {
  std::string device = kAlsaDevice;
  int periods = 2;      // periods in the output buffer (2 .. 4)
  int rtPriority = 20;  // SCHED_FIFO priority asked for the audio thread (0: none)
  int cpu = 3;          // the audio thread's core (-1: not pinned)
  int micChannel = 0;   // the capture channel the microphone is on (ES8389: left)
  bool lockStack = true;  // v0.98.1.1: the audio threads' stacks locked in memory (memlock.h)
  // v0.98.11.4: PipeWire keeps running (as for M5's own apps) and closes the
  // card when nothing plays; a sound just before the start (the launcher's)
  // keeps it open a moment. A busy card is tried again for this long.
  // v0.98.11.5: 2 s; og_session.sh has already waited (and stopped PipeWire
  // if the card stayed busy); after that the session tries again every second.
  int busyWaitMs = 2000;
  ClockHold* clockHold = nullptr;  // --hold-clock: told of every block (clock_hold.h)
  bool spread = false;  // the time of every call counted (--block-log: BlockSpread)
};

class AlsaDriver : public og::platform::AudioDriver {
 public:
  explicit AlsaDriver(const AlsaConfig& config);
  ~AlsaDriver() override;
  AlsaDriver(const AlsaDriver&) = delete;
  AlsaDriver& operator=(const AlsaDriver&) = delete;

  const char* name() const override { return "alsa"; }
  bool start(og::Engine& engine, int sampleRate, int periodFrames, std::string* error) override;
  void setBusyWait(int ms) override;
  bool lastStartBusy() const override;
  void stop() override;
  void setMic(bool wanted) override;
  int mic() const override { return mic_; }
  float load() const override;
  og::platform::BlockTimes takeBlockTimes() override;
  uint32_t xruns() const override;
  std::string describe() const override;
  // Times the microphone's buffer overflowed since start().
  uint32_t micXruns() const;
  // The audio thread's page faults (getrusage per call): in all, in the calls
  // longer than their period, in the worst call. After stop().
  std::string faultReport() const;
  bool popBlockRecord(og::platform::BlockRecord& out) override;  // v0.98.2
  uint32_t blockRecordsLost() const override;
  const og::platform::BlockSpread* blockSpread() const override;
  int audioThreadId() const override;  // v0.99.5
  void memoryRanges(std::vector<std::pair<const void*, size_t>>& out) const override;  // v0.99.5
  // v0.99.10: the playback PCM is opened on the audio thread (start()), so
  // libasound's data for it is in that thread's own heap (glibc's arena of
  // the thread): the PCM object's address.
  const void* audioHeapProbe() const override;

  // --mic-record (the latency measurement): before start(); the microphone
  // stays open and the first `seconds` it hears are kept, with the monotonic
  // time of its samples. saveRecording() after stop(): a float WAV (mono) and
  // a text file ("rate", then one "stamp <frame> <seconds>" a period).
  void recordMic(double seconds);
  bool saveRecording(const std::string& wavPath, const std::string& infoPath, const std::string& extraInfo) const;

  struct Impl;

 private:
  std::unique_ptr<Impl> impl_;
  int mic_ = 0;
};

}  // namespace og::zero
