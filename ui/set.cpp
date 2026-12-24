#include "set.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <cctype>
#include <fstream>

#include "disk_writer.h"
#include "config.h"
#include "core/scales.h"
#include "mod.h"
#include "play.h"
#include "qrcodegen/qrcodegen.hpp"
#include "web_security.h"

namespace og::ui {
namespace {

// Layout (1x pixels; the mockups at 3x).
constexpr int kColX = 7, kColW = 50, kColY = 21, kColH = 13, kColPitch = 14;
constexpr int kBodyX = 63, kBodyR = 312;
constexpr int kRowH = 10;

const char* const kPageNames[SetScreen::kPages] = {"MIDI", "KEYBOARD", "IMU/PAD", "AUDIO", "LANGUAGE", "DISPLAY", "CAMERA", "INFO"};
// v0.98.6.1: the General MIDI programs (SET > MIDI > OUT PROGRAM, a GM sound
// module such as the Unit MIDI's SAM2695).
const char* const kGmNames[128] = {
    "Acoustic Grand Piano", "Bright Acoustic Piano", "Electric Grand Piano", "Honky-tonk Piano", "Electric Piano 1",
    "Electric Piano 2", "Harpsichord", "Clavi", "Celesta", "Glockenspiel", "Music Box", "Vibraphone", "Marimba",
    "Xylophone", "Tubular Bells", "Dulcimer", "Drawbar Organ", "Percussive Organ", "Rock Organ", "Church Organ",
    "Reed Organ", "Accordion", "Harmonica", "Tango Accordion", "Acoustic Guitar (nylon)", "Acoustic Guitar (steel)",
    "Electric Guitar (jazz)", "Electric Guitar (clean)", "Electric Guitar (muted)", "Overdriven Guitar",
    "Distortion Guitar", "Guitar Harmonics", "Acoustic Bass", "Electric Bass (finger)", "Electric Bass (pick)",
    "Fretless Bass", "Slap Bass 1", "Slap Bass 2", "Synth Bass 1", "Synth Bass 2", "Violin", "Viola", "Cello",
    "Contrabass", "Tremolo Strings", "Pizzicato Strings", "Orchestral Harp", "Timpani", "String Ensemble 1",
    "String Ensemble 2", "SynthStrings 1", "SynthStrings 2", "Choir Aahs", "Voice Oohs", "Synth Voice",
    "Orchestra Hit", "Trumpet", "Trombone", "Tuba", "Muted Trumpet", "French Horn", "Brass Section", "SynthBrass 1",
    "SynthBrass 2", "Soprano Sax", "Alto Sax", "Tenor Sax", "Baritone Sax", "Oboe", "English Horn", "Bassoon",
    "Clarinet", "Piccolo", "Flute", "Recorder", "Pan Flute", "Blown Bottle", "Shakuhachi", "Whistle", "Ocarina",
    "Lead 1 (square)", "Lead 2 (sawtooth)", "Lead 3 (calliope)", "Lead 4 (chiff)", "Lead 5 (charang)",
    "Lead 6 (voice)", "Lead 7 (fifths)", "Lead 8 (bass + lead)", "Pad 1 (new age)", "Pad 2 (warm)",
    "Pad 3 (polysynth)", "Pad 4 (choir)", "Pad 5 (bowed)", "Pad 6 (metallic)", "Pad 7 (halo)", "Pad 8 (sweep)",
    "FX 1 (rain)", "FX 2 (soundtrack)", "FX 3 (crystal)", "FX 4 (atmosphere)", "FX 5 (brightness)", "FX 6 (goblins)",
    "FX 7 (echoes)", "FX 8 (sci-fi)", "Sitar", "Banjo", "Shamisen", "Koto", "Kalimba", "Bag pipe", "Fiddle",
    "Shanai", "Tinkle Bell", "Agogo", "Steel Drums", "Woodblock", "Taiko Drum", "Melodic Tom", "Synth Drum",
    "Reverse Cymbal", "Guitar Fret Noise", "Breath Noise", "Seashore", "Bird Tweet", "Telephone Ring", "Helicopter",
    "Applause", "Gunshot"};
const char* const kNoteNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
constexpr int kBuffers[] = {64, 128, 256, 512};

const char* const kSwitchLabels[og::kLearnSwitchCount] = {
    "—",            "LYRICS RESET", "A FREEZE",   "B FREEZE",   "C FREEZE", "ARP",
    "LATCH",        "HOLD",         "GLITCH",     "PORTA",      "MUTE A",   "MUTE B",
    "MUTE C",       "PATCH +",      "PATCH −",    "PANIC",      "LOAD PATCH", "TAPE STOP",
    "LOOP REC/DUB", "LOOP STOP",    "LOOP UNDO",  "LOOP CLEAR", "LOOP MUTE", "LOOP CLICK"};

std::string buildDate() {
  // __DATE__ is "Nov 15 2026".
  static const char* const kMon[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  const char* d = __DATE__;
  int m = 0;
  for (int i = 0; i < 12; ++i)
    if (std::strncmp(d, kMon[i], 3) == 0) m = i + 1;
  char buf[16];
  std::snprintf(buf, sizeof buf, "%.4s-%02d-%02d", d + 7, m, std::atoi(d + 4));
  return buf;
}

// v0.97.1.4: a morph time ("CUT" for 0: the usual switch).
std::string morphText(float ms) {
  if (ms <= 0.0f) return "0 (CUT)";
  char buf[16];
  std::snprintf(buf, sizeof buf, "%.1f s", static_cast<double>(ms) / 1000.0);
  return buf;
}

std::string signedText(float v, const char* fmt) {
  char buf[24];
  std::snprintf(buf, sizeof buf, fmt, static_cast<double>(v));
  return buf;
}

}  // namespace

SetScreen::SetScreen(Fonts& fonts, Synth* synth, PlayScreen* play, PlatformInfo* platform)
    : fonts_(fonts), synth_(synth), play_(play), platform_(platform) {}

SetScreen::~SetScreen() { waitReset(); }

void SetScreen::waitReset() {
  if (resetWorker_.joinable()) resetWorker_.join();
}

void SetScreen::closeResetOnTabLeave() {
  if (st_.resetStage != ResetStage::None && st_.resetStage != ResetStage::Running) {
    st_.resetStage = ResetStage::None;
    dirty_ = true;
  }
}

og::AppPaths SetScreen::currentPaths() const {
  og::AppPaths p;
  if (synth_) {
    p.dataDir = !synth_->settingsDir().empty() ? synth_->settingsDir() : synth_->resourceDir();
    p.factoryDir = synth_->factoryDir();
  }
  if (p.factoryDir.empty() && !p.dataDir.empty()) {
    p = og::resolveAppPaths(p.dataDir);
  }
  return p;
}

void SetScreen::refreshResetPlan() {
  og::FactoryResetOptions opt;
  opt.keepLanguage = true;
  opt.defaultBuffer = synth_ ? synth_->defaultBuffer() : 0;
  opt.defaultPeriods = synth_ ? synth_->defaultPeriods() : 0;
  opt.overrideAvailableBytes = diskOverride_;
  resetPlan_ = og::planFactoryReset(currentPaths(), opt);
}

void SetScreen::settingsResetDone(bool ok, const og::SettingsResetResult& res) {
  dirty_ = true;
  if (!ok) {
    if (synth_) synth_->resumeSaves();
    resetError_ = failedText("reset.error_note");  // (the save's error is in the log)
    st_.resetStage = ResetStage::Error;
    return;
  }
  if (synth_) synth_->settingsReplaced();
  settingsResetResult_ = res;
  settingsResetPending_ = true;
  const int running = platform_ ? platform_->period : res.applied.device.buffer;
  if (running != res.applied.device.buffer) {
    message_ = res.backupRel.empty() ? tr("reset.settings_done_restart_nobak") : trf("reset.settings_done_restart", {res.backupRel});
  } else {
    message_ = res.backupRel.empty() ? tr("reset.settings_done_nobak") : trf("reset.settings_done", {res.backupRel});
  }
}

bool SetScreen::takeSettingsResetApplied(og::SettingsResetResult& out) {
  if (!settingsResetPending_) return false;
  settingsResetPending_ = false;
  out = std::move(settingsResetResult_);
  settingsResetResult_ = og::SettingsResetResult{};
  return true;
}

bool SetScreen::takeFactoryResetStart(og::AppPaths& outPaths, og::FactoryResetOptions& outOpt) {
  if (!factoryStartPending_) return false;
  factoryStartPending_ = false;
  outPaths = factoryStartPaths_;
  outOpt = factoryStartOpt_;
  return true;
}

void SetScreen::startFactoryResetWorker(const og::AppPaths& paths, const og::FactoryResetOptions& opt) {
  waitReset();
  resetWorkerActive_ = true;
  resetWorkerDone_.store(false, std::memory_order_release);
  resetPhase_.store(static_cast<uint8_t>(og::ResetPhase::Staging), std::memory_order_relaxed);
  resetDone_.store(0, std::memory_order_relaxed);
  resetTotal_.store(std::max(1, resetPlan_.factoryFiles), std::memory_order_relaxed);
  resetDrawnDone_ = -1;
  resetDrawnPhase_ = 0;
  st_.resetStage = ResetStage::Running;
  dirty_ = true;
  resetWorker_ = std::thread([this, paths, opt] {
    og::waitForDiskWrites();  // v0.99.29 (S1): the last settings go into the backup
    factoryResult_ = og::runFactoryReset(paths, opt, [this](const og::ResetProgress& pr) {
      resetPhase_.store(static_cast<uint8_t>(pr.phase), std::memory_order_relaxed);
      resetDone_.store(pr.done, std::memory_order_relaxed);
      resetTotal_.store(std::max(1, pr.total), std::memory_order_relaxed);
    });
    resetWorkerDone_.store(true, std::memory_order_release);
  });
}

bool SetScreen::takeFactoryResetFinished(og::FactoryResetResult& out) {
  if (!resetWorkerActive_ || !resetWorkerDone_.load(std::memory_order_acquire)) return false;
  if (resetWorker_.joinable()) resetWorker_.join();
  resetWorkerActive_ = false;
  out = std::move(factoryResult_);
  factoryResult_ = og::FactoryResetResult{};
  return true;
}

void SetScreen::finishFactoryResetUi(const og::FactoryResetResult& res, double /*ms*/) {
  st_.resetStage = ResetStage::None;
  refreshResetPlan();
  if (res.ok) {
    const int running = platform_ ? platform_->period : res.applied.device.buffer;
    if (running != res.applied.device.buffer) {
      message_ = trf("reset.factory_done_restart", {res.backupRel});
    } else {
      message_ = trf("reset.factory_done", {res.backupRel});
    }
  } else {
    std::fprintf(stderr, "reset: %s\n", res.error.c_str());
    og::clearWriteFault();
    resetError_ = failedText("reset.error_note");
    st_.resetStage = res.lowSpace ? ResetStage::LowSpace : ResetStage::Error;
  }
  dirty_ = true;
}

void SetScreen::setResetProgressForShot(og::ResetPhase phase, int done, int total) {
  st_.page = Info;
  st_.resetView = true;
  st_.resetRow = 1;
  st_.resetTarget = ResetTarget::Factory;
  st_.resetStage = ResetStage::Running;
  resetPhase_.store(static_cast<uint8_t>(phase), std::memory_order_relaxed);
  resetDone_.store(done, std::memory_order_relaxed);
  resetTotal_.store(std::max(1, total), std::memory_order_relaxed);
  dirty_ = true;
}

const char* SetScreen::switchLabel(og::LearnSwitch s) {
  const int i = static_cast<int>(s);
  return i >= 0 && i < og::kLearnSwitchCount ? kSwitchLabels[i] : "—";
}

std::string SetScreen::entryName(const og::LearnEntry& e) const {
  if (e.kind == og::LearnKind::Switch && e.sw == og::LearnSwitch::LoadPatch) {
    // v0.97.1.3: LOAD + the patch's name; a patch no longer there says so.
    if (e.patch.empty()) return std::string("LOAD → ") + tr("set.pick_hint");
    const int i = synth_ ? synth_->findPatch(e.patch) : -1;
    if (i < 0) return "LOAD " + tr("set.patch_missing");
    return "LOAD " + synth_->library()[static_cast<size_t>(i)].name;
  }
  switch (e.kind) {
    case og::LearnKind::Switch: return switchLabel(e.sw);
    case og::LearnKind::PadX: return "PAD X";
    case og::LearnKind::PadY: return "PAD Y";
    case og::LearnKind::Key: {  // v0.98.4: PERF > KEY
      static const char* const k[og::kLearnKeyCount] = {"KEY LOCK", "KEY ROOT", "KEY SCALE", "KEY CHORD", "KEY TYPE"};
      return k[static_cast<int>(e.key) % og::kLearnKeyCount];
    }
    case og::LearnKind::Tape:  // v0.98.5: PERF > TAPE
      return e.tape == og::LearnTape::StopTime ? "TAPE STOP TIME" : "TAPE START TIME";
    default: break;
  }
  if (!synth_) return og::modDestInfo(e.dest).name;
  return modDestLabel(synth_->patch(), e.dest);
}

std::vector<og::LearnEntry> SetScreen::choices() const {
  std::vector<og::LearnEntry> out;
  for (int d = static_cast<int>(og::ModDest::ChALevel); d < og::kModDestCount; ++d) {
    const og::ModDest md = static_cast<og::ModDest>(d);
    if (md == og::ModDest::Level || md == og::ModDest::Pan) continue;
    if (synth_ && synth_->destValue(md) < 0.0f) continue;  // nothing there in this patch
    og::LearnEntry e;
    e.dest = md;
    out.push_back(e);
  }
  for (og::LearnKind k : {og::LearnKind::PadX, og::LearnKind::PadY}) {
    og::LearnEntry e;
    e.kind = k;
    out.push_back(e);
  }
  for (int k = 0; k < og::kLearnKeyCount; ++k) {  // v0.98.4: PERF > KEY
    og::LearnEntry e;
    e.kind = og::LearnKind::Key;
    e.key = static_cast<og::LearnKey>(k);
    out.push_back(e);
  }
  for (int k = 0; k < og::kLearnTapeCount; ++k) {  // v0.98.5: PERF > TAPE
    og::LearnEntry e;
    e.kind = og::LearnKind::Tape;
    e.tape = static_cast<og::LearnTape>(k);
    out.push_back(e);
  }
  for (int s = 1; s < og::kLearnSwitchCount; ++s) {
    og::LearnEntry e;
    e.kind = og::LearnKind::Switch;
    e.sw = static_cast<og::LearnSwitch>(s);
    out.push_back(e);
  }
  return out;
}

int SetScreen::rowCount(int page) const {
  switch (page) {
    case Midi:
      if (st_.ble) return 2;  // v0.98.6.3: BLE MIDI; v0.98.6.3.1: BLE LATENCY
      return st_.out ? kOutRows : kMidiRows + static_cast<int>(dev().learn.size());
    case Keyboard: return 6;
    case Pad: return kPadRows;  // v0.98.7
    case Audio: return 6;  // BUFFER, MIC, MIC GAIN (v0.98.1.2), VOLUME DISPLAY (v0.98.2.1), SPEAKER EQ (v0.98.3.1), CLOCK HOLD
    case Language: return static_cast<int>(languages_.size()) + 1;
    case Display: return 4;  // v0.99.25: THEME; v0.98.3: SCREEN OFF; v0.99.26: BIG KNOB; v0.99.27: LIZARD
    case Camera: return 1;   // v0.98.10.2: CAMERA MOD
    default: return 0;
  }
}

void SetScreen::setDev(const og::DeviceSettings& d) {
  if (synth_)
    synth_->setDevice(d);
  else
    local_ = d;
  dirty_ = true;
}

void SetScreen::applyKeyboard() {
  if (!play_) return;
  const og::DeviceSettings d = dev();
  KeyboardSettings k = play_->keyboard();
  k.glitchToggle = d.glitchToggle;
  k.tapeToggle = d.tapeToggle;  // v0.98.5
  play_->setKeyboard(k);
}

// --- Keys -------------------------------------------------------------------------

void SetScreen::handle(const KeyAction& a, double ms) {
  now_ = ms;
  dirty_ = true;
  if (text_.active()) {
    if (text_.handle(a) == TextInput::State::Done && synth_) synth_->setAuthor(text_.text());
    return;
  }
  if (a.type == KeyAction::Release) return;
  const bool press = a.type == KeyAction::Press;
  const Arrow ar = arrowOf(a.key);
  message_.clear();
  if (st_.resetStage != ResetStage::None) {
    handleResetModal(a, ms);
    return;
  }
  if (st_.picker) {
    handlePicker(a);
    return;
  }
  if (st_.license) {
    if (press && a.key == Key::Esc) st_.license = false;
    if (ar == Arrow::Up || ar == Arrow::Down) {
      const int n = static_cast<int>(license_.size());
      st_.licenseTop = std::clamp(st_.licenseTop + (ar == Arrow::Up ? -1 : 1) * (a.shift() ? 10 : 1), 0, std::max(0, n - 12));
    }
    return;
  }
  if (st_.resetView) {
    handleResetView(a, ms);
    return;
  }
  if (st_.webView) {
    handleWebView(a, ms);
    return;
  }
  if (languages_.empty() && synth_) languages_ = listLanguages(findLangDir(synth_->resourceDir()));
  if (!st_.body) {
    // v0.99.27: allow starting the SET > INFO secret command with fn+Up directly
    // without leaving INFO, or entering INFO with Right / Enter.
    if (st_.page == Info && press && a.fn() && ar == Arrow::Up) {
      st_.body = true;
      secretCode_.reset();
      secretCode_.feed(a.key);
      return;
    }
    // The page column.
    if (ar == Arrow::Up || ar == Arrow::Down) {
      st_.page = (st_.page + (ar == Arrow::Up ? kPages - 1 : 1)) % kPages;  // v0.98.9.4: wraps around
      secretCode_.reset();
    } else if (press && (ar == Arrow::Right || a.key == Key::Enter) && (rowCount(st_.page) > 0 || st_.page == Info)) {
      st_.body = true;
      secretCode_.reset();
    }
    return;
  }
  if (st_.calibrateAsk || st_.resetAsk) {  // v0.98.7: CALIBRATE (v0.98.7.2: RESET): Enter does it, any other key cancels
    if (press && a.key == Key::Enter) (st_.calibrateAsk ? calibrateRequest_ : resetRequest_) = true;
    st_.calibrateAsk = st_.resetAsk = false;
    return;
  }
  if (press && a.key == Key::Esc) {
    if (st_.learning >= 0) {
      startLearn(ms);  // ESC also stops waiting
      return;
    }
    st_.body = false;
    secretCode_.reset();
    return;
  }
  if (st_.page == Info) {
    if (press && !a.ctrl() && !a.alt() && secretCode_.feed(a.key)) {
      og::Patch sp;
      og::PatchMeta sm;
      if (makeSecretChipPatch(sp, sm)) {
        if (synth_) synth_->loadTransientPatch(sp, sm);
        secretFxStart_ = ms;
        secretFxUntil_ = ms + 2400.0;
        secretLoadedPending_ = true;
        secretLoadedName_ = sp.name[0] ? std::string(sp.name.data()) : std::string("8-Bit Chiptune Arp");
      }
    }
    return;
  }
  const bool ble = st_.page == Midi && st_.ble;  // v0.98.6.3
  const bool out = st_.page == Midi && (st_.out || ble);  // v0.98.6.1
  int& row = ble ? st_.bleRow : out ? st_.outRow : st_.row[static_cast<size_t>(st_.page)];
  const int n = rowCount(st_.page);
  if (ar == Arrow::Up || ar == Arrow::Down) {
    row = std::clamp(row + (ar == Arrow::Up ? -1 : 1), 0, std::max(0, n - 1));
    if (st_.page == Midi && !out && row >= kMidiRows) {
      const int i = row - kMidiRows;
      if (i < st_.learnTop) st_.learnTop = i;
      if (i >= st_.learnTop + kLearnShown) st_.learnTop = i - kLearnShown + 1;
    }
  } else if (ar == Arrow::Left || ar == Arrow::Right) {
    changeRow(ar == Arrow::Left ? -1 : 1, a.shift());
  } else if (press && a.key == Key::Enter) {
    if (!out) enterRow();
  } else if (press && a.key == Key::Del && st_.page == Midi && !out && row >= kMidiRows) {
    softKey(1, a, ms);  // CLEAR
  }
}

void SetScreen::changeRow(int dir, bool big) {
  og::DeviceSettings d = dev();
  const int row = st_.row[static_cast<size_t>(st_.page)];
  switch (st_.page) {
    case Midi:
      if (st_.ble) {  // v0.98.6.3: BLE MIDI OFF / ON; v0.98.6.3.1: BLE LATENCY STABLE / LOW
        const int state = platform_ ? platform_->ble : -1;
        if (state < 0) return;
        if (st_.bleRow == 0) {
          d.ble = dir > 0;
        } else {
          // v0.98.12.1: BLE LATENCY requires BLE ON and the system setup (origenesis-ble-conn).
          if (!d.ble || !platform_ || !platform_->bleConn || platform_->bleWarning) return;
          d.bleLowLatency = dir > 0;
        }
        setDev(d);
        return;
      }
      if (st_.out) {
        changeOutRow(dir, big);
        return;
      }
      if (row == 0) {
        // v0.98.6: ALL ("") first, then the ports there now (and SET's own
        // while it is unplugged, so it can be stepped away from).
        std::vector<std::string> ports{std::string()};
        if (platform_) ports.insert(ports.end(), platform_->midiPorts.begin(), platform_->midiPorts.end());
        if (std::find(ports.begin(), ports.end(), d.midiPort) == ports.end()) ports.insert(ports.begin() + 1, d.midiPort);
        if (ports.size() == 1) {
          message_ = tr("set.no_ports");
          return;
        }
        int i = 0;
        for (size_t k = 0; k < ports.size(); ++k)
          if (ports[k] == d.midiPort) i = static_cast<int>(k);
        i = (i + dir + static_cast<int>(ports.size())) % static_cast<int>(ports.size());
        d.midiPort = ports[static_cast<size_t>(i)];
      } else if (row == 1) {
        d.midiChannel = std::clamp(d.midiChannel + dir, 0, 16);
      } else if (row == 2) {
        // v0.98.6.1: CLOCK IN's port: OFF, ALL, the ports there (and SET's own while unplugged).
        std::vector<std::string> opts{"\x01", std::string()};
        if (platform_) opts.insert(opts.end(), platform_->midiPorts.begin(), platform_->midiPorts.end());
        const std::string now = d.clockInOn ? d.clockInPort : std::string("\x01");
        if (std::find(opts.begin(), opts.end(), now) == opts.end()) opts.insert(opts.begin() + 2, now);
        int i = 0;
        for (size_t k = 0; k < opts.size(); ++k)
          if (opts[k] == now) i = static_cast<int>(k);
        i = std::clamp(i + dir, 0, static_cast<int>(opts.size()) - 1);
        d.clockInOn = i != 0;
        d.clockInPort = i == 0 ? std::string() : opts[static_cast<size_t>(i)];
      } else if (row == 3) {  // v0.97.1.4
        d.pcTable = dir > 0;
      } else if (row == 4) {
        d.pcMorphMs = std::clamp(d.pcMorphMs + static_cast<float>(dir) * (big ? 1000.0f : 100.0f), 0.0f, 10000.0f);
      } else if (row == 5) {  // v0.98.6.2: GROVE DIN (the Unit MIDI both ways)
        d.groveDin = dir > 0;
      } else {
        // A learn row: its destination steps through the choices.
        og::LearnEntry& e = d.learn[static_cast<size_t>(row - kMidiRows)];
        const std::vector<og::LearnEntry> ch = choices();
        int at = -1;
        for (size_t k = 0; k < ch.size(); ++k)
          if (ch[k].kind == e.kind && ch[k].dest == e.dest && ch[k].sw == e.sw) at = static_cast<int>(k);
        const int stepN = big ? 10 : 1;
        at = at < 0 ? 0 : std::clamp(at + dir * stepN, 0, static_cast<int>(ch.size()) - 1);
        const bool mom = e.momentary;
        const int cc = e.cc;
        e = ch[static_cast<size_t>(at)];
        e.cc = cc;
        e.momentary = mom;
      }
      break;
    case Keyboard:
      if (row == 0) {  // v0.98.4: APPLY TO MIDI IN (the scale lock and chord mode of PERF > KEY)
        if (synth_) synth_->setKeyMidiIn(dir > 0);
        dirty_ = true;
        return;
      } else if (row == 1) {
        if (synth_) synth_->setChordWindow(std::clamp(synth_->chordWindow() + static_cast<float>(dir * (big ? 25 : 5)), 0.0f, 150.0f));
        dirty_ = true;
        return;
      } else if (row == 2) {
        if (synth_) synth_->setBendRange(synth_->bendRange() + static_cast<float>(dir * (big ? 12 : 1)));
        dirty_ = true;
        return;
      } else if (row == 3) {
        if (synth_) synth_->setPortaTime(synth_->portaTime() + static_cast<float>(dir * (big ? 100 : 10)));
        dirty_ = true;
        return;
      } else if (row == 4) {
        d.portaLegato = dir > 0;
      } else {
        d.glitchToggle = dir > 0;
      }
      break;
    case Pad:  // v0.98.7: two columns (padRowName)
      if (row == kPadSource) {
        if (!platform_ || !platform_->imu) {
          message_ = tr("set.no_imu");
          return;
        }
        d.padSource = dir > 0;
      }
      if (row == kPadReturn) d.padCenter = dir > 0;
      if (row == kPadSens) d.tiltSens = std::round((d.tiltSens + static_cast<float>(dir) * (big ? 0.5f : 0.1f)) * 10.0f) / 10.0f;
      if (row == kPadDead) {
        static const int kDead[] = {0, 5, 10, 15, 20, 30};
        int i = 0;
        for (int k = 0; k < 6; ++k)
          if (kDead[k] == d.tiltDead) i = k;
        d.tiltDead = kDead[std::clamp(i + dir, 0, 5)];
      }
      if (row == kPadCurve) d.tiltCurveExp = dir > 0;
      if (row == kPadSmooth) d.tiltSmooth = std::clamp(d.tiltSmooth + dir, 0, 2);
      if (row == kPadInvertX) d.invertX = dir > 0;
      if (row == kPadInvertY) d.invertY = dir > 0;
      if (row == kPadShake) d.shakeAction = std::clamp(d.shakeAction + dir, 0, 2);
      if (row == kPadShakeLevel) d.shakeLevel = std::clamp(d.shakeLevel + dir, 1, 5);
      if (row == kPadCalibrate || row == kPadReset) {
        if (dir > 0) enterRow();
        return;
      }
      break;
    case Display: {
      if (row == 0) {  // v0.99.25: THEME (GLOW / OFF-WHITE / CUD / HIGH CONTRAST)
        const int cur = static_cast<int>(d.uiTheme);
        const int next = (cur + (dir > 0 ? 1 : -1) + og::kUiThemeCount) % og::kUiThemeCount;
        d.uiTheme = static_cast<og::UiTheme>(next);
        theme::apply(d.uiTheme);
        break;
      }
      if (row == 2) {  // v0.99.26: BIG KNOB (ON / OFF)
        d.bigKnob = dir > 0;
        break;
      }
      if (row == 3) {  // v0.99.27: LIZARD (ON / OFF)
        d.lizard = dir > 0;
        break;
      }
      // v0.98.3: SCREEN OFF  OFF / 30s / 1m / 5m
      static const int kOff[] = {0, 30, 60, 300};
      int i = 2;
      for (int k = 0; k < 4; ++k)
        if (kOff[k] == d.screenOffSec) i = k;
      d.screenOffSec = kOff[std::clamp(i + dir, 0, 3)];
      break;
    }
    case Camera: {  // v0.98.10.2: CAMERA MOD  AUTO / OFF
      const bool hasCam = cam_.status != CameraView::Status::NoCamera || (platform_ && platform_->camera);
      if (!hasCam) {
        message_ = tr("set.camera_device_only");
        return;
      }
      d.cameraModOff = dir > 0;
      break;
    }
    case Audio: {
      if (row == 3) {  // v0.98.2.1: VOLUME DISPLAY (every platform keeps it; only the device shows a volume)
        d.volumeInDb = dir > 0;
        break;
      }
      if (row == 4) {  // v0.98.3.1: SPEAKER EQ (every platform keeps it; only the device's speaker uses it)
        d.speakerEq = dir > 0;
        break;
      }
      if (row == 5) {  // CLOCK HOLD (every platform keeps it; only the device has a clock to hold)
        d.clockHold = dir > 0;
        break;
      }
      if (row >= 1) {  // v0.98.1.2: MIC, MIC GAIN (the device sets the codec)
        if (!platform_ || !platform_->micControl) {
          message_ = tr("set.mic_device_only");
          return;
        }
        if (row == 1) d.micBuiltIn = dir > 0;
        if (row == 2) {  // v0.98.11.9: the microphone in use
          const bool hs = !d.micBuiltIn && platform_->micHeadset;
          d.micGain(hs) = std::clamp(d.micGain(hs) + dir * 3, 0, 42);
        }
        break;
      }
      int i = 0;
      for (int k = 0; k < 4; ++k)
        if (kBuffers[k] == d.buffer) i = k;
      d.buffer = kBuffers[std::clamp(i + dir, 0, 3)];
      if (platform_ && d.buffer != platform_->period) message_ = tr("set.next_start");
      break;
    }
    case Language:
      return;
    default: return;
  }
  setDev(d);
  if (st_.page == Keyboard) applyKeyboard();
}

void SetScreen::enterRow() {
  const int row = st_.row[static_cast<size_t>(st_.page)];
  if (st_.page == Pad && row == kPadCalibrate) {  // v0.98.7: asks first (MORPHASE, C.P.S.)
    if (!platform_ || !platform_->imu) {
      message_ = tr("tilt.no_imu");
      return;
    }
    st_.calibrateAsk = true;
    return;
  }
  if (st_.page == Pad && row == kPadReset) {  // v0.98.7.2: the centre back to the device level, asked first
    const og::DeviceSettings d = dev();
    if (d.tiltCenterX == 0.0f && d.tiltCenterY == 0.0f) {
      message_ = tr("tilt.not_calibrated");
      return;
    }
    st_.resetAsk = true;
    return;
  }
  if (st_.page == Midi && row >= kMidiRows) {
    og::DeviceSettings d = dev();
    og::LearnEntry& e = d.learn[static_cast<size_t>(row - kMidiRows)];
    if (e.kind == og::LearnKind::Switch && e.sw == og::LearnSwitch::LoadPatch) {
      // v0.97.1.3: the patch list (the row's patch selected).
      if (!synth_ || synth_->patchCount() == 0) {
        message_ = tr("set.no_patches");
        return;
      }
      st_.picker = true;
      pickMorph_ = e.morphMs;
      st_.pickRow = std::max(0, synth_->findPatch(e.patch));
      st_.pickTop = std::max(0, st_.pickRow - 3);
    } else if (e.kind == og::LearnKind::Switch) {
      e.momentary = !e.momentary;
      setDev(d);
    }
  } else if (st_.page == Language) {
    if (row < static_cast<int>(languages_.size())) {
      const LanguageInfo& l = languages_[static_cast<size_t>(row)];
      std::string err;
      if (synth_ && setLanguage(findLangDir(synth_->resourceDir()), l.code, &err)) {
        fonts_.setCjkFirst(languageFont());
        synth_->setLanguageCode(l.code);
        message_ = trf("set.language_set", {l.name});
      }
    } else {
      text_.begin(synth_ ? synth_->author() : std::string(), 24);
    }
  } else if (st_.page == Display && row == 0) {
    changeRow(+1, false);
  } else if (st_.page == Display && row == 2) {
    og::DeviceSettings d = dev();
    d.bigKnob = !d.bigKnob;
    setDev(d);
  } else if (st_.page == Display && row == 3) {  // v0.99.35: as THEME and BIG KNOB
    og::DeviceSettings d = dev();
    d.lizard = !d.lizard;
    setDev(d);
  }
}

int SetScreen::patchByLetter(char letter, int from) const {
  if (!synth_) return -1;
  const auto& lib = synth_->library();
  const int n = static_cast<int>(lib.size());
  const char want = static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
  for (int k = 1; k <= n; ++k) {
    const int i = (from + k) % n;
    const std::string& name = lib[static_cast<size_t>(i)].name;
    size_t p = 0;  // past the number ("03 FM Electric Piano")
    while (p < name.size() && (std::isdigit(static_cast<unsigned char>(name[p])) || name[p] == ' ' || name[p] == '_')) ++p;
    if (p < name.size() && std::tolower(static_cast<unsigned char>(name[p])) == want) return i;
  }
  return -1;
}

void SetScreen::handlePicker(const KeyAction& a) {
  const bool press = a.type == KeyAction::Press;
  const int n = synth_ ? synth_->patchCount() : 0;
  const Arrow ar = arrowOf(a.key);
  constexpr int kShown = 7;
  auto keepVisible = [&] {
    if (st_.pickRow < st_.pickTop) st_.pickTop = st_.pickRow;
    if (st_.pickRow >= st_.pickTop + kShown) st_.pickTop = st_.pickRow - kShown + 1;
  };
  if (press && a.key == Key::Esc) {
    st_.picker = false;
  } else if (ar == Arrow::Up || ar == Arrow::Down) {
    // Here F / Z / X / C are arrows (as on every list); other letters jump.
    st_.pickRow = std::clamp(st_.pickRow + (ar == Arrow::Up ? -1 : 1) * (a.shift() ? kShown : 1), 0, std::max(0, n - 1));
    keepVisible();
  } else if (ar == Arrow::Left || ar == Arrow::Right) {  // v0.97.1.4: MORPH TIME
    pickMorph_ = std::clamp(pickMorph_ + (ar == Arrow::Left ? -1.0f : 1.0f) * (a.shift() ? 1000.0f : 100.0f), 0.0f, 10000.0f);
  } else if (press && a.key == Key::Enter && n > 0) {
    og::DeviceSettings d = dev();
    const int row = st_.row[Midi] - kMidiRows;
    if (row >= 0 && row < static_cast<int>(d.learn.size())) {
      d.learn[static_cast<size_t>(row)].patch = synth_->patchKey(st_.pickRow);
      d.learn[static_cast<size_t>(row)].morphMs = pickMorph_;
      setDev(d);
      message_ = trf("set.patch_chosen", {synth_->library()[static_cast<size_t>(st_.pickRow)].name});
    }
    st_.picker = false;
  } else if (press && ar == Arrow::None) {
    const char ch = TextInput::charFor(a.key, 0);  // a letter: the next patch beginning with it
    if (std::isalpha(static_cast<unsigned char>(ch))) {
      const int i = patchByLetter(ch, st_.pickRow);
      if (i >= 0) {
        st_.pickRow = i;
        keepVisible();
      }
    }
  }
}

void SetScreen::startLearn(double ms) {
  og::DeviceSettings d = dev();
  if (st_.learning >= 0) {
    // LEARN (or ESC) again: stop waiting; a row that never got a CC goes.
    const int i = st_.learning;
    st_.learning = -1;
    if (i < static_cast<int>(d.learn.size()) && d.learn[static_cast<size_t>(i)].cc < 0) {
      d.learn.erase(d.learn.begin() + i);
      setDev(d);
      st_.row[Midi] = std::max(0, std::min(st_.row[Midi], rowCount(Midi) - 1));
    }
    message_ = tr("set.learn_cancelled");
    return;
  }
  int& row = st_.row[Midi];
  if (st_.body && row >= kMidiRows) {
    st_.learning = row - kMidiRows;  // a row of its own: its CC again
  } else {
    if (static_cast<int>(d.learn.size()) >= og::kMaxLearn) {
      message_ = tr("set.learn_full");
      return;
    }
    og::LearnEntry e;
    const og::ModDest last = synth_ ? synth_->lastDest() : og::ModDest::None;
    if (last != og::ModDest::None && (!synth_ || synth_->destValue(last) >= 0.0f)) {
      e.dest = last;
    } else {
      const std::vector<og::LearnEntry> ch = choices();
      if (!ch.empty()) e = ch.front();
    }
    e.cc = -1;
    d.learn.push_back(e);
    setDev(d);
    st_.learning = static_cast<int>(d.learn.size()) - 1;
    row = kMidiRows + st_.learning;
    st_.body = true;
  }
  if (st_.learning < st_.learnTop) st_.learnTop = st_.learning;
  if (st_.learning >= st_.learnTop + kLearnShown) st_.learnTop = st_.learning - kLearnShown + 1;
  st_.learnSince = ms;
  learnBase_ = lastCc_;  // v0.97.1.2: what came before LEARN is the base
  message_.clear();  // the waiting row says it (a message would hide the rows)
}

bool SetScreen::learnCc(int cc, int value, double ms) {
  cc &= 127;
  value = std::clamp(value, 0, 127);
  lastCc_[static_cast<size_t>(cc)] = value;  // every CC, for the next LEARN's base
  if (st_.learning < 0) return false;
  // Just after LEARN: thrown away (not even a base; MORPHASE v0.33).
  if (ms - st_.learnSince < kLearnDeafMs) return true;
  int& base = learnBase_[static_cast<size_t>(cc)];
  if (base < 0) {  // not seen before LEARN: its first value (MORPHASE)
    base = value;
    return true;
  }
  if (std::abs(value - base) < kLearnMove) return true;  // not moved enough yet
  og::DeviceSettings d = dev();
  if (st_.learning >= static_cast<int>(d.learn.size())) {
    st_.learning = -1;
    return false;
  }
  d.learn[static_cast<size_t>(st_.learning)].cc = cc;
  d.learn[static_cast<size_t>(st_.learning)].pc = false;
  std::string dup;
  for (size_t i = 0; i < d.learn.size(); ++i)
    if (static_cast<int>(i) != st_.learning && !d.learn[i].pc && d.learn[i].cc == cc) dup = entryName(d.learn[i]);
  const std::string name = entryName(d.learn[static_cast<size_t>(st_.learning)]);
  st_.learning = -1;
  setDev(d);
  message_ = dup.empty() ? trf("set.learnt", {std::to_string(cc), name}) : trf("set.learnt_dup", {std::to_string(cc), name, dup});
  now_ = ms;
  dirty_ = true;
  return true;
}

bool SetScreen::learnPc(int program, double ms) {
  if (st_.learning < 0) return false;
  og::DeviceSettings d = dev();
  if (st_.learning >= static_cast<int>(d.learn.size())) {
    st_.learning = -1;
    return false;
  }
  og::LearnEntry& e = d.learn[static_cast<size_t>(st_.learning)];
  if (e.kind != og::LearnKind::Switch) {  // a value cannot follow a program change
    message_ = tr("set.pc_switch_only");
    dirty_ = true;
    return true;
  }
  e.cc = program & 127;
  e.pc = true;
  std::string dup;
  for (size_t i = 0; i < d.learn.size(); ++i)
    if (static_cast<int>(i) != st_.learning && d.learn[i].pc && d.learn[i].cc == e.cc) dup = entryName(d.learn[i]);
  const std::string name = entryName(e);
  st_.learning = -1;
  setDev(d);
  message_ = dup.empty() ? trf("set.learnt_pc", {std::to_string(program), name}) : trf("set.learnt_pc_dup", {std::to_string(program), name, dup});
  now_ = ms;
  dirty_ = true;
  return true;
}

void SetScreen::softKey(int index, const KeyAction& a, double ms) {
  if (a.type != KeyAction::Press || text_.active()) return;
  now_ = ms;
  dirty_ = true;
  message_.clear();
  if (st_.page == Midi && index == 3) {  // v0.98.6.1: OUT shows the MIDI out (again: IN)
    if (st_.learning >= 0) startLearn(ms);  // stops waiting
    st_.out = st_.ble ? true : !st_.out;
    st_.ble = false;
    st_.outRow = 0;
    return;
  }
  if (st_.page == Midi && index == 4) {  // v0.98.6.3: BLE shows BLE-MIDI (again: IN)
    if (st_.learning >= 0) startLearn(ms);
    st_.ble = !st_.ble;
    st_.out = false;
    st_.bleRow = 0;
    return;
  }
  if (st_.page == Midi && st_.ble) return;
  if (st_.page == Midi && st_.out) return;
  if (st_.page == Midi) {
    if (index == 0) {
      startLearn(ms);
    } else if (index == 1) {
      const int row = st_.row[Midi];
      if (!st_.body || row < kMidiRows) {
        message_ = tr("set.clear_pick");
        return;
      }
      og::DeviceSettings d = dev();
      const int i = row - kMidiRows;
      if (st_.learning == i) st_.learning = -1;
      d.learn.erase(d.learn.begin() + i);
      setDev(d);
      st_.row[Midi] = std::min(row, rowCount(Midi) - 1);
      if (st_.row[Midi] < kMidiRows && !d.learn.empty()) st_.row[Midi] = kMidiRows;
      st_.learnTop = std::max(0, std::min(st_.learnTop, static_cast<int>(d.learn.size()) - kLearnShown));
    } else if (index == 2) {
      st_.body = true;
      st_.row[Midi] = 0;
      changeRow(1, false);  // PORT: the next port
    }
  } else if (st_.page == Info && st_.webView) {
    if (index == 0) {
      og::DeviceSettings d = dev();
      d.webEnabled = !d.webEnabled;
      setDev(d);
    } else if (index == 1) {
      if (platform_ && platform_->webRunning) webNewPinRequest_ = true;
    } else if (index == 2) {
      if (platform_ && platform_->webRunning) webRevokeRequest_ = true;
    } else if (index == 4) {
      st_.webView = false;
      st_.body = false;
    }
  } else if (st_.page == Info && index == 0) {
    if (st_.resetStage != ResetStage::None) return;
    st_.resetView = false;
    st_.webView = false;
    if (license_.empty()) license_ = licenseLines();
    st_.license = !st_.license;
    st_.licenseTop = 0;
  } else if (st_.page == Info && index == 1) {
    if (st_.resetStage != ResetStage::None) return;
    st_.license = false;
    st_.resetView = false;
    st_.webView = !st_.webView;
    st_.body = st_.webView;
  } else if (st_.page == Info && index == 4) {
    if (st_.resetStage != ResetStage::None) return;
    st_.license = false;
    st_.webView = false;
    st_.resetView = !st_.resetView;
    if (st_.resetView) {
      st_.resetRow = 0;
      st_.body = true;
      refreshResetPlan();
    } else {
      st_.body = false;
    }
  }
}

void SetScreen::handleWebView(const KeyAction& a, double /*ms*/) {
  const bool press = a.type == KeyAction::Press;
  const Arrow ar = arrowOf(a.key);
  if (press && a.key == Key::Esc) {
    st_.webView = false;
    st_.body = false;
    return;
  }
  if (ar == Arrow::Left || ar == Arrow::Right || (press && a.key == Key::Enter)) {
    og::DeviceSettings d = dev();
    d.webEnabled = (ar == Arrow::Left) ? false : (ar == Arrow::Right) ? true : !d.webEnabled;
    setDev(d);
  }
}

void SetScreen::handleResetView(const KeyAction& a, double /*ms*/) {
  const bool press = a.type == KeyAction::Press;
  const Arrow ar = arrowOf(a.key);
  if (ar == Arrow::Up || ar == Arrow::Down) {
    st_.resetRow = (st_.resetRow + 1) & 1;
    return;
  }
  if (press && a.key == Key::Esc) {
    st_.resetView = false;
    st_.body = false;
    return;
  }
  if (press && a.key == Key::Enter) {
    const og::AppPaths paths = currentPaths();
    if (st_.resetRow == 0) {
      if (paths.dataDir.empty()) {
        resetError_ = tr("reset.no_data_dir");
        st_.resetStage = ResetStage::Error;
        return;
      }
      og::nextSettingsBackupPath(paths.dataDir, "settings_", 0, &resetBackupRel_);
      st_.resetTarget = ResetTarget::Settings;
      st_.resetStage = ResetStage::Confirm1;
    } else {
      refreshResetPlan();
      if (!resetPlan_.factoryValid) {
        resetError_ = tr("reset.no_factory");
        st_.resetStage = ResetStage::Error;
      } else if (!resetPlan_.enoughSpace) {
        st_.resetStage = ResetStage::LowSpace;
      } else {
        resetBackupRel_ = resetPlan_.backupRel;
        st_.resetTarget = ResetTarget::Factory;
        st_.resetStage = ResetStage::Confirm1;
      }
    }
  }
}

void SetScreen::handleResetModal(const KeyAction& a, double /*ms*/) {
  if (st_.resetStage == ResetStage::Running) return;  // ignore keys while running
  if (a.type != KeyAction::Press) return;
  if (st_.resetStage == ResetStage::LowSpace || st_.resetStage == ResetStage::Error) {
    if (a.key == Key::Esc || a.key == Key::Enter) st_.resetStage = ResetStage::None;
    return;
  }
  if (st_.resetStage == ResetStage::Confirm1) {
    if (a.key == Key::Enter) {
      st_.resetStage = ResetStage::Confirm2;
    } else if (a.key == Key::Esc) {
      st_.resetStage = ResetStage::None;
    }
    return;
  }
  if (st_.resetStage == ResetStage::Confirm2) {
    // Only plain Y confirms (prevents accidental double-Enter).
    if (a.key == Key::Y && !a.fn() && !a.ctrl() && !a.alt()) {
      if (synth_ && synth_->refuseWhileSaving()) return;  // v0.99.29 (S1): after the save
      const og::AppPaths paths = currentPaths();
      if (st_.resetTarget == ResetTarget::Settings) {
        og::SettingsResetOptions opt;
        opt.keepFavorites = true;
        opt.keepAuthor = true;
        opt.keepLanguage = true;
        opt.defaultBuffer = synth_ ? synth_->defaultBuffer() : 0;
        opt.defaultPeriods = synth_ ? synth_->defaultPeriods() : 0;
        // v0.99.29 (S1): the last changes go into the backup, on the disk
        // thread (after what is queued there); nothing is saved meanwhile.
        if (synth_) synth_->holdSaves();
        st_.resetStage = ResetStage::None;
        auto res = std::make_shared<og::SettingsResetResult>();
        const bool begun = Synth::startSaveOn(
            synth_,
            [res, dir = paths.dataDir, opt](std::string& e) {
              *res = og::resetSettingsFile(dir, opt);
              e = res->error;
              return res->ok;
            },
            [this, res](bool ok, const std::string&) { settingsResetDone(ok, *res); }, &saveOwner_);
        if (!begun) synth_->resumeSaves();
      } else {
        factoryStartPaths_ = paths;
        factoryStartOpt_ = og::FactoryResetOptions{};
        factoryStartOpt_.keepLanguage = true;
        factoryStartOpt_.defaultBuffer = synth_ ? synth_->defaultBuffer() : 0;
        factoryStartOpt_.defaultPeriods = synth_ ? synth_->defaultPeriods() : 0;
        factoryStartOpt_.overrideAvailableBytes = diskOverride_;
        factoryStartPending_ = true;
        st_.resetStage = ResetStage::Running;
      }
    } else {
      st_.resetStage = ResetStage::None;
      if (a.key != Key::Esc) message_ = tr("reset.cancelled");
    }
  }
}

SoftKeys SetScreen::softKeys() const {
  SoftKeys k{};
  if (text_.active() || st_.resetStage != ResetStage::None) return k;
  switch (st_.page) {
    case Midi:
      if (!st_.ble && !st_.out) {
        k[0] = SoftKey{"LEARN", Icon::None, st_.learning >= 0};
        k[1] = SoftKey{"CLEAR"};
        k[2] = SoftKey{"PORT"};
      }
      k[3] = SoftKey{"OUT", Icon::None, st_.out};  // v0.98.6.1: IN / OUT
      k[4] = SoftKey{"BLE", Icon::None, st_.ble};  // v0.98.6.3: IN / BLE
      break;
    case Info:
      if (st_.webView) {
        const bool on = dev().webEnabled;
        const bool running = platform_ && platform_->webRunning;
        k[0] = SoftKey{"ON/OFF", Icon::None, on};
        if (running) k[1] = SoftKey{"NEW PIN"};
        if (running && platform_->webRemembered > 0) k[2] = SoftKey{"REVOKE"};
        k[4] = SoftKey{"BACK"};
      } else {
        k[0] = SoftKey{"LICENSE", Icon::None, st_.license};
        k[1] = SoftKey{"WEB", Icon::None, platform_ && platform_->webRunning};  // v0.99.0
        k[4] = SoftKey{"RESET", Icon::None, st_.resetView};  // v0.98.13
      }
      break;
    default: break;
  }
  return k;
}

void SetScreen::setCameraView(const CameraView& v, double ms) {
  const bool statusChanged = v.status != cam_.status || v.live != cam_.live || v.error != cam_.error;
  const bool meterChanged = std::fabs(v.brightness - cam_.brightness) > 0.002f ||
                            std::fabs(v.hue - cam_.hue) > 0.002f ||
                            std::fabs(v.motion - cam_.motion) > 0.002f || v.hueValid != cam_.hueValid;
  cam_ = v;
  if (st_.page != Camera) return;
  if (statusChanged) {
    camDrawnMs_ = ms;
    dirty_ = true;
  } else if (meterChanged && ms - camDrawnMs_ >= 1000.0 / 15.0 - 1.0) {
    camDrawnMs_ = ms;
    dirty_ = true;
  }
}

bool SetScreen::update(double ms) {
  now_ = ms;
  if (st_.learning >= 0 && ms - st_.learnSince > 10000.0) {  // MORPHASE: 10 s, then cancelled
    startLearn(ms);
    message_ = tr("set.learn_timeout");
    dirty_ = true;
  }
  const bool lit = platform_ && ms - platform_->lastMidiMs < 300.0;
  if (lit != midiLit_) {
    midiLit_ = lit;
    if (st_.page == Midi) dirty_ = true;
  }
  if (st_.page == Info || st_.page == Pad) dirty_ = true;  // CPU, the tilt
  if (st_.resetStage == ResetStage::Running) {
    const int d = resetDone_.load(std::memory_order_relaxed);
    const uint8_t ph = resetPhase_.load(std::memory_order_relaxed);
    if (d != resetDrawnDone_ || ph != resetDrawnPhase_ || resetWorkerDone_.load(std::memory_order_acquire)) {
      resetDrawnDone_ = d;
      resetDrawnPhase_ = ph;
      dirty_ = true;
    }
  }
  if (platform_ && platform_->bleVersion != bleSeen_) {  // v0.98.6.3: BLE-MIDI's state changed
    bleSeen_ = platform_->bleVersion;
    if (st_.page == Midi) dirty_ = true;
  }
  if (platform_ && platform_->webVersion != webSeen_) {  // v0.99.0: Web editor state changed
    webSeen_ = platform_->webVersion;
    if (st_.page == Info) dirty_ = true;
  }
  const bool d = dirty_;
  dirty_ = false;
  return d;
}

std::vector<std::string> SetScreen::licenseLines() {
  namespace fs = std::filesystem;
  std::vector<std::string> out;
  auto addWrapped = [&](const std::string& line) {
    if (line.empty()) {
      out.push_back("");
      return;
    }
    for (const std::string& l : wrapText(fonts_, Face::Mono, theme::kTiny, line, kBodyR - kBodyX - 8, 99)) out.push_back(l);
  };
  // The same list as docs/third_party_licenses.md (v0.99.37).
  out.push_back("== ORIGENESIS ==");
  addWrapped("MIT License. Copyright (c) 2026 Tokagetchi");
  out.push_back("");
  out.push_back("== In the programs ==");
  addWrapped("stb_image 2.30, stb_image_write 1.16, stb_truetype 1.26 (Sean Barrett) - public domain or MIT");
  addWrapped("nlohmann/json 3.11.3 (Niels Lohmann) - MIT");
  addWrapped("QR Code generator 1.8.0 (Project Nayuki) - MIT");
  addWrapped("ZXing-C++ 3.2.2 - Apache-2.0");
  addWrapped("UTF-8 decoder (Bjoern Hoehrmann), inside ZXing-C++ - MIT");
  addWrapped("miniaudio 0.11.26 (David Reid) - public domain or MIT-0");
  addWrapped("libstdc++ and libgcc (GCC runtime) - GPL-3.0 with the GCC Runtime Library Exception");
  out.push_back("");
  out.push_back("== Libraries of the system ==");
  addWrapped("GNU C Library (glibc) - LGPL-2.1-or-later");
  addWrapped("ALSA library (libasound) - LGPL-2.1-or-later");
  addWrapped("D-Bus library (libdbus) - AFL-2.1 or GPL-2.0-or-later");
  addWrapped("libjpeg-turbo - IJG and BSD-3-Clause");
  addWrapped("libcamera (og_camera only) - LGPL-2.1-or-later");
  out.push_back("");
  std::vector<fs::path> files;
  std::error_code ec;
  for (fs::directory_iterator it(fonts_.dir(), ec), end; !ec && it != end; it.increment(ec))
    if (it->path().filename().string().rfind("OFL", 0) == 0) files.push_back(it->path());
  std::sort(files.begin(), files.end());
  for (const fs::path& f : files) {
    out.push_back("== " + f.filename().string() + " ==");
    std::ifstream in(f);
    std::string line;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      addWrapped(line);
    }
    out.push_back("");
  }
  if (out.empty()) out.push_back(tr("set.no_license"));
  return out;
}

// --- Drawing ---------------------------------------------------------------------

void SetScreen::drawColumn(Canvas& c) {
  for (int i = 0; i < kPages; ++i) {
    const Rect b{kColX, kColY + i * kColPitch, kColW, kColH};
    const bool on = i == st_.page;
    if (on) {
      if (!st_.body) c.glow(b, 3, theme::accent, 2, 0.45f);
      c.fillRound(b, 3, theme::accent);
    }
    fonts_.draw(c, Face::Mono, theme::kSmall, b.x + 4, b.y + 9, kPageNames[i], on ? theme::bg : theme::text2);
  }
}

void SetScreen::drawRow(Canvas& c, int y, const std::string& label, const std::string& value, bool sel, bool dim, Color vc,
                        int h) {
  drawRowIn(c, kBodyX, kBodyR, y, label, value, sel, dim, vc, h);
}

void SetScreen::drawRowIn(Canvas& c, int x0, int x1, int y, const std::string& label, const std::string& value, bool sel, bool dim,
                          Color vc, int h) {
  const Rect b{x0, y, x1 - x0, h};
  if (sel) {
    c.fillRound(b, 2, theme::accentBg);
    c.strokeRound(b, 2, theme::accent);
  }
  fonts_.draw(c, Face::Mono, theme::kSmall, b.x + 4, y + 8, label, dim ? theme::text3 : sel ? theme::text : theme::text2);
  const std::string v = fitText(fonts_, Face::MonoBold, theme::kSmall, value, b.w - 8 - fonts_.width(Face::Mono, theme::kSmall, label) - 6);
  fonts_.draw(c, Face::MonoBold, theme::kSmall, b.right() - 4 - fonts_.width(Face::MonoBold, theme::kSmall, v), y + 8, v,
              dim ? theme::text3 : vc ? vc : theme::text);
}

void SetScreen::draw(Canvas& c, double ms) {
  now_ = ms;
  drawColumn(c);
  if (st_.license) {
    drawLicense(c);
  } else if (st_.resetView) {
    drawResetView(c);
  } else if (st_.webView) {
    drawWebView(c);
  } else {
    if (st_.picker) {
      drawMidi(c, ms);
      drawPicker(c);
      if (!message_.empty()) drawToast(c, fonts_, message_, theme::accent, kBody, kSoftTop - 5);
      return;
    }
    switch (st_.page) {
      case Midi:
        if (st_.ble)
          drawMidiBle(c);
        else if (st_.out)
          drawMidiOut(c);
        else
          drawMidi(c, ms);
        break;
      case Keyboard: drawKeyboard(c); break;
      case Pad: drawPad(c); break;
      case Audio: drawAudio(c); break;
      case Language: drawLanguage(c); break;
      case Display: drawDisplay(c); break;
      case Camera: drawCamera(c); break;
      default: drawInfo(c); break;
    }
  }
  if (st_.resetStage != ResetStage::None) {
    drawResetModal(c);
  } else if (!message_.empty()) {
    drawToast(c, fonts_, message_, theme::accent, kBody, kSoftTop - 5);
  }
}

void SetScreen::drawMidi(Canvas& c, double /*ms*/) {
  const og::DeviceSettings d = dev();
  const int sel = st_.body ? st_.row[Midi] : -1;
  int x = kBodyX + 1;
  x += fonts_.draw(c, Face::Mono, theme::kSmall, x, 28, "MIDI · IN ", theme::accentLight);
  if (midiLit_) {
    c.fillRound({x + 1, 23, 5, 5}, 2, theme::accent);
    fonts_.draw(c, Face::Text, theme::kSmall, x + 9, 28, tr("set.receiving"), theme::accentLight);
  }
  if (platform_ && platform_->usbGadget >= 0) {  // v0.98.6.2: the USB MIDI device (USB-C2), right-aligned
    const bool on = platform_->usbGadget > 0;
    const std::string t = tr(on ? "set.usb_pc_on" : "set.usb_pc_off");
    const int w = fonts_.width(Face::Text, theme::kSmall, t);
    c.fillRound({kBodyR - w - 10, 23, 5, 5}, 2, on ? theme::accent : theme::line2);
    fonts_.draw(c, Face::Text, theme::kSmall, kBodyR - w - 2, 28, t, on ? theme::accentLight : theme::text3);
  }
  // v0.98.6: ALL (every port, with how many are there) or one port, which
  // may be unplugged now.
  const int nPorts = platform_ ? static_cast<int>(platform_->midiPorts.size()) : 0;
  const bool there = platform_ && !platform_->midiOpen.empty();
  std::string port;
  if (d.midiPort.empty())
    port = nPorts == 0 ? "ALL · " + tr("set.no_port") : "ALL · " + std::to_string(nPorts);
  else
    port = there ? d.midiPort : d.midiPort + " " + tr("set.port_gone");
  constexpr int kPitch = 9;
  drawRow(c, 30, "IN PORT", port, sel == 0, !there, 0, kPitch);
  drawRow(c, 30 + kPitch, "CHANNEL", d.midiChannel == 0 ? "OMNI" : std::to_string(d.midiChannel), sel == 1, false, 0, kPitch);
  {  // v0.98.6.1: where the clock comes from (the ARP follows it with PERF > ARP CLK SYNC)
    std::string clock = !d.clockInOn ? std::string("OFF") : d.clockInPort.empty() ? std::string("ALL") : d.clockInPort;
    bool gone = false;
    if (d.clockInOn && !d.clockInPort.empty() && platform_) {
      gone = std::find(platform_->midiPorts.begin(), platform_->midiPorts.end(), d.clockInPort) == platform_->midiPorts.end();
      if (gone) clock += " " + tr("set.port_gone");
    }
    drawRow(c, 30 + 2 * kPitch, "CLOCK IN", clock, sel == 2, gone, 0, kPitch);
  }
  drawRow(c, 30 + 3 * kPitch, "PC MODE", d.pcTable ? "TABLE" : "FOLDER", sel == 3, false, 0, kPitch);  // v0.97.1.4
  drawRow(c, 30 + 4 * kPitch, "PC MORPH", morphText(d.pcMorphMs), sel == 4, d.pcTable, 0, kPitch);
  drawRow(c, 30 + 5 * kPitch, "GROVE DIN", d.groveDin ? "ON" : "OFF", sel == 5, false, 0, kPitch);  // v0.98.6.2
  fonts_.draw(c, Face::Text, theme::kTiny, kBodyX + 1, 92, tr("set.learn_title"), theme::text3);
  const int n = static_cast<int>(d.learn.size());
  if (n == 0) fonts_.draw(c, Face::Text, theme::kSmall, kBodyX + 4, 104, tr("set.learn_none"), theme::text3);
  for (int k = 0; k < kLearnShown && st_.learnTop + k < n; ++k) {
    const int i = st_.learnTop + k;
    const og::LearnEntry& e = d.learn[static_cast<size_t>(i)];
    const Rect b{kBodyX, 95 + k * 12, kBodyR - kBodyX, 10};
    const bool on = sel == kMidiRows + i;
    const bool wait = st_.learning == i;
    if (wait) {
      c.fillRect(b, theme::accentBg, 0.8f);
      for (int xx = b.x + 1; xx < b.right() - 1; xx += 4) {
        c.hline(xx, std::min(xx + 1, b.right() - 2), b.y, theme::accent);
        c.hline(xx, std::min(xx + 1, b.right() - 2), b.bottom() - 1, theme::accent);
      }
      for (int yy = b.y; yy < b.bottom(); yy += 4) {
        c.vline(b.x, yy, std::min(yy + 1, b.bottom() - 1), theme::accent);
        c.vline(b.right() - 1, yy, std::min(yy + 1, b.bottom() - 1), theme::accent);
      }
    } else if (on) {
      c.fillRound(b, 2, theme::accentBg);
      c.strokeRound(b, 2, theme::accent);
    }
    const std::string cc = wait ? "…" : e.cc < 0 ? "CC --" : (e.pc ? "PC " : "CC ") + std::to_string(e.cc);
    fonts_.draw(c, Face::MonoBold, theme::kSmall, b.x + 4, b.y + 8, cc, wait ? theme::accentLight : theme::text);
    std::string dest = entryName(e);
    if (wait) dest += "  ← " + tr("set.learn_next");
    const bool load = e.kind == og::LearnKind::Switch && e.sw == og::LearnSwitch::LoadPatch;  // one shot: no mode
    const std::string mode = load ? (e.morphMs > 0.0f ? "MORPH " + morphText(e.morphMs) : "")
                                  : e.kind == og::LearnKind::Switch && !e.pc ? (e.momentary ? "MOMENTARY" : "TOGGLE") : "";
    const int mw = mode.empty() ? 0 : fonts_.width(Face::Mono, theme::kTiny, mode) + 6;
    fonts_.draw(c, Face::Text, theme::kSmall, b.x + 39, b.y + 8, fitText(fonts_, Face::Text, theme::kSmall, dest, b.w - 43 - mw),
                wait ? theme::accentLight : theme::text);
    if (!mode.empty()) fonts_.draw(c, Face::Mono, theme::kTiny, b.right() - mw, b.y + 7, mode, theme::text3);
  }
  if (n > kLearnShown) {
    const int h = kLearnShown * 12, bh = std::max(4, h * kLearnShown / n), by = 95 + (h - bh) * st_.learnTop / std::max(1, n - kLearnShown);
    c.fillRect({kBodyR + 2, 95, 1, h}, theme::line2);
    c.fillRect({kBodyR + 2, by, 1, bh}, theme::accent);
  }
}

const char* SetScreen::gmName(int program) { return program >= 1 && program <= 128 ? kGmNames[program - 1] : ""; }

void SetScreen::changeOutRow(int dir, bool big) {
  og::DeviceSettings d = dev();
  switch (st_.outRow) {
    case 0: {  // OUT PORT: OFF, ALL, the ports there (and SET's own while unplugged)
      std::vector<std::string> opts{"\x01", std::string()};
      if (platform_) opts.insert(opts.end(), platform_->midiOutPorts.begin(), platform_->midiOutPorts.end());
      const std::string now = d.outOn ? d.outPort : std::string("\x01");
      if (std::find(opts.begin(), opts.end(), now) == opts.end()) opts.insert(opts.begin() + 2, now);
      int i = 0;
      for (size_t k = 0; k < opts.size(); ++k)
        if (opts[k] == now) i = static_cast<int>(k);
      i = std::clamp(i + dir, 0, static_cast<int>(opts.size()) - 1);
      d.outOn = i != 0;
      d.outPort = i == 0 ? std::string() : opts[static_cast<size_t>(i)];
      break;
    }
    case 1: d.outChannel = std::clamp(d.outChannel + dir, 1, 16); break;
    case 2: d.outKeys = dir > 0; break;
    case 3: d.outProgram = std::clamp(d.outProgram + dir * (big ? 8 : 1), 0, 128); break;
    default: d.clockOut = dir > 0; break;
  }
  setDev(d);
}

void SetScreen::drawMidiOut(Canvas& c) {
  const og::DeviceSettings d = dev();
  const int sel = st_.body ? st_.outRow : -1;
  fonts_.draw(c, Face::Mono, theme::kSmall, kBodyX + 1, 28, "MIDI · OUT", theme::accentLight);
  constexpr int kPitch = 9;
  const std::vector<std::string> ports = platform_ ? platform_->midiOutPorts : std::vector<std::string>{};
  std::string port;
  bool dim = false;
  if (!d.outOn) {
    port = "OFF";
  } else if (d.outPort.empty()) {
    port = ports.empty() ? "ALL · " + tr("set.no_port") : "ALL · " + std::to_string(ports.size());
    dim = ports.empty();
  } else {
    dim = std::find(ports.begin(), ports.end(), d.outPort) == ports.end();
    port = dim ? d.outPort + " " + tr("set.port_gone") : d.outPort;
  }
  drawRow(c, 30, "OUT PORT", port, sel == 0, dim, 0, kPitch);
  drawRow(c, 30 + kPitch, "OUT CHANNEL", std::to_string(d.outChannel), sel == 1, !d.outOn, 0, kPitch);
  drawRow(c, 30 + 2 * kPitch, "OUT NOTES", d.outKeys ? "ARP + KEYS" : "ARP", sel == 2, !d.outOn, 0, kPitch);
  const std::string prog = d.outProgram == 0 ? std::string("OFF") : std::to_string(d.outProgram) + " " + gmName(d.outProgram);
  drawRow(c, 30 + 3 * kPitch, "OUT PROGRAM", prog, sel == 3, !d.outOn, 0, kPitch);
  drawRow(c, 30 + 4 * kPitch, "CLOCK OUT", d.clockOut ? "ON" : "OFF", sel == 4, !d.outOn, 0, kPitch);
  int ly = 93;  // the Unit MIDI's switch (BYPASS / SEPARATE)
  for (const std::string& l : wrapText(fonts_, Face::Text, theme::kTiny, tr("set.din_note"), kBodyR - kBodyX - 8, 4)) {
    fonts_.draw(c, Face::Text, theme::kTiny, kBodyX + 4, ly, l, theme::text3);
    ly += 9;
  }
}

// v0.98.6.3 (SPEC 15): BLE-MIDI. BLE MIDI OFF / ON (settings.json midi.ble),
// its state (the connected phone's name or address), a warning when the
// BlueZ settings are missing, and the note (v0.98.6.3.1: how to connect, not
// encrypted, nearby devices can connect while it is on).
void SetScreen::drawMidiBle(Canvas& c) {
  const og::DeviceSettings d = dev();
  const int sel = st_.body ? st_.bleRow : -1;
  const int state = platform_ ? platform_->ble : -1;
  fonts_.draw(c, Face::Mono, theme::kSmall, kBodyX + 1, 28, "MIDI · BLE", theme::accentLight);
  constexpr int kPitch = 9;
  const bool bleConn = platform_ && platform_->bleConn;
  const bool noBleSetup = state >= 0 && (!bleConn || (platform_ && platform_->bleWarning));
  const bool canLatency = state >= 0 && d.ble && !noBleSetup;
  const std::string latencyVal = noBleSetup ? "--" : (d.bleLowLatency ? "LOW (7.5 ms)" : "STABLE (15 ms)");
  drawRow(c, 30, "BLE MIDI", d.ble ? "ON" : "OFF", sel == 0, state < 0, 0, kPitch);
  drawRow(c, 30 + kPitch, "BLE LATENCY", latencyVal, sel == 1, !canLatency, 0, kPitch);
  std::string st;
  bool lit = false;
  switch (state) {
    case -1: st = tr("set.ble_none"); break;
    case 1: st = tr("set.ble_starting"); break;
    case 2: st = trf("set.ble_waiting", {og::config::kProductName}); break;
    case 3:
      st = trf("set.ble_connected", {platform_->blePeer});
      lit = true;
      break;
    case 4: st = trf("set.ble_failed", {platform_->bleError}); break;
    default: st = tr("set.ble_off"); break;
  }
  if (state == 1 && !platform_->bleError.empty()) st += " " + platform_->bleError;
  if (!d.ble && state >= 0) {
    st = tr("set.ble_off");
    lit = false;
  }
  c.fillRound({kBodyX + 4, 51, 5, 5}, 2, lit ? theme::accent : theme::line2);
  fonts_.draw(c, Face::Text, theme::kSmall, kBodyX + 13, 56,
              fitText(fonts_, Face::Text, theme::kSmall, st, kBodyR - kBodyX - 16), lit ? theme::accentLight : theme::text2);
  int ly = 69;
  if (d.ble && platform_ && platform_->bleWarning) {  // v0.98.6.3.1: origenesis-ble-setup not installed
    for (const std::string& l : wrapText(fonts_, Face::Text, theme::kTiny, tr("set.ble_setup_missing"), kBodyR - kBodyX - 8, 2)) {
      fonts_.draw(c, Face::Text, theme::kTiny, kBodyX + 4, ly, l, theme::accent);
      ly += 9;
    }
    ly += 3;
  }
  for (const std::string& l : wrapText(fonts_, Face::Text, theme::kTiny, tr("set.ble_note"), kBodyR - kBodyX - 8, 7)) {
    if (ly > kSoftTop - 4) break;
    fonts_.draw(c, Face::Text, theme::kTiny, kBodyX + 4, ly, l, theme::text3);
    ly += 9;
  }
}

void SetScreen::drawKeyMap(Canvas& c, const Rect& r, int /*layout: v0.98.4 the piano only*/) {
  c.fillRound(r, 4, theme::accentBg2);
  c.strokeRound(r, 4, theme::accentLine);
  static const Key kTop[] = {Key::Q, Key::W, Key::E, Key::R, Key::T, Key::Y, Key::U, Key::I, Key::O, Key::P};
  static const Key kBottom[] = {Key::A, Key::S, Key::D, Key::F, Key::G, Key::H, Key::J, Key::K, Key::L};
  static const int kPianoTop[] = {-1, 1, 3, -1, 6, 8, 10, -1, 13, 15};
  static const int kPianoBottom[] = {0, 2, 4, 5, 7, 9, 11, 12, 14};
  const int kw = 18, kh = 17, pitch = 20;  // v0.99.34: room for the letter over its note
  auto key = [&](int x, int y, Key k, int semis, bool black) {
    const Rect b{x, y, kw, kh};
    const std::string letter = keyName(k);
    std::string up = letter;
    for (char& ch : up) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    if (semis < 0) {  // not a note on this layout
      for (int i = 0; i < kw; i += 3) {
        c.blend(b.x + i, b.y, theme::line2);
        c.blend(b.x + i, b.bottom() - 1, theme::line2);
      }
      for (int i = 0; i < kh; i += 3) {
        c.blend(b.x, b.y + i, theme::line2);
        c.blend(b.right() - 1, b.y + i, theme::line2);
      }
      fonts_.draw(c, Face::Mono, theme::kTiny, b.x + (kw - fonts_.width(Face::Mono, theme::kTiny, up)) / 2, b.y + 11, up, theme::text3);
      return;
    }
    const int note = semis % 12;
    const bool root = note == 0;
    const Color fill = root ? theme::accent : black ? theme::keyBlack : theme::keyWhite;
    const Color ink = root ? theme::bg : black ? theme::keyWhite : theme::keyBlack;
    c.fillRound(b, 2, fill);
    if (black && !root) c.strokeRound(b, 2, theme::accentLight);
    if (!black && !root) c.strokeRound(b, 2, theme::line2);
    fonts_.draw(c, Face::Mono, theme::kTiny, b.x + (kw - fonts_.width(Face::Mono, theme::kTiny, up)) / 2, b.y + 7, up,
                root ? theme::bg : mix(fill, ink, 0.7f));
    const char* nn = kNoteNames[note];
    fonts_.draw(c, Face::MonoBold, theme::kTiny, b.x + (kw - fonts_.width(Face::MonoBold, theme::kTiny, nn)) / 2, b.y + 15, nn, ink);
  };
  // v0.97.1.1: Cardputer Zero's keys stand in a grid (no stagger, the key
  // sticker): Q above A, W above S ... P above the Enter key (not a note).
  const int x0 = r.x + 12;
  for (int i = 0; i < 10; ++i) {
    key(x0 + i * pitch, r.y + 2, kTop[i], kPianoTop[i], true);
  }
  for (int i = 0; i < 9; ++i) {
    key(x0 + i * pitch, r.y + 20, kBottom[i], kPianoBottom[i], false);  // v0.97.1.1: the device's grid, Q above A
  }
}

void SetScreen::drawKeyboard(Canvas& c) {
  const og::DeviceSettings d = dev();
  fonts_.draw(c, Face::Text, theme::kSmall, kBodyX + 1, 28, "KEYBOARD · " + tr("set.keyboard_title"), theme::accentLight);
  drawKeyMap(c, {kBodyX, 31, kBodyR - kBodyX, 39}, 0);
  const int sel = st_.body ? st_.row[Keyboard] : -1;
  char buf[32];
  drawRow(c, 72, "APPLY TO MIDI IN", synth_ && synth_->keyMidiIn() ? "ON" : "OFF", sel == 0);  // v0.98.4
  std::snprintf(buf, sizeof buf, "%.0f ms", synth_ ? static_cast<double>(synth_->chordWindow()) : 60.0);
  drawRow(c, 82, "CHORD WINDOW", buf, sel == 1);
  std::snprintf(buf, sizeof buf, "±%.0f st", synth_ ? static_cast<double>(synth_->bendRange()) : 2.0);
  drawRow(c, 92, "BEND RANGE", buf, sel == 2);
  std::snprintf(buf, sizeof buf, "%.0f ms", synth_ ? static_cast<double>(synth_->portaTime()) : 100.0);
  drawRow(c, 102, "PORTAMENTO", buf, sel == 3);
  drawRow(c, 112, "PORTA MODE", d.portaLegato ? "LEGATO" : "ALWAYS", sel == 4);
  drawRow(c, 122, "GLITCH KEY", d.glitchToggle ? "TOGGLE" : "HOLD", sel == 5);
}

void SetScreen::drawPad(Canvas& c) {
  const og::DeviceSettings d = dev();
  const bool imu = platform_ && platform_->imu;
  fonts_.draw(c, Face::Text, theme::kSmall, kBodyX + 1, 28, "IMU/PAD · " + tr("set.pad_title"), theme::accentLight);
  // The tilt: a cross with the point (as on PLAY).
  const Rect box{kBodyX, 31, 60, 40};
  c.fillRound(box, 4, theme::accentBg2);
  c.strokeRound(box, 4, theme::accentLine);
  const int cx = box.x + box.w / 2, cy = box.y + box.h / 2;
  c.hline(box.x + 3, box.right() - 4, cy, theme::line2);
  c.vline(cx, box.y + 3, box.bottom() - 4, theme::line2);
  if (imu && !d.padSource && (d.tiltCenterX != 0.0f || d.tiltCenterY != 0.0f))  // v0.98.7.2: calibrated (as PLAY)
    c.strokeRound({cx - 4, cy - 4, 9, 9}, 4, theme::text2);
  const int px = cx + static_cast<int>(std::lround(padX_ * static_cast<float>(box.w / 2 - 4)));
  const int py = cy - static_cast<int>(std::lround(padY_ * static_cast<float>(box.h / 2 - 4)));
  c.glow({px - 2, py - 2, 5, 5}, 2, theme::accent, 2, 0.5f);
  c.fillRound({px - 2, py - 2, 5, 5}, 2, theme::accent);
  char buf[64];
  const int tx = box.right() + 8, tw = kBodyR - tx - 2;
  std::snprintf(buf, sizeof buf, "X %+.2f  Y %+.2f", static_cast<double>(padX_), static_cast<double>(padY_));
  fonts_.draw(c, Face::Mono, theme::kSmall, tx, box.y + 11, buf, theme::text);
  // v0.98.7: the IMU's angle from the centre, and the tilt's switches.
  const bool useImu = imu && !d.padSource;
  if (useImu) {
    std::snprintf(buf, sizeof buf, "%+.1f°  %+.1f°", static_cast<double>(platform_->imuX - d.tiltCenterX),
                  static_cast<double>(platform_->imuY - d.tiltCenterY));
    const int w = fonts_.draw(c, Face::Mono, theme::kTiny, tx, box.y + 22, buf, theme::text2);
    // v0.98.7.2: how far the calibration moved the centre ("CAL -" when not).
    const bool cal = d.tiltCenterX != 0.0f || d.tiltCenterY != 0.0f;
    std::snprintf(buf, sizeof buf, "CAL %+.1f°  %+.1f°", static_cast<double>(d.tiltCenterX), static_cast<double>(d.tiltCenterY));
    fonts_.draw(c, Face::Mono, theme::kTiny, tx + w + 10, box.y + 22, cal ? std::string(buf) : std::string("CAL —"),
                cal ? theme::accentLight : theme::text3);
  } else {
    const std::string keyHint = tr(imu ? "set.pad_keys" : "set.pad_no_imu");
    fonts_.draw(c, Face::Text, theme::kTiny, tx, box.y + 22, fitText(fonts_, Face::Text, theme::kTiny, keyHint, tw),
                imu ? theme::text3 : theme::accentLight);
  }
  // v0.98.7.1: each axis's switch, then the keys (fn+G / fn+V ON / OFF of X /
  // Y, with Shift their HOLD; fn+R / fn+Y the routes).
  int x = tx;
  for (int ax = 0; ax < 2; ++ax) {
    const bool off = tiltOff_[static_cast<size_t>(ax)], hd = tiltHold_[static_cast<size_t>(ax)] && !off;
    const std::string s = std::string(ax == 0 ? "X " : "Y ") + (off ? "OFF" : hd ? "HOLD" : "ON");
    x += fonts_.draw(c, Face::MonoBold, theme::kTiny, x, box.y + 33, s, off ? theme::text3 : hd ? theme::arp : theme::accentLight) + 5;
  }
  fonts_.draw(c, Face::Mono, theme::kTiny, x, box.y + 33,
              fitText(fonts_, Face::Mono, theme::kTiny, "fn(+Shift)+G/V · fn+R/Y", kBodyR - x - 2), theme::text3);
  // Two columns of rows (v0.98.7): the tilt on the left, the rest on the right.
  const int sel = st_.body ? st_.row[Pad] : -1;
  const int mid = (kBodyX + kBodyR) / 2;
  constexpr int kTop = 74, kPitch = 9;
  static const char* const kSmooth[] = {"LOW", "MID", "HIGH"};
  static const char* const kShake[] = {"OFF", "GLITCH", "TAPE"};
  auto row = [&](int i, const char* label, const std::string& value, bool dim = false) {
    const bool left = i < kPadLeftRows;
    const int y = kTop + (left ? i : i - kPadLeftRows) * kPitch;
    drawRowIn(c, left ? kBodyX : mid + 2, left ? mid - 2 : kBodyR, y, label, value, sel == i, dim, 0, kPitch);
  };
  row(kPadSource, "SOURCE", useImu ? "IMU" : "PAD", !imu);
  row(kPadReturn, "PAD RETURN", d.padCenter ? "CENTER" : "HOLD");
  row(kPadSens, "SENS", signedText(d.tiltSens, "×%.1f"));
  std::snprintf(buf, sizeof buf, "%d %%", d.tiltDead);
  row(kPadDead, "DEAD ZONE", d.tiltDead == 0 ? std::string("OFF") : std::string(buf), !useImu);
  row(kPadCurve, "CURVE", d.tiltCurveExp ? "EXP" : "LINEAR", !useImu);
  row(kPadSmooth, "SMOOTH", kSmooth[std::clamp(d.tiltSmooth, 0, 2)], !useImu);
  row(kPadInvertX, "INVERT X", d.invertX ? "ON" : "OFF");
  row(kPadInvertY, "INVERT Y", d.invertY ? "ON" : "OFF");
  row(kPadShake, "SHAKE", kShake[std::clamp(d.shakeAction, 0, 2)], !imu);
  row(kPadShakeLevel, "SHAKE LEVEL", std::to_string(d.shakeLevel), !imu || d.shakeAction == 0);
  row(kPadCalibrate, "CALIBRATE", "ENTER", !imu);
  const bool calibrated = d.tiltCenterX != 0.0f || d.tiltCenterY != 0.0f;  // v0.98.7.2
  row(kPadReset, "RESET", calibrated ? "ENTER" : "—", !imu || !calibrated);
  if (st_.calibrateAsk) message_ = tr("set.calibrate_ask");
  if (st_.resetAsk) message_ = tr("set.reset_ask");
}

void SetScreen::drawAudio(Canvas& c) {
  const og::DeviceSettings d = dev();
  fonts_.draw(c, Face::Text, theme::kSmall, kBodyX + 1, 28, "AUDIO · " + tr("set.audio_title"), theme::accentLight);
  const int sel = st_.body ? st_.row[Audio] : -1;
  const int rate = platform_ ? platform_->sampleRate : 48000;
  char buf[48];
  std::snprintf(buf, sizeof buf, "%d", d.buffer);
  drawRow(c, 31, "BUFFER", buf, sel == 0);
  // v0.98.1.2: the microphone (the device): AUTO shows the one in use.
  const bool mic = platform_ && platform_->micControl;
  std::string micText = d.micBuiltIn ? "BUILT-IN" : "AUTO";
  if (mic && !d.micBuiltIn) micText += platform_->micHeadset ? " · HEADSET" : " · BUILT-IN";
  drawRow(c, 41, "MIC", micText, sel == 1, !mic);
  std::snprintf(buf, sizeof buf, "%d dB", d.micGain(mic && !d.micBuiltIn && platform_->micHeadset));  // v0.98.11.9
  drawRow(c, 51, "MIC GAIN", buf, sel == 2, !mic);
  drawRow(c, 61, "VOLUME DISPLAY", d.volumeInDb ? "dB" : "0-100", sel == 3);  // v0.98.2.1
  drawRow(c, 71, "SPEAKER EQ", d.speakerEq ? "ON" : "OFF", sel == 4);         // v0.98.3.1
  drawRow(c, 81, "CLOCK HOLD", d.clockHold ? "ON" : "OFF", sel == 5);
  // v0.98.3.1: RATE and LATENCY share a row (the note keeps its three lines).
  std::snprintf(buf, sizeof buf, "%d kHz · %.1f ms", rate / 1000, 1000.0 * d.buffer / rate);
  drawRow(c, 91, "RATE · LATENCY", buf, false, true);
  const int running = platform_ ? platform_->period : d.buffer;
  const std::string note = sel == 5   ? tr("set.clock_hold_note")
                           : sel == 4 ? tr("set.speaker_eq_note")
                           : sel == 3 ? tr("set.volume_display_note")
                           : sel >= 1 ? tr("set.mic_note")
                           : running != d.buffer ? trf("set.audio_running", {std::to_string(running)})
                                                 : tr("set.audio_note");
  int ly = 111;  // under the last row
  for (const std::string& l : wrapText(fonts_, Face::Text, theme::kTiny, note, kBodyR - kBodyX - 8, 3)) {
    fonts_.draw(c, Face::Text, theme::kTiny, kBodyX + 4, ly, l, theme::text3);
    ly += 10;
  }
}

// v0.98.3 / v0.99.25 / v0.99.26 / v0.99.27: DISPLAY. THEME, SCREEN OFF, BIG KNOB, LIZARD.
void SetScreen::drawDisplay(Canvas& c) {
  const og::DeviceSettings d = dev();
  fonts_.draw(c, Face::Text, theme::kSmall, kBodyX + 1, 28, "DISPLAY · " + tr("set.display_title"), theme::accentLight);
  const int sel = st_.body ? st_.row[Display] : -1;
  drawRow(c, 31, "THEME", og::uiThemeLabel(d.uiTheme), sel == 0);
  const char* off = d.screenOffSec == 0 ? "OFF" : d.screenOffSec == 30 ? "30s" : d.screenOffSec == 60 ? "1m" : "5m";
  drawRow(c, 44, "SCREEN OFF", off, sel == 1);
  drawRow(c, 57, "BIG KNOB", d.bigKnob ? "ON" : "OFF", sel == 2, false, d.bigKnob ? theme::accent : theme::text3);
  drawRow(c, 70, "LIZARD", d.lizard ? "ON" : "OFF", sel == 3, false, d.lizard ? theme::chB : theme::text3);
  int ly = 89;
  const std::string& note = (sel == 1) ? tr("set.screen_off_note")
                            : (sel == 2) ? tr("set.big_knob_note")
                            : (sel == 3) ? tr("set.lizard_note")
                                         : tr("set.theme_note");
  for (const std::string& l : wrapText(fonts_, Face::Text, theme::kTiny, note, kBodyR - kBodyX - 8, 4)) {
    fonts_.draw(c, Face::Text, theme::kTiny, kBodyX + 4, ly, l, theme::text3);
    ly += 10;
  }
}

// v0.98.10.2: CAMERA. CAMERA MOD (AUTO / OFF) and live meters of CAM BRT /
// CAM HUE / CAM MOV while the camera is running.
void SetScreen::drawCamera(Canvas& c) {
  const og::DeviceSettings d = dev();
  fonts_.draw(c, Face::Text, theme::kSmall, kBodyX + 1, 28, "CAMERA · " + tr("set.camera_title"), theme::accentLight);
  const int sel = st_.body ? st_.row[Camera] : -1;
  const bool hasCam = cam_.status != CameraView::Status::NoCamera || (platform_ && platform_->camera);
  drawRow(c, 31, "CAMERA MOD", d.cameraModOff ? "OFF" : "AUTO", sel == 0, !hasCam,
          !hasCam ? theme::text3 : d.cameraModOff ? theme::text3 : theme::chB);
  std::string stText;
  Color stCol = theme::text3;
  bool stDim = true;
  switch (cam_.status) {
    case CameraView::Status::NoCamera:
      stText = tr("set.camera_status_none");
      break;
    case CameraView::Status::Off:
      stText = tr("set.camera_status_off");
      break;
    case CameraView::Status::Idle:
      stText = tr("set.camera_status_idle");
      stCol = theme::text2;
      stDim = false;
      break;
    case CameraView::Status::Starting:
      stText = tr("set.camera_status_starting");
      stCol = theme::text2;
      stDim = false;
      break;
    case CameraView::Status::ActiveMod:
      stText = tr("set.camera_status_mod");
      stCol = theme::chB;
      stDim = false;
      break;
    case CameraView::Status::ActiveFinder:
      stText = tr("set.camera_status_finder");
      stCol = theme::chB;
      stDim = false;
      break;
    case CameraView::Status::Error:
      stText = trf("img.cam_error", {cam_.error});
      stCol = theme::accentLight;
      stDim = false;
      break;
  }
  drawRow(c, 42, "STATUS", stText, false, stDim, stCol);
  c.hline(kBodyX + 2, kBodyR - 2, 56, theme::line2);
  auto meter = [&](int y, const char* label, float v, bool hueBar, bool valid) {
    fonts_.draw(c, Face::Mono, theme::kSmall, kBodyX + 4, y, label, cam_.live ? theme::text2 : theme::text3);
    const Rect b{kBodyX + 56, y - 6, 152, 6};
    if (hueBar) {
      for (int x = 0; x < b.w; ++x) {
        const float h = static_cast<float>(x) / static_cast<float>(b.w) * 6.0f;
        const float fr = h - std::floor(h);
        float R = 0, G = 0, B = 0;
        switch (static_cast<int>(h) % 6) {
          case 0: R = 1; G = fr; break;
          case 1: R = 1 - fr; G = 1; break;
          case 2: G = 1; B = fr; break;
          case 3: G = 1 - fr; B = 1; break;
          case 4: R = fr; B = 1; break;
          default: R = 1; B = 1 - fr; break;
        }
        c.vline(b.x + x, b.y, b.bottom() - 1, rgbColor(static_cast<int>(R * 200), static_cast<int>(G * 200), static_cast<int>(B * 200)),
                valid ? 0.55f : 0.18f);
      }
      const int mx = b.x + static_cast<int>(std::clamp(v, 0.0f, 1.0f) * static_cast<float>(b.w - 1));
      c.vline(mx, b.y - 1, b.bottom(), valid ? theme::text : theme::text3);
      c.vline(mx + 1, b.y - 1, b.bottom(), valid ? theme::text : theme::text3);
    } else {
      c.fillRound(b, 1, theme::surface2);
      if (valid) c.fillRound(Rect{b.x, b.y, std::max(2, static_cast<int>(std::clamp(v, 0.0f, 1.0f) * static_cast<float>(b.w))), b.h}, 1, theme::chB);
    }
    char buf[8];
    std::snprintf(buf, sizeof buf, "%.2f", static_cast<double>(v));
    fonts_.draw(c, Face::MonoBold, theme::kSmall, kBodyR - 4 - fonts_.width(Face::MonoBold, theme::kSmall, buf), y, buf,
                valid ? theme::text : theme::text3);
  };
  const float brt = cam_.live ? cam_.brightness : 0.0f;
  const float hue = cam_.live ? cam_.hue : 0.0f;
  const float mov = cam_.live ? cam_.motion : 0.0f;
  meter(68, "CAM BRT", brt, false, cam_.live);
  meter(80, "CAM HUE", hue, true, cam_.live && cam_.hueValid);
  meter(92, "CAM MOV", mov, false, cam_.live);
  const std::string note = hasCam ? tr("set.camera_mod_note") : tr("set.camera_none_note");
  int ly = 107;
  for (const std::string& l : wrapText(fonts_, Face::Text, theme::kTiny, note, kBodyR - kBodyX - 8, 3)) {
    fonts_.draw(c, Face::Text, theme::kTiny, kBodyX + 4, ly, l, theme::text3);
    ly += 10;
  }
}

void SetScreen::drawLanguage(Canvas& c) {
  if (languages_.empty() && synth_) languages_ = listLanguages(findLangDir(synth_->resourceDir()));
  fonts_.draw(c, Face::Text, theme::kSmall, kBodyX + 1, 28, "LANGUAGE · " + tr("set.language_title"), theme::accentLight);
  const int sel = st_.body ? st_.row[Language] : -1;
  const int n = static_cast<int>(languages_.size());
  for (int i = 0; i < n; ++i) {
    const LanguageInfo& l = languages_[static_cast<size_t>(i)];
    const Rect b{kBodyX, 31 + i * 12, kBodyR - kBodyX, 11};
    const bool on = sel == i;
    if (on) {
      c.fillRound(b, 2, theme::accentBg);
      c.strokeRound(b, 2, theme::accent);
    }
    const bool cur = l.code == languageCode();
    if (cur) c.fillRound({b.x + 4, b.y + 3, 5, 5}, 2, theme::accent);
    // Each name in its own script: the language's CJK face first while it
    // is drawn (README_set), then the screen's language again.
    fonts_.setCjkFirst(l.font);
    fonts_.draw(c, Face::Text, theme::kBody, b.x + 13, b.y + 9, l.name, on || cur ? theme::text : theme::text2);
    fonts_.setCjkFirst(languageFont());
    fonts_.draw(c, Face::Mono, theme::kTiny, b.right() - 4 - fonts_.width(Face::Mono, theme::kTiny, l.code), b.y + 8, l.code, theme::text3);
  }
  const std::string author = text_.active() ? text_.withCaret() : synth_ && !synth_->author().empty() ? synth_->author() : "--";
  drawRow(c, 31 + n * 12 + 4, "AUTHOR", author, sel == n);
}

void SetScreen::drawInfo(Canvas& c) {
  const int w = drawLogo(c, fonts_, kBodyX + 1, 46, 22, theme::accent);
  (void)w;
  fonts_.draw(c, Face::Mono, theme::kSmall, kBodyX + 2, 58, std::string("v") + OG_VERSION_STRING + " · build " + buildDate(), theme::text2);
  const PlatformInfo p = platform_ ? *platform_ : PlatformInfo{};
  if (p.webRunning && !p.webUrl.empty()) {
    std::string shortUrl = p.webUrl;
    if (shortUrl.rfind("http://", 0) == 0) shortUrl = shortUrl.substr(7);
    const std::string tag = "WEB " + shortUrl;
    const int tw = fonts_.width(Face::Mono, theme::kTiny, tag);
    fonts_.draw(c, Face::Mono, theme::kTiny, std::max(kBodyX + 145, kBodyR - tw - 2), 58,
                fitText(fonts_, Face::Mono, theme::kTiny, tag, kBodyR - (kBodyX + 145)), theme::chB);
  }
  char buf[96];
  auto line = [&](int y, const char* label, const std::string& v) {
    fonts_.draw(c, Face::Mono, theme::kSmall, kBodyX + 4, y, label, theme::text3);
    fonts_.draw(c, Face::Text, theme::kSmall, kBodyX + 46, y, fitText(fonts_, Face::Text, theme::kSmall, v, kBodyR - kBodyX - 48), theme::text);
  };
  const double periodMs = 1000.0 * p.period / std::max(1, p.sampleRate);
  if (p.audio && p.audioMs >= 0.0)
    std::snprintf(buf, sizeof buf, "%d %% (AUDIO %.2f ms / %.1f ms)", p.cpuPercent, p.audioMs, periodMs);
  else
    std::snprintf(buf, sizeof buf, "-- (%s)", tr("set.no_audio").c_str());
  line(70, "CPU", buf);
  line(80, "BATTERY", std::to_string(p.battery) + " %" + (p.charging ? " " + tr("set.charging") : std::string()));
  line(90, "IMU", p.imu ? tr("set.present") : tr("set.imu_none"));
  line(100, "CAMERA", p.camera ? tr("set.present") : tr("set.camera_none"));
  std::snprintf(buf, sizeof buf, "%d kHz · %d", p.sampleRate / 1000, p.period);
  line(110, "AUDIO", buf);
  line(120, "VOICES", trf("set.voices", {std::to_string(synth_ ? synth_->voiceCount() : 0)}));
  fonts_.draw(c, Face::Text, theme::kTiny, kBodyX + 1, 131,
              fitText(fonts_, Face::Text, theme::kTiny, "FONTS: JetBrains Mono · Space Grotesk · Noto Sans JP/SC/TC — SIL OFL 1.1", kBodyR - kBodyX),
              theme::text3);
  if (now_ < secretFxUntil_) {
    drawSecretSparkles(c, kBodyX, kBodyR, now_ - secretFxStart_, secretFxUntil_ - secretFxStart_);
    const std::string badge = "★ 8-BIT SECRET";
    const int bw = fonts_.width(Face::MonoBold, theme::kTiny, badge) + 8;
    const Rect br{kBodyR - bw - 3, 25, bw, 11};
    c.fillRound(br, 2, theme::arpBg);
    c.strokeRound(br, 2, theme::arp);
    fonts_.draw(c, Face::MonoBold, theme::kTiny, br.x + 4, br.y + 8, badge, theme::arp);
  }
}

void SetScreen::drawResetView(Canvas& c) {
  fonts_.draw(c, Face::Text, theme::kSmall, kBodyX + 1, 28, "RESET · " + tr("reset.title"), theme::accentLight);
  auto drawChoice = [&](int y, const char* label, bool sel, Color vc) {
    const Rect b{kBodyX, y, kBodyR - kBodyX, 12};
    if (sel) {
      c.fillRound(b, 2, theme::accentBg);
      c.strokeRound(b, 2, theme::accent);
    }
    fonts_.draw(c, Face::Mono, theme::kSmall, b.x + 4, y + 9, label, sel ? theme::text : theme::text2);
    const char* val = "ENTER";
    fonts_.draw(c, Face::MonoBold, theme::kSmall, b.right() - 4 - fonts_.width(Face::MonoBold, theme::kSmall, val), y + 9, val, vc);
  };
  drawChoice(33, "RESET SETTINGS", st_.resetRow == 0, theme::text);
  drawChoice(47, "FACTORY RESET", st_.resetRow == 1, st_.resetRow == 1 ? theme::accentLight : theme::text);
  c.hline(kBodyX + 2, kBodyR - 2, 64, theme::line2);
  const std::string note = tr(st_.resetRow == 0 ? "reset.settings_note" : "reset.factory_note");
  int ly = 75;
  for (const std::string& l : wrapText(fonts_, Face::Text, theme::kTiny, note, kBodyR - kBodyX - 8, 5)) {
    fonts_.draw(c, Face::Text, theme::kTiny, kBodyX + 4, ly, l, theme::text2);
    ly += 10;
  }
  std::string foot;
  if (resetPlan_.factoryValid) {
    foot = trf("reset.disk_footer", {og::formatByteSize(resetPlan_.availableBytes), og::formatByteSize(resetPlan_.factoryBytes)});
  } else {
    foot = tr("reset.no_factory_short");
  }
  fonts_.draw(c, Face::Text, theme::kTiny, kBodyX + 4, 130,
              fitText(fonts_, Face::Text, theme::kTiny, foot, kBodyR - kBodyX - 8), theme::text3);
}

void SetScreen::drawWebView(Canvas& c) {
  const og::DeviceSettings d = dev();
  const PlatformInfo p = platform_ ? *platform_ : PlatformInfo{};
  const bool running = p.webRunning;
  const bool hasError = !running && !p.webError.empty();

  // Header
  fonts_.draw(c, Face::Text, theme::kSmall, kBodyX + 1, 28, "WEB · " + tr("web.title"), theme::accentLight);
  std::string badge = running ? (p.webActive > 0 ? trf("web.clients_active", {std::to_string(p.webActive)}) : "ON")
                              : (hasError ? "ERROR" : "OFF");
  Color badgeCol = running ? theme::chB : (hasError ? theme::accent : theme::text3);
  const int bw = fonts_.width(Face::MonoBold, theme::kTiny, badge);
  if (running) c.fillRect(Rect{kBodyR - bw - 8, 23, 4, 4}, theme::chB);
  fonts_.draw(c, Face::MonoBold, theme::kTiny, kBodyR - bw - 2, 28, badge, badgeCol);

  const bool showQr = running && !p.webUrl.empty();
  const int rightEdge = showQr ? 248 : kBodyR;

  // Toggle row
  drawRowIn(c, kBodyX, rightEdge, 33, "WEB EDITOR", d.webEnabled ? "ON" : "OFF", true, false,
            d.webEnabled ? theme::chB : theme::text2, 12);

  if (running) {
    auto kv = [&](int y, const char* lbl, const std::string& val, Color vc, Face f = Face::Mono) {
      fonts_.draw(c, Face::Mono, theme::kTiny, kBodyX + 3, y, lbl, theme::text3);
      const int lw = fonts_.width(Face::Mono, theme::kTiny, lbl) + 6;
      const std::string fit = fitText(fonts_, f, theme::kSmall, val, rightEdge - kBodyX - lw - 4);
      fonts_.draw(c, f, theme::kSmall, kBodyX + lw, y, fit, vc);
    };
    std::string dispUrl = p.webUrl;
    if (dispUrl.rfind("http://", 0) == 0) dispUrl = dispUrl.substr(7);
    kv(56, "URL", dispUrl, theme::text);

    std::string dispMdns = p.webMdnsUrl;
    if (dispMdns.rfind("http://", 0) == 0) dispMdns = dispMdns.substr(7);
    if (!dispMdns.empty()) {
      kv(68, "mDNS", dispMdns, theme::text2);
    } else {
      kv(68, "PORT", std::to_string(p.webPort), theme::text2);
    }

    kv(81, "PIN", og::formatPinSpaced(p.webPin), theme::arp, Face::MonoBold);

    c.hline(kBodyX + 2, rightEdge - 2, 87, theme::line2);
    std::string cli = p.webRemembered > 0
                          ? trf("web.clients_count", {std::to_string(p.webRemembered),
                                                      p.webLatestClient.empty() ? "Browser" : p.webLatestClient})
                          : tr("web.clients_none");
    fonts_.draw(c, Face::Text, theme::kTiny, kBodyX + 3, 98,
                fitText(fonts_, Face::Text, theme::kTiny, cli, rightEdge - kBodyX - 6), theme::text2);

    int ly = 111;
    for (const std::string& l : wrapText(fonts_, Face::Text, theme::kTiny, tr("web.on_note"), rightEdge - kBodyX - 6, 2)) {
      fonts_.draw(c, Face::Text, theme::kTiny, kBodyX + 3, ly, l, theme::text3);
      ly += 10;
    }

    // Cached scannable QR code for p.webUrl on the right side (252..312, y=33..93).
    if (qrUrl_ != p.webUrl) {
      qrUrl_ = p.webUrl;
      qrSize_ = 0;
      qrModules_.clear();
      try {
        const auto qr = qrcodegen::QrCode::encodeText(qrUrl_.c_str(), qrcodegen::QrCode::Ecc::LOW);
        qrSize_ = qr.getSize();
        qrModules_.assign(static_cast<size_t>(qrSize_) * static_cast<size_t>(qrSize_), 0);
        for (int y = 0; y < qrSize_; ++y) {
          for (int x = 0; x < qrSize_; ++x) {
            qrModules_[static_cast<size_t>(y) * static_cast<size_t>(qrSize_) + static_cast<size_t>(x)] =
                qr.getModule(x, y) ? 1 : 0;
          }
        }
      } catch (...) {
        qrSize_ = 0;
      }
    }
    if (qrSize_ > 0) {
      const int scale = (qrSize_ <= 25) ? 2 : 1;
      const int quiet = 3;
      const int box = qrSize_ * scale + quiet * 2;
      const int qx = kBodyR - box;
      const int qy = 33;
      c.fillRound(Rect{qx, qy, box, box}, 2, theme::qrLight);
      for (int y = 0; y < qrSize_; ++y) {
        for (int x = 0; x < qrSize_; ++x) {
          if (qrModules_[static_cast<size_t>(y) * static_cast<size_t>(qrSize_) + static_cast<size_t>(x)]) {
            c.fillRect(Rect{qx + quiet + x * scale, qy + quiet + y * scale, scale, scale}, theme::qrDark);
          }
        }
      }
    }
  } else if (hasError) {
    const Rect eb{kBodyX, 50, kBodyR - kBodyX, 46};
    c.fillRound(eb, 3, theme::accentBg);
    c.strokeRound(eb, 3, theme::accent);
    int ly = 61;
    for (const std::string& l :
         wrapText(fonts_, Face::Text, theme::kTiny, trf("web.start_failed", {p.webError}), eb.w - 10, 3)) {
      fonts_.draw(c, Face::Text, theme::kTiny, eb.x + 5, ly, l, theme::accentLight);
      ly += 11;
    }
    fonts_.draw(c, Face::Mono, theme::kTiny, kBodyX + 3, 110, "PORT: " + std::to_string(d.webPort), theme::text3);
  } else {
    int ly = 58;
    for (const std::string& l : wrapText(fonts_, Face::Text, theme::kTiny, tr("web.off_note"), kBodyR - kBodyX - 6, 4)) {
      fonts_.draw(c, Face::Text, theme::kTiny, kBodyX + 3, ly, l, theme::text2);
      ly += 11;
    }
    fonts_.draw(c, Face::Mono, theme::kTiny, kBodyX + 3, 116, "PORT: " + std::to_string(d.webPort), theme::text3);
  }
}

void SetScreen::drawResetModal(Canvas& c) {
  c.fillRect(Rect{0, 0, kScreenW, kScreenH}, theme::bg, 0.68f);
  auto drawBox = [&](const Rect& r, Color border) {
    c.glow(r, 4, border, 3, 0.40f);
    c.fillRound(r, 4, theme::surface2);
    c.strokeRound(r, 4, border);
  };
  auto drawKv = [&](int x, int y, int lw, int tw, const std::string& k, const std::string& v, Color vc) {
    const int px = theme::kTiny + 1;
    fonts_.draw(c, Face::Text, px, x, y, fitText(fonts_, Face::Text, px, k, lw - 4), theme::text3);
    fonts_.draw(c, Face::Text, px, x + lw, y, fitText(fonts_, Face::Text, px, v, tw - lw), vc);
  };

  if (st_.resetStage == ResetStage::Confirm1 && st_.resetTarget == ResetTarget::Settings) {
    const Rect r{12, 23, 296, 102};
    drawBox(r, theme::accent);
    fonts_.draw(c, Face::Text, theme::kBody, r.x + 10, r.y + 15,
                fitText(fonts_, Face::Text, theme::kBody, tr("reset.settings_confirm1"), r.w - 20), theme::text);
    c.hline(r.x + 8, r.right() - 8, r.y + 21, theme::line2);
    const int x = r.x + 10, lw = 48, tw = r.w - 20;
    drawKv(x, r.y + 34, lw, tw, tr("reset.label_restore"), tr("reset.settings_what_reset"), theme::accentLight);
    drawKv(x, r.y + 47, lw, tw, tr("reset.label_keep"), tr("reset.settings_what_keep"), theme::chB);
    drawKv(x, r.y + 60, lw, tw, tr("reset.label_backup"), resetBackupRel_, theme::text2);
    fonts_.draw(c, Face::Text, theme::kTiny, x, r.y + 74,
                fitText(fonts_, Face::Text, theme::kTiny, tr("reset.settings_restart_hint"), tw), theme::text3);
    c.hline(r.x + 8, r.right() - 8, r.y + 82, theme::line2);
    fonts_.draw(c, Face::Text, theme::kTiny + 1, x, r.y + 95,
                fitText(fonts_, Face::Text, theme::kTiny + 1, tr("reset.confirm1_keys"), tw), theme::accentLight);
    return;
  }

  if (st_.resetStage == ResetStage::Confirm1 && st_.resetTarget == ResetTarget::Factory) {
    const Rect r{10, 17, 300, 114};
    drawBox(r, theme::accent);
    fonts_.draw(c, Face::Text, theme::kBody, r.x + 10, r.y + 15,
                fitText(fonts_, Face::Text, theme::kBody, tr("reset.factory_confirm1"), r.w - 20), theme::text);
    c.hline(r.x + 8, r.right() - 8, r.y + 21, theme::line2);
    const int x = r.x + 10, lw = 48, tw = r.w - 20;
    drawKv(x, r.y + 34, lw, tw, tr("reset.label_restore"),
           trf("reset.factory_what_restore", {og::formatByteSize(resetPlan_.factoryBytes)}), theme::accentLight);
    drawKv(x, r.y + 47, lw, tw, tr("reset.label_move"), tr("reset.factory_what_move"), theme::arp);
    drawKv(x, r.y + 60, lw, tw, tr("reset.label_folder"), trf("reset.factory_folder_val", {resetBackupRel_}), theme::text2);
    drawKv(x, r.y + 73, lw, tw, tr("reset.label_disk"),
           trf("reset.factory_disk_ok", {og::formatByteSize(resetPlan_.requiredBytes), og::formatByteSize(resetPlan_.availableBytes)}),
           theme::chB);
    fonts_.draw(c, Face::Text, theme::kTiny, x, r.y + 86,
                fitText(fonts_, Face::Text, theme::kTiny, tr("reset.factory_caution_hint"), tw), theme::text3);
    c.hline(r.x + 8, r.right() - 8, r.y + 93, theme::line2);
    fonts_.draw(c, Face::Text, theme::kTiny + 1, x, r.y + 106,
                fitText(fonts_, Face::Text, theme::kTiny + 1, tr("reset.confirm1_keys"), tw), theme::accentLight);
    return;
  }

  if (st_.resetStage == ResetStage::Confirm2) {
    const Rect r{16, 26, 288, 94};
    drawBox(r, theme::accent);
    const bool fac = st_.resetTarget == ResetTarget::Factory;
    fonts_.draw(c, Face::Text, theme::kBody, r.x + 10, r.y + 16,
                fitText(fonts_, Face::Text, theme::kBody, tr(fac ? "reset.factory_confirm2" : "reset.settings_confirm2"), r.w - 20),
                theme::accentLight);
    c.hline(r.x + 8, r.right() - 8, r.y + 22, theme::accentLine);
    const int x = r.x + 10, tw = r.w - 20;
    fonts_.draw(c, Face::Text, theme::kTiny + 1, x, r.y + 37,
                fitText(fonts_, Face::Text, theme::kTiny + 1,
                        trf(fac ? "reset.factory_confirm2_line1" : "reset.settings_confirm2_line1", {resetBackupRel_}), tw),
                theme::text);
    fonts_.draw(c, Face::Text, theme::kTiny + 1, x, r.y + 51,
                fitText(fonts_, Face::Text, theme::kTiny + 1,
                        tr(fac ? "reset.factory_confirm2_line2" : "reset.settings_confirm2_line2"), tw),
                theme::arp);
    const Rect kb{r.x + 10, r.y + 60, r.w - 20, 24};
    c.fillRound(kb, 3, theme::accentBg);
    c.strokeRound(kb, 3, theme::accentLine);
    fonts_.draw(c, Face::Text, theme::kSmall, kb.x + 10, kb.y + 15,
                fitText(fonts_, Face::Text, theme::kSmall, tr("reset.confirm2_yes"), kb.w / 2 - 12), theme::accentPale);
    fonts_.draw(c, Face::Text, theme::kSmall, kb.x + kb.w / 2 - 2, kb.y + 15,
                fitText(fonts_, Face::Text, theme::kSmall, tr("reset.confirm2_no"), kb.w / 2 - 6), theme::text2);
    return;
  }

  if (st_.resetStage == ResetStage::Running) {
    const Rect r{20, 35, 280, 78};
    drawBox(r, theme::accent);
    fonts_.draw(c, Face::Text, theme::kBody, r.x + 10, r.y + 17,
                fitText(fonts_, Face::Text, theme::kBody, tr("reset.running_title"), r.w - 20), theme::text);
    fonts_.draw(c, Face::Text, theme::kTiny + 1, r.x + 10, r.y + 32,
                fitText(fonts_, Face::Text, theme::kTiny + 1, tr("reset.running_warn"), r.w - 20), theme::arp);
    const Rect bar{r.x + 10, r.y + 42, r.w - 20, 6};
    c.fillRound(bar, 2, theme::bg);
    c.strokeRound(bar, 2, theme::line2);
    const auto phase = static_cast<og::ResetPhase>(resetPhase_.load(std::memory_order_relaxed));
    const int done = resetDone_.load(std::memory_order_relaxed);
    const int total = std::max(1, resetTotal_.load(std::memory_order_relaxed));
    float frac = 0.0f;
    if (phase == og::ResetPhase::Staging) {
      frac = 0.80f * std::clamp(static_cast<float>(done) / static_cast<float>(total), 0.0f, 1.0f);
    } else if (phase == og::ResetPhase::BackingUp || phase == og::ResetPhase::Applying) {
      frac = 0.80f + 0.16f * std::clamp(static_cast<float>(done) / static_cast<float>(total), 0.0f, 1.0f);
    } else if (phase == og::ResetPhase::Cleaning) {
      frac = 0.96f;
    } else if (phase == og::ResetPhase::Done) {
      frac = 1.0f;
    }
    const int fw = std::max(4, static_cast<int>(static_cast<float>(bar.w) * frac));
    c.fillRound(Rect{bar.x, bar.y, std::min(bar.w, fw), bar.h}, 2, theme::accent);
    const int pct = static_cast<int>(frac * 100.0f + 0.5f);
    const char* phKey = phase == og::ResetPhase::Staging     ? "reset.phase_staging"
                        : phase == og::ResetPhase::BackingUp ? "reset.phase_backup"
                        : phase == og::ResetPhase::Applying  ? "reset.phase_apply"
                                                             : "reset.phase_clean";
    const std::string detail = trf("reset.progress_detail",
                                   {tr(phKey), std::to_string(done), std::to_string(total), std::to_string(pct)});
    fonts_.draw(c, Face::Text, theme::kTiny + 1, r.x + 10, r.y + 63,
                fitText(fonts_, Face::Text, theme::kTiny + 1, detail, r.w - 20), theme::text2);
    return;
  }

  if (st_.resetStage == ResetStage::LowSpace) {
    const Rect r{14, 24, 292, 98};
    drawBox(r, theme::arp);
    fonts_.draw(c, Face::Text, theme::kBody, r.x + 10, r.y + 16,
                fitText(fonts_, Face::Text, theme::kBody, tr("reset.low_space_title"), r.w - 20), theme::arp);
    c.hline(r.x + 8, r.right() - 8, r.y + 22, theme::line2);
    const int x = r.x + 10, tw = r.w - 20;
    const uint64_t deficit = resetPlan_.requiredBytes > resetPlan_.availableBytes
                                 ? resetPlan_.requiredBytes - resetPlan_.availableBytes
                                 : 0;
    fonts_.draw(c, Face::Text, theme::kTiny + 1, x, r.y + 37,
                fitText(fonts_, Face::Text, theme::kTiny + 1,
                        trf("reset.low_space_need", {og::formatByteSize(resetPlan_.requiredBytes)}), tw),
                theme::text);
    fonts_.draw(c, Face::Text, theme::kTiny + 1, x, r.y + 50,
                fitText(fonts_, Face::Text, theme::kTiny + 1,
                        trf("reset.low_space_free", {og::formatByteSize(resetPlan_.availableBytes), og::formatByteSize(deficit)}), tw),
                theme::accentLight);
    int ly = r.y + 64;
    for (const std::string& l : wrapText(fonts_, Face::Text, theme::kTiny, tr("reset.low_space_hint"), tw, 2)) {
      fonts_.draw(c, Face::Text, theme::kTiny, x, ly, l, theme::text3);
      ly += 10;
    }
    fonts_.draw(c, Face::Text, theme::kTiny + 1, x, r.y + 91, tr("reset.back_keys"), theme::text2);
    return;
  }

  // ResetStage::Error
  const Rect r{18, 34, 284, 80};
  drawBox(r, theme::accent);
  fonts_.draw(c, Face::Text, theme::kBody, r.x + 10, r.y + 16,
              fitText(fonts_, Face::Text, theme::kBody, tr("reset.error_title"), r.w - 20), theme::accentLight);
  c.hline(r.x + 8, r.right() - 8, r.y + 22, theme::line2);
  int ly = r.y + 36;
  for (const std::string& l : wrapText(fonts_, Face::Text, theme::kTiny + 1, resetError_, r.w - 20, 2)) {
    fonts_.draw(c, Face::Text, theme::kTiny + 1, r.x + 10, ly, l, theme::text);
    ly += 12;
  }
  fonts_.draw(c, Face::Text, theme::kTiny + 1, r.x + 10, r.y + 72, tr("reset.back_keys"), theme::text2);
}

void SetScreen::drawPicker(Canvas& c) {
  // v0.97.1.3: the PATCH list's look, small: ★, the name, the category.
  const Rect b{kBodyX - 4, 22, kBodyR - kBodyX + 6, 110};
  c.fillRound(b, 4, theme::surface);
  c.strokeRound(b, 4, theme::accent);
  fonts_.draw(c, Face::Text, theme::kSmall, b.x + 6, b.y + 10, tr("set.pick_title"), theme::accentLight);
  const auto& lib = synth_->library();
  const int n = static_cast<int>(lib.size());
  const og::DeviceSettings d = dev();
  const int row = st_.row[Midi] - kMidiRows;
  const std::string cur = row >= 0 && row < static_cast<int>(d.learn.size()) ? d.learn[static_cast<size_t>(row)].patch : std::string();
  for (int k = 0; k < 7 && st_.pickTop + k < n; ++k) {
    const int i = st_.pickTop + k;
    const auto& e = lib[static_cast<size_t>(i)];
    const Rect r{b.x + 3, b.y + 14 + k * 12, b.w - 10, 11};
    const bool on = i == st_.pickRow;
    if (on) {
      c.fillRound(r, 2, theme::accentBg);
      c.strokeRound(r, 2, theme::accent);
    }
    if (synth_->favorite(i)) fonts_.draw(c, Face::Text, theme::kSmall, r.x + 3, r.y + 9, "★", theme::arp);
    if (synth_->patchKey(i) == cur) c.fillRound({r.x + 4, r.y + 4, 4, 4}, 2, theme::accentLight);
    const std::string cat = e.meta.category;
    const int cw = cat.empty() ? 0 : fonts_.width(Face::Mono, theme::kTiny, cat) + 6;
    fonts_.draw(c, Face::Text, theme::kSmall, r.x + 13, r.y + 9, fitText(fonts_, Face::Text, theme::kSmall, e.name, r.w - 18 - cw),
                on ? theme::text : theme::text2);
    if (cw) fonts_.draw(c, Face::Mono, theme::kTiny, r.right() - cw + 2, r.y + 8, cat, theme::text3);
  }
  if (n > 7) {
    const int h = 7 * 12, bh = std::max(4, h * 7 / n), by = b.y + 14 + (h - bh) * st_.pickTop / std::max(1, n - 7);
    c.fillRect({b.right() - 4, b.y + 14, 1, h}, theme::line2);
    c.fillRect({b.right() - 4, by, 1, bh}, theme::accent);
  }
  // v0.97.1.4: MORPH TIME of this row (←→; 0 = the usual switch).
  const int fy = b.y + 14 + 7 * 12 + 1;
  c.hline(b.x + 3, b.right() - 4, fy, theme::line2);
  fonts_.draw(c, Face::Mono, theme::kSmall, b.x + 6, fy + 9, "MORPH TIME", theme::text2);
  const std::string mt = morphText(pickMorph_);
  fonts_.draw(c, Face::MonoBold, theme::kSmall, b.right() - 6 - fonts_.width(Face::MonoBold, theme::kSmall, mt), fy + 9, mt, theme::accentLight);
}

void SetScreen::drawLicense(Canvas& c) {
  if (license_.empty()) license_ = licenseLines();
  const Rect b{kBodyX, 21, kBodyR - kBodyX, 112};
  c.fillRound(b, 4, theme::surface);
  c.strokeRound(b, 4, theme::line2);
  const int n = static_cast<int>(license_.size());
  for (int k = 0; k < 12 && st_.licenseTop + k < n; ++k) {
    const std::string& l = license_[static_cast<size_t>(st_.licenseTop + k)];
    fonts_.draw(c, Face::Mono, theme::kTiny, b.x + 4, b.y + 9 + k * 9, l, l.rfind("==", 0) == 0 ? theme::accentLight : theme::text2);
  }
  if (n > 12) {
    const int h = b.h - 6, bh = std::max(4, h * 12 / n), by = b.y + 3 + (h - bh) * st_.licenseTop / std::max(1, n - 12);
    c.fillRect({b.right() - 3, b.y + 3, 1, h}, theme::line2);
    c.fillRect({b.right() - 3, by, 1, bh}, theme::accent);
  }
}

}  // namespace og::ui
