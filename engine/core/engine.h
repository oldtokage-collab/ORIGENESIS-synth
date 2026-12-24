// The synth engine: voices, channel buses, master section (SPEC 4, 5).
//
// Threading:
//   - prepare(), setPatch(), postEvent(), setExternal(), collectGarbage()
//     and stats() are called from the app thread.
//   - process() is called from the audio thread. It never allocates, locks,
//     does I/O or throws (SPEC 4.3).
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "config.h"
#include "core/channel_mod.h"
#include "core/display_tap.h"
#include "core/event.h"
#include "core/memory_pinner.h"
#include "core/prepared_patch.h"
#include "core/record_ring.h"
#include "core/spsc_queue.h"
#include "core/voice.h"
#include "fx/limiter.h"
#include "fx/master_fx.h"
#include "perform/arp.h"
#include "perform/chaos.h"
#include "modes/grand.h"
#include "modes/vocoder.h"
#include "perform/glitch.h"
#include "perform/looper.h"
#include "perform/tape_stop.h"

namespace og {

// Buffers owned by the app that receive the engine output while recording
// (resampling, SPEC 8.3). Hand them over with Engine::setRecordTarget().
struct RecordTarget {
  float* left = nullptr;
  float* right = nullptr;
  int64_t capacity = 0;  // frames
};

// v0.98.8 (SPEC 8.1 / 8.3): what a take records and when it starts.
enum class RecSource : uint8_t { Output = 0, Input = 1 };  // the output after the limiter (stereo) / the microphone (mono)
enum class RecStart : uint8_t { Now = 0, Note = 1, Bar = 2 };  // at once / the first note / the next bar (BARS)

// v0.98.8: a clip the engine plays once, added before the limiter (the
// app's file preview). The app keeps the samples alive until previewDone()
// reaches its id.
struct PreviewClip {
  const float* left = nullptr;
  const float* right = nullptr;  // nullptr: mono
  int64_t frames = 0;            // 0: stop the clip playing
  double step = 1.0;             // the clip's sample rate / the engine's
  uint32_t id = 0;
};

struct EngineStats {
  int activeVoices = 0;
  int peakVoices = 0;
  uint32_t steals = 0;
  uint32_t fades = 0;       // of these: GRAND notes given up gently ...
  float fadeDb = -120.0f;   // ... and the last one's level then, dB below all that sounded
  uint32_t droppedEvents = 0;
  uint32_t nonFiniteSamples = 0;
  uint32_t fxResets = 0;
  uint32_t patchSwaps = 0;
  int peakGrains = 0;           // most Granular grains in use at once (all voices)
  float minLimiterGain = 1.0f;  // since the last resetStats()
  // v0.98.3.1: the speaker path's limiter (1 while the path is off), and the
  // samples either limiter reduced by more than 1 dB since resetStats().
  float minSpeakerGain = 1.0f;
  uint64_t limiterReducedSamples = 0, speakerReducedSamples = 0;
  uint32_t arpNotes = 0;        // notes played by the arpeggiator
  uint32_t glitchEvents = 0;    // GLITCH events started (buffer + Chaos)
  // v0.80 VOICE lyrics: the syllable sung by the last note (index into
  // Patch::lyrics, -1 = none / after a reset) and how often the cursor moved.
  int lyricSyllable = -1;
  uint32_t lyricAdvances = 0;
  // v0.98.2: notes started by NoteOn events and morphs started (for the
  // device's record of long process() calls).
  uint32_t noteOns = 0, morphs = 0;
};

// Performance settings: not part of the patch (SPEC 19 decision 4). Sent to
// the engine as events (EventType::BendRange / Portamento).
struct PerformSettings {
  float bendRange = 2.0f;        // semitones
  PortaMode portaMode = PortaMode::Off;
  float portaTimeMs = 100.0f;
  // v0.96.8 (SPEC 6.10): VOICE lyrics: a key pressed this soon after the
  // syllable started, while an earlier key is still down, sings the same
  // syllable (a chord; 0 .. 150 ms).
  float chordWindowMs = static_cast<float>(config::kLyricsChordMs);
  // v0.98.4 (SPEC 10.4): scale lock and chord mode act on MIDI in too.
  bool keyMidiIn = false;
};

class Engine : private ArpSink {
 public:
  Engine();
  ~Engine() override;
  Engine(const Engine&) = delete;
  Engine& operator=(const Engine&) = delete;

  // Allocates every buffer. Resets the engine and loads the init patch.
  void prepare(double sampleRate, int maxBlockSize = config::kMaxBlockSize);

