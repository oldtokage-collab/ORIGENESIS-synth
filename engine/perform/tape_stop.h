// Tape Stop (v0.98.5, SPEC 10.3): the whole master output slows down to a
// stop, speed and pitch together, like a tape or a record losing power;
// Tape Start spins it back up to the sound playing now. A device setting
// (settings.json), like GLITCH; never in the patch.
//
// The master output (after Reverb and GLITCH, before the limiter) is always
// written into a ring buffer; while the Tape Stop works it is read back at
// a varying speed (4-point Hermite). Idle, the output is the input itself
// (bit for bit). How it comes back (SPEC 19 #114): a reader slower than the
// writer always ends behind it, so the start spins up from the sound playing
// now (from a stop, where the output is silent) or from where the tape is
// (a stop let go early), and the last part of START TIME crossfades into
// the live output (equal power, 20 % of START TIME within 10 .. 100 ms).
//
// The speed curves are shared by the engine and the PERF > TAPE picture.
#pragma once
#include <atomic>
#include <cstdint>

#include "core/audio_ring.h"

namespace og {

// Saved by number in settings.json: append only.
enum class TapeStopMode : uint8_t { Stop = 0, Brake = 1, Spinback = 2 };
inline constexpr int kTapeStopModeCount = 3;
constexpr bool isValidTapeStopMode(int v) { return v >= 0 && v < kTapeStopModeCount; }
const char* tapeStopModeName(TapeStopMode m);  // "STOP", "BRAKE", "SPINBACK"

struct TapeStopSettings {
  TapeStopMode mode = TapeStopMode::Stop;
  int stopMs = 1000;   // 50 .. 4000: time to stop
  int startMs = 500;   // 0 .. 4000: time to come back (0 = at once)
  int curve = 0;       // 0 .. 100 %: 0 = steady slowing, 100 = slow first, sudden at the end
  bool operator==(const TapeStopSettings& o) const {
    return mode == o.mode && stopMs == o.stopMs && startMs == o.startMs && curve == o.curve;
  }
  bool operator!=(const TapeStopSettings& o) const { return !(*this == o); }
};

// Event field ids (EventType::TapeSet). Not stored anywhere (settings use names).
enum class TapeField : uint8_t { Mode, StopMs, StartMs, Curve };
void applyTapeField(TapeStopSettings& s, TapeField f, float value);  // clamps

inline constexpr int kTapeStopMinMs = 50;
inline constexpr int kTapeStopMaxMs = 4000;
inline constexpr float kTapeSpinbackSpeed = -3.0f;  // the fastest backwards speed

// The time the stop takes (BRAKE: a quarter of STOP TIME, at least 50 ms).
int tapeStopDurationMs(const TapeStopSettings& s);
// The speed while stopping, x = 0 .. 1 of the stop's duration: 1 at x = 0,
// 0 at x = 1 (SPINBACK goes below 0 and back to 0).
float tapeStopSpeed(const TapeStopSettings& s, float x);
// The speed while starting, x = 0 .. 1 of START TIME: 0 -> 1 (the stop's
// curve played backwards in time).
float tapeStartSpeed(const TapeStopSettings& s, float x);
// The output level at a speed: a tape head's output falls with the speed;
// 1 above 0.25, smoothly to 0 at 0.
float tapeSpeedGain(float speed);

class TapeStop {
 public:
  // v0.98.7: Tilt: PERF > TAPE TILT slows the tape as the device is tilted.
  enum class Phase : uint8_t { Idle = 0, Stopping = 1, Stopped = 2, Starting = 3, Return = 4, Tilt = 5 };
  static constexpr float kTiltOn = 0.01f;      // below this slowing the tilt lets the tape go
  static constexpr double kTiltSmoothMs = 25.0; // the speed follows the tilt this smoothly
  static constexpr double kTiltBackMs = 20.0;   // back to the live output once the tape is at 1x again
  static constexpr int kBufferBits = 19;    // 2^19 frames: 10.9 s at 48 kHz (SPINBACK 4 s needs about 9.5)
  static constexpr int kGlitchXfade = 32;   // samples: a GLITCH event's end, as GLITCH's own events
  static constexpr double kJumpMs = 5.0;    // START TIME 0 and PANIC: to the live output

