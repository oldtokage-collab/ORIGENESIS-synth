// The UI's handle on the engine (v0.88): patches, notes and the performance
// controls of the PLAY screen, all sent as engine events or patch hand-overs
// from the UI thread (the engine's single producer). The platform owns the
// engine and runs Engine::process() on its audio thread.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/engine.h"
#include "core/mod_edit.h"
#include "core/patch.h"
#include "core/prepared_patch.h"
#include "core/random_patch.h"
#include "file_util.h"
#include "patch_meta.h"
#include "settings.h"
#include "perform/perform_types.h"
#include "perform/key_chord.h"
#include "perform/looper.h"
#include "perform/tape_stop.h"

namespace og::ui {

// v0.99.29 (S1): who asks for a save (a screen, the Web server). When it is
// gone before the save ends, its `done` is not called any more.
class SaveOwner {
 public:
  SaveOwner() = default;
  SaveOwner(const SaveOwner&) = delete;
  SaveOwner& operator=(const SaveOwner&) = delete;
  std::weak_ptr<const int> token() const { return alive_; }

 private:
  std::shared_ptr<const int> alive_ = std::make_shared<const int>(0);
};

class Synth {
 public:
  explicit Synth(og::Engine& engine);
  ~Synth();
  Synth(const Synth&) = delete;
  Synth& operator=(const Synth&) = delete;

  og::Engine& engine() { return e_; }

  // Patches: the *.json files of `dir`, sorted by name (factory patches
  // carry a number, SPEC 16). Resources ("Samples/x.wav") are read relative to
  // `resourceDir`, or to `dir` when it is empty.
  int scanPatches(const std::string& dir, const std::string& resourceDir = "");
  // v0.91.1: a data folder laid out like the device's ORIGENESIS/: the patches
  // of `root`/Patches, the resources relative to `root` (SPEC 16).
  // v0.99.8: the app's data folder: its patches read only its material folders.
  int scanData(const std::string& root) {
    confined_ = true;
    return scanPatches(root + "/Patches", root);
  }
  bool confined() const { return confined_; }
  int patchCount() const { return static_cast<int>(files_.size()); }
  int patchIndex() const { return index_; }
  // Loads patch `i` (wrapping); false with `error` when the file cannot be
  // read. Missing samples / images still load (they stay silent); the
  // message is in `error` and the return value is true.
  // `keepHistory` (v0.99.29): it is the patch already loaded, read again from
  // its file; else the random patches' undo ends here.
  bool selectPatch(int i, std::string* error = nullptr, bool keepHistory = false);

  // v0.99.29 (S1): saving a file from a screen or a UI command of the Web.
  // `work` runs on the disk thread and must bring only what it was given (by
  // value) to the disk, in the order of og::commitFile(); true: done, else
  // `error` says why, for the log (it is written there; the screens say
  // failedText()). `done` runs on this thread, from pollLoad(), once `work`
  // is over: only then is anything said to be saved. Meanwhile saving() is
  // true and whatever would get in the way is refused (patches are loaded,
  // saved, deleted, renamed, made by RAND or brought back only after it).
  // Without background edits (tools, tests) both run at once. False: another
  // save is running, nothing was started.
  using SaveWork = std::function<bool(std::string& error)>;
  using SaveDone = std::function<void(bool ok, const std::string& error)>;
  bool startSave(SaveWork work, SaveDone done, const SaveOwner* owner = nullptr);
  // The same for a screen that may have no synth (both parts at once then).
  static bool startSaveOn(Synth* s, const SaveWork& work, const SaveDone& done, const SaveOwner* owner) {
    if (s) return s->startSave(work, done, owner);
    og::clearWriteFault();
    std::string err;
    const bool ok = work(err);
    if (done) done(ok, err);
    return true;
  }
  bool saving() const;
  double savingMs() const;      // how long it has been running
  bool savingHere() const { return save_ != nullptr; }  // a save of this device (not of an HTTP thread)
  // For a key that would get in the way: true (and the App says so) while
  // something is being saved.
  bool refuseWhileSaving();
  uint32_t savesRefused() const { return savesRefused_; }
  // Waits for the save running and tells who asked for it (the program's end, tests).
  void finishSave();
  // How a save went, for the App to show on whatever tab is open by then.
  struct SaveNote {
    std::string text;
    bool ok = true;
  };
  void noteSave(bool ok, const std::string& text) { saveNotes_.push_back({text, ok}); }
  bool takeSaveNote(SaveNote& n) {
    if (saveNotes_.empty()) return false;
    n = std::move(saveNotes_.front());
    saveNotes_.erase(saveNotes_.begin());
    return true;
  }
  // v0.96.6: the same from the screens (9 / 0, the PATCH list): the file is
  // read at once (false: it cannot be read); its samples are prepared on a
  // worker thread (seconds for long tapes) while the old patch plays on and
  // the screen keeps running. pollLoad() (once per UI frame) hands it over:
  // true when the patch changed, with the first resource warning.
  // v0.97.1.4: `morphMs` > 0 hands it over as a patch morph (SPEC 19 #101).
  bool requestPatch(int i, std::string* error = nullptr, float morphMs = 0.0f);
  bool pollLoad(std::string* warning = nullptr);
  bool loading() const { return patchLoadReqId_ != 0; }
  // v0.98.8.5: an edit (new tapes, a sample, a table) is being prepared on
  // the worker and has taken longer than `ms` (the screens say so).
  bool preparingSlowly(double ms = 400.0) const;
  // Waits for the loads asked for (tests, tools); the first resource warning.
  std::string waitLoad();
  // The patch the next 9 / 0 steps from: the one being loaded, else the current.
  int pendingIndex() const;
  void useInitPatch();
  // v0.99.27: load an unlisted in-memory patch (easter egg) without touching the library.
  bool loadTransientPatch(const og::Patch& p, const og::PatchMeta& meta);  // false: a save is running
  // v0.99.28: random patch generation, single-channel randomizer, and 8-step undo history.
  static constexpr int kRandomHistoryMax = 8;
  // While a file is being saved (v0.99.29, S1) none of the three does anything:
  // activeChannels 0, ok false, false.
  og::RandomPatchResult generateRandomPatch(uint32_t seed = 0);
  og::RandomChannelResult randomizeChannel(int channel, bool keepMode, uint32_t seed = 0);
  bool undoRandomPatch();
  // v0.99.29 (R1): a patch file was written again: what undo would bring back
  // for it is no longer what is in the file (edited), or gets its new name
  // and meta (`meta`).
  void patchFileChanged(const std::string& file, const og::PatchMeta* meta = nullptr, const std::string& name = "");
  int randomHistoryCount() const { return static_cast<int>(randomHistory_.size()); }
  // v0.99.29: undo would lose something: the patch was edited after the last
  // RANDOM and those edits are not in a file. Else it needs no question.
  bool undoRandomLosesEdits() const { return !randomHistory_.empty() && edited_ && editedSinceRandom_; }
  // v0.99.34: the pattern goes into the slot and PATTERN to STEP (else the
  // preset would not be heard; the arpeggiator stays ON or OFF). True when
  // PATTERN was another one.
  bool loadStepPreset(int index);
  void randomizeStep(uint32_t seed);  // v0.99.30: STEP > RAND
  // v0.99.30 (R14): the slot holds a pattern somebody made: a preset or RAND
  // writes over it only when asked (nothing in it, a preset as it is: at once).
  // `forRandom`: neither is what RAND itself made just before (it cannot be
  // made again, so a preset does ask).
  bool stepPatternIsOwn(bool forRandom = false) const;
  const og::Patch& patch() const { return patch_; }
  const std::string& patchName() const { return name_; }
  // v0.93 (UI_SPEC 12.2): edited since it was loaded (the * after the name).
  // Until saving exists (v0.95) a patch change clears it.
  bool edited() const { return edited_; }
  // v0.99.1: monotonically increases on every patch load, init, save, or edit
  // so WebServer can detect device/Web patch changes cheaply.
  uint64_t patchRevision() const { return patchRev_; }