  // App thread ---------------------------------------------------------------
  // Prepare `patch` (resolving resources with `loader`) and hand it to the
  // audio thread. If voices are sounding, the output fades out over
  // kPatchFadeMs first, then the voices stop and the new patch takes over;
  // note events arriving meanwhile are applied after the swap. As setPrepared()
  // with the queue full.
  // `warnings` (optional, v0.88): resources that did not load.
  // `prepared` (optional, v0.90): the prepared patch handed over, for the
  // screen to draw its samples / tables / pictures. Its resources never
  // change; it is freed by collectGarbage() only after a later setPatch().
  bool setPatch(const Patch& patch, ResourceLoader* loader = nullptr, std::vector<std::string>* warnings = nullptr,
                const PreparedPatch** prepared = nullptr);
  // v0.96.6: hands over a patch prepared elsewhere (preparePatch() on another
  // thread; the hand-over itself stays on the thread that calls setPatch()).
  // Takes ownership. v0.99.30: with the queue full (the audio stands still) the
  // newest patch waits here, collectGarbage() hands it over as soon as there is
  // room (patchWaiting(); one waiting before it is freed, it was superseded).
  bool setPrepared(PreparedPatch* p, const PreparedPatch** prepared = nullptr);
  bool patchWaiting() const { return waiting_ != nullptr; }
  // v0.90: new lyrics for the playing patch, without the patch-change fade
  // (UI_SPEC 7.3): handed over by pointer; the syllable being sung finishes,
  // the next note sings the first new syllable. False if the queue is full.
  bool setLyrics(const Lyrics& lyrics);
  // v0.99.2: swaps one user wave slot (0..7) live without patch-change fade or
  // allSoundOff(). Built off the audio thread, pushed lock-free from the UI
  // thread; retired waves are freed by collectGarbage() on the UI thread.
  bool setWave(int slot, std::shared_ptr<MipWave> wave);
  // v0.99.4: swaps one image slot (0..3) live, like setWave(): the grid Image
  // Synth / Image Filter read (developed). Built off the audio thread, pushed
  // lock-free from the UI thread; retired grids are freed by collectGarbage()
  // on the UI thread. A new prepared patch drops the live grids.
  bool setImage(int slot, std::shared_ptr<const ImageGrid> grid);
  // Queue an event for the next process() call. Event::frame is the offset
  // inside that block (0 for real-time input).
  bool postEvent(const Event& e);
  // v0.98.2 (SPEC 19 #109): the same from a second thread, the key thread
  // (its own single-producer queue: the device reads the keys apart from the
  // screen). Applied at the start of the next process() chunk.
  bool postKeyEvent(const Event& e);
  // v0.98.6: the same from a third thread, the MIDI input thread (og::ui::MidiRouter).
  bool postMidiEvent(const Event& e);
  // v0.98.9.3 (G3): with timestamps on, a MIDI event stamped with arriveUs
  // (midiStampNow() when received) is applied at its own sample, one audio
  // period after it arrived (a constant latency instead of 0 .. 1 period of
  // jitter at the chunk's start). Off: every MIDI event at the chunk's start
  // (renders and tests). Set before the audio starts.
  void setMidiTimestamps(bool on) { midiStamps_.store(on, std::memory_order_relaxed); }
  static uint32_t midiStampNow();
  // v0.98.2.1 (og_zero --block-log): the engine's own memory, the object
  // (with the voices' state) and the buffers prepare() allocates, as ranges
  // (start, bytes), to count the pages pushed out to swap. App thread; the
  // ranges stay the same between prepare() calls.
  void memoryRanges(std::vector<std::pair<const void*, size_t>>& out) const;
  // v0.99.5: the part of memoryRanges() of one class (Core, Voices, Delay, Looper).
  void memoryRanges(MemRanges& out, PinClass cls) const;
  // v0.99.5 (memory_pinner.h): pins the memory the audio thread reads: the
  // engine's own sets now (again after each prepare()), each patch, wave and
  // picture when it is handed over, the looper's planes when they come; each
  // set is unpinned before its memory is freed. App thread. nullptr detaches
  // (unpins everything). The pinner must be detached before it goes.
  void setMemoryPinner(MemoryPinner* pinner);
  // v0.99.10: the recordings of GLITCH, Tape Stop and the live input in
  // 16-bit samples (true, the default) or float. Before prepare().
  void setRingSamples16(bool on) { ring16_ = on; }
  bool ringSamples16() const { return ring16_; }
  // v0.99.10: the live input is about to come (true) or has gone (false).
  // App thread, before the driver hands the input over: its ring's pages
  // are made present and pinned first (and unpinned once nothing is written).
  void setLiveInput(bool on);
  // v0.99.10: samples clipped at the 16-bit recordings' full scale (+6 dB
  // for the master, 0 dB for the input) since prepare().
  uint32_t ringClips() const;
  // v0.99.10: the frames of each ring in use now (GLITCH, Tape Stop, live).
  int64_t glitchRingFrames() const { return glitch_.ring().window(); }
  int64_t tapeRingFrames() const { return tape_.ring().window(); }
  // Convenience: post the events for a set of performance settings.
  void setPerformSettings(const PerformSettings& s);
  // Convenience: post the events for the arpeggiator / STEP pattern / GLITCH
  // settings (device settings, SPEC 10.2 / 10.3).
  void setArpSettings(const ArpSettings& s);
  // v0.99.30: only what differs from the pattern sent before (one value turned:
  // one event), and never more than half of the event queue: what does not fit
  // follows with collectGarbage() (each UI frame), so that notes, above all
  // their ends, always find room.
  void setStepPattern(const StepPattern& p);
  void setGlitchSettings(const GlitchSettings& s);
  void setTapeStopSettings(const TapeStopSettings& s);  // v0.98.5
  // v0.98.5: what the screens show of the Tape Stop (any thread).
  TapeStop::Phase tapePhase() const { return static_cast<TapeStop::Phase>(stats_.tapePhase.load(std::memory_order_relaxed)); }
  float tapeSpeed() const { return stats_.tapeSpeed.load(std::memory_order_relaxed); }
  float tapeProgress() const { return stats_.tapeProgress.load(std::memory_order_relaxed); }
  // v0.98.9 (SPEC 10.4): the phrase looper. ensureLooper() allocates and
  // touches the two 16-bit 30 s planes once on the app thread before the
  // audio thread uses them; looperCommand(Trigger) calls it automatically.
  void ensureLooper();
  bool looperAllocated() const { return looperReady_.load(std::memory_order_acquire); }
  void setLooperSettings(const LooperSettings& s);
  void looperCommand(LooperCommand cmd);
  LooperView looperView() const { return looper_.view(); }
  void looperWave(std::array<uint8_t, kLooperWaveCols>& out) const { looper_.readWave(out); }
  // v0.98.9.2: metronome click on the monitor output (never in DisplayTap / RecordRing / WAV export).
  // Off by default so offline renders stay clean unless --click is requested; Session turns it on.
  void setClickOutput(bool on) { clickOutput_.store(on, std::memory_order_relaxed); }
  bool clickOutput() const { return clickOutput_.load(std::memory_order_relaxed); }
  void setLoopPanelOpen(bool open);
  // Copies the loop into stereo float vectors for WAV export (app/worker thread).
  // v0.98.9.1: PLAY / STOP only; waits for the audio thread itself (call it off the UI thread). `serial`: the
  // loop serial at the copy.
  bool copyLoopForExport(std::vector<float>& left, std::vector<float>& right, double& sampleRate, uint32_t* serial = nullptr);
  // Notes played by the arpeggiator while ArpSettings::midiOut is on
  // (NoteOn / NoteOff, Event::frame = offset in the process() call that
  // produced them). v0.98.6.1: also the keys' notes while the ARP is off
  // (MidiOutSet bit 0) and the clock (MidiClock 24 per quarter note,
  // MidiStart when the ARP starts playing, MidiStop when it stops; bit 1).
  // One consumer: the thread that sends MIDI (the device's MIDI thread).
  bool popMidiOut(Event& e) { return midiOut_.pop(e); }
  // Resampling (SPEC 8.3): the final output (after the master FX and the
  // limiter) is copied into `t` between EventType::RecordStart and
  // RecordStop, or until the buffers are full. The buffers must stay valid
  // until another target is set. App thread.
  bool setRecordTarget(const RecordTarget& t) { return recTargets_.push(t); }
  int64_t recordedFrames() const { return recFrames_.load(std::memory_order_acquire); }
  bool recording() const { return recActive_.load(std::memory_order_relaxed); }
  // v0.98.8 (SPEC 8.1 / 8.3): a take into recordRing() (the app's writer
  // thread reads it). The output takes 2 floats per frame, the input 1.
  // RecStart::Bar: it starts on the next bar of the ARP / STEP playing, else
  // on the first note; `bars` > 0: it ends after exactly that many 4/4 bars
  // at the tempo when it starts. App thread (events).
  void recordArm(RecSource source, RecStart start, int bars = 0);
  // Ends the take now (a take still waiting ends empty).
  void recordStopTake();
  RecordRing& recordRing() { return ring_; }
  // Takes armed / ended so far (a take is over when the two are equal),
  // whether the current one started, and its frames written to the ring.
  uint32_t takesArmed() const { return ringArmed_.load(std::memory_order_acquire); }
  uint32_t takesEnded() const { return ringEnded_.load(std::memory_order_acquire); }
  bool takeStarted() const { return ringStarted_.load(std::memory_order_acquire); }
  int64_t takeFrames() const { return ringFrames_.load(std::memory_order_acquire); }
  // v0.98.8: peak meters (the output after the limiter, the input) while
  // on; takePeaks() returns the highest since the last call.
  void setMeters(bool on) { metersOn_.store(on, std::memory_order_relaxed); }
  void takePeaks(float& left, float& right, float& input);
  // v0.98.8: the file preview (PreviewClip). App thread.
  bool setPreview(const PreviewClip& c) { return previewIn_.push(c); }
  // The last clip finished, stopped or replaced; the clip playing (0: none)
  // and its position in its own frames.
  uint32_t previewDone() const { return previewDone_.load(std::memory_order_acquire); }
  uint32_t previewPlaying() const { return previewId_.load(std::memory_order_acquire); }
  int64_t previewPosition() const { return previewPos_.load(std::memory_order_relaxed); }
  // IMU, camera (app thread). MicLevel is ignored: the engine measures it from
  // process()'s input (v0.99.17).
  void setExternal(ExternalSource src, float value);
  // v0.98.3.1 (SPEC 19 #112): the device's speaker path (config.h
  // kSpeakerGainDb): on while the sound goes to the speaker (no headphones),
  // the SPEAKER EQ (SET > AUDIO), and the gain (tools: to measure). App
  // thread; the audio thread takes them at its next block. The screen's
  // capture, the meters and resampling come before it (stereo).
  void setSpeakerOutput(bool on) { spkOn_.store(on, std::memory_order_relaxed); }
  void setSpeakerEq(bool on) { spkEqOn_.store(on, std::memory_order_relaxed); }
  void setSpeakerGainDb(float db) { spkGainDb_.store(db, std::memory_order_relaxed); }
  bool speakerOutput() const { return spkOn_.load(std::memory_order_relaxed); }
  // Free patches retired by the audio thread.
  void collectGarbage();
  EngineStats stats() const;
  void resetStats();
  // What the screen shows of the sound (v0.88): captures, peaks, STEP
  // position and held notes. UI side only (see DisplayTap).
  DisplayTap& display() { return tap_; }

