// Looper (v0.98.9 .. v0.98.9.2, SPEC 10.7): single-track stereo phrase looper
// with overdub, feedback decay, 1-level undo/redo, WAV export, metronome click,
// 1-bar count-in and start/end quantize with preroll.
//
// Placed after the master FX and GLITCH, before Tape Stop and the output
// limiter: patch switches fade only the synth side so the loop plays on
// seamlessly, Tape Stop slows both synth and loop together, and the loop's
// own playback is added after the recording tap so it is never recorded twice.
//
// Real-time rule (SPEC 4.3): process() never allocates, frees, locks, does
// file I/O or throws. The two 16-bit Q1.14 stereo planes (30 s max, ~11.0 MiB
// in all) and the 0.3 s preroll / pickup buffers live in LooperStorage,
// allocated and page-touched off the audio thread by Engine::ensureLooper()
// and handed over by atomic pointer.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace og {

inline constexpr double kLooperMaxSeconds = 30.0;
inline constexpr double kLooperPreRollSeconds = 0.30;  // v0.98.9.2: max preroll / pickup window
inline constexpr int kLooperSeamFrames = 64;           // ~1.3 ms at 48 kHz: seam & ramp length
inline constexpr int kLooperFadeFrames = 128;          // ~2.7 ms at 48 kHz: play/stop/undo/clear ramp
inline constexpr int kLooperWaveCols = 180;            // waveform overview columns for PERF > LOOP
inline constexpr float kLooperQ14Scale = 16384.0f;     // Q1.14: [-2.0, +1.99994] (+6 dBFS)
inline constexpr float kLooperQ14Inv = 1.0f / 16384.0f;
// v0.98.9.1 (review N3): background consolidation budgets, in frames per
// process() call (the engine calls it per 32-sample chunk). Normal: 16x real
// time; while the previous overdub is still being folded in: 64x; while a
// punch-in waits for it: 256x (about 8 ns per frame on the device).
inline constexpr int kLooperFillFrames = 512;
inline constexpr int kLooperPrevFillFrames = 2048;
inline constexpr int kLooperArmedFillFrames = 8192;

// Saved / exposed enums: append only.
enum class LooperState : uint8_t {
  Empty = 0,
  Waiting = 1,  // armed: waiting for the next bar/beat or the first note
  Rec = 2,
  Play = 3,
  Overdub = 4,
  Stop = 5,
  CountIn = 6,  // v0.98.9.2: 1-bar count-in before Rec
};
inline constexpr int kLooperStateCount = 7;
constexpr bool isValidLooperState(int v) { return v >= 0 && v < kLooperStateCount; }

enum class LooperSource : uint8_t { Synth = 0, Mic = 1, SynthMic = 2 };
inline constexpr int kLooperSourceCount = 3;
constexpr bool isValidLooperSource(int v) { return v >= 0 && v < kLooperSourceCount; }
const char* looperSourceName(LooperSource s);

enum class LooperLength : uint8_t { Bars1 = 0, Bars2 = 1, Bars4 = 2, Bars8 = 3, Free = 4 };
inline constexpr int kLooperLengthCount = 5;
constexpr bool isValidLooperLength(int v) { return v >= 0 && v < kLooperLengthCount; }
const char* looperLengthName(LooperLength l);
int looperBarsOf(LooperLength l);            // 1, 2, 4, 8, or 0 for Free
LooperLength looperLengthForBars(int bars);  // 1/2/4/8 -> Bars*, else Free
// Largest bar count in {1, 2, 4, 8} <= wantedBars that fits within maxSeconds at `bpm`.
int fitLooperBars(int wantedBars, double bpm, double maxSeconds = kLooperMaxSeconds);

enum class LooperQuantize : uint8_t { Off = 0, Beat = 1, Bar = 2 };
inline constexpr int kLooperQuantizeCount = 3;
constexpr bool isValidLooperQuantize(int v) { return v >= 0 && v < kLooperQuantizeCount; }
const char* looperQuantizeName(LooperQuantize q);

// v0.98.9.2: metronome click mode & count-in (append only).
enum class LooperClick : uint8_t { Off = 0, Rec = 1, On = 2 };
inline constexpr int kLooperClickCount = 3;
constexpr bool isValidLooperClick(int v) { return v >= 0 && v < kLooperClickCount; }
const char* looperClickName(LooperClick c);

