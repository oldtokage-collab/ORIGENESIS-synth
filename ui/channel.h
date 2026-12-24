// The channel screens A / B / C (UI_SPEC 7; v0.89): the page column
// (SOURCE, SLOT 1, SLOT 2, AMP), the SOURCE page with the MODE row, the VA
// screen (the waveform of the oscillators), the FM screen (the algorithm
// diagram and the operator table) and the FM operator page. The other modes
// have their own graphs and VOICE its own screen with the lyrics (v0.90).
// SLOT 1 / 2: the type buttons, the slot's curve, the signal flow; AMP: the
// amp envelope with the sounding position, level, pan, tune and the master
// ADSR (v0.91, channel_slots.cpp).
//
// Values change while the sound plays (Synth::setParam). Works without an
// engine on a local patch (tests, tools).
#pragma once

#include <array>
#include <atomic>
#include <future>
#include <memory>
#include <cstdint>
#include <utility>
#include <string>
#include <vector>

#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "input/text_input.h"
#include "knob.h"
#include "lyrics_entry.h"
#include "modes/mode.h"
#include "picker.h"
#include "tapeset.h"
#include "synth.h"
#include "viz_data.h"
#include "widgets.h"

namespace og::ui {


class ChannelScreen {
 public:
  ChannelScreen(Fonts& fonts, Synth* synth);
  ~ChannelScreen();
  // v0.96.4: whether the platform has the microphone open (the VOCODER chip).
  void setMicState(int state) { micState_ = state; }