  // Audio thread -------------------------------------------------------------
  // `input` (optional): `frames` mono samples from the microphone, written to
  // the live-input ring buffer used by Granular (SPEC 6.5). nullptr = silence.
  void process(float* outL, float* outR, int frames, const float* input = nullptr);

  double sampleRate() const { return sampleRate_; }
  int maxBlockSize() const { return maxBlock_; }
  int latency() const { return limiter_.latency(); }
  int activeVoices() const { return stats_.active.load(std::memory_order_relaxed); }
  // True while the arpeggiator holds a chord or a GLITCH buffer event runs
  // (sound can follow although no voice is active right now).
  bool performBusy() const { return stats_.performBusy.load(std::memory_order_relaxed); }
  // True while a patch change is fading out or waiting in the queue.
  bool patchChangePending() const { return fading_ || !incoming_.empty() || heldSwap_ || waiting_; }
  // v0.97.1.4: a patch morph's progress 0..1 (-1: none running).
  float morphProgress() const { return morphProgress_.load(std::memory_order_relaxed); }
  // Patches still kept for voices started with them (after morphs).
  int retainedPatches() const { return retainedCount_.load(std::memory_order_relaxed); }
  // The patch currently used by the audio thread (for tools / tests running
  // on the same thread as process()).
  const PreparedPatch* currentPatch() const { return current_; }
  // v0.99.10.3 (app thread): the patches handed over (not yet freed), each
  // as the object itself and the objects holding its material (what
  // pinPatch() pins before the material), for the fault trace.
  void patchObjectRanges(MemRanges& out) const;