enum class LooperCountIn : uint8_t { Off = 0, Bar1 = 1 };
inline constexpr int kLooperCountInCount = 2;
constexpr bool isValidLooperCountIn(int v) { return v >= 0 && v < kLooperCountInCount; }
const char* looperCountInName(LooperCountIn c);

struct LooperSettings {
  LooperSource source = LooperSource::Synth;
  LooperLength length = LooperLength::Bars2;      // default: 2 BARS
  LooperQuantize quantize = LooperQuantize::Beat; // start & FREE end rounding
  int feedback = 100;                             // 0 .. 100 % per overdub cycle
  int level = 100;                                // 0 .. 100 % playback level
  bool mute = false;                              // runtime mute (not written to settings.json)
  LooperClick click = LooperClick::Off;           // v0.98.9.2: OFF / REC / ON
  int clickLevel = 50;                            // v0.98.9.2: 0 .. 100 %
  LooperCountIn countIn = LooperCountIn::Off;     // v0.98.9.2: OFF / 1 BAR
  bool operator==(const LooperSettings& o) const {
    return source == o.source && length == o.length && quantize == o.quantize &&
           feedback == o.feedback && level == o.level && mute == o.mute &&
           click == o.click && clickLevel == o.clickLevel && countIn == o.countIn;
  }
  bool operator!=(const LooperSettings& o) const { return !(*this == o); }
};

// Event field / command ids (not persisted in files).
enum class LooperField : uint8_t {
  Source = 0,
  Length = 1,
  Quantize = 2,
  Feedback = 3,
  Level = 4,
  Mute = 5,
  Click = 6,
  ClickLevel = 7,
  CountIn = 8,
};
enum class LooperCommand : uint8_t { Trigger = 0, PlayStop = 1, Undo = 2, Clear = 3 };
void applyLooperField(LooperSettings& s, LooperField f, float value);

// Saturating conversion to Q1.14 (never wraps around).
inline int16_t floatToLooperQ14(float x) {
  if (!(x == x)) return 0;
  const float s = x * kLooperQ14Scale;
  if (s >= 32767.0f) return 32767;
  if (s <= -32768.0f) return -32768;
  return static_cast<int16_t>(std::lrintf(s));
}
inline float looperQ14ToFloat(int16_t q) { return static_cast<float>(q) * kLooperQ14Inv; }

// Pre-allocated stereo sample planes + preroll/pickup buffers (owned by Engine on the app side).
struct LooperStorage {
  int maxFrames = 0;
  int maxPreFrames = 0;
  // Each plane holds 2 * (maxFrames + kLooperSeamFrames) interleaved int16_t (L, R).
  std::vector<int16_t> plane[2];
  // v0.98.9.2: 0.3 s stereo preroll ring and early-pickup snapshot (~56 KiB each).
  std::vector<int16_t> preRoll;
  std::vector<int16_t> pickup;

  void allocate(double sampleRate) {
    maxFrames = std::max(1024, static_cast<int>(std::llround(kLooperMaxSeconds * sampleRate)));
    maxPreFrames = std::max(64, static_cast<int>(std::llround(kLooperPreRollSeconds * sampleRate)));
    const size_t n = static_cast<size_t>(maxFrames + kLooperSeamFrames) * 2;
    plane[0].assign(n, 0);
    plane[1].assign(n, 0);
    const size_t pn = static_cast<size_t>(maxPreFrames) * 2;
    preRoll.assign(pn, 0);
    pickup.assign(pn, 0);
  }
  size_t bytes() const {
    return (plane[0].capacity() + plane[1].capacity() + preRoll.capacity() + pickup.capacity()) * sizeof(int16_t);
  }
};

// Which plane holds the audible loop at each position (v0.98.9.1).
struct LooperLayers {
  int64_t len = 0;
  int base = 0, write = 1;
  int64_t odStart = 0, odWritten = 0;
  bool undone = false;
  bool prevPending = false;
  int64_t prevFill = 0, prevOdStart = 0, prevOdWritten = 0;