  // Notes from the built-in keyboard (engine keys: they go through the ARP,
  // the keyboard transpose and LATCH like MIDI keys).
  // v0.96.8: keyMs = when the key went down (the UI clock; < 0 unknown), for
  // the VOICE lyrics' chords (Event::keyTime).
  // v0.98.4: `source` (og::kNoteFromKeys / kNoteFromMidi): the keys come with
  // the scale lock applied and `transpose` (V / B) in the note; MIDI in goes
  // through the patch's scale lock and chord mode with APPLY TO MIDI IN only.
  void noteOn(int note, float velocity, double keyMs = -1.0, uint8_t source = og::kNoteFromKeys, int transpose = 0);
  // v0.96.8: the chord window of the lyrics (ms, 0 .. 150; settings.json).
  void setChordWindow(float ms);
  float chordWindow() const { return perform_.chordWindowMs; }
  void noteOff(int note);
  void allSoundOff();  // panic (DEL)

  // Performance controls (device settings, never stored in the patch).
  void setSustain(bool down);       // Space: while pressed
  void setHold(bool on);            // HOLD soft key (toggle, SPEC 19 #69)
  void setLatch(bool on, bool persist = true);  // LATCH soft key (also the ARP latch)
  void setArp(bool on, bool persist = true);
  void setGlitchHeld(bool on);      // GLITCH soft key
  void setBend(float v);            // -1 .. 1 (Z / X)
  void setPortamento(bool on, bool persist = true);  // C
  void setMute(int channel, bool muted);
  void setFxBypass(int fx, bool bypassed);  // FxType index (fn + 1 .. 7)
  void setTempo(double bpm, bool persist = true);

  bool hold() const { return hold_; }
  bool latch() const { return arp_.latch; }
  bool arp() const { return arp_.on; }
  bool glitchHeld() const { return glitchHeld_; }
  bool portamento() const { return perform_.portaMode != og::PortaMode::Off; }
  og::PortaMode portaMode() const { return perform_.portaMode; }
  bool muted(int c) const { return muted_[static_cast<size_t>(c)]; }
  bool fxBypassed(int fx) const { return bypass_[static_cast<size_t>(fx)]; }
  double tempo() const { return tempo_; }
  const og::ArpSettings& arpSettings() const { return arp_; }
  // v0.98.4: scale lock and chord mode (PERF > KEY, the patch's perf.key).
  const og::KeySettings& keySettings() const { return patch_.key; }
  // An edit of the patch (`*`) unless `edit` is false (a start option).
  void setKeySettings(const og::KeySettings& k, bool edit = true);
  // SET > KEYBOARD APPLY TO MIDI IN (settings.json perform.key_midi_in).
  void setKeyMidiIn(bool on);
  bool keyMidiIn() const { return perform_.keyMidiIn; }
  // The STEP pattern the engine plays (the engine default until PERF, v0.93).
  const og::StepPattern& stepPattern() const { return step_; }
  // For tests / tools: the ARP pattern (PERF, v0.93, gets the full screen).
  void setArpPattern(og::ArpPattern p) {
    arp_.pattern = p;
    e_.setArpSettings(arp_);
  }

  // Frees patches the audio thread retired (call once per UI frame).
  void collect() { e_.collectGarbage(); }

  // Editing (v0.89). Numbers, choices and switches go to the sounding patch
  // as events (no fade, UI_SPEC 7); a table / envelope reference, a mode or
  // a channel switched on / off hands the whole patch over (with the short
  // patch-change fade). After an edit the voice count is estimated again
  // and sent (EventType::VoiceLimit).
  float param(int channel, int index) const;
  void setParam(int channel, int index, float value);
  // OFF (enabled = false) or a mode. Each channel keeps the settings of each
  // mode while the program runs (UI_SPEC 7.2): switching back restores them.
  // (Choosing GRAND brings the piano's amp, leaving it the amp from before: swapPianoAmp().)
  void setChannelMode(int channel, bool enabled, og::SynthMode mode);
  int voiceCount() const { return voices_; }
  // The voices in use as the screens show them: not those only giving way to a new note (GRAND: 45 ms).
  int shownVoices() const { return std::min(e_.activeVoices(), voices_); }
  // v0.98.2: the most voices this patch could have for its weight (the
  // estimate before the patch's own VOICES), for the CH screens.
  int maxVoices() const { return fit_; }