 private:
  void startPatchChange();
  void swapPatch();
  // v0.97.1.4 (SPEC 19 #101): patch morph, audio thread only. The morph's
  // state is the audio thread's alone: the app hands over one finished
  // prepared patch through incoming_ and never touches what is below.
  struct MorphItem {
    float* v = nullptr;       // the value in current_ (nullptr: edited, no longer morphed)
    float from = 0.0f, to = 0.0f;
    bool log = false;         // interpolated as a ratio (both ends > 0)
    int8_t kind = 0;          // 0 read from the patch, 1 mode / 2 slot parameter (voices' copies), 3 FX, 4 LFO
    int8_t channel = 0, slot = 0;
    int16_t index = 0;
  };
  void startMorph(PreparedPatch* p);
  void morphStep();
  void morphCancel(const void* begin, size_t bytes);
  void releaseRetained(bool force);
  void addMorph(float* v, float from, float to, bool log, int kind = 0, int channel = 0, int slot = 0, int index = 0);
  void resetLfoClocks();
  void rebaseLfoClocks();
  void handleEvent(const Event& e);
  void noteOn(int note, float velocity);
  void noteOff(int note);
  void sustain(bool down);
  void allNotesOff();
  void allSoundOff();
  // v0.98.6.1: MIDI out (the queue midiOut_, `at` an absolute sample index).
  void pushOut(EventType type, int note, float velocity, int64_t at);
  void outKeysOff();  // every key note sent out gets its note off
  void renderVoices(int offset, int n);
  void processChannelLevel(int offset, int n);
  void processVocoder(int c, int offset, int n);  // v0.96.4 (SPEC 6.14)
  void mixSegment(float* outL, float* outR, int offset, int n);
  void speakerStage(float* l, float* r, int n);  // v0.98.3.1
  // Performance tools.
  void arpNoteOn(int note, float velocity) override;
  void arpNoteOff(int note) override;
  void keyOn(int note, float velocity, uint8_t source = kNoteFromScore, int keyTranspose = 0);
  void keyOff(int note);
  // v0.98.4: the notes of the keys (a chord counts each note once per key
  // holding it; the voice / the ARP note goes off when no key holds it).
  void keyNoteOn(int note, float velocity);
  void keyNoteOff(int note);
  void startStrummed(int key, int index, float velocity);
  void resetKeyNotes();
  void updateHold();
  void applyArpSettings(const ArpSettings& s);
  void applyTempo(double bpm);
  float glitchProbability(int64_t t);
  void runPerform(int64_t now);   // actions due at `now`
  int64_t nextPerformTime() const;
  void advanceBarGrid(int64_t now);            // v0.98.9.1: beats since the ARP grid origin
  void advanceFreeGrid(int64_t now);           // v0.98.9.2: continuous internal beat grid
  void rebaseFreeGrid(int64_t now);
  LooperGrid looperGrid(int64_t now);          // v0.98.9.1 .. v0.98.9.2: beat / bar grid context
  void applyLooperStep(const Looper::StepResult& sr, int64_t t);
  void looperTransportStarted(int64_t t);      // v0.98.9.1: MIDI Start + its first clock
  bool shouldSoundClick() const;               // v0.98.9.2: metronome click active condition
  void triggerClick(bool accent, int64_t now);
  void updateClickAt(int64_t now);
  int64_t nextClickWake(int64_t now) const;
  // v0.98.9.3 (G1): the external clock drives the beat grid (CLK SYNC on, after MIDI Start).
  bool extClockDrives() const { return clockSyncActive_ && midiClockStart_ >= 0 && extClocks_ >= 0; }
  // v0.98.9.3 (G4): a loop is recording or playing; its own beats lead the click.
  bool loopBeatsLead() const;
  void handleTimedMidi(int64_t upTo);  // v0.98.9.3 (G3)
  void checkArpStopped(int64_t now);
  bool anyVoiceSounding() const;
  // Matrix evaluated from the global sources only (Mono LFOs, MIDI controls,
  // IMU, camera, mic) at absolute time t; cached per t.
  void evaluateGlobalMods(int64_t t);
  void updateFxLive(int64_t gridTime);
  void updateMonoLfoRates(int64_t t);
  int pickVoice();
  NoteStart makeStart(int note, float velocity, double glideFrom);
  double polyGlideFrom() const;
  bool anyKeyHeld() const;
  // VOICE lyrics cursor (SPEC 6.10, v0.80).
  VoiceSyllable advanceSyllable();
  void lyricsReset();
  // Mono note stack.
  void stackPush(int note, float velocity);
  void stackRemove(int note);

