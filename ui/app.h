// The UI application (UI_SPEC 4): tabs, the page hierarchy inside a tab, the
// header and the soft keys. Platform independent: the platform feeds key
// actions and the header status and shows the canvas it draws.
//
// v0.88: PLAY is the instrument (play.h). The other tabs show their pages,
// and the page bodies say in which version they are built (UI_SPEC 17).
#pragma once

#include <array>
#include <memory>
#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "gfx/font.h"
#include "channel.h"
#include "easter_eggs.h"
#include "fx.h"
#include "help.h"
#include "img.h"
#include "recovery.h"
#include "midi_router.h"
#include "set.h"
#include "smp.h"
#include "mod.h"
#include "patch.h"
#include "perf.h"
#include "input/input.h"
#include "play.h"
#include "synth.h"
#include "tilt.h"
#include "widgets.h"

namespace og::ui {

class App {
 public:
  // `synth` may be null (no sound: the frame only, for tests and tools).
  explicit App(Fonts& fonts, Synth* synth = nullptr);
  PlayScreen& playScreen() { return play_; }
  ChannelScreen& channelScreen() { return channel_; }
  ModScreen& modScreen() { return mod_; }
  PerfScreen& perfScreen() { return perf_; }
  FxScreen& fxScreen() { return fx_; }
  PatchScreen& patchScreen() { return patch_; }
  ImgScreen& imgScreen() { return img_; }
  SetScreen& setScreen() { return set_; }  // v0.97.1
  SmpScreen& smpScreen() { return smp_; }  // v0.98.8
  ScreenLizard& lizard() { return lizard_; }  // v0.99.27
  // v0.98.9.1: the toast shown (tests); v0.99.29: "saving ..." comes before others.
  const std::string& toastText() const { return savingText_.empty() ? toast_ : savingText_; }
  // v0.98.8: SMP wants the microphone (REC with MIC, or a microphone take):
  // the platform opens it as for a patch that listens to it.
  // v0.98.9: PERF > LOOP with MIC / SYNTH+MIC too.
  bool micWanted() const { return smp_.micWanted() || perf_.micWanted(tab_ == Tab::Perf) || loopTriggerPending_; }
  // v0.97.1 (SET): what the platform has (MIDI ports, audio timing, sensors).
  void setPlatform(const PlatformInfo& p);
  // v0.98.10.1: the machine's camera (none: the simulator, a model without
  // one). Not owned; App runs it while IMG > CAMERA is open or while the patch
  // uses a camera modulation source and SET > CAMERA is AUTO (v0.98.10.2).
  void setCamera(Camera* c) {
    camera_ = c;
    img_.setCamera(c);
  }
  const CameraStats& cameraModStats() const { return camSmooth_.value(); }
  uint8_t cameraHeader() const { return camHeader_; }
  // v0.98.2: tells the KeyRouter how the keys play now (after the keys handled).
  void publishKeys();
  const PlatformInfo& platform() const { return platform_; }
  // v0.97.1: one MIDI message from the platform (this thread): notes, bend,
  // pressure, program change (the patch), CCs (MIDI Learn first), clock.
  // v0.98.6: `routed`: the MidiRouter sent its sound to the engine already
  // (the device's MIDI thread); the app does the rest (Learn, PC, screens).
  void midi(uint8_t status, uint8_t data1, uint8_t data2, double ms, bool routed = false);
  // v0.98.6: the router the platform's MIDI input uses (its channel and
  // the Learn wait are published with publishKeys()).
  MidiRouter& midiRouter() { return midiRouter_; }
  // v0.97.1: the PAD let go (the mouse button): back to the centre when SET
  // > IMU/PAD > PAD RETURN is CENTER.
  void padReleased();
  // Channel 0..2 of tab A / B / C, -1 for the other tabs.
  static int channelOf(Tab t);

  void handle(const KeyAction& a, double ms);
  void setStatus(const HeaderStatus& s);
  const HeaderStatus& status() const { return status_; }  // as last drawn (tests)
  // Draws when something changed (or `force`); returns true if it drew.
  bool draw(Canvas& c, double ms, bool force = false);