  // Slots and AMP (v0.91, UI_SPEC 7.5 / 7.6). A slot parameter goes to the
  // sounding patch as an event (a wave / envelope reference hands the patch
  // over); the slot type and SWAP hand the patch over. Each slot keeps the
  // settings of each type while the program runs, like the modes.
  void setSlotType(int channel, int slot, og::ProcType type);
  void setSlotParam(int channel, int slot, int index, float value);
  // v0.99.7: the Image Filter CURVE (made valid first); the sounding notes
  // go on (only the changed points reach the engine, no hand-over).
  void setSlotCurve(int channel, int slot, const og::SlotCurve& curve);
  void swapSlots(int channel);
  // v0.99.24: copy one channel layer (including its MOD matrix routes) to another channel.
  og::ChannelCopyResult copyChannel(int srcChannel, int dstChannel);
  // core/amp_params.h; the master ADSR is the whole patch's.
  void setAmpParam(int channel, int index, float value);
  // v0.99.13: per-channel key / velocity split and fixed pitch (EventType::ChanSplitSet).
  void setSplitParam(int channel, int index, float value);
  // v0.99.1.2: patch common settings (VOICES, MONO MODE, PATCH GAIN).
  void setPatchVoices(int voices);
  void setPatchMonoMode(og::MonoMode mode);
  void setPatchGainDb(float db);

  // MOD (v0.92, UI_SPEC 8; core/mod_edit.h). A point's field, an LFO's
  // field and a matrix amount go to the sounding patch as events; a new
  // envelope (points added or removed, sustain, loop, unit, a template) and
  // a matrix slot's source / destination / via hand the patch over.
  void setEnvField(int envId, int point, og::EnvField field, float value);
  void setEnvelope(int envId, const og::EnvelopeDef& env);
  void setLfoField(int lfo, og::LfoField field, float value);
  void setMatrixSlot(int slot, const og::ModSlot& m);
  // v0.93: a Sampler / Tape zone (patch.samples[i]); handed over (the zones
  // are prepared with the patch).
  void setSampleSlot(int i, const og::SampleSlot& s);
  // v0.98.8 (SMP > FILES NAME): a material file renamed: the playing patch's
  // sources that refer to `from` now refer to `to` (handed over; the edit
  // mark stays as it was, the file of a saved patch was rewritten too).
  void renameSource(const std::string& from, const std::string& to);
  // v0.99.8 (SMP > MISSING, the Web editor's MISSING): the files the
  // patch's sources name that cannot be read (gone, moved, or refused as
  // outside the material folders), by order of the sources.
  std::vector<std::string> missingFiles() const;
  // A material file `rel` that the patch could read.
  bool materialExists(const std::string& rel) const;
  // v0.99.9: a Sampler channel given the file `rel` takes the file's own
  // loop (an AIFF's sustain loop): PLAY MODE loop / pingpong and LOOP START /
  // END at the file's markers. False (nothing changed) when the file has no
  // loop, the channel is not a Sampler, or its group has other zones (the
  // loop range is one for all of them).
  bool applyFileLoop(int channel, const std::string& rel);
  // Each pair's file replaced in every source of the patch (one hand-over;
  // the patch is edited: SAVE keeps it). The pairs that changed a source.
  int relinkSources(const std::vector<std::pair<std::string, std::string>>& pairs);
  // After `from` was found at `to`: the other missing files of from's folder
  // that are in to's folder under the same names (from, to).
  std::vector<std::pair<std::string, std::string>> sameFolderMoves(const std::string& from, const std::string& to) const;
  // v0.98.8.1 (the picker, SPEC 19 #125): several sample slots and the
  // channel parameters that go with them in one hand-over (a Granular's
  // SAMPLE, a WT's TABLE); a table slot.
  void setSampleSlots(const std::vector<std::pair<int, og::SampleSlot>>& slots,
                      const std::vector<std::pair<int, std::pair<int, float>>>& params = {});
  void setTableSlot(int i, const og::TableSlot& t, int channel = -1, int tableParam = -1, float value = 0.0f);
  // v0.98.8.3: a sample group's name (the tape set in it). The patch is
  // edited (`*`) but not handed over: the engine never reads the names.
  void setGroupName(int group, const std::string& name);