  // `ch` 0..2 (tab A / B / C). Presses and repeats.
  void handle(int ch, const KeyAction& a);
  void softKey(int ch, int index, const KeyAction& a);
  SoftKeys softKeys(int ch) const;
  void draw(Canvas& c, int ch, double ms = -1.0);
  void setKnobOverlaySuppressed(bool suppressed) { knobSuppressed_ = suppressed; }
  // Every UI frame while a channel tab is shown: follows the sounding voice
  // (play position, grains, vowel, syllable). True if it must be drawn again.
  bool update(int ch, double ms = 0.0);  // ms: the reels turn with the time
  // v0.93: an envelope to open on the MOD tab (FM OP ENV, AMP ENV), -1 none;
  // App takes it after a soft key.
  int takeEnvJump() {
    const int e = envJump_;
    envJump_ = -1;
    return e;
  }
  // v0.95.1: ENTER on a USER WAVE row: the wave to open on PATCH > WAVES (0: the
  // first free one), -1 none.
  int takeWaveJump() {
    const int w = waveJump_;
    waveJump_ = -1;
    return w;
  }
  // v0.97: ENTER on the image row (Image Synth, IMG FLT) or WT's IMAGE: the
  // image slot (0..3) to open on IMG, -1 none.
  int takeImageJump() {
    const int i = imageJump_;
    imageJump_ = -1;
    return i;
  }
  // Sampler zones (UI_SPEC 7.2, v0.93): the fields of the selected zone.
  // v0.98.8.1: the velocity range too (screen only, never stored as numbers).
  enum ZoneField : uint8_t { ZoneSelect, ZoneRoot, ZoneFine, ZoneLow, ZoneHigh, ZoneGain, ZoneLowVel, ZoneHighVel };
  // v0.98.8.1 (UI_SPEC 7.7, SPEC 19 #125): "choose material" (the picker
  // over the screen): ZONES' ADD / FILE, a Granular's SAMPLE row, a WT's
  // TABLE row. While it is open it takes the keys (SPACE listens).
  bool pickerOpen() const { return picker_ && picker_->isOpen(); }
  // v0.98.8.5.1 (review #5, #10): another tab is shown: the questions over
  // the page (SAVE over a set, free idle groups) are dropped, the picker is
  // closed (not while it waits for a take from SMP > REC: keepPicker), the
  // list's preview stops and its file is let go.
  void leave(bool keepPicker);
  // Every frame while another tab is shown: the list preview's samples go
  // once the engine is done with them.
  void idle() {
    if (setPreview_) setPreview_->update();
  }
  const MaterialPicker* picker() const { return picker_.get(); }
  MaterialPicker* picker() { return picker_.get(); }
  // v0.98.8.6.1 (Gemini's review #4): channel `ch` only (the one shown).
  void space(int ch, double ms);
  // v0.98.8.6.1 (review #4): a question over the page (AUTO checking the
  // octave or asking, freeing idle groups, SAVE over a set): every key, SPACE
  // and the keyboard mode's too, goes to handle() and answers it.
  bool questionOpen() const {
    return octave_.checking || octave_.asking || pending_.active || !overwriteAsk_.empty() || copyAsk_.active || undoAsk_;
  }
  // REC in the picker: the app opens SMP > REC (true once); after SAVE it
  // brings the take back here (pickerTake: the picker again, the take selected).
  bool takeRecordJump() {
    const bool r = recJump_;
    recJump_ = false;
    return r;
  }
  void pickerTake(const std::string& source);
  // v0.98.8.1: the Sampler's zone list (ZONES), open on channel `ch`.
  bool zoneListOpen(int ch) const { return st_[static_cast<size_t>(ch)].zoneList; }
  // v0.98.8.3 (UI_SPEC 7.8): the Tape's TAPESET chooser and the AUTO list.
  bool tapeChooserOpen(int ch) const { return st_[static_cast<size_t>(ch)].tapeChooser; }
  // SPACE goes to the screen (the picker, the chooser) rather than the audition.
  bool takesSpace(int ch) const {
    const State& s = st_[static_cast<size_t>(ch)];
    return pickerOpen() || s.tapeChooser || s.autoList || (s.zoneList && s.page == 0);  // v0.98.8.3.1: the lists
  }
  // v0.98.8.3.1: the question before a group no channel plays is freed.
  bool replaceAsked() const { return pending_.active; }
  // v0.98.8.6: AUTO looks at the octave of a few tapes (checking) and asks
  // when the names are a whole number of octaves off (octaveAsked).
  bool octaveChecking() const { return octave_.checking; }
  bool octaveAsked() const { return octave_.asking; }
  int octaveShift() const { return octave_.shift; }
  bool autoListOpen(int ch) const { return st_[static_cast<size_t>(ch)].autoList; }
  const std::vector<og::TapeSetFile>& tapeSets() const { return tapeSets_; }
  const std::vector<og::TapeFolder>& autoFolders() const { return autoFolders_; }
  // The sample slots (patch.samples) of the channel's group, and the one shown.
  std::vector<int> zones(int ch) const;
  int zone(int ch) const;
  // Matrix routes shown as rows (UI_SPEC 7, v0.93): to which value, from where.
  struct RouteDef {
    const char* srcLabel;   // RouteSrc / RouteBoth
    const char* amtLabel;   // RouteAmt
    og::ModDest dest;
    og::ModSource fixed;    // None: the source can be chosen
    bool envOnly;           // the choice: ENV 1..16 only
    og::ModSource def;      // shown (and used) before a slot exists
  };
  std::vector<RouteDef> routes(int ch) const;
  // The matrix slot of route `i` (-1: none yet) and its source.
  int routeSlot(int ch, int i) const;
  og::ModSource routeSource(int ch, int i) const;

  // v0.96.1: the tilt (the IMU, or the PAD that stands in for it) for the VECTOR
  // picture while no voice sounds, and which of the two moves it.
  void setTilt(float x, float y, bool imu) {
    tiltX_ = x;
    tiltY_ = y;
    tiltImu_ = imu;
  }
  // VECTOR: true while the path is edited (its own arrows and soft keys).
  bool pathEditing(int ch) const;
  // v0.99.7: true while the Image Filter CURVE is edited (its own arrows and soft keys).
  bool curveEditing(int ch) const;
  // v0.99.13: Key Learn for FIXED NOTE / KEY LO / KEY HI on CH > AMP.
  bool splitLearning() const { return splitLearn_; }
  void stopSplitLearning() { splitLearn_ = false; }
  bool learnSplitNote(int note);

  // Lyrics entry (VOICE, UI_SPEC 7.3): while it runs every key goes here.
  bool textActive() const { return text_.active() || lyrics_.active(); }
  const LyricsEntry& lyricsEntry() const { return lyrics_; }
  void handleText(int ch, const KeyAction& a);
  void drawEntryKeys(Canvas& c) { lyrics_.drawKeys(c, fonts_); }  // while lyricsEntry() is active, over the soft keys

