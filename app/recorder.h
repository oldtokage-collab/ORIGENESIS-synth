// v0.98.8 (SPEC 8.1 / 8.3): the recorder. It arms a take in the engine
// (Engine::recordArm) and a writer thread takes what the audio thread puts
// in the recording ring and writes it straight to a 24-bit WAV file, so a
// take costs no memory however long it is. The writer thread also waits for
// the threshold (with a little of what came before), cuts the trailing
// silence and stops at the length limit.
//
// UI thread: start(), stop(), cancel(), update() (once per frame), the
// getters. The v0.98.9 looper reads the same ring its own way.
#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>

#include "core/engine.h"
#include "file_util.h"

namespace og {

class Recorder {
 public:
  struct Take {
    RecSource source = RecSource::Input;
    RecStart start = RecStart::Now;
    int bars = 0;            // RecStart::Bar: the length in 4/4 bars (0: until stopped)
    // Nothing is kept until a sample reaches this level (dBFS); the
    // `preRollMs` before it are kept too. <= -200: from the first frame.
    float gateDb = -200.0f;
    double preRollMs = 50.0;
    // The trailing frames under -60 dBFS are cut (a short tail kept).
    bool trimTail = true;
    double maxSeconds = 60.0;
    std::string path;        // the file written (a temporary one)
  };
  enum class State : uint8_t { Idle, Waiting, Recording, Finishing, Done, Failed };

  explicit Recorder(Engine& engine) : e_(engine) {}
  ~Recorder();
  Recorder(const Recorder&) = delete;
  Recorder& operator=(const Recorder&) = delete;

  // Arms the take and starts the writer thread. False with `error` when the
  // file cannot be opened or a take is still running.
  bool start(const Take& t, std::string* error = nullptr);
  // Ends the take (what came so far is kept).
  void stop();
  // Ends the take and deletes its file.
  void cancel();
  // Once per UI frame: ends the take at the length limit, joins the writer
  // when it is done. True when the state changed.
  bool update();
  // Back to Idle after a Done / Failed take was dealt with (the file stays).
  void reset();

  State state() const { return state_.load(std::memory_order_acquire); }
  bool busy() const {
    const State s = state();
    return s == State::Waiting || s == State::Recording || s == State::Finishing;
  }
  const Take& take() const { return take_; }
  int channels() const { return take_.source == RecSource::Output ? 2 : 1; }
  int sampleRate() const { return rate_; }
  // Frames kept so far (the file's length once Done).
  int64_t frames() const { return kept_.load(std::memory_order_acquire); }
  double seconds() const { return rate_ > 0 ? static_cast<double>(frames()) / rate_ : 0.0; }
  bool limitReached() const { return limit_.load(std::memory_order_acquire); }
  // Floats the ring dropped during this take (the writer fell behind).
  uint64_t dropped() const { return dropped_; }
  const std::string& error() const { return error_; }
  WriteFault fault() const { return fault_; }  // v0.99.29: why, with State::Failed

 private:
  void run();
  Engine& e_;
  Take take_;
  int rate_ = 48000;
  uint32_t takeId_ = 0;
  uint64_t droppedAtStart_ = 0, dropped_ = 0;
  std::atomic<State> state_{State::Idle};
  std::atomic<int64_t> kept_{0};
  std::atomic<bool> limit_{false}, cancel_{false};
  bool stopSent_ = false;
  std::string error_;
  WriteFault fault_ = WriteFault::None;
  std::thread worker_;
};

}  // namespace og
