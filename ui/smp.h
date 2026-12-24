// The SMP tab (v0.98.8, UI_SPEC 11.5, SPEC 8): the material workshop.
// - The page column on the left (as SET): FILES, REC, EDIT, TABLE. ↑↓
//   choose a page, → or Enter go into it, ESC comes back.
// - FILES: the WAV files of Samples/, Tapes/ and Tables/ (FOLDER), their
//   length, mono / stereo and how many patches use them; the selected one's
//   waveform and patches. SPACE plays it (again: stops). NAME renames it
//   (the user patches that use it are rewritten), DEL deletes it (asks,
//   naming the patches); a factory patch's material cannot be renamed or
//   deleted.
// - REC: the microphone (MANUAL / THRESHOLD) or the output after the
//   limiter (RESAMPLE: MANUAL / NOTE / BARS) into Samples/ through
//   og::Recorder (the take is written to a file as it comes). The take
//   goes on whatever tab is shown (the header shows "● 4.1s"). When it is
//   done: SPACE / LISTEN, SAVE (as REC_001 / RES_001), DISCARD, NAME.
// - EDIT (v0.98.8.2) and TABLE (v0.98.8.4) say when they come.
#pragma once

#include <atomic>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "input/text_input.h"
#include "job.h"
#include "preview.h"
#include "material.h"
#include "material_lists.h"
#include "recorder.h"
#include "pitch.h"
#include "sample_edit.h"
#include "table_maker.h"
#include "synth.h"
#include "wav.h"
#include "widgets.h"

namespace og::ui {

// SMP > EDIT's SAVE: `<name>_eN.wav` next to `rel` (v0.98.8.6.1: in its own
// folder, Tapes/<folder>/ too), a name no file has in any letters' case.
std::string nextEditRel(const std::string& dataDir, const std::string& rel);

class SmpScreen {
 public:
  enum Page { Files, Rec, Edit, Table, Missing, kPages };  // v0.99.8: MISSING
  // The length limits of a take (SPEC 19 #124: the memory one take takes
  // when it is played or edited, about 11.5 MB as floats).
  static constexpr double kMicMaxSeconds = 60.0;
  static constexpr double kResampleMaxSeconds = 30.0;
  // v0.98.8.2: EDIT holds at most this many samples (all channels) of the
  // working sound and as many of a result: 60 s mono / 30 s stereo, about
  // 11.5 MB each, as a take (SPEC 19 #124).
  static constexpr size_t kEditMaxFloats = 60 * 48000;

  SmpScreen(Fonts& fonts, Synth* synth);
  ~SmpScreen();
  SmpScreen(const SmpScreen&) = delete;
  SmpScreen& operator=(const SmpScreen&) = delete;

  void handle(const KeyAction& a, double ms);
  void softKey(int index, const KeyAction& a, double ms);
  SoftKeys softKeys() const;
  void draw(Canvas& c, double ms);
  // Every frame on every tab (`shown`: the SMP tab is on the screen): the
  // take, the meters, the preview, the background jobs. True when the
  // screen needs drawing.
  bool update(double ms, bool shown);
  // v0.99.29 (S1): a take of fn+Shift+Q that waited for another file being
  // saved: its turn now. False: none waits. (Also at the program's end.)
  bool saveDueTake();
  bool textActive() const { return text_.active(); }
  // SPACE: the selected file / the take (again: stop).
  void space(double ms);
  // The microphone is wanted: REC with MIC on the screen, or a microphone
  // take running (the platform opens it; the device holds the speaker down
  // as for a microphone patch).
  bool micWanted() const;
  // "● 4.1s" while a take runs ("● WAIT" before it starts), else "".
  std::string headerRec() const;
  // From the app's header status: the volume / output and the microphone
  // (-1 none, 0 closed, 1 open).
  void setOutput(bool volumeShown, bool headphones, int mic) {
    volumeShown_ = volumeShown;
    headphones_ = headphones;
    mic_ = mic;
  }

  // v0.98.8.1: REC of the CH screens' picker: REC opens here, and after SAVE
  // takeReturn() gives the saved file once (the app goes back to the picker).
  void openRecForPicker();
  bool takeReturn(std::string& rel) {
    if (returnRel_.empty()) return false;
    rel = returnRel_;
    returnRel_.clear();
    return true;
  }