  // State for tests.
  enum class Focus : uint8_t { Pages, Body };
  struct State {
    int page = 0;         // 0 SOURCE, 1 SLOT 1, 2 SLOT 2, 3 AMP
    Focus focus = Focus::Pages;
    int row = 0;          // selected row of the body
    int top = 0;          // first row shown (scrolling)
    int op = 0;           // FM operator page open: 1..6 (0 = the list)
    int listRow = 0;      // row of the FM list to come back to
    std::array<std::pair<int, int>, 4> saved{};  // row / top of the other pages
    int corner = 0;       // VECTOR (v0.96.1): the corner shown in the table, 0..3 = A..D
    bool pathEdit = false; // VECTOR: the path is being edited
    bool curveEdit = false;     // v0.99.7: the Image Filter CURVE is being edited (SLOT pages)
    int curvePoint = 0;         // its point chosen
    bool curveFlatAsk = false;  // FLAT was pressed once (again: every point to 0 dB)
    int point = 0;        // VECTOR: the path point chosen, 0..7
    bool zoneList = false; // v0.98.8.1: the Sampler's zone list (ZONES)
    int zoneTop = 0;       // its first row shown
    int zoneDel = -1;      // the slot DEL was pressed on once (again: deleted)
    // v0.98.8.3 (Tape): the TAPESET chooser, MOVE in the tape set's list, AUTO.
    bool tapeChooser = false;
    int chooserCol = 0;                 // 0 this patch's groups, 1 the saved sets
    std::array<int, 2> chooserRow{};
    int setDel = -1;                    // the saved set DEL was pressed on once
    bool tapeMove = false;
    int groupClear = -1;                // v0.98.11.3: the group CLEAR was pressed on once (a channel plays it)
    bool groupMove = false;             // v0.98.11.3: MOVE in the chooser's left column
    bool autoList = false;
    int autoRow = 0;
    int copyTarget = 0;  // v0.99.24: AMP COPY TO target (0 / 1 = other two channels in A/B/C order)
    int randChoice = 0;  // v0.99.28: AMP RANDOM choice (0 SAME MODE, 1 ANY MODE, 2 UNDO)
  };
  const State& state(int ch) const { return st_[static_cast<size_t>(ch)]; }
  const og::Patch& patch() const;
  // The rows of the body: kind and index.
  struct Row {
    // End: the lyrics' loop / stop (VOICE). v0.91: SlotType / SlotParam (the
    // page's slot), Amp (core/amp_params.h).
    // v0.93: RouteSrc / RouteAmt / RouteBoth: a matrix route to a value of the
    // page (index = the route, routes()); Zone: the Sampler zone (ZoneField).
    enum Kind : uint8_t { Mode, Param, Op, End, SlotType, SlotParam, Amp, RouteSrc, RouteAmt, RouteBoth, Zone, Corner, Split, Random, CopyTo, Heading, PatchCommon } kind;
    int index;  // Param / SlotParam / Amp: parameter index; Op: operator 1..6
  };
  std::vector<Row> rows(int ch) const;
  // v0.99.35 (channel_patch.cpp): AMP's last rows, under the heading PATCH:
  // values of the whole patch, not of the channel. Heading is not chosen.
  enum PatchField : uint8_t { PatchVoices, PatchMono, PatchGain, PatchFieldCount };
  static const og::ParamDesc& patchDesc(int index);
  // v0.98.7 (fn+R / fn+Y): the matrix destination of the value row selected
  // now (None: the page column, or a row that is not a destination).
  og::ModDest selectedDest(int ch) const;
  // A message for the screen (a sentence of the language files), cleared by the next key.
  const std::string& message() const { return message_; }

 public:
  KnobSpec rowKnob(int ch, const Row& r) const;  // the row's small knob
  std::string rowValue(int ch, const Row& r) const;

