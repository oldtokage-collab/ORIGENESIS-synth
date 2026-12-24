// The SET tab (UI_SPEC 14; v0.97.1, the mockups Set_MIDI / Set_Keyboard /
// Set_Info and README_set.md): the device settings (settings.json), page by
// page: MIDI, KEYBOARD, SCALE, IMU/PAD, AUDIO, LANGUAGE, INFO.
// - The page column on the left (as the CH screens): ↑↓ choose a page (shown
//   at once), → or Enter go into it, ESC comes back.
// - MIDI: the input port (PORT steps through them), the channel, clock in /
//   out, and the MIDI Learn rows (CC → destination; LEARN waits for the next
//   CC, 10 s; CLEAR removes a row; ←→ change a row's destination, Enter a
//   switch's TOGGLE / MOMENTARY).
// - KEYBOARD: the key map (piano / scale names), LAYOUT, CHORD WINDOW, BEND
//   RANGE, PORTAMENTO, PORTA MODE, GLITCH KEY. SCALE: category, scale, key.
// - IMU/PAD: the tilt (a cross), SOURCE, PAD RETURN, SENS, INVERT X / Y.
// - AUDIO: the buffer (from the next start), the microphone and its gain
//   (the device, v0.98.1.2), rate, latency.
// - LANGUAGE: the languages in their own scripts (Enter switches), AUTHOR.
// - INFO: logo, version, CPU, battery, IMU, camera, audio, voices, fonts;
//   LICENSE shows the font licences.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#include "easter_eggs.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "i18n.h"
#include "input/input.h"
#include "input/text_input.h"
#include "paths.h"
#include "reset.h"
#include "settings.h"
#include "synth.h"
#include "widgets.h"

namespace og::ui {

class PlayScreen;

// What the platform tells the screens (v0.97.1): MIDI ports, audio timing,
// sensors. The app keeps it; SET shows it.
struct PlatformInfo {
  std::vector<std::string> midiPorts;  // input ports, in the platform's order
  std::string midiOpen;                // the port open now ("" none)
  std::vector<std::string> midiOutPorts;  // v0.98.6.1: the ports MIDI can be sent to
  int usbGadget = -1;  // v0.98.6.2: the USB MIDI device (USB-C2, Slave): -1 none, 0 waiting, 1 a host has it
  // v0.98.6.3: BLE-MIDI (og::platform::BleStatus): -1 none here (the simulator),
  // 0 off, 1 starting, 2 waiting (advertising), 3 connected, 4 failed.
  int ble = -1;
  std::string blePeer, bleError;
  bool bleWarning = false;  // v0.98.6.3.1: the BlueZ settings (origenesis-ble-setup) are missing
  bool bleConn = false;     // v0.98.12.1: origenesis-ble-conn is running (BLE LATENCY works)
  uint32_t bleVersion = 0;  // changes with any of the above
  double lastMidiMs = -1e9;            // when the last MIDI message came in (UI clock)
  bool audio = false;
  int sampleRate = 48000, period = 256;  // frames per audio period, as running
  double audioMs = -1.0;               // time of one audio callback (smoothed)
  bool imu = false, camera = false;    // the simulator has neither
  // v0.98.7: the IMU's tilt in degrees, filtered (X: the right side down +,
  // Y: the far side down +), and the shake 0 .. 1, while `imu`.
  float imuX = 0.0f, imuY = 0.0f, imuShake = 0.0f;
  // v0.98.1.2: the platform sets the microphone input and gain (the device;
  // SET > AUDIO MIC / MIC GAIN), and which microphone is in use now.
  bool micControl = false;
  bool micHeadset = false;
  bool charging = false;
  int battery = 80;
  int cpuPercent = -1;
  // v0.99.0: Web editor live state (SET > INFO and SET > INFO > WEB).
  bool webRunning = false;
  int webPort = 8910;
  std::string webUrl;        // "http://192.168.1.20:8910" or "http://localhost:8910"
  std::string webMdnsUrl;    // "http://cardputerzero.local:8910" (empty when none)
  std::string webPin;        // 6-digit PIN
  std::string webError;      // non-empty on bind/start failure (e.g. port in use)
  int webRemembered = 0;     // remembered browser count
  int webActive = 0;         // connected SSE browser count
  std::string webLatestClient;
  uint32_t webVersion = 0;
};

class SetScreen {
 public:
  // The lines of INFO > LICENSE: ORIGENESIS, the libraries, the fonts' licenses.
  std::vector<std::string> licenseLines();
  SetScreen(Fonts& fonts, Synth* synth, PlayScreen* play, PlatformInfo* platform);
  ~SetScreen();
  SetScreen(const SetScreen&) = delete;
  SetScreen& operator=(const SetScreen&) = delete;