  // v0.94: PERF and FX (UI_SPEC 9, 10). ARP, STEP and GLITCH are device
  // settings (never in the patch): with a settings folder (the data folder,
  // og_sim) they are saved at once to settings.json, the STEP pattern to its
  // slot file (Patterns/<n>.json, SPEC 19 #78). Without one nothing is written.
  void setSettingsDir(const std::string& dir);  // loads settings.json and the slot
  const std::string& settingsDir() const { return settingsDir_; }
  // v0.99.29 (S1): with background edits (the app) a change of the settings or
  // of the STEP pattern is written a second after the last one (3 s after the
  // first at the latest) by the disk thread, never by the caller; pollLoad()
  // looks after it. flushSaves() writes what waits now and comes back when it
  // is on the disk (the program's end, before a reset).
  void flushSaves();
  // The same without waiting (before a reset, whose own thread waits).
  void holdSaves();
  // The settings file was replaced by a reset: what waited is not written over it.
  void settingsReplaced();
  void resumeSaves();  // a factory reset that failed: the settings are saved again
  // v0.99.29 (S3): settings.json is there but could be neither read nor backed
  // up: this run has the defaults and does not write over it. Empty: all well.
  const std::string& settingsProtected() const { return settingsProtected_; }
  // v0.98.13: read-only factory seed folder and platform buffer defaults
  // (e.g. 128 x 3 on Cardputer Zero), plus reset / startup recovery helpers.
  void setFactoryDir(const std::string& dir) { factoryDir_ = dir; }
  const std::string& factoryDir() const { return factoryDir_; }
  void setPlatformDefaults(int buffer, int periods) {
    defaultBuffer_ = buffer;
    defaultPeriods_ = periods;
  }
  int defaultBuffer() const { return defaultBuffer_; }
  int defaultPeriods() const { return defaultPeriods_; }
  const std::string& corruptSettingsBackup() const { return corruptSettingsBackup_; }
  uint32_t settingsRevision() const { return settingsRev_; }
  void applySettingsSnapshot(const og::Settings& s, bool loadPattern = true);
  void stopForFactoryReset();
  void reloadAfterFactoryReset(const og::Settings& s);
  const og::GlitchSettings& glitchSettings() const { return glitch_; }
  void setArpField(og::ArpParamId id, float value, bool persist = true);
  void setGlitchField(og::GlitchParamId id, float value, bool persist = true);
  // v0.98.5: Tape Stop (PERF > TAPE, fn+T), a device setting.
  const og::TapeStopSettings& tapeStopSettings() const { return tapeStop_; }
  void setTapeStopSettings(const og::TapeStopSettings& s, bool persist = true);
  // fn+T: true = stop, false = start (the key's HOLD / TOGGLE is the caller's).
  void setTapeHeld(bool on);
  // v0.98.7 (PERF > TAPE TILT): how much the tilt slows the tape, 0 .. 1 (sent when it changes).
  void setTapeTilt(float amount);
  bool tapeHeld() const { return tapeHeld_; }
  // What the screens show of it: idle, stopping, stopped or starting, and the speed.
  struct TapeView {
    enum Phase : uint8_t { Idle = 0, Stopping, Stopped, Starting, Tilt } phase = Idle;  // v0.98.7: Tilt (PERF > TAPE TILT)
    float speed = 1.0f;
    float progress = 0.0f;  // 0 .. 1 through the stop or the start
  };
  TapeView tapeView() const;  // from the engine (og_uishot: the one given)
  void setTapeViewForShot(const TapeView& v) {  // og_uishot: --tape
    tapeShot_ = true;
    tapeShotView_ = v;
  }
  // v0.99.30: `send` false: several values at once; sendStepPattern() then
  // brings them all to the sound.
  void setStepField(int step, og::ArpStepField field, float value, bool persist = true, bool send = true);
  void sendStepPattern() { e_.setStepPattern(step_); }
  // v0.99.1: flush deferred PERF settings/pattern persistence after Web drag.
  void flushPerfSettings(bool includePattern = false);
  // v0.98.9: the phrase looper (PERF > LOOP, fn+Q / W / E).
  const og::LooperSettings& looperSettings() const { return looper_; }
  void setLooperSettings(const og::LooperSettings& s, bool persist = true);
  void ensureLooper() { e_.ensureLooper(); }
  void looperCommand(og::LooperCommand cmd, std::string* reducedNotice = nullptr);
  og::LooperView looperView() const { return e_.looperView(); }
  void looperWave(std::array<uint8_t, og::kLooperWaveCols>& out) const { e_.looperWave(out); }
  void markLoopSaved(uint32_t serial) { savedLoopSerial_ = serial; }
  bool loopUnsaved() const;
  // v0.98.9.1 (review G5): when a BARS take has started with fewer bars than
  // LENGTH (the tempo fell while it waited), LENGTH follows and `notice` says so.
  bool takeLooperReduced(std::string& notice);
  void setStepPattern(const og::StepPattern& p);  // RAND / CLEAR
  int patternSlot() const { return patternSlot_; }
  void loadPatternSlot(int slot);                 // 0..7 (missing file: the default pattern)
  // The master FX: a parameter of the playing patch (EventType::FxSet, no
  // fade); DRY: while on, every FX but the limiter is bypassed.
  void setFxParam(int unit, int index, float value);
  void setDry(bool on);
  bool dry() const { return dry_; }