  Tab tab() const { return tab_; }
  bool keysMode() const { return keysMode_; }
  bool auditionHeld() const { return auditionHeld_; }
  const std::vector<int>& auditionNotes() const { return audition_; }
  // fn + J (the PRSC legend of the sticker): the platform saves a screenshot.
  bool takeScreenshotRequest();
  // v0.98.1 (UI_SPEC 5.2): fn + S / fn + D (volume down / up, repeating) and
  // fn + A (mute), on every screen and while typing. The platform owns the
  // volume: it takes the presses (`steps`: + up, - down) and shows the result
  // with showNotice(). A platform without a volume of its own leaves them.
  bool takeVolumeRequest(int& steps, bool& muteToggle);
  // A short line in the header (every tab) for `holdMs`, e.g. "VOL -12 dB".
  // v0.98.11.9: `warn` draws it in amber, as the looper's "earphones recommended".
  void showNotice(const std::string& text, double ms, double holdMs = 1500.0, bool warn = false);
  // v0.99.36: the start screen covered the screen for `ms` more: a notice waits, to be read after it.
  void delayNotice(double ms) {
    if (platformNoticeUntil_ > 0.0) platformNoticeUntil_ += ms;
  }
  // v0.98.11.6 (UI_SPEC 5.5): as M5's own apps, ESC held (not while typing)
  // shows "keep holding ESC to quit" at kQuitHintMs and ends the program at
  // kQuitHoldMs; let go before: nothing (v0.98.3's Enter question is gone).
  // The platform takes the request, calls writeRecovery() and ends (the
  // simulator too).
  static constexpr double kQuitHintMs = 1000.0;
  static constexpr double kQuitHoldMs = 2500.0;
  bool quitAsked() const { return quitAsk_; }
  bool quitting() const { return quitting_; }
  bool recoverAsked() const { return recoverAsk_; }
  // v0.99.34 (UI_SPEC 15): fn + H, the help over the screen (app_help.cpp).
  bool helpOpen() const { return helpOpen_; }
  int helpPage() const { return helpPage_; }
  HelpState helpStateNow() const;  // the scene it shows, or would show, now
  // v0.98.11.6: at the end (ESC held, or the platform told to end): the
  // unsaved patch edits and the unsaved loop are kept in Cache/recovery/.
  // Returns a line for the log ("" when nothing was unsaved).
  std::string writeRecovery();
  // v0.99.29 (S1): while a file is being saved the end waits (drawQuit says so).
  bool takeQuitRequest() {
    if (quitRequest_ && synth_ && synth_->saving()) return false;
    const bool q = quitRequest_;
    quitRequest_ = false;
    return q;
  }
  // v0.99.0: Web editor actions requested from SET > INFO > WEB.
  bool takeWebNewPinRequest() { return set_.takeWebNewPinRequest(); }
  bool takeWebRevokeRequest() { return set_.takeWebRevokeRequest(); }
  // v0.96.1 (UI_SPEC 13, SPEC 19 #85): the PAD, the stand-in of the IMU:
  // alt + F / Z / X / C move it on every screen (og_sim: the mouse too); it
  // stays where it is left. Its X / Y are the IMU tilt sources.
  void setPad(float x, float y);
  float padX() const { return padX_; }
  float padY() const { return padY_; }
  // v0.98.7 (SPEC 13, UI_SPEC 5.2): the tilt that reaches the sources: the
  // IMU (PlatformInfo::imuX / Y, SET > IMU/PAD SOURCE IMU) plus the PAD as an
  // offset, or the PAD alone; fn+G ON / OFF (held 1 s: calibrate), fn+V HOLD.
  const Tilt& tilt() const { return tilt_; }
  static constexpr double kCalibrateHoldMs = 1000.0;
  static constexpr float kTiltAmount = 0.5f;  // fn+R / fn+Y: the new route's amount
  // SHAKE LEVEL 1 .. 5: the shake (PlatformInfo::imuShake, 0 .. 1 = 0 .. 2 g
  // away from gravity) that works it; it lets go kShakeTailMs after.
  static constexpr float kShakeLevels[5] = {0.15f, 0.25f, 0.35f, 0.5f, 0.7f};
  static constexpr double kShakeTailMs = 300.0;

  // PLAY soft key state.
  struct PlayState {
    int view = 0;  // 0 Scope, 1 Stereo, 2 Spectrum, 3 Spectrogram
    bool arp = false, latch = false, hold = false, glitch = false;
  };
  PlayState play() const;