  void handle(const KeyAction& a, double ms);
  void softKey(int index, const KeyAction& a, double ms);
  SoftKeys softKeys() const;
  void draw(Canvas& c, double ms);
  bool update(double ms);  // true when the screen needs drawing
  bool textActive() const { return text_.active(); }  // AUTHOR
  // v0.98.13: true while a reset confirmation, error, or progress modal is open.
  bool modalActive() const { return st_.resetStage != ResetStage::None; }
  bool resetRunning() const { return st_.resetStage == ResetStage::Running; }

  enum class ResetTarget : uint8_t { Settings = 0, Factory };
  enum class ResetStage : uint8_t { None = 0, Confirm1, Confirm2, Running, LowSpace, Error };

  enum Page { Midi, Keyboard, Pad, Audio, Language, Display, Camera, Info, kPages };  // v0.98.3: DISPLAY; v0.98.4: SCALE went to PERF > KEY; v0.98.10.2: CAMERA
  // v0.98.10.2: what SET > CAMERA shows (updated from App).
  struct CameraView {
    enum class Status : uint8_t { NoCamera, Off, Idle, Starting, ActiveMod, ActiveFinder, Error };
    Status status = Status::NoCamera;
    float brightness = 0.0f, hue = 0.0f, motion = 0.0f;
    bool hueValid = false;
    bool live = false;
    std::string error;
  };
  void setCameraView(const CameraView& v, double ms);
  struct State {
    int page = 0;
    bool body = false;  // the focus is in the page (else the page column)
    std::array<int, kPages> row{};
    int learnTop = 0;
    int learning = -1;  // the MIDI Learn row waiting for a CC (-1 none)
    double learnSince = 0.0;
    bool license = false;  // INFO > LICENSE shown
    int licenseTop = 0;
    bool picker = false;   // v0.97.1.3: LOAD PATCH's patch list shown
    bool out = false;      // v0.98.6.1: the MIDI page shows OUT (the OUT soft key)
    int outRow = 0;
    bool ble = false;      // v0.98.6.3: the MIDI page shows BLE (the BLE soft key)
    int bleRow = 0;        // 0 BLE MIDI (the only row)
    int pickRow = 0, pickTop = 0;
    bool calibrateAsk = false;  // v0.98.7: IMU/PAD CALIBRATE waits for Enter
    bool resetAsk = false;      // v0.98.7.2: IMU/PAD RESET waits for Enter
    bool resetView = false;     // v0.98.13: INFO > RESET view shown
    bool webView = false;       // v0.99.0: INFO > WEB view shown (Q4 = Option B)
    int resetRow = 0;           // 0 = RESET SETTINGS, 1 = FACTORY RESET
    ResetTarget resetTarget = ResetTarget::Settings;
    ResetStage resetStage = ResetStage::None;
  };
  const State& state() const { return st_; }
  const std::string& message() const { return message_; }
  // PLAY's pad position (drawn on IMU/PAD).
  void setPad(float x, float y) {
    padX_ = x;
    padY_ = y;
  }
  void setTiltState(int axis, bool off, bool hold) {  // v0.98.7; per axis v0.98.7.1
    tiltOff_[static_cast<size_t>(axis & 1)] = off;
    tiltHold_[static_cast<size_t>(axis & 1)] = hold;
  }

  // Every CC from the app's MIDI input (also when not learning): true when a
  // waiting row took it (it then does nothing else; while waiting, every CC
  // is kept from the sound, MORPHASE B.2).
  // v0.97.1.2 (MORPHASE v0.33, AEOLYRA): CCs in the first 200 ms after LEARN
  // are thrown away; a CC is learnt once its value is 8 or more away from
  // its base. The base is the CC's last value from before LEARN when one
  // came (a toggle pad: one press), else its first value after the 200 ms.
  bool learnCc(int cc, int value, double ms);
  static constexpr double kLearnDeafMs = 200.0;
  static constexpr int kLearnMove = 8;
  // The last value of a CC seen (-1: none since the start).
  int lastCcValue(int cc) const { return lastCc_[static_cast<size_t>(cc & 127)]; }
  bool learning() const { return st_.learning >= 0; }
  // Learn row destinations as the screen names them ("A FOLD", "LYRICS RESET").
  std::string entryName(const og::LearnEntry& e) const;
  static const char* switchLabel(og::LearnSwitch s);
  // v0.97.1.3: the list row a letter key jumps to (the next patch, after
  // `from`, whose name begins with it past its number), -1 none.
  int patchByLetter(char letter, int from) const;
  // The destinations a row steps through (the matrix's, the PAD, the switches).
  std::vector<og::LearnEntry> choices() const;