  // PATCH (v0.95, UI_SPEC 12). The patches of the folder with their meta
  // and facts (same order as patchIndex()).
  struct PatchEntry {
    std::string file;  // path
    std::string name;
    og::PatchMeta meta;
    og::PatchFacts facts;
    long long mtime = 0;  // file time (seconds), "newest first"
    // v0.99.30: the file when it was read, to know whether to read it again.
    struct Stamp {
      std::filesystem::file_time_type time{};
      uintmax_t size = 0;
      bool known = false;
      bool operator==(const Stamp& o) const { return known && o.known && time == o.time && size == o.size; }
    } stamp;
  };
  const std::vector<PatchEntry>& library() const { return library_; }
  const std::string& patchFolder() const { return patchFolder_; }
  const std::string& resourceDir() const { return dir_; }
  // The loaded patch's file ("" for INIT) and meta.
  std::string patchFile() const;
  const og::PatchMeta& meta() const { return meta_; }
  // ★ (settings.json: the meta ids, "file:<name>" without one).
  bool favorite(int i) const;
  // v0.97.1.3: a patch's lasting key (the same as ★ uses), and the patch of
  // the folder with that key (-1: not there any more).
  std::string patchKey(int i) const { return favoriteKey(i); }
  int findPatch(const std::string& key) const;
  int findPatchFile(const std::string& path) const;  // the patch in that file, -1 none
  void setFavorite(int i, bool on);
  const std::string& author() const { return author_; }
  void setAuthor(const std::string& a);
  // Saves the playing patch (with its edits). `overwrite`: into the loaded
  // file (never a factory patch). `exists` is set and nothing is written
  // when a new file would replace another one, unless `replace`.
  struct SaveRequest {
    std::string name, category, author;
    std::vector<std::string> tags;
    bool overwrite = false;
    int favorite = 0;  // 0 keep, 1 on, 2 off
  };
  std::string saveTarget(const SaveRequest& r) const;  // the file it goes to
  bool savePatch(const SaveRequest& r, bool replace, std::string* error, bool* exists);
  // v0.99.29 (S1): the same from the screens and the Web, through startSave():
  // the patch as it is now goes to its file; `done` hears how it went. What is
  // edited meanwhile stays unsaved (the *). A failure leaves the file, the *
  // and the loaded patch as they were. `unique`: a name taken becomes
  // "<name>_2.json" ... instead of `exists`. False: not started (`exists`, or
  // another save is running: neither set).
  bool startSavePatch(const SaveRequest& r, bool replace, bool unique, SaveDone done, const SaveOwner* owner,
                      bool* exists = nullptr);
  // v0.98.11 (PATCH > LIST > MENU): create a fresh INIT patch (unsaved, not on
  // disk until SAVE), duplicate patch `i` without loading it, or delete user
  // patch `i` (moved to Trash/Patches/, thumbnail & ★ removed; if loaded, keeps
  // playing with `*`).
  bool newPatch();  // false: a save is running
  bool duplicatePatch(int i, int* newIndex = nullptr, std::string* newName = nullptr, std::string* error = nullptr);
  using DuplicateDone = std::function<void(bool ok, int newIndex, const std::string& newName, const std::string& error)>;
  bool startDuplicatePatch(int i, DuplicateDone done, const SaveOwner* owner);
  // v0.99.29: the name and the meta of patch file `file` were written (the
  // Web's INFO): the loaded patch follows without being prepared again.
  void patchMetaWritten(const std::string& file, const og::PatchMeta& meta, const std::string& name);
  bool deletePatch(int i, bool* isFactory = nullptr, std::string* error = nullptr);
  // Rescans the patch folder while preserving current/queued/loading indices.
  // v0.99.30 (S10): reads only the files that changed (their time or size) and
  // those of `written`, which the caller has just written.
  void rescanLibrary(const std::vector<std::string>& written = {});
  // SPACE on the list: patch `i` sounds while held, then the playing patch
  // (with its edits) comes back (UI_SPEC 12.1). v0.99.0.2: prepared off the
  // UI thread on the single background load worker.
  enum class AuditionState : uint8_t { Idle = 0, Loading, Playing };
  void auditionPatch(int i);
  void endAudition();
  // Cancels any in-flight audition load and silences a sounding audition note
  // without restoring the main patch yet (used while moving between rows with
  // SPACE held before a debounced switch starts).
  void pauseAuditionForSwitch();
  bool auditioning() const { return auditionState_ != AuditionState::Idle; }
  AuditionState auditionState() const { return auditionState_; }
  bool auditionLoading() const { return auditionState_ == AuditionState::Loading; }
  bool auditionPlaying() const { return auditionState_ == AuditionState::Playing; }
  int auditionTargetIndex() const { return auditionTarget_; }
  // Increments whenever an async audition fails to load; both device UI and
  // WebServer compare against their own last-seen sequence.
  uint32_t auditionErrorSeq() const { return auditionErrorSeq_; }
  const std::string& auditionError() const { return auditionError_; }
  // Keeps the background load worker at SCHED_OTHER and off `cpu` (default 3
  // on Linux, the audio thread's core on Cardputer Zero; < 0 disables affinity).
  void setWorkerAvoidCpu(int cpu) { workerAvoidCpu_ = cpu; }
  const std::string& language() const { return language_; }
  // v0.95.1 WAVES (UI_SPEC 12.4): a user wave's source ("builtin:saw",
  // "Samples/x.wav", "image:2?row=63", "" = empty), handed over (a short
  // fade); where the patch uses wave `i` ("A OSC1", "A OP2", "LFO 2", ...);
  // SPACE: wave `i` alone on a plain VA voice while held.
  void setWaveSlot(int i, const std::string& source, bool forceReload = false);
  // v0.99.2: swaps a pre-built MipWave directly in RAM without touching disk
  // (used during Web WAVES live pen/harmonics dragging; disk write happens on release/commit).
  void setWaveSlotMemory(int i, const std::string& source, std::shared_ptr<og::MipWave> wave);
  std::vector<std::string> waveUses(int i) const;
  void auditionWave(int i);
  // v0.97 IMG (UI_SPEC 11): an image slot's file and develop settings,
  // handed over at once (an empty source clears the slot).
  void setImageSlot(int i, const og::ImageSlot& s);
  // v0.97: develop settings changed while the sound plays. The patch is
  // prepared again on a worker thread (the old one plays on) and handed over
  // by pollLoad(); when anything was edited meanwhile it is prepared again
  // from the newest patch, so a quick run of changes reaches the sound when
  // the keys rest.
  void setImageDevelop(int i, const og::DevelopSettings& d);
  // A develop hand-over still being prepared (tests).
  bool developPending() const { return editReqId_ != 0; }
  // v0.99.4 Web PAINT: an image slot painted in memory. `source` is the
  // undeveloped grid (what is painted), `developed` the grid made from it
  // with `devFor` (the same object when `devFor` changes nothing), `fileSize`
  // the width / height the saved file will have. Handed to the engine
  // lock-free at once (no fade, no file); the next preparation of the patch
  // takes these grids over (ResourceReuse), so saving the file later
  // (commitImageSlot) needs no decoding and sounds the same.
  void setImageSlotMemory(int i, std::shared_ptr<const og::ImageGrid> source,
                          std::shared_ptr<const og::ImageGrid> developed, const og::DevelopSettings& devFor,
                          std::pair<int, int> fileSize);
  // v0.99.4: the painted image was written to `source` (relative to the data
  // folder): the slot now names that file (its develop settings stay).
  // v0.99.6: the painted grid sounding already, nothing is prepared again (the
  // notes go on); only when something is made from the slot.
  void commitImageSlot(int i, const std::string& source);
  // v0.99.6: a user wave, a table or an Image Synth sample is made from image slot i.
  bool imageSlotFeedsOthers(int i) const;
  // v0.99.4: counts changes of an image slot's pixels (a file chosen, a paint
  // in memory, a commit); screens that keep a copy compare it.
  uint64_t imagePixelsRevision(int i) const {
    return i >= 0 && i < og::kNumImageSlots ? imagePixelsRev_[static_cast<size_t>(i)] : 0;
  }
  // v0.99.4: the grid image slot `i` sounds with now (a live paint first,
  // else the playing patch's); `undeveloped`: before its develop settings.
  std::shared_ptr<const og::ImageGrid> slotImage(int i, bool undeveloped) const;
  // The file size of image slot `i` ({0, 0}: none).
  std::pair<int, int> slotImageFileSize(int i) const;
  // v0.97.1 SET (UI_SPEC 14): the device settings of the SET pages, saved to
  // settings.json as they change.
  const og::DeviceSettings& device() const { return device_; }
  // v0.98.11.9: the headset's microphone is the one in use (the platform
  // says; MIC GAIN shows and changes that microphone's gain).
  void setMicHeadset(bool h) { micHeadset_ = h; }
  bool micHeadset() const { return micHeadset_; }
  int micGainDb() const { return device_.micGain(micHeadset_); }
  void stepMicGain(int db) {
    og::DeviceSettings d = device_;
    d.micGain(micHeadset_) = std::clamp(d.micGain(micHeadset_) + db, 0, 42);
    setDevice(d);
  }
  void setDevice(const og::DeviceSettings& d);
  void setLanguageCode(const std::string& code);  // LANGUAGE (saved)
  float bendRange() const { return perform_.bendRange; }
  void setBendRange(float semitones);  // 0 .. 24
  float portaTime() const { return perform_.portaTimeMs; }
  void setPortaTime(float ms);         // 0 .. 2000
  bool clockIn() const { return arp_.clockSync; }  // PERF > ARP CLK SYNC (v0.98.6.1: SET picks the clock's port)
  void setClockIn(bool on);            // MIDI clock in: the ARP follows it
  // MIDI in (from the platform, on this thread). Notes go through the same
  // path as the built-in keys; CCs reach the matrix (MIDI CC sources).
  void midiControl(int cc, int value);  // 0..127
  void midiPitchBend(float v);          // -1 .. 1
  void midiAftertouch(float v);         // 0 .. 1
  void midiRealtime(uint8_t status);    // 0xF8 clock, 0xFA start, 0xFB continue, 0xFC stop
  void panic();
  // MIDI Learn: a CC's value (0..1 over the destination's range) set like an
  // edit (the patch is marked edited); false when the patch has nothing there.
  bool setByDest(og::ModDest d, float norm);
  // The value a destination has now, 0..1 over its range (-1: none).
  float destValue(og::ModDest d) const;
  // The destination of the value last changed on the edit screens (LEARN's
  // first guess); None before any.
  og::ModDest lastDest() const { return lastDest_; }
  // v0.98.7: the matrix destination of a value of `p` (None: not one): a
  // mode parameter, a slot parameter, an AMP parameter (LEVEL, PAN,
  // TRANSPOSE, FINE) of channel 0..2.
  static og::ModDest modeParamDest(const og::Patch& p, int channel, int index);
  static og::ModDest slotParamDest(const og::Patch& p, int channel, int slot, int index);
  static og::ModDest ampParamDest(int channel, int index);
  void setFreeze(int channel, bool on);  // FREEZE of the VOCODER or GRANULAR (nothing in another mode)
  // v0.95.1 CARD: a card's patch becomes the playing one, unsaved (`*`).
  // False: a save is running (v0.99.29).
  bool setPatchFromCard(const og::Patch& p, const og::PatchMeta& meta, std::vector<std::string>* warnings = nullptr);
  // v0.98.11.6 (UI_SPEC 5.5): the patch kept for recovery becomes the playing
  // one, unsaved (`*`). SAVE goes into `sourceFile` (a file name of the
  // folder) when it is still there and not a factory patch; else (also for
  // `factory`) the patch is a new one and SAVE asks for a name. Returns
  // whether it is tied to its file.
  bool setPatchRecovered(const og::Patch& p, const og::PatchMeta& meta, const std::string& sourceFile, bool factory);