  double sampleRate_ = config::kDefaultSampleRate;
  int maxBlock_ = config::kMaxBlockSize;
  PreparedPatch* current_ = nullptr;
  // v0.97.1.4: the morph (audio thread only; items reserved in prepare()).
  std::vector<MorphItem> morphItems_;
  bool morphing_ = false;
  int64_t morphStart_ = 0, morphLen_ = 1;
  static constexpr int kRetainMax = 4;
  std::array<PreparedPatch*, kRetainMax> retained_{};  // old patches voices still use
  std::atomic<float> morphProgress_{-1.0f};
  std::atomic<int> retainedCount_{0};
  PreparedPatch* heldSwap_ = nullptr;  // taken from the queue looking for a morph: swapped with the fade
  SpscQueue<PreparedPatch*, 8> incoming_;
  PreparedPatch* waiting_ = nullptr;  // v0.99.30 (app thread): the newest patch, incoming_ was full
  SpscQueue<PreparedPatch*, 16> garbage_;
  // v0.90: lyrics handed over while playing (setLyrics); `lyricsLive_` wins
  // over the patch's own until the next patch change.
  SpscQueue<Lyrics*, 4> lyricsIn_;
  SpscQueue<Lyrics*, 16> lyricsGarbage_;
  Lyrics* lyricsLive_ = nullptr;
  const Lyrics& lyrics() const { return lyricsLive_ ? *lyricsLive_ : current_->patch.lyrics; }
  // v0.99.2: live user-wave swaps (UI -> audio lock-free; retired -> UI GC).
  struct WaveSwap {
    int slot = 0;
    std::shared_ptr<MipWave> owned;
  };
  SpscQueue<WaveSwap*, 16> waveIn_;
  SpscQueue<WaveSwap*, 32> waveGarbage_;
  std::array<WaveSwap*, config::kNumUserWaves> liveWaves_{};
  // v0.99.4: live image swaps (Web PAINT), same scheme as the waves.
  struct ImageSwap {
    int slot = 0;
    std::shared_ptr<const ImageGrid> owned;
  };
  SpscQueue<ImageSwap*, 16> imageIn_;
  SpscQueue<ImageSwap*, 32> imageGarbage_;
  std::array<ImageSwap*, kNumImageSlots> liveImages_{};
  PatchResources activeRes_{};  // audio-thread copy of current_->res with liveWaves_ applied
  // v0.99.5 (setMemoryPinner): what has been handed over and not freed yet
  // (app thread only). Every patch, wave and picture the engine frees goes
  // through free*(), which unpins it first.
  MemoryPinner* pinner_ = nullptr;
  std::vector<PreparedPatch*> uiPatches_;
  std::vector<WaveSwap*> uiWaves_;
  std::vector<ImageSwap*> uiImages_;
  bool enginePinned_ = false, looperPinned_ = false;
  // v0.99.10 (audio_ring.h): app-thread copies of the settings that size
  // the rings, set before their events are posted; the rings grow to them
  // (pages present, pinned) before the audio thread is given them.
  bool ring16_ = true;
  GlitchSettings uiGlitchSet_;
  // v0.99.30 (app thread): the STEP pattern asked for and as sent so far.
  StepPattern stepWanted_, stepSent_;
  void serviceStepPattern();
  TapeStopSettings uiTapeSet_;
  bool uiTilt_ = false;
  bool liveWanted_ = false, liveOffPending_ = false;
  std::atomic<bool> liveWriting_{false};  // audio thread: the input came in its last block
  void serviceRings();
  void pinRings();
  void adoptPatch(PreparedPatch* p);
  void freePatch(PreparedPatch* p);
  void adoptWave(WaveSwap* w);
  void freeWave(WaveSwap* w);
  void adoptImage(ImageSwap* s);
  void freeImage(ImageSwap* s);
  void pinPatch(PreparedPatch* p);
  // v0.99.10: the FX lines (PinClass::Delay) and the voices' work area
  // (PinClass::Voices) the patches handed over use (v0.99.10.1: the rest is
  // not pinned); again whenever a patch comes or goes, or a live FX edit
  // opens a unit (FxSet mix > 0). Each page in one set only.
  void pinPatchWork();
  void patchWork(const PreparedPatch& p, MemRanges& work) const;
  size_t modeWork_ = 0, slotWork_ = 0;  // floats per voice-channel / slot (prepare())
  uint32_t fxEditMask_ = 0;      // units opened by a live edit (FxSet), until the audio thread has applied it:
  uint32_t fxPosted_ = 0, fxEditUntil_ = 0;  // FxSet events posted; the count it has to reach
  uint32_t pinnedFxUnits_ = 0;   // the units whose lines are pinned as PinClass::Delay
  MemRanges pinnedFx_, pinnedWork_;  // as last pinned
  void serviceFxPins();
  // Audio thread: the units the playing patch can hear and those still
  // running, and the FxSet events applied, said once per block.
  std::atomic<uint32_t> audioFxUnits_{0}, fxApplied_{0};
  uint32_t lastFxUnits_ = 0, fxTaken_ = 0, fxTakenSaid_ = 0;
  void reportFxUnits();
  void pinWave(WaveSwap* w);
  void pinImage(ImageSwap* s);
  void pinEngineMemory();
  void pinLooper();
  void unpinEngineMemory();
  template <class F>
  void eachMemoryRange(F&& f) const;
  void syncActiveResourcesAudio();
  void clearLiveWavesAudio();
  SpscQueue<Event, config::kEventQueueSize> events_;
  SpscQueue<Event, 256> keyEvents_;  // v0.98.2: postKeyEvent()
  SpscQueue<Event, 512> midiEvents_;  // v0.98.6: postMidiEvent() (a knob turned fast sends many)
  // v0.98.9.3 (G3): MIDI events waiting for their sample (sorted by `at`), and the
  // audio clock's mapping to the steady clock (a slow filter of the callbacks' start).
  struct TimedMidi {
    int64_t at = 0;
    Event e;
  };
  static constexpr int kTimedMidiMax = 512;
  std::array<TimedMidi, kTimedMidiMax> timedMidi_{};
  int timedMidiN_ = 0;
  std::atomic<bool> midiStamps_{false};
  bool cbAnchorValid_ = false;
  double cbAnchorUs_ = 0.0;
  int cbLastFrames_ = 0;