  // IN PORT, CHANNEL, CLOCK IN, PC MODE, PC MORPH (v0.97.1.4; v0.98.6.1: CLOCK
  // OUT went to OUT), GROVE DIN (v0.98.6.2, from OUT); then the learn rows.
  static constexpr int kMidiRows = 6;
  // v0.98.6.1 OUT: OUT PORT, OUT CHANNEL, OUT NOTES, OUT PROGRAM, CLOCK OUT.
  static constexpr int kOutRows = 5;
  static const char* gmName(int program);  // 1..128
  static constexpr int kLearnShown = 3;
  // v0.97.1.4: a program change while waiting to learn: a switch row takes it
  // (true: taken, it does nothing else).
  bool learnPc(int program, double ms);
  // The morph time the patch list sets (ms).
  float pickMorph() const { return pickMorph_; }
  int rowCount(int page) const;
  // v0.98.7 IMU/PAD: the rows, the left column then the right one.
  enum PadRow {
    kPadSource, kPadReturn, kPadSens, kPadDead, kPadCurve, kPadSmooth,
    kPadInvertX, kPadInvertY, kPadShake, kPadShakeLevel, kPadCalibrate, kPadReset, kPadRows  // v0.98.7.2: RESET
  };
  static constexpr int kPadLeftRows = 6;
  // CALIBRATE confirmed with Enter: the app takes it (the IMU's angle now).
  // v0.98.7.2: RESET confirmed: the centre back to the device level.
  bool takeResetRequest() {
    const bool r = resetRequest_;
    resetRequest_ = false;
    return r;
  }
  bool takeCalibrateRequest() {
    const bool r = calibrateRequest_;
    calibrateRequest_ = false;
    return r;
  }
  // v0.98.13: App coordination for settings reset and factory reset.
  bool takeSettingsResetApplied(og::SettingsResetResult& out);
  bool takeFactoryResetStart(og::AppPaths& outPaths, og::FactoryResetOptions& outOpt);
  void startFactoryResetWorker(const og::AppPaths& paths, const og::FactoryResetOptions& opt);
  bool takeFactoryResetFinished(og::FactoryResetResult& out);
  void finishFactoryResetUi(const og::FactoryResetResult& res, double ms);
  // v0.99.0: Web editor actions from SET > INFO > WEB.
  bool takeWebNewPinRequest() {
    const bool r = webNewPinRequest_;
    webNewPinRequest_ = false;
    return r;
  }
  bool takeWebRevokeRequest() {
    const bool r = webRevokeRequest_;
    webRevokeRequest_ = false;
    return r;
  }
  // v0.99.27: SET > INFO secret command loaded the unlisted 8-bit patch.
  bool takeSecretPatchLoaded(std::string& nameOut) {
    if (!secretLoadedPending_) return false;
    secretLoadedPending_ = false;
    nameOut = secretLoadedName_;
    return true;
  }
  bool secretFxActive(double ms) const { return ms < secretFxUntil_; }
  void reloadLanguages() { languages_.clear(); }
  void waitReset();
  // Test / og_uishot helpers.
  void setDiskSpaceOverrideForTest(uint64_t bytes) { diskOverride_ = bytes; }
  void setResetProgressForShot(og::ResetPhase phase, int done, int total);
  void setResetMessage(const std::string& msg) {
    message_ = msg;
    dirty_ = true;
  }
  void closeResetOnTabLeave();