 private:
  void nextTab(int dir);
  void handleEdit(const KeyAction& a);
  bool handleCtrlShortcut(const KeyAction& a, double ms);  // v0.99.23: global Ctrl+key shortcuts
  bool isTextActive() const;
  void pressSoftKey(int index, const KeyAction& a, double ms);
  SoftKeys softKeys() const;
  void drawBody(Canvas& c, double ms);  // the header and the tab's page
  // v0.99.34: the help (app_help.cpp).
  const char* helpSceneId(bool& pages) const;
  bool helpBlocked() const;
  void openHelp();
  void closeHelp();
  void handleHelp(const KeyAction& a, double ms);
  void drawHelpOver(Canvas& c, double ms);
  bool helpOpen_ = false;
  bool helpNew_ = false;    // the screen under it is to be drawn (opened, another scene)
  bool helpDirty_ = false;  // ... its page
  int helpPage_ = 0;
  Tab helpTab_ = Tab::Play;
  HelpState help_;
  std::unique_ptr<Canvas> helpBase_, helpView_;  // the screen under it, the page over it (only while open)
  std::string helpToast_;  // what is shown over the page now
  bool helpMark_ = false;

  Fonts& fonts_;
  Synth* synth_;
  Tab tab_ = Tab::Play;
  Tab shownTab_ = Tab::Play;  // v0.98.8.5.1: the tab drawn last (leaving a CH tab closes its questions)
  PlayScreen play_;
  ChannelScreen channel_;
  ModScreen mod_;  // v0.92
  PerfScreen perf_;  // v0.94
  FxScreen fx_;      // v0.94
  PatchScreen patch_;  // v0.95
  ImgScreen img_;      // v0.97
  PlatformInfo platform_;  // v0.97.1
  SetScreen set_;          // v0.97.1
  SmpScreen smp_;          // v0.98.8
  Tab recReturn_ = Tab::Play;  // v0.98.8.1: the CH tab whose picker asked for a take
  void recordJump();
  std::array<bool, og::kMaxLearn> learnHigh_{};  // the last value of each learn row's CC was >= 64
  bool padByKeys_ = false;
  MidiRouter midiRouter_;  // v0.98.6
  std::string padNotice_;  // v0.97.1.3: the unsaved-edits warning of a LOAD PATCH pad, off PLAY  // alt + arrows moved the PAD (their release may centre it)
  void learnCc(int cc, int value, double ms, bool routed = false);
  void programChange(int program, double ms);  // v0.97.1.4
  void learnSwitch(og::LearnSwitch s, int mode, double ms);  // mode 0 toggle, 1 on, 2 off
  double lastMs_ = 0.0;
  double lastDrawMs_ = 0.0;  // v0.99.29
  float padX_ = 0.0f, padY_ = 0.0f;
  bool glitchMark_ = false;  // UI_SPEC 9.3: GLITCH on, shown on every tab
  // v0.89.1 (UI_SPEC 5.3): the audition (Space, Shift + Space) and the
  // keyboard mode (ctrl) of the edit screens.
  std::vector<int> audition_;  // notes sounding for the audition
  bool auditionHeld_ = false;  // Shift + Space: kept sounding
  uint32_t auditionErrorSeq_ = 0;  // v0.99.0.2: last Synth::auditionErrorSeq() shown
  bool keysMode_ = false;
  // v0.99.23: Ctrl dual-role (Mod-Tap): tap toggles keysMode_ on edit screens;
  // holding Ctrl with another key runs global PLAY shortcuts on every screen.
  bool ctrlHeld_ = false;
  bool ctrlUsed_ = false;
  int ctrlBend_ = 0;            // -1 (Ctrl+Z), +1 (Ctrl+X), 0 (none)
  bool ctrlSustain_ = false;    // Ctrl+Space held
  bool patchNoticeOnLoad_ = false;  // show new patch name in edit-tab header when load finishes
  bool noImuPadHintShown_ = false;  // v0.99.23: one-time virtual PAD hint on no-IMU hardware
  bool tapeKeyDown_ = false;  // v0.98.5: fn + T pressed, T not yet released
  double loopWDownMs_ = -1.0;       // v0.98.9: fn + W pressed (< 1 s: UNDO on release, >= 1 s: CLEAR)
  bool loopClearDone_ = false;
  double loopPedalDownMs_ = -1.0;   // momentary MIDI LOOP CLEAR held
  double loopClearAskUntil_ = -1.0; // MIDI LOOP CLEAR waiting for its second press within 2 s
  bool learnKeys_ = false, keysBeforeLearn_ = false;  // v0.98.5: KEY > LEARN's keyboard mode
  void startAudition();
  // v0.98.4: fn + K / fn + L, back to the mode used last (MAP / DIATONIC at first).
  void toggleKeyMode(bool lock, double ms);
  og::ScaleLock lastLock_ = og::ScaleLock::Map;
  og::ChordMode lastChordMode_ = og::ChordMode::Diatonic;
  void stopAudition();
  HeaderStatus status_;
  bool dirty_ = true;
  bool statusDirty_ = false;  // v0.99.34: the header changed (the help draws only that again)
  bool shotRequest_ = false;
  int volumeSteps_ = 0;        // v0.98.1: fn + S / D since the last take
  bool muteToggle_ = false;    // fn + A
  std::string platformNotice_;
  bool platformNoticeWarn_ = false;  // v0.98.11.9
  double platformNoticeUntil_ = -1.0;
  double escDownMs_ = -1.0;  // v0.98.3: when ESC went down (-1: not held, or it was typing's)
  bool quitAsk_ = false, quitRequest_ = false;
  bool quitting_ = false;      // v0.98.11.6: the end has started (saving)
  double quitHeldMs_ = 0.0;    // how long ESC has been held (the bar)
  // v0.98.11.6: what the last end kept, offered back at the start.
  bool recoverAsk_ = false, recoverChecked_ = false;
  bool recoverLoopKept_ = false;  // v0.99.29 (R11): a loop could not be restored and stays kept
  og::RecoveryInfo recover_;
  void drawRecover(Canvas& c);
  void answerRecover(bool restore, double ms);
  void drawQuit(Canvas& c);
  // v0.98.7: the tilt.
  Tilt tilt_;
  double calDownMs_ = -1.0;  // fn+G went down (-1: not held)
  bool calDone_ = false;     // ... and was held long enough to calibrate
  float srcX_ = 0.0f, srcY_ = 0.0f;  // what the sources got last
  bool srcSent_ = false;
  // v0.99.29 (S1): a file is being saved ("saving ..."; a key was refused:
  // "wait until it is done"), and how the last save went.
  void updateSaving(double ms);
  std::string savingText_;
  uint32_t savesRefusedSeen_ = 0;
  double saveBusyUntil_ = -1.0;
  SaveOwner saveOwner_;
  std::string toast_;  // fn+R / fn+Y: over the page, every tab
  double toastUntil_ = -1.0;
  void applyTilt(double ms);
  void updateShake(double ms);
  float shakeSent_ = -1.0f;
  int shakeAction_ = 0;          // what a shake works now: 0 none, 1 GLITCH, 2 Tape Stop
  double shakeLastMs_ = 0.0;     // the shake was last over 60 % of the threshold
  double shakeQuietUntil_ = 0.0; // no new shake before this
  bool imuActive() const;
  void calibrateTilt(double ms);
  void assignTilt(int axis, double ms);
  og::ModDest currentDest() const;
  void showToast(const std::string& text, double ms, double holdMs = 2500.0);
  void loopTrigger(double ms);       // v0.98.9.1: fn+Q / LOOP REC (waits for the microphone to open)
  void syncLoopPanel();              // v0.98.9.2: keeps Engine informed whether PERF > LOOP is open
  bool loopTriggerPending_ = false;  // v0.98.9.1: a MIC take waiting for the microphone
  double loopTriggerSince_ = 0.0;
  bool loopPanelSent_ = false;
  og::LooperClick lastClickMode_ = og::LooperClick::On;
  // v0.98.10.2: camera lifecycle and smoothed modulation sources.
  void updateCamera(double ms);
  Camera* camera_ = nullptr;
  CameraFrame camFrame_, camPrev_;
  CameraSmoother camSmooth_;
  bool camRunning_ = false;
  bool camErrorLatched_ = false;
  bool camLastFinder_ = false;
  bool camLastModOff_ = false;
  bool camLastPatchUses_ = false;
  uint8_t camHeader_ = 0;
  bool camExtNonZero_ = false;
  int flash_ = -1;          // soft key pressed just now
  double flashUntil_ = 0.0;
  ScreenLizard lizard_;     // v0.99.27: idle screen-edge lizard (UI thread only)
};

}  // namespace og::ui