  static bool inRun(int64_t p, int64_t start, int64_t count, int64_t len) {
    if (count <= 0 || len <= 0) return false;
    if (count >= len) return true;
    const int64_t rel = p >= start ? p - start : p + len - start;
    return rel < count;
  }
  bool written(int64_t p) const { return inRun(p, odStart, odWritten, len); }
  bool pendingPrev(int64_t p) const {
    return prevPending && p >= prevFill && !inRun(p, prevOdStart, prevOdWritten, len) && !written(p);
  }
  int planeAt(int64_t p, bool undoneState) const {
    if (pendingPrev(p)) return write;
    if (undoneState) return base;
    return written(p) ? write : base;
  }
};

// Beat / bar grid context from Engine (v0.98.9.1 .. v0.98.9.2).
struct LooperGrid {
  int64_t nextBar = -1;     // >= 0: the next bar of the ARP's grid
  bool arpRunning = false;  // ARP / STEP is running
  bool onClock = false;     // external MIDI clock is active
  bool audible = false;     // v0.98.9.2 (Q3 = 3B): a beat grid is audible or shown
  int64_t prevBeat = -1, nextBeat = -1;
  int64_t prevBar = -1, nextBarGrid = -1;
  bool clockOut = false;    // v0.98.9.3 (P1): starting a take would send CLOCK OUT's MIDI Start
  LooperGrid() = default;
  LooperGrid(int64_t next) : nextBar(next), arpRunning(next >= 0), audible(next >= 0) {}  // NOLINT: -1 = no grid
};

// Lock-free snapshot read by the UI thread.
struct LooperView {
  LooperState state = LooperState::Empty;
  float progress = 0.0f;
  float odStart = 0.0f, odEnd = 0.0f;
  double loopSeconds = 0.0;
  double recTempo = 120.0;
  int bars = 0;
  int currentBar = 1;
  int currentBeat = 1;
  int countIn = 0;    // v0.98.9.2: 4..1 while state == CountIn, else 0
  uint8_t waitFor = 0;  // v0.98.9.3 (P3): Looper::WaitFor while state == Waiting
  int clickBeat = 0;  // v0.98.9.2: 1..4 while metronome click is active, else 0
  int layers = 0;
  bool undoAvailable = false;
  bool redoAvailable = false;
  bool recIntoOverdub = false;
  bool muted = false;
  float outPeak = 0.0f, inPeak = 0.0f;
  uint32_t serial = 0;
};

class Looper {
 public:
  //Outcome flags returned to Engine when a command/note/process step updates transport.
  struct StepResult {
    bool startedTransport = false;  // Rec or Play just started (send MidiStart if CLOCK OUT)
    bool rebaseFreeGrid = false;    // Rebase Engine's internal beat phase to 0 at this sample
  };

  void prepare(double sampleRate);
  void reset();

  // App thread: hand over allocated storage before the first recording.
  void setStorage(LooperStorage* st) { storageIn_.store(st, std::memory_order_release); }

  // Audio thread: settings & commands.
  void setSettings(const LooperSettings& s);
  const LooperSettings& settings() const { return set_; }

  StepResult commandEx(LooperCommand cmd, int64_t now, double tempoNow, const LooperGrid& grid);
  bool command(LooperCommand cmd, int64_t now, double tempoNow, const LooperGrid& grid) {
    return commandEx(cmd, now, tempoNow, grid).startedTransport;
  }
  // Called on NoteOn: starts a BARS take waiting for the first note.
  StepResult onNoteOn(int64_t now, double tempoNow, const LooperGrid& grid = LooperGrid{});
  // Called when ARP or external clock stops while a take was waiting for its bar.
  StepResult onBarGridStopped(int64_t now, double tempoNow, const LooperGrid& grid = LooperGrid{});
  // v0.98.9.1 (G13): a take waiting for the ARP's next bar follows tempo changes.
  bool waitingOnTime() const { return state_ == LooperState::Waiting && !waitNote_ && !waitClock_ && waitStart_ >= 0; }
  bool waitingOnArpBar() const { return waitingOnTime() && waitArpBar_; }
  void retimeWait(int64_t nextBar) {
    if (waitingOnArpBar() && nextBar >= 0) waitStart_ = nextBar;
  }
  // v0.98.9.3 (G2): a take waiting for the internal (free) grid's next beat / bar
  // follows tempo changes too; `byBar` says which boundary it waits for.
  bool waitingOnFreeGrid(bool& byBar) const {
    byBar = waitFreeBar_;
    return waitingOnTime() && waitFreeGrid_;
  }
  void retimeFreeWait(int64_t boundary) {
    if (waitingOnTime() && waitFreeGrid_ && boundary >= 0) waitStart_ = boundary;
  }
  // v0.98.9.3 (C1): ARP / STEP started during the count-in: the count-in ends and
  // the take starts on the ARP's next bar (at once when that bar is now).
  StepResult countInToArpBar(int64_t now, double tempoNow, const LooperGrid& grid);
  // v0.98.9.3 (P3): what a waiting take waits for (the PLAY / PERF > LOOP notice).
  enum class WaitFor : uint8_t { None, Note, Beat, Bar, Clock };
  WaitFor waitingFor() const;
  // v0.98.9.1 (G13): external clock downbeat (every 96 clocks after MIDI Start) or beat (every 24).
  bool onDownbeat(int64_t now, double tempoNow);
  bool onClockBeat(int64_t now, double tempoNow);
  // PANIC (DEL): cancels a pending/active first recording or count-in to Empty, or stops playback (content kept).
  void panic();