 private:
  void changeRow(int dir, bool big);
  void enterRow();
  void startLearn(double ms);
  void applyKeyboard();
  void drawColumn(Canvas& c);
  void drawRow(Canvas& c, int y, const std::string& label, const std::string& value, bool sel, bool dim = false, Color vc = 0,
               int h = 10);
  // v0.98.7: a row between x0 and x1 (the two columns of IMU/PAD).
  void drawRowIn(Canvas& c, int x0, int x1, int y, const std::string& label, const std::string& value, bool sel, bool dim = false,
                 Color vc = 0, int h = 10);
  void drawKeyMap(Canvas& c, const Rect& r, int layout);
  void drawMidi(Canvas& c, double ms);
  void drawMidiOut(Canvas& c);  // v0.98.6.1
  void changeOutRow(int dir, bool big);
  void drawMidiBle(Canvas& c);  // v0.98.6.3
  void drawKeyboard(Canvas& c);
  void drawPad(Canvas& c);
  void drawAudio(Canvas& c);
  void drawLanguage(Canvas& c);
  void drawInfo(Canvas& c);
  void drawDisplay(Canvas& c);  // v0.98.3
  void drawCamera(Canvas& c);   // v0.98.10.2
  void drawLicense(Canvas& c);
  void drawResetView(Canvas& c);   // v0.98.13: INFO > RESET
  void drawWebView(Canvas& c);     // v0.99.0: INFO > WEB (ON/OFF, URL, mDNS, PIN, QR)
  void drawResetModal(Canvas& c);  // v0.98.13: 2-step confirm, low space, progress
  void handleResetModal(const KeyAction& a, double ms);
  void handleResetView(const KeyAction& a, double ms);
  void handleWebView(const KeyAction& a, double ms);
  void refreshResetPlan();
  og::AppPaths currentPaths() const;
  void drawPicker(Canvas& c);
  void handlePicker(const KeyAction& a);
  og::DeviceSettings dev() const { return synth_ ? synth_->device() : local_; }
  void setDev(const og::DeviceSettings& d);

  Fonts& fonts_;
  Synth* synth_;
  PlayScreen* play_;
  PlatformInfo* platform_;
  og::DeviceSettings local_;  // without an engine
  State st_;
  std::string message_;
  TextInput text_;
  std::vector<LanguageInfo> languages_;
  std::vector<std::string> license_;
  float padX_ = 0.0f, padY_ = 0.0f;
  bool calibrateRequest_ = false;  // v0.98.7
  bool resetRequest_ = false;      // v0.98.7.2
  std::array<bool, 2> tiltOff_{}, tiltHold_{};
  double now_ = 0.0;
  uint32_t bleSeen_ = 0;     // PlatformInfo::bleVersion drawn
  uint32_t webSeen_ = 0;     // v0.99.0: PlatformInfo::webVersion drawn
  bool webNewPinRequest_ = false;
  bool webRevokeRequest_ = false;
  SecretCodeTracker secretCode_;  // v0.99.27: Up Up Down Down Left Right Left Right B A on SET > INFO
  double secretFxStart_ = -1e9;
  double secretFxUntil_ = -1e9;
  bool secretLoadedPending_ = false;
  std::string secretLoadedName_;
  std::string qrUrl_;        // cached QR for SET > INFO > WEB
  int qrSize_ = 0;
  std::vector<uint8_t> qrModules_;
  bool dirty_ = true;
  bool midiLit_ = false;
  CameraView cam_;           // v0.98.10.2
  double camDrawnMs_ = -1e9;
  float pickMorph_ = 0.0f;  // v0.97.1.4: MORPH TIME in the patch list
  std::array<int, 128> learnBase_{};  // each CC's base this learn (-1 none yet)
  std::array<int, 128> lastCc_ = [] {  // each CC's last value, learning or not (-1 none)
    std::array<int, 128> a{};
    a.fill(-1);
    return a;
  }();
  // v0.98.13: settings reset and factory reset state & background worker.
  og::FactoryResetPlan resetPlan_;
  std::string resetBackupRel_;
  std::string resetError_;
  uint64_t diskOverride_ = std::numeric_limits<uint64_t>::max();
  bool settingsResetPending_ = false;
  void settingsResetDone(bool ok, const og::SettingsResetResult& res);  // v0.99.29 (S1)
  SaveOwner saveOwner_;
  og::SettingsResetResult settingsResetResult_;
  bool factoryStartPending_ = false;
  og::AppPaths factoryStartPaths_;
  og::FactoryResetOptions factoryStartOpt_;
  std::thread resetWorker_;
  bool resetWorkerActive_ = false;
  std::atomic<bool> resetWorkerDone_{false};
  std::atomic<uint8_t> resetPhase_{0};
  std::atomic<int> resetDone_{0};
  std::atomic<int> resetTotal_{1};
  int resetDrawnDone_ = -1;
  uint8_t resetDrawnPhase_ = 0;
  og::FactoryResetResult factoryResult_;
};

}  // namespace og::ui