  std::array<Voice, config::kMaxVoices> voices_{};
  EngineShared shared_;
  PerformSettings perform_;
  std::array<std::atomic<float>, kExternalSourceCount> external_{};
  bool sustainDown_ = false;
  uint64_t ageCounter_ = 0;
  uint32_t noteCounter_ = 0;
  double lastPitch_ = -1.0;  // last played note (portamento source)
  // Lyrics cursor: the syllable sung now, the index of the next one, and
  // when the cursor last moved (v0.96.8: by the key's own time when the UI
  // gave one, else by the engine's clock; PerformSettings::chordWindowMs).
  VoiceSyllable lyricCur_;
  int lyricNext_ = 0;
  uint32_t lyricSerial_ = 0;
  int64_t lyricTime_ = 0;
  uint32_t lyricKeyTime_ = 0;   // 0: the last advance had no key time
  bool lyricFresh_ = true;  // no advance since the last reset
  uint32_t noteKeyTime_ = 0;    // the key time of the NoteOn being handled
  bool noteFromArp_ = false;    // the note being started comes from the ARP / STEP
  uint8_t noteSource_ = 0;      // v0.98.6.1: where the key being handled comes from (kNoteFromKeys ...)
  bool outKeys_ = false, outClock_ = false;  // v0.98.6.1: MidiOutSet
  bool outRunning_ = false;     // MidiStart sent, MidiStop not yet
  double nextClockOut_ = -1.0;  // the next clock's sample index (< 0: not running)
  std::array<uint64_t, 2> outHeld_{};  // the key notes sent out and still on
  int64_t time_ = 0;         // absolute sample index of the next sub-block
  int64_t callStart_ = 0;    // absolute sample index of the current process() call

  // Performance tools (device settings, not part of the patch).
  Arp arp_;
  Glitch glitch_;
  Looper looper_;  // v0.98.9
  TapeStop tape_;  // v0.98.5
  std::unique_ptr<LooperStorage> looperStorage_;
  std::atomic<bool> looperReady_{false};
  const float* subBlockInput_ = nullptr;  // mono microphone samples of the sub-block being rendered
  float micEnv_ = 0.0f;  // v0.99.17: the input's smoothed RMS (MIC LEVEL source)
  void updateMicLevel(const float* in, int n);
  int64_t midiClockStart_ = -1;           // v0.98.9: external MidiStart's bar grid
  // v0.98.9.1 (review G13): the ARP grid in beats (followed through tempo changes) and the
  // external clocks since MIDI Start (-1: none).
  int64_t gridOrigin_ = -1, gridBaseSample_ = -1;
  double gridBaseBeats_ = 0.0, gridTempo_ = 120.0;
  int64_t extClocks_ = -1;
  int64_t lastExtBeatSample_ = -1, lastExtBarSample_ = -1;
  // v0.98.9.2: internal continuous beat grid (when ARP and external clock are inactive).
  int64_t freeBaseSample_ = 0;
  double freeBaseBeats_ = 0.0, freeTempo_ = config::kDefaultTempo;
  bool loopPanelOpen_ = false;
  int64_t lastClickSample_ = -1000;
  int curClickBeat_ = 0;
  ArpSettings arpSet_;
  StepPattern pattern_;
  GlitchSettings glitchSet_;
  ChaosState chaos_;
  MasterFx fx_;
  FxPatch fxLive_;              // master FX parameters with the global modulation (v0.7)
  int64_t fxLiveGrid_ = -1;     // 32-sample grid point fxLive_ was computed for
  GlitchPosition glitchPos_ = GlitchPosition::Post;  // position in use (switches between events)
  bool pedalDown_ = false;
  bool noteHold_ = false;
  int keyTranspose_ = 0;
  std::array<int8_t, 128> keyShift_{};  // transpose applied at key-down; kKeyUp = not down
  static constexpr int8_t kKeyUp = -128;
  double internalTempo_ = config::kDefaultTempo;
  // MIDI clock (tempo only, MORPHASE REF_ARP 5.2).
  double clockBpm_ = 120.0;
  int64_t lastClock_ = -1;
  int64_t beatStart_ = -1;
  int clockIndex_ = 0;
  bool clockSyncActive_ = false;
  SpscQueue<Event, 1024> midiOut_;
  // Resampling.
  SpscQueue<RecordTarget, 4> recTargets_;
  RecordTarget rec_;
  int64_t recFrom_ = -1, recTo_ = -1;  // absolute sample range being recorded
  int64_t recPos_ = 0;
  std::atomic<int64_t> recFrames_{0};
  std::atomic<bool> recActive_{false};
  // v0.98.8: the recording ring (audio thread: the take; the app: the reader).
  RecordRing ring_;
  RecSource ringSrc_ = RecSource::Output;
  RecStart ringStart_ = RecStart::Now;
  int ringBars_ = 0;
  bool ringWaiting_ = false;             // armed, waiting for the first note
  bool ringWaitBar_ = false;             // v0.98.9.2: armed, waiting for ARP's next bar
  bool ringWaitClock_ = false;           // v0.98.9.2: armed, waiting for external clock downbeat
  int64_t ringWaitSample_ = -1;
  int64_t ringFrom_ = -1, ringTo_ = -1;  // absolute sample range of the take
  int64_t ringCount_ = 0;
  int64_t arpRunStart_ = -1;             // the first note of the ARP running now (the bar grid)
  std::atomic<uint32_t> ringArmed_{0}, ringEnded_{0};
  std::atomic<int64_t> ringFrames_{0};
  std::atomic<bool> ringStarted_{false};
  std::atomic<bool> metersOn_{false};
  std::atomic<float> peakL_{0.0f}, peakR_{0.0f}, peakIn_{0.0f};
  void ringStartAt(int64_t t);
  void ringEnd();
  void ringCopy(const float* outL, const float* outR, const float* input, int n);
  // v0.98.8: the preview clip.
  SpscQueue<PreviewClip, 8> previewIn_;
  PreviewClip preview_;
  double previewPosF_ = 0.0;
  std::atomic<uint32_t> previewDone_{0}, previewId_{0};
  std::atomic<int64_t> previewPos_{0};
  void mixPreview(float* l, float* r, int n);