  // v0.90: the samples, tables and pictures of the patch last handed over
  // (for the CH screens to draw); nullptr before the first.
  const og::PatchResources* resources() const;
  // v0.99.9.1: changes whenever resources() may give other material (a patch
  // handed over, a live wave or picture). resources() always returns the same
  // address, so watch this, never that address, to notice a change.
  uint64_t resourcesRevision() const;
  // v0.98.3.1: a picture of the data folder through the shared cache (IMG:
  // no second decoding of a file the patch already uses); null on failure.
  std::shared_ptr<const og::ImageData> loadImage(const std::string& source, std::string* error = nullptr) const;
  // v0.98.3.1: the grid the patch last handed over made from that file
  // (undeveloped: before its develop settings), and the file's size; null /
  // {0, 0} if the patch does not use it.
  std::shared_ptr<const og::ImageGrid> preparedImage(const std::string& source, bool undeveloped) const;
  std::pair<int, int> preparedImageSize(const std::string& source) const;
  // v0.98.3.1: edits that prepare the patch again (an envelope, a mode, a
  // slot, a picture ...) do it on a worker thread (the app); off (tools,
  // tests): on the calling thread at once. Either way the material that
  // does not change is taken over (ResourceReuse).
  void setBackgroundEdits(bool on) { backgroundEdits_ = on; }
  // v0.98.3.1: how long the patch preparations took (loads and edits; the
  // device prints it when the program ends). Any thread writes, the UI reads
  // after the job has been joined.
  struct PrepStats {
    int loads = 0, edits = 0;
    double loadMaxMs = 0.0, editMaxMs = 0.0, editSumMs = 0.0;
  };
  PrepStats prepStats() const { return prepStats_; }
  // Lyrics (UI_SPEC 7.3): new text (romaji), sung from the next note without
  // a fade; `errors` gets the parts that could not be read. The end mode
  // (loop / stop) the same way. RESET: the next note sings the first syllable.
  void setLyricsText(const std::string& text, std::vector<std::string>* errors = nullptr);
  void setLyricsLoop(bool loop);
  void lyricsReset();
  // The syllable sung by the last note (-1: none yet / after a reset).
  int lyricSyllable() const { return e_.stats().lyricSyllable; }

 private:
  void post(const og::Event& ev);
  void handOver();
  void updateVoiceLimit();