  // Next absolute sample where Waiting/CountIn -> Rec happens (INT64_MAX if none).
  int64_t nextWakeTime() const;
  StepResult advanceTime(int64_t now, double tempoNow);

  bool empty() const { return state_ == LooperState::Empty; }
  bool transportRunning() const {
    return state_ == LooperState::Rec || state_ == LooperState::Play || state_ == LooperState::Overdub;
  }
  bool activeOrFading() const {
    return transportRunning() || state_ == LooperState::CountIn || outGain_ > 1e-5f || clearFadeLeft_ > 0;
  }
  LooperState state() const { return state_; }
  int64_t countOrigin() const { return countOrigin_; }
  double countTempo() const { return countTempo_; }
  int64_t writePos() const { return writePos_; }
  int64_t recTargetLen() const { return recTargetLen_; }
  int64_t playPos() const { return playPos_; }
  int64_t loopLen() const { return len_; }
  int recBars() const { return recBars_; }
  double recTempo() const { return recTempo_; }
  void setPublishedClickBeat(int beat1to4) { pub_.clickBeat.store(beat1to4, std::memory_order_relaxed); }

  // Audio thread: records from (l, r) / `mic` and mixes the loop playback into (l, r).
  bool process(float* l, float* r, const float* mic, int n, int64_t now, double tempoNow);

  // Lock-free state for the UI (any thread).
  LooperView view() const;
  void readWave(std::array<uint8_t, kLooperWaveCols>& out) const;

  // App/worker thread export helper (PLAY / STOP only).
  bool copyForExport(std::vector<float>& left, std::vector<float>& right, double& sampleRate,
                     uint32_t* serial = nullptr);

 private:
  struct Busy {
    explicit Busy(Looper& l) : lp(l) {
      if (lp.busyDepth_++ == 0) lp.audioBusy_.store(true, std::memory_order_seq_cst);
    }
    ~Busy() {
      if (--lp.busyDepth_ == 0) lp.audioBusy_.store(false, std::memory_order_seq_cst);
    }
    Looper& lp;
  };

  void adoptStorage();
  void pushPreRoll(float inL, float inR);
  StepResult beginQuantizedStart(int64_t now, double tempoNow, const LooperGrid& grid);
  void startRecAt(double tempoNow, int keepPickup = 0);
  void startRecWithPreRoll(double tempoNow, int preFrames);
  void capturePickupAtRecStart(int64_t recSample, double tempoNow);
  void finishRecToPlay(int64_t finalLen, int64_t extraRecorded);
  void beginOverdub();
  void consolidateStep(int budget);
  int audiblePlaneAt(int64_t pos) const { return lay_.planeAt(pos, lay_.undone); }
  void refreshWaveStep(int cols);
  void startClearFade();
  void stopPlayback();
  void publishAtomics(int64_t curSample = -1);
  float peakDecay(int n);

  double sampleRate_ = 48000.0;
  LooperSettings set_;
  std::atomic<LooperStorage*> storageIn_{nullptr};
  LooperStorage* storage_ = nullptr;