 private:
  const og::ChannelPatch& channel(int ch) const { return patch().channels[static_cast<size_t>(ch)]; }
  void changeValue(int ch, const Row& r, int dir, bool big);
  void resetValue(int ch, const Row& r);
  void setParam(int ch, int index, float v);
  void setMode(int ch, bool enabled, og::SynthMode m);
  void jumpTo(int ch, int index, Row::Kind kind = Row::Param);
  void setSlotType(int ch, int slot, og::ProcType t);
  void setSlotParam(int ch, int slot, int index, float v);
  void setAmp(int ch, int index, float v);
  void setSplit(int ch, int index, float v);
  bool splitRowSelected(int ch) const;
  float patchValue(int index) const;
  void setPatchValue(int index, float v);
  bool patchRowUnused(const Row& r) const;  // MONO while VOICES is not 1
  bool patchRowSelected(int ch, int* index = nullptr) const;
  void drawPatchGraph(Canvas& c, int ch, const Rect& r);
  bool ampOrSplitUnused(int ch, const Row& r) const;
  void swapSlots(int ch);
  void setPage(int ch, int page);
  bool view(int ch, og::ChannelView& v) const;  // the sounding voice, false if none
  const og::PatchResources* resourcesOrNone() const;
  void drawSlotPage(Canvas& c, int ch, int slot);
  void drawSlotChips(Canvas& c, int ch, int slot, const Rect& r);
  void drawFlow(Canvas& c, int ch, int slot, int x, int y);  // under the page column
  void drawResponse(Canvas& c, int ch, int slot, const Rect& r);
  void drawRingGraph(Canvas& c, int ch, int slot, const Rect& r);
  void drawShaperGraph(Canvas& c, int ch, int slot, const Rect& r);
  void drawImgFltGraph(Canvas& c, int ch, int slot, const Rect& r);
  void drawAmpGraph(Canvas& c, int ch, const Rect& r);
  void drawSplitGraph(Canvas& c, int ch, const Rect& r);
  void drawPicture(Canvas& c, const og::ImageGrid& g, const Rect& w);
  void beginLyrics(int ch);
  void setLyricsLoop(bool loop);
  bool shown(int ch, og::ModeDisplay& d) const;  // the sounding voice, false if none
  void drawWtGraph(Canvas& c, int ch, const Rect& r);
  void drawAddGraph(Canvas& c, int ch, const Rect& r);
  void drawImageGraph(Canvas& c, int ch, const Rect& r);
  // v0.93 (the mockups, channel_draw.cpp).
  void drawGranGraph(Canvas& c, int ch, const Rect& r);
  void drawSampGraph(Canvas& c, int ch, const Rect& r);
  void drawTapeGraph(Canvas& c, int ch, const Rect& r);
  void drawVaPage(Canvas& c, int ch);
  void drawFmPage(Canvas& c, int ch);
  void drawOpPage(Canvas& c, int ch);
  void drawAmpPage(Canvas& c, int ch);
  void drawSlider(Canvas& c, int ch, const Rect& r, float value, const char* left, const char* right);
  // A row of the value tables: label and value, the selected one framed.
  void drawRow(Canvas& c, int ch, const Rect& r, const Row& row, bool selected, bool boxed = false);
  void drawVoice(Canvas& c, int ch);
  void drawLyrics(Canvas& c, int ch, const Rect& r);
  void drawVoiceMouth(Canvas& c, int ch, const Rect& r);
  void drawVowels(Canvas& c, int ch, const Rect& r);
  void drawVoiceTable(Canvas& c, int ch, const Rect& r);
  // Min / max per column of a sample, cached per sample and width.
  const std::vector<std::pair<float, float>>& overview(const og::SampleData* d, int width);
  void keepVisible(State& s, int count) const;
  void drawPages(Canvas& c, int ch);
  void drawMaxVoices(Canvas& c);  // v0.98.2: the most voices for the patch's weight
  void drawRows(Canvas& c, int ch, const Rect& r);
  std::string rowLabel(int ch, const Row& r) const;
  void triggerKnobOverlay(int ch, const Row& r, double ms);
  Rect knobAnchor(int ch) const;