  og::Engine& e_;
  std::vector<std::string> files_;
  std::string dir_;  // where the resources are read from
  bool confined_ = false;  // v0.99.8: dir_ is the app's data folder: sources stay inside its material folders
  bool edited_ = false;
  int index_ = -1;
  og::Patch patch_;
  std::string name_;
  og::ArpSettings arp_;
  og::StepPattern step_;
  og::StepPattern lastRandomStep_;  // v0.99.30: what RAND made last
  bool hasRandomStep_ = false;
  og::GlitchSettings glitch_;  // v0.94
  og::TapeStopSettings tapeStop_;  // v0.98.5
  og::LooperSettings looper_;      // v0.98.9
  uint32_t savedLoopSerial_ = 0;
  bool loopRecSeen_ = false;  // v0.98.9.1: REC seen by takeLooperReduced()
  TapeView tapeShotView_;
  bool tapeHeld_ = false;  // v0.98.5: fn+T (the toggle's state)
  float tapeTilt_ = 0.0f;  // v0.98.7
  bool tapeShot_ = false;
  int patternSlot_ = 0;
  std::string settingsDir_;
  std::string factoryDir_;
  int defaultBuffer_ = 0, defaultPeriods_ = 0;
  std::string corruptSettingsBackup_;
  uint32_t settingsRev_ = 0;
  bool dry_ = false;
  std::array<bool, 8> dryKept_{};  // the bypass states before DRY
  void saveSettings();
  void savePattern();
  void writeSettings();
  void writePattern();
  void serviceSaves();  // v0.99.29 (S1), from pollLoad()
  using SaveClock = std::chrono::steady_clock;
  bool settingsDirty_ = false, patternDirty_ = false;
  bool savesHeld_ = false;  // a factory reset is replacing the files
  // v0.99.29 (S1): the save running for startSave().
  struct SaveJob {
    std::mutex mu;
    std::condition_variable cv;
    bool over = false, ok = false;
    std::string error;
    og::WriteFault fault = og::WriteFault::None;
    SaveDone done;
    bool owned = false;
    std::weak_ptr<const int> owner;
  };
  std::shared_ptr<SaveJob> save_;
  uint32_t savesRefused_ = 0;
  std::vector<SaveNote> saveNotes_;
  void serviceSave();  // from pollLoad()
  void queueSaves();   // what waits goes to the disk thread now
  bool patchSaved(const std::string& path, const SaveRequest& r, const og::PatchMeta& m, uint64_t serial);
  bool savePlan(const SaveRequest& r, bool replace, bool unique, std::string& path, og::PatchMeta& m,
                std::shared_ptr<og::Patch>& p, bool* exists) const;
  SaveClock::time_point dirtyFirst_{}, dirtyLast_{};
  bool deferSave(bool& dirty);  // true: written later
  std::string settingsProtected_;
  // v0.95
  std::vector<PatchEntry> library_;
  std::string patchFolder_;
  og::PatchMeta meta_;
  std::vector<std::string> favorites_;
  std::string language_ = "en", author_;
  AuditionState auditionState_ = AuditionState::Idle;
  int auditionTarget_ = -1;            // patch index, or 1000 + wave index
  bool auditionAudioSwapped_ = false;  // true while Engine holds an audition patch instead of patch_
  uint32_t auditionErrorSeq_ = 0;
  std::string auditionError_;
  std::string favoriteKey(int i) const;
  void readEntry(PatchEntry& e);
  void forgetPatchFile(const std::string& path);  // v0.99.30: read it again at the next scan
  og::PerformSettings perform_;
  og::DeviceSettings device_;               // v0.97.1
  bool micHeadset_ = false;                 // v0.98.11.9
  int midiOutBits_ = -1;                     // v0.98.6.1: the MidiOutSet last posted
  void postMidiOut();
  og::ModDest lastDest_ = og::ModDest::None;  // v0.97.1
  // Destination -> what it sets: kind 0 mode param, 1 slot param, 2 amp, 3 FX,
  // 4 LFO rate, 5 GLITCH probability; false if the patch has none.
  struct DestRef {
    int kind = -1, channel = 0, slot = 0, index = -1;
  };
  bool destRef(og::ModDest d, DestRef& r) const;
  bool hold_ = false, glitchHeld_ = false;
  std::array<bool, 3> muted_{};
  std::array<bool, 8> bypass_{};
  double tempo_ = 120.0;
  int voices_ = 0;  // last voice count sent / prepared
  int fit_ = og::config::kMaxVoices;  // v0.98.2: maxVoices()
  int estimate();  // sets fit_, returns the voice count
  const og::PreparedPatch* shown_ = nullptr;  // last handed over (resources for the screen)
  // v0.99.2: UI-thread-only view of live user-wave overrides (never mutates *shown_,
  // which is shared read-only with the audio thread). Cleared automatically when shown_ changes.
  mutable og::PatchResources uiRes_{};
  // v0.99.9.1: which hand-over these belong to, by its serial (shownSerial_),
  // not by the PreparedPatch address, which a later patch may be given again.
  uint64_t shownSerial_ = 0;  // +1 at each patch handed over (shown_ changed)
  // v0.99.30 (S6): the patch handed over last waits for room in the engine's
  // queue; the edits (editSerial_) it was made with.
  bool handWaiting_ = false;
  uint64_t handEdits_ = 0;
  void handedOver();
  void serviceHandOver();
  mutable uint64_t resourcesRev_ = 0;
  mutable uint64_t uiResFor_ = 0;
  uint64_t uiLiveWavesFor_ = 0;
  std::array<std::shared_ptr<og::MipWave>, og::config::kNumUserWaves> uiLiveWaves_{};
  void applyLiveWavesToReuse(og::ResourceReuse& reuse) const;
  // v0.99.4: image slots painted in memory (Web PAINT), for the patch shown
  // when they were painted (UI thread only).
  struct LiveImage {
    std::shared_ptr<const og::ImageGrid> source, developed;
    og::DevelopSettings devFor;
    std::pair<int, int> fileSize{0, 0};
  };
  uint64_t uiLiveImagesFor_ = 0;
  std::array<LiveImage, og::kNumImageSlots> uiLiveImages_{};
  std::array<uint64_t, og::kNumImageSlots> imagePixelsRev_{};
  const LiveImage* liveImage(int i) const;
  void applyLiveImagesToReuse(og::ResourceReuse& reuse) const;
  void dropLiveImage(int i);
  void startEditOrPrepare();  // a background edit job, or (tests, tools) a preparation at once
  bool backgroundEdits_ = false;               // v0.98.3.1
  PrepStats prepStats_;                        // v0.98.3.1 (counted when a job is taken / a hand-over is made)
  void countPrep(bool edit, double ms) {
    PrepStats& s = prepStats_;
    if (edit) {
      ++s.edits;
      s.editMaxMs = std::max(s.editMaxMs, ms);
      s.editSumMs += ms;
    } else {
      ++s.loads;
      s.loadMaxMs = std::max(s.loadMaxMs, ms);
    }
  }
  std::shared_ptr<og::ResourceReuse> reuseOfShown() const;
  // v0.99.0.2: single resident background worker for patch loads, edit
  // preparations, patch/wave auditions, and post-audition patch restores.
  // Guarantees at most one PreparedPatch is under construction at any time
  // (total in RAM <= 2: the sounding patch + the one being prepared).
  enum class WorkerKind : uint8_t { PatchLoad, Edit, AuditionPatch, AuditionWave, AuditionRestore };
  struct WorkerRequest {
    WorkerKind kind = WorkerKind::PatchLoad;
    uint64_t id = 0;
    int index = -1;
    og::Patch patch;
    og::PatchMeta meta;
    std::string name, dir;
    bool confined = false;  // v0.99.8: the app's data folder (FileResourceLoader)
    std::string filePath;  // non-empty for AuditionPatch (JSON read on worker)
    float morphMs = 0.0f;
    uint64_t editSerial = 0;
    std::shared_ptr<og::ResourceReuse> reuse;
  };
  struct WorkerResult {
    WorkerKind kind = WorkerKind::PatchLoad;
    uint64_t id = 0;
    int index = -1;
    og::Patch patch;
    og::PatchMeta meta;
    std::string name;
    float morphMs = 0.0f;
    uint64_t editSerial = 0;
    og::PreparedPatch* prepared = nullptr;
    bool ok = true;
    bool cancelled = false;
    std::string error;
    double prepMs = 0.0;
  };
  void ensureWorker();
  void stopWorker();
  void workerLoop();
  void submitWorker(std::unique_ptr<WorkerRequest> req, bool cancelRunning = true);
  void cancelWorker();
  void abortAuditionNoRestore();
  void recordAuditionError(const std::string& err);
  bool workerActive() const;