  // Patch change fade.
  bool fading_ = false;
  int fadeLeft_ = 0;
  int fadeLen_ = 1;
  std::array<Event, config::kDeferredEventMax> deferred_{};
  int deferredCount_ = 0;

  // Mono note stack (most recent last).
  std::array<uint8_t, 16> stackNote_{};
  std::array<float, 16> stackVel_{};
  int stackSize_ = 0;

  std::array<std::vector<float>, config::kNumChannels> busL_, busR_;
  std::vector<float> workPool_;
  AudioRing liveRing_;  // microphone ring buffer (kLiveInputSeconds; v0.99.10: AudioRing)
  // Channel-level processing slots (Image Filter, SPEC 6.9): one state per
  // channel and slot, run on the channel bus.
  std::array<std::array<ProcState, config::kNumProcSlots>, config::kNumChannels> chanProc_{};
  std::array<std::array<bool, config::kNumProcSlots>, config::kNumChannels> chanProcReady_{};
  std::array<std::array<std::array<float, kMaxProcParams>, config::kNumProcSlots>, config::kNumChannels>
      chanLive_{};                 // modulated parameters of the channel-level slots
  int64_t firstNoteTime_ = -1;     // last note-on that started from silence
  // v0.99.7: the free envelopes run once per channel for the Image Filter
  // CURVE's SHIFT / DEPTH (CURVE_PLAN 4.2 plan A): they start when a note
  // begins while no key is held (legato: a note joining held keys does not
  // restart them) and release when the last key is let go (sustain, HOLD and
  // LATCH keep them held).
  std::array<std::array<EnvelopeRunner, config::kNumFreeEnvelopes>, config::kNumChannels> chanEnv_{};
  std::array<uint32_t, config::kNumChannels> chanEnvSeen_{};  // chanEnvStarts_ already applied
  std::array<bool, config::kNumChannels> chanEnvGate_{};      // started and not released
  std::array<int64_t, config::kNumChannels> chanEnvTime_{};   // control point last advanced to
  uint32_t chanEnvStarts_ = 0;    // counts the starts (note-ons with no key held)
  float chanEnvVelocity_ = 1.0f;  // of the note that started them
  ModSourceValues globalSrc_;     // the sources of the last evaluateGlobalMods()
  bool anyKeyHeldOrSustained() const;
  // Advance the channel envelopes of channel c to the control point t (once
  // per point) and return the extra amount the envelope rows give slot sl's
  // target k (only CURVE's SHIFT / DEPTH, k 2 / 3).
  void advanceChanEnv(int c, int64_t t, int period);
  float chanEnvAmount(int c, int sl, int k) const;
  // v0.96.4 VOCODER (SPEC 6.14): the analysis / synthesis stage of each
  // channel, its modulated parameters, the gains applied after it (LEVEL and
  // PAN, ramped), and the mono modulator taps of the channels listened to.
  std::array<vocoder::Stage, config::kNumChannels> voc_{};
  std::array<bool, config::kNumChannels> vocReady_{};
  std::array<std::array<float, kMaxModeParams>, config::kNumChannels> vocLive_{};
  std::array<float, config::kNumChannels> vocGL_{}, vocGR_{}, vocDGL_{}, vocDGR_{};
  // GRAND: the soundboard of each channel. The channel is finished like a VOCODER's and
  // uses its state above (ready, live parameters, gains); the voices' sends come in modTap_.
  // grandFade_: samples left of a board whose channel a morph gave to another mode.
  std::array<grand::Stage, config::kNumChannels> grand_{};
  std::array<int, config::kNumChannels> grandFade_{};
  std::array<float, config::kNumChannels> grandFadeL_{}, grandFadeR_{};
  // The last two samples a GRAND channel gave (left, right) and, after a morph that changed its
  // slots or its mode, the correction that joins the old sound to the new one.
  struct GrandJoin {
    float last[2] = {}, before[2] = {}, step[2] = {}, slope[2] = {};
    int age = -1;  // samples since the change; -1: nothing to join
    bool changed = false;
  };
  std::array<GrandJoin, config::kNumChannels> grandJoin_{};
  void controlLive(int c, const ParamLayout& ml, int64_t t, int period);
  void chaosOverrides(int c, int slot, int64_t t, float* out) const;
  void controlFinish(int c, int64_t t, int period, bool first);
  void processGrand(int c, int offset, int n);
  void fadeBoard(int c, int offset, int n);
  void joinGrand(int c, int offset, int n);
  // The voice for a new note while a GRAND channel plays (SPEC-wise pickVoice(), by loudness).
  bool grandPlays() const;
  void startGrandNote(const NoteStart& ns);
  std::array<std::vector<float>, config::kNumChannels> modTap_;
  std::array<std::vector<float>, config::kNumChannels> modTapW_;  // v0.99.14: active voice weights for modTap_
  int64_t liveBlockStart_ = 0;     // index in the live input of the sub-block's first sample
  ModDestValues globalMod_;
  std::array<ChannelMod, config::kNumChannels> globalChanMod_{};
  int64_t globalModTime_ = -1;     // time of the cached global evaluation, -1 = stale
  ModeShared modeShared_;
  float headroom_ = 0.5f;
  float previewGain_ = 0.355f;  // v0.98.11.8: kPreviewGainDb
  Limiter limiter_;
  // v0.98.9.2: monitor-only metronome click synthesis & dedicated lookahead limiter.
  struct ClickSynth {
    int pos = 0;
    int len = 0;
    double phase = 0.0;
    double baseInc = 0.0;
    double dropInc = 0.0;
    float dropEnv = 0.0f;
    float dropMul = 1.0f;
    float env = 0.0f;
    float envMul = 1.0f;
    float harm2 = 0.0f;
    float norm = 1.0f;
    int retrigLeft = 0;
    float retrigVal = 0.0f;
    float lastOut = 0.0f;
    void reset() { *this = ClickSynth{}; }
    bool active() const { return pos < len || retrigLeft > 0; }
    void trigger(bool accent, float level01, double sampleRate);
    void renderAdd(float* dst, int n);
  };
  ClickSynth clickSynth_;
  Limiter clickLimiter_;
  std::vector<float> cleanL_, cleanR_, clickBuf_;
  std::atomic<bool> clickOutput_{false};
  bool clickLimActive_ = false;
  float clickLimMix_ = 0.0f;
  // v0.98.3.1: the speaker path (speakerStage).
  struct Biquad {
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
    float z1 = 0.0f, z2 = 0.0f;
    float run(float x) {
      const float y = b0 * x + z1;
      z1 = b1 * x - a1 * y + z2;
      z2 = b2 * x - a2 * y;
      return y;
    }
  };
  std::atomic<bool> spkOn_{false}, spkEqOn_{false};
  std::atomic<float> spkGainDb_{static_cast<float>(config::kSpeakerGainDb)};
  bool spkActive_ = false;   // audio thread: the path ran in the last block
  float spkGain_ = 1.0f;     // smoothed linear gain
  float spkEqMix_ = 0.0f;    // 0 .. 1, smoothed (the EQ switches without a click)
  float spkCoef_ = 0.0f;     // 10 ms smoothing
  Biquad spkHp1_, spkHp2_, spkPeak_;
  Limiter spkLimiter_;
  // v0.88: screen data, channel mutes (ramped), LATCH without the ARP.
  DisplayTap tap_;
  std::vector<float> tapeLoad_;  // v0.98.11.7: the Tape motor load of a segment (ModeShared)
  std::vector<float> monoTmp_;  // channel mono mixes of a segment (kNumChannels x maxBlock)
  std::array<float, config::kNumChannels> muteTarget_{1.0f, 1.0f, 1.0f};
  std::array<float, config::kNumChannels> muteGain_{1.0f, 1.0f, 1.0f};
  float muteCoef_ = 0.01f;
  std::array<uint32_t, 4> latched_{};  // notes kept sounding by LATCH (ARP off)
  int plainKeysDown_ = 0;              // keys down while the ARP is off
  // v0.98.4 (SPEC 10.4): what each key plays (after the scale lock and the
  // chord mode; a scale change while a key is down does not change it).
  std::array<std::array<int8_t, kChordMaxNotes>, 128> keyOut_{};
  std::array<uint8_t, 128> keyOutCount_{};
  std::array<uint8_t, 128> keyStarted_{};  // bit per keyOut_ note: started (STRUM starts them one by one)
  std::array<uint8_t, 128> noteRef_{};     // keys holding a note (incl. LATCH)
  std::array<uint8_t, 128> latchCount_{};  // of those, latched (ARP off)
  std::array<int, kChordMaxNotes> prevChord_{};  // VOICE LEADING follows it
  int prevChordCount_ = 0;
  struct Strummed {
    int64_t at = 0;
    uint8_t key = 0, index = 0;
    uint8_t source = 0;  // v0.98.6.1
    float velocity = 0.0f;
  };
  std::array<Strummed, 64> strum_{};
  int strumCount_ = 0;
  bool chordSibling_ = false;  // starting the 2nd.. note of a chord: VOICE sings the same syllable
  void releaseLatched();
  void publishState();

