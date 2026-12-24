// Device / performance settings (SPEC 16: settings.json). Not part of any
// patch: loading, saving or randomizing a patch never changes them
// (SPEC 19 decision 4).
#pragma once

#include <string>
#include <vector>

#include "core/engine.h"
#include "mod/mod_types.h"
#include "perform/perform_types.h"

namespace og {

inline constexpr int kSettingsFormat = 4;  // 2: arp, pattern, glitch (v0.5); 3: pattern slot files 1..8 (v0.94.2); 4: SET (v0.97.1)
inline constexpr int kPatternFormat = 1;

// v0.97.1 (SET, UI_SPEC 14): what a MIDI Learn row does. Saved by name;
// the numbers are kept anyway (append only).
enum class LearnSwitch : uint8_t {
  None = 0,
  LyricsReset,  // VOICE: the next note sings the first syllable
  FreezeA,      // FREEZE of channel A / B / C (VOCODER, v0.99.35: GRANULAR too)
  FreezeB,
  FreezeC,
  Arp,          // the PLAY soft keys
  Latch,
  Hold,
  Glitch,
  Porta,        // the PLAY key C
  MuteA,        // the PLAY keys 1 / 2 / 3
  MuteB,
  MuteC,
  PatchNext,    // the PLAY keys 0 / 9
  PatchPrev,
  Panic,        // every voice off
  LoadPatch,    // v0.97.1.3: a chosen patch (LearnEntry::patch), as 9 / 0
  TapeStop,     // v0.98.5: the Tape Stop (fn+T)
  LoopRec,      // v0.98.9: the looper's main button (fn+Q: REC / PLAY / OVERDUB)
  LoopStop,     // PLAY / STOP (fn+E; cancels REC)
  LoopUndo,     // UNDO / REDO (fn+W)
  LoopClear,    // CLEAR (2x within 2 s, or held 1 s when momentary)
  LoopMute,     // MUTE on / off
  LoopClick,    // v0.98.9.2: CLICK off <-> last non-off mode (REC / ON)
};
inline constexpr int kLearnSwitchCount = 24;
const char* learnSwitchName(LearnSwitch s);  // "lyrics_reset", ...
bool learnSwitchFromName(const char* name, LearnSwitch& out);

enum class LearnKind : uint8_t { Dest = 0, PadX, PadY, Switch, Key, Tape };

// v0.98.4 (SPEC 10.4): the PERF > KEY values a CC can choose (LearnKind::Key):
// the CC's range split evenly over the choices. Saved by name ("key_lock" ..).
enum class LearnKey : uint8_t { Lock = 0, Root, Scale, Chord, Type };
inline constexpr int kLearnKeyCount = 5;
const char* learnKeyName(LearnKey k);  // "key_lock", ...
bool learnKeyFromName(const char* name, LearnKey& out);

// v0.98.5 (SPEC 10.3): the Tape Stop times a CC can set (LearnKind::Tape),
// over their whole range. Saved by name ("tape_stop_time" ..).
enum class LearnTape : uint8_t { StopTime = 0, StartTime };
inline constexpr int kLearnTapeCount = 2;
const char* learnTapeName(LearnTape t);
bool learnTapeFromName(const char* name, LearnTape& out);

// v0.99.25 (SET > DISPLAY THEME): UI colour preset (device + Web editor default).
// Saved by name ("glow", "offwhite", "cud", "high_contrast"); enum values are append-only.
enum class UiTheme : uint8_t {
  Glow = 0,
  OffWhite = 1,
  Cud = 2,
  HighContrast = 3,
};
inline constexpr int kUiThemeCount = 4;
const char* uiThemeName(UiTheme t);
const char* uiThemeLabel(UiTheme t);
const char* uiThemeShortLabel(UiTheme t);
bool uiThemeFromName(const char* name, UiTheme& out);

// One MIDI Learn row: a CC moves a value (a matrix destination, named after
// the channel's mode, or the PAD) or works a switch (value >= 64).
struct LearnEntry {
  int cc = -1;  // 0..127, -1 = not learnt yet
  LearnKind kind = LearnKind::Dest;
  ModDest dest = ModDest::None;
  LearnSwitch sw = LearnSwitch::None;
  LearnKey key = LearnKey::Lock;  // v0.98.4: LearnKind::Key
  LearnTape tape = LearnTape::StopTime;  // v0.98.5: LearnKind::Tape
  bool momentary = false;  // switches: on while >= 64 (else every >= 64 toggles)
  std::string patch;       // LOAD PATCH: the patch's id (as the ★ list: meta id, or "file:<name>")
  float morphMs = 0.0f;    // v0.97.1.4 LOAD PATCH: morph time (0 = the usual switch), 0..10000
  bool pc = false;         // v0.97.1.4: triggered by program change `cc` (a switch row), not a CC
  bool operator==(const LearnEntry& o) const {
    return cc == o.cc && kind == o.kind && dest == o.dest && sw == o.sw && key == o.key && tape == o.tape && momentary == o.momentary && patch == o.patch &&
           morphMs == o.morphMs && pc == o.pc;
  }
};
inline constexpr int kMaxLearn = 16;

// v0.97.1: the SET pages' device settings.
struct DeviceSettings {
  // KEYBOARD (v0.98.4: the scale layout, scale and key went to the patch: PERF > KEY)
  bool glitchToggle = false; // GLITCH soft key: while pressed / on-off
  bool tapeToggle = false;   // v0.98.5: fn+T (Tape Stop): while held / on-off
  bool portaLegato = false;  // what PORTA (key C) switches on: Always / LegatoOnly
  // MIDI
  std::string midiPort;      // the input port's name (v0.98.6: "" = every port)
  int midiChannel = 0;       // 0 = omni, 1..16
  // v0.98.6.1: where the MIDI clock (and start / stop) is taken from: off,
  // every port (clockInPort ""), or one port. The ARP follows it with
  // PERF > ARP CLK SYNC.
  bool clockInOn = false;
  std::string clockInPort;
  // v0.98.6.1: MIDI out. Off, every output port (outPort "") or one; the
  // channel 1..16; the notes sent: the ARP's (PERF > ARP MIDI OUT) or also
  // the keys played while the ARP is off; a GM program sent (0 = none,
  // 1..128); the clock (24 per quarter note, START / STOP with the ARP).
  bool outOn = false;
  std::string outPort;
  int outChannel = 1;
  bool outKeys = false;
  int outProgram = 0;
  bool clockOut = false;
  // v0.98.6.1 (the device): a DIN MIDI unit on the Grove port (its 5 V on,
  // /dev/ttyS0 at 31250 bps) while on.
  bool groveDin = false;
  bool ble = false;          // v0.98.6.3 (the device): BLE-MIDI (SET > MIDI > BLE), off by default
  // v0.98.6.3.1: BLE LATENCY: false = STABLE (15 ms, origenesis-ble-conn asks
  // for it; the default), true = LOW (the 7.5 ms an iPhone asks for).
  bool bleLowLatency = false;
  bool pcTable = false;      // v0.97.1.4 PC MODE: false = FOLDER (the folder's order), true = TABLE (the PC rows)
  float pcMorphMs = 0.0f;    // v0.97.1.4: morph time of program changes in FOLDER mode
  std::vector<LearnEntry> learn;
  // IMU / PAD
  bool padCenter = false;    // the PAD goes back to the centre when let go
  float tiltSens = 1.0f;     // 0.5 .. 2
  bool invertX = false, invertY = false;
  // v0.98.7 (SET > IMU/PAD, the device's IMU). SOURCE: the IMU when the device
  // has one (false) or the PAD (true).
  bool padSource = false;
  int tiltDead = 5;            // DEAD ZONE: % of the range ignored around the centre (0 = OFF, 5, 10, 15, 20, 30)
  bool tiltCurveExp = false;   // CURVE: LINEAR / EXP (gentle for small tilts, strong for large ones)
  int tiltSmooth = 1;          // SMOOTH: 0 LOW, 1 MID, 2 HIGH
  float tiltCenterX = 0.0f;    // the calibrated centre, degrees of tilt X / Y
  float tiltCenterY = 0.0f;
  int shakeAction = 0;         // SHAKE: what a shake does: 0 OFF, 1 GLITCH, 2 TAPE STOP
  int shakeLevel = 3;          // SHAKE LEVEL 1 .. 5: how hard a shake must be (1 = lightest)
  int tapeTilt = 0;            // PERF > TAPE TILT: 0 OFF, 1 X, 2 Y, 3 -X, 4 -Y (tilting that way slows the tape)
  // AUDIO
  int buffer = 256;          // frames per audio period (64 / 128 / 256 / 512), from the next start
  // v0.98.1 (the device): periods in the output buffer (2 .. 4), and the
  // output volume og_zero owns while it runs (dB of the codec's DAC, 0 = full;
  // fn + S / fn + D), one for the speaker and one for the headphones.
  int periods = 2;
  int volumeSpeaker = -6;       // v0.98.11.8 (was -13)
  int volumeHeadphones = -13;   // v0.98.11.8 (was -20)
  // v0.98.1.2 (the device): which microphone (AUTO: the headset's while
  // headphones are in, else the built-in one; BUILT-IN: always the built-in
  // one, for headphones without a microphone) and the codec's microphone gain
  // (dB of its PGA, 0 .. 42 in steps of 3).
  bool micBuiltIn = false;
  int micGainDb = 36;
  // v0.98.11.9 (SPEC 19 #149): the headset's microphone has a gain of its own
  // (its voice at 10 cm is about 6 dB under the built-in one's at 30 cm), 42 dB
  // by default (measured: voice peak -19 dBFS, the quiet -60 dBFS). MIC GAIN
  // shows and changes the gain of the microphone in use.
  int micGainHeadsetDb = 42;
  int micGain(bool headset) const { return headset ? micGainHeadsetDb : micGainDb; }
  int& micGain(bool headset) { return headset ? micGainHeadsetDb : micGainDb; }
  // v0.98.2.1 (SET > AUDIO VOLUME DISPLAY): the volume shown as 0..100
  // (false, the default) or in dB (true). Only the display: the volume
  // itself is kept in dB either way.
  bool volumeInDb = false;
  // v0.98.3.1 (SET > AUDIO SPEAKER EQ, the device): the speaker path's EQ
  // (cut below 200 Hz, a presence peak). Off by default until the author has
  // compared both on the device's speaker.
  bool speakerEq = false;
  // (SET > AUDIO CLOCK HOLD, the device): keep the CPU clock up while there is
  // sound (platform/zero/clock_hold.h). On: decided by the author after the
  // battery measurement (2026-12-24: no difference that could be measured).
  bool clockHold = true;
  // v0.98.3 (SET > DISPLAY SCREEN OFF): seconds without a key before the
  // screen goes dark (the sound goes on); 0 = never. 30 / 60 / 300.
  int screenOffSec = 60;
  // v0.99.25 (SET > DISPLAY THEME): UI colour preset.
  UiTheme uiTheme = UiTheme::Glow;
  // v0.99.26 (SET > DISPLAY BIG KNOB): show the large rotary knob overlay while
  // editing a value (default ON; OFF keeps only the small arc meter per row).
  bool bigKnob = true;
  // v0.99.27 (SET > DISPLAY LIZARD): show the idle screen-edge lizard easter egg
  // while audio plays without key input (default ON).
  bool lizard = true;
  // v0.98.10.2 (SET > CAMERA CAMERA MOD): false = AUTO (run the camera while
  // the patch uses a camera modulation source), true = OFF (keep camera
  // modulation sources at 0; taking photos in IMG > CAMERA still works).
  bool cameraModOff = false;
  // v0.98.8.1 (SMP > REC, settings.json "rec"): what the last take was set to.
  int recSource = 0;        // 0 MIC, 1 RESAMPLE
  int recMicStart = 1;      // 0 MANUAL, 1 THRESHOLD
  int recResampleStart = 0; // 0 MANUAL, 1 NOTE, 2 BARS
  int recThresholdDb = -30; // -60 .. -6
  int recBars = 4;          // 1, 2, 4, 8, 16
  // v0.99.0 (SET > INFO > WEB, settings.json "web"): built-in Web editor HTTP
  // server. Off by default (0 memory / 0 threads while off). Port is strictly
  // > 1024 (Store-compatible, no root / setcap).
  bool webEnabled = false;
  int webPort = 8910;
  bool operator==(const DeviceSettings& o) const;
};
void sanitize(DeviceSettings& d);

struct Settings {
  PerformSettings perform;   // pitch-bend range, portamento
  double tempo = 120.0;
  // v0.5: performance tools (SPEC 10.2, 10.3)
  ArpSettings arp;
  StepPattern pattern;       // the STEP pattern being edited
  int patternSlot = 0;       // 0..7, the slot it was loaded from
  GlitchSettings glitch;
  TapeStopSettings tapeStop;  // v0.98.5 (SPEC 10.3)
  LooperSettings looper;      // v0.98.9 (SPEC 10.4)
  // v0.95 (SPEC 19 #81): the ★ patches (meta ids, or "file:<name>" for a
  // patch without an id), the language ("en", "ja", ...; SET in v0.97) and
  // the author written into saved patches.
  std::vector<std::string> favorites;
  std::string language = "en";
  std::string author;
  DeviceSettings device;  // v0.97.1
  int format = kSettingsFormat;  // as read (0: none in the file)
};

struct SettingsIoResult {
  bool ok = false;
  bool unreadable = false;  // v0.99.29 (S3): the file is there but cannot be read (not: its content is broken)
  std::string error;
  std::vector<std::string> warnings;
};

SettingsIoResult settingsFromJson(const std::string& text, Settings& out);
std::string settingsToJson(const Settings& s, int indent = 2);
SettingsIoResult loadSettingsFile(const std::string& path, Settings& out);
bool saveSettingsFile(const std::string& path, const Settings& s, std::string* error = nullptr);

// Send the settings to an engine (as events).
void applySettings(Engine& engine, const Settings& s);

// STEP pattern slot files (Patterns/<1..8>.json from v0.94.2, <0..7> before):
// length, wrap and the 16 steps only (MORPHASE REF_ARP 3.3).
SettingsIoResult patternFromJson(const std::string& text, StepPattern& out);
std::string patternToJson(const StepPattern& p, int indent = 2);
SettingsIoResult loadPatternFile(const std::string& path, StepPattern& out);
bool savePatternFile(const std::string& path, const StepPattern& p, std::string* error = nullptr);
// "Patterns/4.json" for slot 3 (0-based; the screen says STEP 4), relative to
// the settings folder (v0.94.2: named like the screen, SPEC 19 #80).
std::string patternSlotPath(int slot);
// Settings written before format 3 named the slot files 0..7: renames them
// once to 1..8 (the highest first). Returns how many were renamed.
int migratePatternSlotFiles(const std::string& settingsDir);

const char* portaModeName(PortaMode m);
bool portaModeFromName(const char* name, PortaMode& out);

}  // namespace og