  int workerAvoidCpu_ = 3;
  mutable std::mutex workerMu_;
  std::condition_variable workerCv_;
  std::thread workerThread_;
  bool workerStop_ = false;
  bool workerBusy_ = false;
  std::atomic<bool> workerCancel_{false};
  std::unique_ptr<WorkerRequest> pendingReq_;
  std::unique_ptr<WorkerResult> readyRes_;

  uint64_t nextReqId_ = 0;
  uint64_t patchLoadReqId_ = 0;
  int patchLoadIndex_ = -1;
  uint64_t editReqId_ = 0;
  std::chrono::steady_clock::time_point editStarted_{};
  uint64_t auditionReqId_ = 0;
  uint64_t restoreReqId_ = 0;

  // v0.98.8.6: sample levels being made (serviceLevels(), from pollLoad()).
  std::future<void> levelJob_;
  void serviceLevels();
  std::unique_ptr<WorkerRequest> readPatchRequest(int i, std::string* error) const;
  std::string applyLoadedPatch(WorkerResult& res);
  void dropLoad();
  // v0.98.8.5: `reuse` (default: the playing patch's material) is what the
  // job need not load again.
  void startEditJob(std::shared_ptr<og::ResourceReuse> reuse = nullptr);
  void markEdited() {
    edited_ = true;
    editedSinceRandom_ = true;
    ++editSerial_;
    ++patchRev_;
  }
  uint64_t editSerial_ = 0;  // v0.97: counts the edits (a develop job made before one is stale)
  uint64_t patchRev_ = 1;    // v0.99.1: counts every patch state change (load / init / save / edit)
  void sendLyrics();
  void swapPianoAmp(int channel, bool in);
  // Settings of each mode per channel (UI_SPEC 7.2), while the program runs.
  struct ModeMemory {
    bool set = false;
    std::array<float, og::kMaxModeParams> params{};
  };
  std::array<std::array<ModeMemory, og::kSynthModeCount>, 3> modeMemory_{};
  // GRAND plays with an amp of its own (grand::pianoAmpEnv()): the envelope and the velocity
  // sensitivity of the other modes wait here while it is chosen, and its own while it is not.
  // Per patch: cleared where another patch comes in.
  struct AmpMemory {
    bool set = false;
    og::EnvelopeDef env{};
    float velSens = 0.0f;
    void keep(const og::AmpPatch& a) { set = true, env = a.env, velSens = a.velSens; }
    void give(og::AmpPatch& a) const { a.env = env, a.velSens = velSens; }
  };
  struct AmpMemories {
    AmpMemory piano, others;
  };
  std::array<AmpMemories, 3> ampMemory_{};
  struct SlotMemory {
    bool set = false;
    std::array<float, og::kMaxProcParams> params{};
  };
  std::array<std::array<std::array<SlotMemory, og::kProcTypeCount>, og::config::kNumProcSlots>, 3> slotMemory_{};
  // v0.99.28: history of up to 8 previous patches before randomizing (for "undo random").
  struct RandomSnapshot {
    og::Patch patch;
    og::PatchMeta meta;
    std::string name;
    std::string file;  // v0.99.29 (R1): the patch's file ("" none), not its number, which moves when patches come and go
    bool edited = false;
    bool editedSinceRandom = false;  // v0.99.29: undoRandomLosesEdits() before that RANDOM
  };
  bool editedSinceRandom_ = false;
  void pushRandomHistory();
  uint32_t nextRandomSeed(uint32_t requested);
  void applyPreparedPatchNow(const std::shared_ptr<og::ResourceReuse>& reuse);
  std::vector<RandomSnapshot> randomHistory_;
  int randomSerial_ = 0;
  uint32_t randomSeedState_ = 0;
};

// v0.99.29: what the screens say when a file could not be written: the sentence
// `id` ("Could not save{0}. ...") with the reason, og::writeFault() of this
// thread, when it is known ("" else). Never the program's own text or a path.
std::string failedText(const char* id);

// Short mode names of the screen (VA FM WT ADD ...); core/mode_order.h has their order.
const char* modeShortName(og::SynthMode m);
// Slot types as the screen shows them (UI_SPEC 7.5: OFF FILTER COMB FORMANT RING SHAPER IMG FLT).
const char* procShortName(og::ProcType t);
const char* arpPatternName(og::ArpPattern p);
const char* arpRateName(og::ArpRate r);
// "C4", "D#5" (C4 = 60).
std::string noteName(int note);

}  // namespace og::ui