  LooperState state_ = LooperState::Empty;
  int64_t waitStart_ = -1;
  bool waitNote_ = false;
  bool waitClock_ = false;     // waiting for external clock downbeat
  bool waitClockBeat_ = false; // waiting for external clock beat (BEAT start quantize)
  bool waitArpBar_ = false;    // waiting for ARP's next bar (retimed across tempo changes)
  bool waitFreeGrid_ = false;  // v0.98.9.3 (G2): waiting for the free grid's boundary (retimed too)
  bool waitFreeBar_ = false;   // ... its next bar (else its next beat)
  bool waitBeat_ = false;      // v0.98.9.3 (P3): the boundary waited for is a beat (else a bar)
  // v0.98.9.3 (P2): what sounded past the take's end is added into the head [0, seamLen_),
  // fading out: a raised cosine over up to 0.3 s, gathered in storage_->pickup first and
  // added at once when complete (or when cycle 1 stops / overdubs early, what it has, faded
  // out by then), so the loop never holds half of it; linear over 64 samples, as it plays,
  // into an OVERDUB (seamLinear_).
  int64_t seamLen_ = 0;
  bool seamLinear_ = false;
  int64_t seamApplyN_ = 0;  // > 0: frames gathered and waiting to be added (not while exporting)
  void applySeam(int64_t n);
  void finishSeam();
  bool recIntoOverdub_ = false;

  // v0.98.9.2: count-in & preroll / early-pickup state.
  int64_t countOrigin_ = -1;
  double countTempo_ = 120.0;
  int preWritePos_ = 0;
  int preFilled_ = 0;
  int64_t pickupStart_ = -1;   // >= 0: early note/press sample before waitStart_
  int pickupLen_ = 0;          // frames stored in storage_->pickup for baking into loop tail

  int64_t len_ = 0;            // loop length in frames (once recorded)
  int64_t recTargetLen_ = 0;   // target length during Rec
  int64_t writePos_ = 0;       // frames recorded during Rec
  int64_t playPos_ = 0;        // playback / overdub cursor in [0, len_)
  double recTempo_ = 120.0;    // tempo fixed at the moment Rec started
  int recBars_ = 0;            // 1/2/4/8 for BARS or BAR-quantized FREE, else 0

  // 2-plane undo / redo state.
  LooperLayers lay_;
  int64_t fillCursor_ = 0;
  int layers_ = 0;
  bool hasUndo_ = false;
  bool odArmed_ = false;

  // Click-free ramps & seam blending.
  int seamPos_ = -1;
  float outGain_ = 0.0f;
  float muteGain_ = 1.0f;
  float levelGain_ = 1.0f;
  float smoothCoef_ = 0.01f;
  float odGain_ = 0.0f;
  bool odClosing_ = false;

  // Crossfade from the previously audible plane on Undo / Redo.
  int undoXfLeft_ = 0;
  bool undoFromUndone_ = false;

  // Short decaying tail when Clear or Stop happens abruptly.
  int clearFadeLeft_ = 0;
  float lastOutL_ = 0.0f, lastOutR_ = 0.0f;
  float inPeakEnv_ = 0.0f, outPeakEnv_ = 0.0f;
  int decayN_ = -1;
  float decay_ = 1.0f;

  // WAV export (copyForExport on another thread).
  std::atomic<bool> exportHold_{false};
  std::atomic<bool> audioBusy_{false};
  int busyDepth_ = 0;
  bool hasDeferredCmd_ = false;
  LooperCommand deferredCmd_ = LooperCommand::Trigger;
  double deferredTempo_ = 120.0;
  LooperGrid deferredGrid_;

  int waveScanCol_ = 0;
  int waveDirtyCols_ = 0;
  uint32_t serial_ = 0;

  struct Published {
    std::atomic<uint8_t> state{0};
    std::atomic<float> progress{0.0f}, odStart{0.0f}, odEnd{0.0f};
    std::atomic<double> loopSeconds{0.0}, recTempo{120.0};
    std::atomic<int> bars{0}, currentBar{1}, currentBeat{1}, countIn{0}, clickBeat{0}, layers{0};
    std::atomic<int> waitFor{0};  // v0.98.9.3 (P3)
    std::atomic<bool> undoAvail{false}, redoAvail{false}, recIntoOd{false}, muted{false};
    std::atomic<float> outPeak{0.0f}, inPeak{0.0f};
    std::atomic<uint32_t> serial{0};
    std::atomic<const LooperStorage*> storage{nullptr};
    std::atomic<int64_t> exportLen{0};
    std::array<std::atomic<uint8_t>, kLooperWaveCols> wave{};
  } pub_;
};

}  // namespace og