  // v0.98.8.2: EDIT a file of the data folder ("Samples/x.wav"); FILES'
  // EDIT key and the take's EDIT come here.
  void openEdit(const std::string& rel, double ms);
  // v0.98.9 (fn+Shift+Q): starts / stops a take from any screen and auto-saves it to Samples/.
  void shortcutRec(double ms);
  bool takeAutoToast(std::string& out);
  void markFilesDirty() { listDirty_ = true; useDirty_ = true; }
  void markMissingDirty() { mi_.dirty = true; }  // v0.99.8: a patch was loaded
  void openMissing();                            // v0.99.8: SMP > MISSING
  // v0.98.13: stops preview/recording/background scans and marks caches dirty
  // for factory reset, or refreshes REC controls after settings reset.
  void stopForFactoryReset();
  void reloadAfterReset();

  // Tests and tools.
  Page page() const { return page_; }
  const og::AudioData* editWork() const { return ed_.work.get(); }
  const std::vector<std::string>& editApplied() const { return ed_.applied; }
  const std::string& editFile() const { return ed_.rel; }
  bool editBusy() const { return editJob_.running(); }
  int64_t editStart() const { return ed_.s; }
  int64_t editEnd() const { return ed_.e; }
  const og::TableMakeResult& tableResult() const { return tb_.result; }  // v0.98.8.4
  bool tableBusy() const { return tableJob_.running() || trackJob_.running(); }
  bool takeShown() const { return takeView_; }
  bool inPage() const { return body_; }  // v0.99.34: else the page column has the keys
  bool asking() const { return confirmDelete_; }
  const og::Recorder* recorder() const { return recorder_.get(); }
  const std::vector<og::MaterialFile>& files() const { return files_; }
  const std::vector<std::string>& folders() const { return dirs_; }  // v0.99.8
  std::string folderShown() const { return lists_.sub(folder_); }
  int row() const { return fileRow_; }
  const std::vector<std::string>& missingShown() const { return mi_.files; }  // v0.99.8
  size_t missingOffered() const { return mi_.batch.size(); }
  bool missingSearching() const { return findJob_.running(); }
  int missingRow() const { return mi_.row; }
  const std::string& message() const { return message_; }
  bool usageReady() const { return useReady_; }
  // Waits for the background jobs (the usage scan, a file load).
  void waitJobs();

 private:
  template <class T>
  using Job = BackgroundJob<T>;
  struct Loaded {
    std::shared_ptr<og::WavData> data;
    std::vector<float> peaks;
  };

  // FILES
  void refreshFiles();  // v0.98.11.2: files_ from the lists held (no file read)
  void scanUse();
  const og::MaterialFile* selected() const;
  // v0.99.8: the rows: "up" (inside a folder), the folders, then files_.
  int firstFileRow() const { return (hasUp_ ? 1 : 0) + static_cast<int>(dirs_.size()); }
  int rowCount() const { return firstFileRow() + static_cast<int>(files_.size()); }
  const std::string* selectedDir() const;
  bool upSelected() const { return hasUp_ && fileRow_ == 0; }
  void enterFolder(const std::string& name);
  void goUp();
  void startDelete();
  void doDelete();
  void startRename();
  void finishRename();
  std::vector<std::string> usersOf(const std::string& rel) const;
  void drawFiles(Canvas& c, double ms);
  // MISSING (v0.99.8)
  void refreshMissing();
  void startFind();
  void fixMissing(const std::string& to);
  void applyBatch();
  void handleMissingKeys(const KeyAction& a, double ms);
  void missingSoftKey(int index, double ms);
  void drawMissing(Canvas& c, double ms);
  const og::MaterialFound* foundFor(const std::string& rel) const;
  // REC
  int recRows() const;
  void saveRec();  // v0.98.8.1: SOURCE, START, THRESHOLD, BARS to settings.json
  void changeRec(int dir, bool big);
  void startTake(double ms);
  void takeFinished();
  bool showTake(std::string* err);
  bool keepFailedTake();
  // v0.99.29 (S1): what a save has to say, here and (off the tab) by the App.
  void saveSaid(bool ok, const std::string& text, double holdMs = 2500.0);
  bool saveBusy() { return synth_ && synth_->refuseWhileSaving(); }
  void saveTake(bool thenEdit);
  void discardTake();
  void drawRec(Canvas& c, double ms);
  void drawTake(Canvas& c);
  void drawMeter(Canvas& c, const Rect& r, float db, float holdDb, bool threshold);
  // Preview
  void play(const std::shared_ptr<og::WavData>& d, const std::string& what);
  void stopPreview();
  bool playing(const std::string& what) const;
  // Common
  void drawColumn(Canvas& c);
  void drawRow(Canvas& c, int x0, int x1, int y, const std::string& label, const std::string& value, bool sel,
               bool dim = false, Color vc = 0);
  void drawWave(Canvas& c, const Rect& r, const std::vector<float>& peaks, Color col);
  void say(const std::string& m, double ms, double holdMs = 3000.0);
  std::string dataDir() const;
  std::string takePath() const;
  static std::vector<float> peaksOf(const og::WavData& d, int columns);