  struct AtomicStats {
    std::atomic<int> active{0};
    std::atomic<int> peak{0};
    std::atomic<uint32_t> steals{0};
    std::atomic<uint32_t> fades{0};
    std::atomic<float> fadeDb{-120.0f};
    std::atomic<uint32_t> dropped{0};
    std::atomic<uint32_t> nonFinite{0};
    std::atomic<uint32_t> fxResets{0};
    std::atomic<uint32_t> swaps{0};
    std::atomic<int> grains{0};
    std::atomic<float> minGain{1.0f};
    std::atomic<float> minSpeakerGain{1.0f};                       // v0.98.3.1
    std::atomic<uint64_t> limiterReduced{0}, speakerReduced{0};  // v0.98.3.1
    std::atomic<uint32_t> arpNotes{0};
    std::atomic<uint32_t> glitchEvents{0};
    std::atomic<uint8_t> tapePhase{0};  // v0.98.5
    std::atomic<float> tapeSpeed{1.0f}, tapeProgress{0.0f};
    std::atomic<int> lyricSyllable{-1};
    std::atomic<uint32_t> lyricAdvances{0};
    std::atomic<uint32_t> noteOns{0}, morphs{0};  // v0.98.2
    std::atomic<bool> performBusy{false};
    std::atomic<bool> resetRequest{false};
  } stats_;
};

}  // namespace og