  Fonts& fonts_;
  Synth* synth_;
  og::Patch local_;  // without an engine
  std::array<State, 3> st_{};
  // v0.99.24: channel layer copy confirmation when the destination is enabled.
  struct CopyConfirm {
    bool active = false;
    int src = 0;
    int dst = 0;
  };
  CopyConfirm copyAsk_;
  bool undoAsk_ = false;  // v0.99.29 (R2): RANDOM > UNDO PATCH with unsaved changes: sure?
  void requestCopyChannel(int src, int dst);
  void executeCopyChannel(int src, int dst);
  void executeRandomChannel(int ch, int choice);
  void undoRandom(int ch);
  static int otherChannel(int ch, int idx);
  std::string message_;
  TextInput text_;                 // a tape set's name
  LyricsEntry lyrics_;             // VOICE: ROMAJI / ENGLISH
  const og::SampleData* ovData_ = nullptr;
  int ovWidth_ = 0;
  uint64_t ovRev_ = 0;  // v0.99.9.1
  std::vector<std::pair<float, float>> ov_;
  std::array<uint64_t, 3> lastShown_{};  // what update() drew last
  std::array<int, 3> lastSyllable_{-2, -2, -2};
  int envJump_ = -1;
  int waveJump_ = -1;
  int imageJump_ = -1;  // v0.97
  int imageRefOf(int ch, const Row& r) const;  // the image row's slot (0..3), -1 other rows
  // v0.98.8.1: the picker and the zone list (channel_zones.cpp).
  enum class Pick : uint8_t { None, AddZones, ZoneFile, Granular, Table };
  std::unique_ptr<MaterialPicker> picker_;
  Pick pick_ = Pick::None;
  int pickCh_ = 0;
  bool recJump_ = false;
  void openPicker(int ch, Pick what);
  void pickerResult(MaterialPicker::Result r);
  void picked(int ch);
  bool pickRow(int ch, const Row& r);  // ENTER on a Granular SAMPLE / WT TABLE row: the picker
  void openZoneList(int ch);
  void handleZoneList(int ch, const KeyAction& a);
  void zoneListKey(int ch, int index);
  void drawZoneList(Canvas& c, int ch);
  void setSamples(const std::vector<std::pair<int, og::SampleSlot>>& slots,
                  const std::vector<std::pair<int, std::pair<int, float>>>& params = {});
  void splitZones(int ch);
  void pitchZone(int ch);
  std::string dataDir() const;
  // v0.98.8.3 (channel_tapes.cpp): tape sets.
  std::vector<og::TapeSetFile> tapeSets_;
  std::vector<og::TapeFolder> autoFolders_;
  bool nameEntry_ = false;       // SAVE: the set's name is typed (text_)
  std::unique_ptr<FilePreview> setPreview_;  // SPACE in the chooser
  void previewTapeSet(int ch);
  std::string overwriteAsk_;     // SAVE: this name exists; ENTER replaces it
  bool isTape(int ch) const;
  void openTapeChooser(int ch);
  void handleTapeChooser(int ch, const KeyAction& a);
  void tapeChooserKey(int ch, int index);
  void drawTapeChooser(Canvas& c, int ch);
  std::string groupUsers(int group) const;  // v0.98.11.3: "A·C", the channels playing the group
  void swapGroups(int a, int b);            // v0.98.11.3: contents, names and the channels' numbers
  void clearGroup(int ch, int group);
  void openAutoList(int ch);
  void handleAutoList(int ch, const KeyAction& a);
  void drawAutoList(Canvas& c, int ch);
  void handleTapeList(int ch, const KeyAction& a);
  void tapeListKey(int ch, int index);
  void handleSetName(int ch, const KeyAction& a);
  void saveTapeSetAs(int ch, const std::string& name);
  SaveOwner saveOwner_;  // v0.99.29 (S1)
  // The channel's group replaced by `tapes` (named `name`); false: no room.
  // v0.98.8.3.1: when it does not fit, the slots of groups no channel plays
  // count too: it asks first (pending_), then frees them (`reclaim`).
  bool replaceGroup(int ch, const std::vector<og::TapeEntry>& tapes, const std::string& name, bool reclaim = false);
  struct PendingReplace {
    bool active = false;
    int ch = 0;
    std::vector<og::TapeEntry> tapes;
    std::string name, question;
  } pending_;
  // v0.98.8.6 (SPEC 19 #132): AUTO's ENTER: the pitch of a few of the
  // folder's tapes is looked at on a worker thread first (update() takes the
  // result); names a whole number of octaves off ask "fix the ROOTs?"
  // (ENTER: fixed, another key: as named, ESC / a soft key / another tab:
  // nothing is loaded).
  struct OctaveAsk {
    bool checking = false, asking = false;
    int ch = 0;
    int shift = 0;  // semitones
    float levelDb = 0.0f;  // v0.98.11.8: AUTO's gain (dB) for every tape
    og::TapeFolder folder;
    std::shared_ptr<std::atomic<bool>> stop;
    std::future<og::OctaveCheck> job;
  } octave_;
  void startAuto(int ch, const og::TapeFolder& f);
  void finishAuto(int ch, og::TapeFolder f, int shift);
  void dropAuto() {
    if (octave_.stop) octave_.stop->store(true);
    octave_.checking = octave_.asking = false;
  }
  // The groups no channel plays (but `except`), and their slots no Granular reads.
  std::vector<int> idleGroups(int except) const;
  // A Granular (SOURCE SAMPLE) or, v0.98.8.5.1, a Vocoder (SOURCE SAMPLE)
  // channel other than `exceptCh` reads this slot directly (not by its group).
  bool slotRead(int slot, int exceptCh = -1) const;
  void previewList(int ch);       // v0.98.8.3.1: SPACE in the zone / tape list and AUTO
  void splitTapes(int ch);  // the group's ranges split between the roots (no message)
  void setGroupName(int group, const std::string& name);
  int waveRefOf(int ch, const Row& r) const;
  std::array<int, 3> zoneSel_{};                 // index into zones()
  std::array<og::ModSource, 18> routeSrc_{};     // [ch][page 0..2][route 0..1], None: the default
  uint16_t createdSlots_ = 0;                    // matrix slots this screen made (removed at amount 0)
  int createdFor_ = -2;                          // the patch they belong to
  double reelAngle_ = 0.0, lastMs_ = -1.0;       // Tape reels
  bool loadingShown_ = false;                     // v0.98.8.5: "loading the material..." (Synth::preparingSlowly)
  void changeRoute(int ch, const Row& r, int dir, bool big);
  void setRouteAmount(int ch, int i, float amount);
  void changeZone(int ch, int field, int dir, bool big);
  void setMatrixSlot(int slot, const og::ModSlot& m);
  // VECTOR (v0.96.1, channel_vector.cpp).
  void drawVector(Canvas& c, int ch);
  void handlePath(int ch, const KeyAction& a);
  void vectorKey(int ch, int index, const KeyAction& a);
  // v0.99.7: the Image Filter CURVE (channel_curve.cpp).
  void drawCurveGraph(Canvas& c, int ch, int slot, const Rect& r);
  void handleCurve(int ch, const KeyAction& a);
  void curveKey(int ch, int index);
  void setSlotCurve(int ch, int slot, const og::SlotCurve& c);
  // A slot row the slot's current setting does not use (drawn dim): the
  // picture's and time axis' rows with SOURCE CURVE, DEPTH with IMAGE.
  bool slotRowUnused(int ch, const Row& r) const;
  void tiltRoutes(int ch, int from, int to);  // the routes made / removed with the mode (-1 = none)
  // WEST (v0.96.2, channel_west.cpp).
  void drawWest(Canvas& c, int ch);
  // MODAL (v0.96.3, channel_modal.cpp).
  void drawModal(Canvas& c, int ch);
  // GRAND (channel_grand.cpp).
  void drawGrand(Canvas& c, int ch);
  // VOCODER (v0.96.4, channel_vocoder.cpp).
  void drawVocoder(Canvas& c, int ch);
  int micState_ = 0;  // -1 = no microphone, 0 = closed, 1 = open (the platform)
  int tiltRouteSlot(int ch, int axis) const;
  float tiltX_ = 0.0f, tiltY_ = 0.0f;
  bool tiltImu_ = false;
  std::array<int8_t, 6> tiltSlot_{{-1, -1, -1, -1, -1, -1}};  // [ch][axis]: the slot this screen made
  int tiltFor_ = -2;                                         // the patch they belong to
  // v0.99.1.2: 70 ms smoothed VOICE articulatory pose & vowel dot per channel.
  std::array<VoiceMouthPose, 3> mouthPose_{};
  std::array<float, 3> mouthDotX_{{0.5f, 0.5f, 0.5f}};
  std::array<float, 3> mouthDotY_{{0.5f, 0.5f, 0.5f}};
  std::array<bool, 3> mouthInit_{{false, false, false}};
  int mouthPatchIdx_ = -2;
  // v0.99.13: Key Learn for FIXED NOTE / KEY LO / KEY HI on CH > AMP.
  bool splitLearn_ = false;
  int splitLearnCh_ = 0;
  int splitLearnParam_ = 0;
  // v0.99.26: active rotary knob overlay while editing a value.
  KnobOverlay knobOverlay_;
  int knobOverlayCh_ = -1;
  bool knobOverlayVaMain_ = false;
  bool knobSuppressed_ = false;
  double nowMs_ = 0.0;
};

// The body rows shown at once (1x layout).
inline constexpr int kChannelRowsShown = 11;  // v0.93: the right-hand table (the mockups)

}  // namespace og::ui