  Fonts& fonts_;
  Synth* synth_;
  Page page_ = Files;
  bool body_ = false;
  double now_ = 0.0;
  std::string message_;
  double messageUntil_ = -1.0;
  bool volumeShown_ = false, headphones_ = false;
  int mic_ = -1;
  bool shown_ = false;
  TextInput text_;
  int textFor_ = 0;  // 1 renaming a file, 2 naming the take

  // FILES
  og::MaterialFolder folder_ = og::MaterialFolder::Samples;
  int sort_ = 0;  // 0 name, 1 newest, 2 longest
  std::vector<og::MaterialFile> files_;
  std::vector<std::string> dirs_;  // v0.99.8: the folders of the folder shown
  bool hasUp_ = false;
  // v0.98.11.2: the lists are made on a thread of their own; files_ is the
  // folder's list in the order chosen. selectRel_: the file to select when
  // the list shows it (a rename).
  MaterialLists lists_;
  std::string selectRel_;
  // v0.99.9: a folder just entered: its first folder or file is selected
  // when its listing comes (not the "up" row).
  bool firstRow_ = false;
  int fileRow_ = 0, fileTop_ = 0;
  bool listDirty_ = true;
  og::MaterialUse use_;
  bool useReady_ = false, useDirty_ = true;
  Job<og::MaterialUse> useJob_;
  Job<Loaded> loadJob_;
  Loaded loaded_;
  std::string loadedRel_;
  double selMovedMs_ = 0.0;
  bool confirmDelete_ = false;

  // REC
  int recRow_ = 0;
  int source_ = 0;     // 0 MIC, 1 RESAMPLE
  int micStart_ = 1;   // 0 MANUAL, 1 THRESHOLD
  int resStart_ = 0;   // 0 MANUAL, 1 NOTE, 2 BARS
  int threshDb_ = -30;
  int bars_ = 4;
  std::unique_ptr<og::Recorder> recorder_;
  og::Recorder::State lastState_ = og::Recorder::State::Idle;
  float levL_ = -90.0f, levR_ = -90.0f, levIn_ = -90.0f;
  float holdL_ = -90.0f, holdR_ = -90.0f, holdIn_ = -90.0f;
  double holdUntil_[3] = {0.0, 0.0, 0.0};
  bool takeView_ = false;
  bool takeDue_ = false;     // ... or waits for another save to end
  bool takeSaving_ = false;  // v0.99.29 (S1): the take's file is on its way to Samples/
  SaveOwner saveOwner_;
  std::shared_ptr<og::WavData> take_;
  std::vector<float> takePeaks_;
  std::string takeName_;
  int takeSource_ = 0;
  bool returnPending_ = false;  // v0.98.8.1: opened by the picker's REC
  std::string returnRel_;
  bool autoSaveTake_ = false;   // v0.98.9: started (v0.98.9.1: or stopped) by fn+Shift+Q
  bool shortcutPending_ = false;  // v0.98.9.1: fn+Shift+Q waiting for the microphone to open
  double shortcutSince_ = 0.0;
  void beginShortcutTake(double ms);
  std::string autoToast_;