  // Allocates the ring buffer (call off the audio thread). v0.99.10: 16-bit
  // samples or float; room for 2^kBufferBits frames, of which only the
  // window the settings need is used (ringNeed()).
  void prepare(double sampleRate, bool samples16 = false);
  void reset();  // idle, the buffer cleared
  void setSettings(const TapeStopSettings& s);
  const TapeStopSettings& settings() const { return set_; }

  void engage();                   // fn+T down (or the toggle on): stop from the speed now
  void release();                  // fn+T up (or the toggle off): start from the speed now
  void glitchEvent(int64_t length);// GLITCH: stop over `length` samples, then back at once
  void cancel();                   // PANIC: back to the live output (5 ms)
  // v0.98.7: 0 .. 1, how much the tilt slows the tape (speed 1 - amount)
  // while no stop runs; a stop (fn+T, GLITCH) takes over from the speed now.
  void setTilt(float amount);
  float tilt() const { return tilt_; }

  bool active() const { return phase_ != Phase::Idle; }
  bool engaged() const { return engaged_; }
  bool fromGlitch() const { return glitch_; }
  Phase phase() const { return phase_; }
  float speed() const { return phase_ == Phase::Idle ? 1.0f : speed_; }
  float progress() const { return len_ > 0 ? static_cast<float>(pos_) / static_cast<float>(len_) : 0.0f; }

  void process(float* l, float* r, int n);

  // v0.98.8.6: its buffers, f(pointer, bytes) (Engine::memoryRanges(): what locking the engine's data takes).
  // v0.99.10: the window in use only.
  template <typename F>
  void eachBuffer(F&& f) const {
    ring_.eachRange(ring_.cover(), f);
  }

  // v0.99.10: the frames of recording a stop needs: how far the reader falls
  // behind the writer in one stop and the start after it (or a GLITCH TAPE
  // STOP event of `glitchStopFrames`), and a margin. The tilt can hold the
  // tape slow for as long as it likes: the whole room. (A stop engaged again
  // while it starts adds to how far behind it is; past the window the reader
  // is pulled forward, as it was past the old 10.9 s.)
  static int64_t ringNeed(const TapeStopSettings& s, bool tilt, int64_t glitchStopFrames, double sampleRate);
  // What the audio thread's settings, tilt and a stop running need.
  int64_t audioNeed() const { return audioNeed_.load(std::memory_order_relaxed); }
  AudioRing& ring() { return ring_; }
  const AudioRing& ring() const { return ring_; }

 private:
  float readL(double p) const;
  float readR(double p) const;
  float tapeAt(int c, int64_t i) const { return ring_.readAt(c, i, written_); }
  void publishNeed();
  void begin(Phase p, int64_t len);
  void startReturn(int64_t len);
  float speedNow() const;

  TapeStopSettings set_;
  double sampleRate_ = 48000.0;
  AudioRing ring_;          // v0.99.10 (was two float vectors of 2^19)
  int64_t settingsNeed_ = 0; // ringNeed() of set_ and the tilt
  std::atomic<int64_t> audioNeed_{0};
  int64_t written_ = 0;   // frames written so far (the newest is written_ - 1)
  double read_ = 0.0;     // reading position (absolute frame index)
  Phase phase_ = Phase::Idle;
  int64_t pos_ = 0, len_ = 0;  // samples into the phase / its length
  float from_ = 1.0f;     // the speed when the phase began
  float speed_ = 1.0f;
  int64_t endXf_ = 0;     // Starting: the last samples crossfade into the live output
  int inXf_ = 0;          // samples left of the crossfade from the live output into the tape
  bool engaged_ = false;
  bool glitch_ = false;   // the stop came from GLITCH (ends with Return)
  bool aa_ = false;       // SPINBACK: the reading is low-passed above 1x
  float tilt_ = 0.0f;     // v0.98.7: the tilt's slowing 0 .. 1
  float tiltCoef_ = 0.0f; // its one-pole smoothing per sample
  float lpL1_ = 0, lpL2_ = 0, lpR1_ = 0, lpR2_ = 0;
};

}  // namespace og