  // EDIT (v0.98.8.2, smp_edit.cpp; the mockups 06_edit and 07_edit_progress)
  struct EditState {
    std::string rel;                      // the file (REVERT reads it again; SAVE names the new one after it)
    std::shared_ptr<og::AudioData> work;  // the sound being edited (the preview plays parts of it)
    uint32_t version = 0;                 // changes with `work` (v0.98.8.5.1: never repeats, editVersions_)
    std::vector<std::string> applied;     // "TRIM", "NORM" ... since the file was read
    int64_t s = 0, e = 0;                 // the S / E marks (frames of work)
    int marker = -1;                      // what ←→ move: -1 the rows' values, 0 S, 1 E
    int zoom = 0;                         // x1 x2 x4 x8 x16
    int64_t viewStart = 0;
    int row = 0;                          // PROCESS, its values
    int kind = 1;                         // og::EditKind (NORMALIZE first)
    og::EditParams params;
    std::shared_ptr<og::AudioData> result;  // the process on S..E (LISTEN), kept for APPLY
    std::string resultKey;
    bool revertAsk = false;
    std::vector<float> peaks;  // the waveform of the view
    std::string peaksKey;
    double jobStartMs = 0.0;
  } ed_;
  uint32_t editVersions_ = 0;  // v0.98.8.5.1: the last EDIT version given out
  BackgroundJob<std::shared_ptr<og::AudioData>> editJob_;
  int editThen_ = 0;  // when the job is done: 1 listen, 2 apply
  std::shared_ptr<std::atomic<float>> editProgress_ = std::make_shared<std::atomic<float>>(0.0f);
  std::shared_ptr<std::atomic<bool>> editCancel_ = std::make_shared<std::atomic<bool>>(false);
  void handleEditKeys(const KeyAction& a, double ms);
  void editSoftKey(int index, double ms);
  SoftKeys editSoftKeys() const;
  void drawEdit(Canvas& c);
  void runEdit(int then, double ms);
  void editResult(const std::shared_ptr<og::AudioData>& r, double ms);
  void applyResult(double ms);
  void saveEdit(double ms);
  void editChange(int dir, bool big);
  bool updateEdit(double ms);
  int editRows() const;
  std::string editKey() const;
  int64_t viewLength() const;

  // TABLE (v0.98.8.4, smp_table.cpp; the mockup 08_table_maker): a Wavetable
  // table from the sound open in EDIT (its S..E).
  struct TableState {
    int row = 0;                     // PITCH, FRAMES, RANGE, CYCLES, ALIGN
    int pitchNote = -1;              // -1 AUTO, else the note given
    og::TableMakeParams params;
    std::vector<og::PitchFrame> track;  // for the view (v0.98.8.5: and the table, not tracked again)
    // v0.98.8.5: the sound as one channel, made once per EDIT version and
    // shared with the jobs (a mono sound: its own channel, no copy). Two
    // 11.5 MB copies at once (60 s) held the audio thread up when memory was short.
    std::shared_ptr<const std::vector<float>> mono;
    uint32_t monoVersion = 0;
    bool monoMade = false;
    std::string trackKey, resultKey;
    og::TableMakeResult result;
    double changedMs = 0.0;
    og::TableMakeResult wave;        // 1 WAVE, being named
  } tb_;
  BackgroundJob<std::vector<og::PitchFrame>> trackJob_;
  BackgroundJob<og::TableMakeResult> tableJob_;
  void handleTableKeys(const KeyAction& a, double ms);
  void tableSoftKey(int index, double ms);
  SoftKeys tableSoftKeys() const;
  void drawTable(Canvas& c);
  bool updateTable(double ms);
  void tableChange(int dir, bool big);
  std::string tableKey() const;
  void listenTable(double ms);
  void saveTableAs(const std::string& name, bool wave);

  // Preview (v0.98.8.1: the shared FilePreview)
  FilePreview preview_;
  // MISSING (v0.99.8): the patch's files that cannot be read, the files of
  // the same name found (searched when asked, on a thread of its own), and
  // after a fix the other files of the same old folder found in the new one.
  struct MissingState {
    std::vector<std::string> files;
    int row = 0, top = 0, cand = 0;
    std::map<std::string, og::MaterialFound> found;
    std::vector<std::pair<std::string, std::string>> batch;
    bool dirty = true;
    uint64_t rev = 0;
  } mi_;
  BackgroundJob<og::MaterialFound> findJob_;
  std::shared_ptr<std::atomic<bool>> findStop_ = std::make_shared<std::atomic<bool>>(false);
};

}  // namespace og::ui
