#include "session.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <filesystem>
#include <thread>

#ifdef __linux__
#include <pthread.h>
#include <sched.h>
#include <unistd.h>
#endif

#include "config.h"
#include "core/patch.h"
#include "core/scales.h"
#include "disk_writer.h"
#include "first_run.h"
#include "i18n.h"
#include "paths.h"
#include "reset.h"
#include "shot.h"

namespace og::platform {

namespace {
// v0.99.38: this thread away from the audio thread's core (Linux; -1: any).
void keepOffCpu(int core) {
#ifdef __linux__
  const long n = sysconf(_SC_NPROCESSORS_ONLN);
  if (core < 0 || n < 2) return;
  cpu_set_t set;
  CPU_ZERO(&set);
  for (long i = 0; i < n && i < CPU_SETSIZE; ++i)
    if (i != core) CPU_SET(static_cast<int>(i), &set);
  pthread_setaffinity_np(pthread_self(), sizeof set, &set);
#else
  (void)core;
#endif
}
double clockMs() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
}  // namespace

const char* const kSharedUsage =
    "  [--fonts DIR] [--shots DIR] [--patches DIR] [--data DIR] [--factory DIR]\n"
    "  [--reset-settings]  (back up and reset settings.json, then exit)\n"
    "  [--lang en|ja|zh-Hans|zh-Hant]\n"
    "  [--keys piano|scale] [--scale-name NAME] [--root 0..11]\n"
    "  [--glitch hold|toggle] [--period FRAMES] [--no-audio]\n"
    "  [--chord-window MS] [--log-keys] [--log-midi] [--web-port PORT]\n"
    "  [--script \"tab*8 sym+n 7 fn+z shot wait:500 quit\"]  (keys pressed by the program)\n"
    "  [--splash | --no-splash]  (the start screen; without either: shown, but not with --script)\n"
    "  (the keyboard, the buffer and the MIDI port come from SET / settings.json\n"
    "   unless given here)\n";

bool parseSharedOption(int argc, char** argv, int& i, Options& o) {
  const std::string a = argv[i];
  auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
  if (a == "--fonts") {
    o.fonts = next();
  } else if (a == "--shots") {
    o.shots = next();
  } else if (a == "--data") {
    o.data = next();
  } else if (a == "--factory") {
    o.factory = next();
  } else if (a == "--reset-settings") {
    o.resetSettings = true;
  } else if (a == "--lang") {
    o.lang = next();
  } else if (a == "--patches") {
    o.patches = next();
  } else if (a == "--keys") {
    o.keyMap = next() == "scale" ? 1 : 0;  // v0.98.4: the first patch's scale lock MAP (PERF > KEY)
  } else if (a == "--scale-name") {
    const int s = og::scaleFromAlias(next().c_str());
    if (s >= 0) o.keyScale = s;
  } else if (a == "--root") {
    o.keyRoot = std::clamp(std::atoi(next().c_str()), 0, 11);
  } else if (a == "--glitch") {
    o.keyboard.glitchToggle = next() == "toggle";
    o.keyboardGiven = true;
  } else if (a == "--no-audio") {
    o.audio = false;
  } else if (a == "--period") {
    o.period = std::clamp(std::atoi(next().c_str()), 32, 4096);
    o.periodGiven = true;
  } else if (a == "--log-keys") {
    o.logKeys = true;
  } else if (a == "--log-midi") {
    o.logMidi = true;
  } else if (a == "--chord-window") {  // v0.96.8: until SET (v0.98.x); saved to settings.json
    o.chordWindowMs = static_cast<float>(std::atof(next().c_str()));
  } else if (a == "--splash" || a == "--no-splash") {  // v0.99.36
    o.splash = a == "--splash" ? 1 : 0;
  } else if (a == "--script") {  // v0.98.0.1
    o.script = next();
  } else if (a == "--web-port") {  // v0.99.0
    const int p = std::atoi(next().c_str());
    if (p > 1024 && p <= 65535) o.webPort = p;
  } else {
    return false;
  }
  return true;
}

namespace {

std::string shotBase(const std::string& dir) {
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  const std::time_t t = std::time(nullptr);
  char stamp[32];
  std::strftime(stamp, sizeof stamp, "%Y%m%d_%H%M%S", std::localtime(&t));
  static int n = 0;
  char buf[64];
  std::snprintf(buf, sizeof buf, "/og_%s_%02d", stamp, ++n);
  return dir + buf;
}

// v0.97.1.2 --log-midi: one line per MIDI message, raw and read
// ("12345.6 ms  B0 07 40  ch 1  CC 7 = 64"). Clock (F8) is left out.
void logMidiMessage(uint8_t status, uint8_t data1, uint8_t data2, double ms) {
  if (status == 0xF8) return;
  char what[64];
  const int ch = (status & 0x0F) + 1;
  switch (status & 0xF0) {
    case 0x80: std::snprintf(what, sizeof what, "ch %d  note off %d", ch, data1); break;
    case 0x90:
      std::snprintf(what, sizeof what, data2 ? "ch %d  note on %d vel %d" : "ch %d  note off %d (on, vel 0)", ch, data1, data2);
      break;
    case 0xA0: std::snprintf(what, sizeof what, "ch %d  poly pressure %d = %d", ch, data1, data2); break;
    case 0xB0: std::snprintf(what, sizeof what, "ch %d  CC %d = %d", ch, data1, data2); break;
    case 0xC0: std::snprintf(what, sizeof what, "ch %d  program %d", ch, data1); break;
    case 0xD0: std::snprintf(what, sizeof what, "ch %d  pressure %d", ch, data1); break;
    case 0xE0: std::snprintf(what, sizeof what, "ch %d  bend %+d", ch, (data2 << 7 | data1) - 8192); break;
    default:
      std::snprintf(what, sizeof what, "%s", status == 0xFA ? "start" : status == 0xFB ? "continue" : status == 0xFC ? "stop" : "system");
      break;
  }
  std::printf("%10.1f ms  %02X %02X %02X  %s\n", ms, status, data1, data2, what);
  std::fflush(stdout);
}

}  // namespace

Session::Session(const char* program, const Options& options) : program_(program), opt_(options) {}

int runResetSettingsCli(const char* program, const Options& o, const char* argv0) {
  const og::AppPaths paths = og::resolveAppPaths(o.data, argv0 ? argv0 : "", o.factory);
  og::SettingsResetOptions ro;
  ro.keepFavorites = true;
  ro.keepAuthor = true;
  ro.keepLanguage = true;
  ro.defaultBuffer = o.freshBuffer;
  ro.defaultPeriods = o.freshPeriods;
  const og::SettingsResetResult res = og::resetSettingsFile(paths.dataDir, ro);
  if (!res.ok) {
    std::fprintf(stderr, "%s: reset-settings failed: %s\n", program, res.error.c_str());
    return 1;
  }
  std::printf("%s: settings reset to defaults (%s)\n", program, paths.settingsFile().c_str());
  if (res.hadPrevious && !res.backupPath.empty()) {
    std::printf("%s: previous settings backed up to %s%s\n", program, res.backupPath.c_str(),
                res.previousCorrupt ? " (unreadable; full defaults written)" : "");
  }
  return 0;
}

Session::~Session() {
  stopWeb();
  stopAudio();
}

bool Session::init(const char* argv0, const std::function<void(const og::ui::Canvas&)>& loading) {
  std::string err;
  fontDir_ = og::ui::findFontDir(opt_.fonts, argv0 ? argv0 : "");
  if (!fonts_.load(fontDir_, &err)) {
    std::fprintf(stderr, "%s: %s (use --fonts DIR)\n", program_.c_str(), err.c_str());
    return false;
  }
  // Engine, patches.
  engine_.prepare(opt_.sampleRate);
  engine_.setClickOutput(true);  // v0.98.9.2: monitor output hears the metronome click
  engine_.setMidiTimestamps(true);  // v0.98.9.3 (G3): MIDI events at their own sample
  synth_ = std::make_unique<og::ui::Synth>(engine_);
  synth_->setBackgroundEdits(true);  // v0.98.3.1: edits prepared on the worker (the UI never waits)
  paths_ = og::resolveAppPaths(opt_.data, argv0 ? argv0 : "", opt_.factory);
  const std::string& dataDir = paths_.dataDir;
  synth_->setFactoryDir(paths_.factoryDir);
  synth_->setPlatformDefaults(opt_.freshBuffer, opt_.freshPeriods);
  // v0.98.13: finish or clean up a factory reset interrupted by power loss
  // before scanning patches or reading settings.json.
  og::InterruptedResetResult interrupted;
  if (opt_.patches.empty()) {
    interrupted = og::recoverInterruptedReset(dataDir);
    if (interrupted.recovered || interrupted.failed || interrupted.cleanedStage) {
      std::fprintf(stderr, "%s: %s\n", program_.c_str(), interrupted.message.c_str());
    }
  }
  // store-deb (STORE_PLAN 3.3): the program's languages come from its factory
  // copy; the data folder's Lang/ only adds languages.
  if (!paths_.factoryDir.empty()) og::ui::setProgramLangDir(og::joinPath(paths_.factoryDir, "Lang"));
  // store-deb (STORE_PLAN 3.2): the Store build fills the data folder itself
  // (first start), and adds the factory files that are new after an update.
  og::FactorySeedResult seeded;
  if (paths_.packaged && opt_.patches.empty()) {
    seeded = og::seedFactoryData(paths_, og::config::kVersion);
    if (seeded.noSpace) {
      std::fprintf(stderr, "%s: factory data: not enough free space in %s (needs %s, free %s); nothing copied\n",
                   program_.c_str(), dataDir.c_str(), og::formatByteSize(seeded.neededBytes).c_str(),
                   og::formatByteSize(seeded.freeBytes).c_str());
    } else if (seeded.checked) {
      std::fprintf(stderr, "%s: factory data (%s, %s -> %s): %d file(s) copied (%s)%s%s\n", program_.c_str(),
                   paths_.factoryDir.c_str(), seeded.firstRun ? "first start" : seeded.previousVersion.c_str(),
                   og::config::kVersion, seeded.copied, og::formatByteSize(seeded.copiedBytes).c_str(),
                   seeded.error.empty() ? "" : "; stopped: ", seeded.error.c_str());
      for (const std::string& rel : seeded.added) std::fprintf(stderr, "%s:   + %s\n", program_.c_str(), rel.c_str());
    }
  }
  const std::string patchDir = opt_.patches.empty() ? dataDir + "/Patches" : opt_.patches;
  const int found = opt_.patches.empty() ? synth_->scanData(dataDir) : synth_->scanPatches(opt_.patches);
  // v0.94: the device settings (ARP, STEP slots, GLITCH, tempo) live in the data
  // folder too and are saved as they change.
  if (opt_.patches.empty()) {
    std::error_code ec;
    const bool fresh = !std::filesystem::exists(dataDir + "/settings.json", ec);
    synth_->setSettingsDir(dataDir);
    if (!synth_->corruptSettingsBackup().empty()) {
      std::fprintf(stderr, "%s: settings.json could not be read; backed up to %s and reset to defaults\n",
                   program_.c_str(), synth_->corruptSettingsBackup().c_str());
    }
    if (!synth_->settingsProtected().empty()) {  // v0.99.29 (S3)
      std::fprintf(stderr, "%s: %s; the defaults for this run, nothing written over it\n", program_.c_str(),
                   synth_->settingsProtected().c_str());
    }
    if (fresh && (opt_.freshBuffer > 0 || opt_.freshPeriods > 0)) {  // v0.98.1: the platform's buffer
      og::DeviceSettings d = synth_->device();
      if (opt_.freshBuffer > 0) d.buffer = opt_.freshBuffer;
      if (opt_.freshPeriods > 0) d.periods = opt_.freshPeriods;
      synth_->setDevice(d);
    }
  }
  if (opt_.chordWindowMs >= 0.0f) synth_->setChordWindow(opt_.chordWindowMs);  // v0.96.8
  // v0.95: the language (--lang, else settings.json, else English) and its CJK face.
  {
    const std::string code = !opt_.lang.empty() ? opt_.lang : synth_->language();
    std::string e;
    langDir_ = og::ui::findLangDir(dataDir);
    og::ui::setLanguage(langDir_, code, &e);
    if (!e.empty()) std::fprintf(stderr, "%s: %s\n", program_.c_str(), e.c_str());
    fonts_.setCjkFirst(og::ui::languageFont());
    if (opt_.splash > 0 || (opt_.splash < 0 && opt_.script.empty())) {  // v0.99.36
      splash_ = std::make_unique<SplashRun>();
      splash_->art.prepareText(fonts_, std::string("v") + og::config::kVersion);
      splash_->logo = std::thread([art = &splash_->art] { art->prepareLogo(); });
    }
    if (loading) {  // v0.98.3
      canvas_.clear(og::ui::Splash::kGround);
      loading(canvas_);
    }
  }
  if (found > 0) {
    std::string e;
    if (!synth_->selectPatch(0, &e) || !e.empty()) std::fprintf(stderr, "%s: %s\n", program_.c_str(), e.c_str());
  } else {
    std::fprintf(stderr, "%s: no patches in %s (init patch)\n", program_.c_str(), patchDir.c_str());
    synth_->useInitPatch();
  }
  if (opt_.keyMap >= 0 || opt_.keyScale >= 0 || opt_.keyRoot >= 0) {  // v0.98.4: not an edit of the patch
    og::KeySettings k = synth_->keySettings();
    if (opt_.keyMap >= 0) k.lock = opt_.keyMap ? og::ScaleLock::Map : og::ScaleLock::Off;
    if (opt_.keyScale >= 0) k.scale = opt_.keyScale;
    if (opt_.keyRoot >= 0) k.root = opt_.keyRoot;
    synth_->setKeySettings(k, false);
  }
  app_ = std::make_unique<og::ui::App>(fonts_, synth_.get());
  if (!synth_->corruptSettingsBackup().empty()) {
    app_->showNotice(og::ui::trf("reset.settings_corrupt_notice", {synth_->corruptSettingsBackup()}), 0.0, 5000.0, true);
  } else if (!synth_->settingsProtected().empty()) {  // v0.99.29 (S3)
    app_->showNotice(og::ui::tr("reset.settings_protected_notice"), 0.0, 8000.0, true);
  } else if (interrupted.failed) {  // v0.99.29 (R6)
    app_->showNotice(og::ui::tr("reset.interrupted_failed"), 0.0, 8000.0, true);
  } else if (interrupted.recovered) {
    app_->showNotice(og::ui::trf("reset.interrupted_recovered", {interrupted.backupRel}), 0.0, 5000.0, true);
  } else if (seeded.noSpace) {
    app_->showNotice(og::ui::trf("seed.no_space", {og::formatByteSize(seeded.neededBytes), og::formatByteSize(seeded.freeBytes)}),
                     0.0, 8000.0, true);
  } else if (!seeded.error.empty()) {
    app_->showNotice(og::ui::tr("seed.error"), 0.0, 8000.0, true);
  } else if (seeded.copied > 0) {
    app_->showNotice(seeded.firstRun ? og::ui::trf("seed.first", {std::to_string(seeded.copied), og::formatByteSize(seeded.copiedBytes)})
                                     : og::ui::trf("seed.added", {std::to_string(seeded.copied)}),
                     0.0, 5000.0, false);
  }
  midiIn_ = std::make_unique<MidiInput>(app_->midiRouter());  // v0.98.6
  midiIn_->setOutSource([this](og::Event& e) { return engine_.popMidiOut(e); });  // v0.98.6.1: MIDI out
  if (opt_.keyboardGiven) app_->playScreen().setKeyboard(opt_.keyboard);  // else SET's (settings.json)
  if (!opt_.script.empty()) {  // v0.98.0.1
    std::string e;
    if (!parseKeyScript(opt_.script, script_, &e)) {
      std::fprintf(stderr, "%s: %s\n", program_.c_str(), e.c_str());
      return false;
    }
  }
  return true;
}

void Session::startAudio(AudioDriver* driver) {
  stopAudio();
  if (!opt_.audio || !driver) return;
  if (!opt_.periodGiven) opt_.period = synth_->device().buffer;  // v0.97.1: SET > AUDIO
  std::string e;
  audio_ = driver;
  audioOn_ = driver->start(engine_, opt_.sampleRate, opt_.period, &e);
  audioRetry_ = !audioOn_ && driver->lastStartBusy();  // v0.98.11.5
  audioRetryAt_ = audioRetryFrom_ = -1.0;
  if (!audioOn_)
    std::fprintf(stderr, "%s: audio: %s (%s)\n", program_.c_str(), e.c_str(),
                 audioRetry_ ? "trying again every second" : "running without sound");
}

// v0.98.11.5: another program still holds the card (PipeWire, for the
// launcher's sounds): every second one more try that does not wait, and the
// notice in the header meanwhile, so the program never stays silent unsaid.
void Session::retryAudio(double ms) {
  if (!audioRetry_ || !audio_ || audioOn_) return;
  if (audioRetryFrom_ < 0.0) audioRetryFrom_ = ms;
  if (audioRetryAt_ >= 0.0 && ms < audioRetryAt_) return;
  audioRetryAt_ = ms + 1000.0;
  audio_->setBusyWait(0);
  std::string e;
  audioOn_ = audio_->start(engine_, opt_.sampleRate, opt_.period, &e);
  if (audioOn_) {
    audioRetry_ = false;
    std::fprintf(stderr, "%s: audio: opened %.1f s after the first try\n", program_.c_str(), (ms - audioRetryFrom_) / 1000.0);
    app_->showNotice(og::ui::tr("audio.ready"), ms, 1500);
  } else if (!audio_->lastStartBusy()) {
    audioRetry_ = false;
    std::fprintf(stderr, "%s: audio: %s (running without sound)\n", program_.c_str(), e.c_str());
  } else {
    app_->showNotice(og::ui::tr("audio.busy"), ms, 1500);
  }
}

void Session::finish() {
  // v0.99.29 (S1): the end waits for a file being saved, by the device or by a
  // browser (which still gets its answer); nothing new is begun.
  if (web_) web_->beginClosing();
  if (app_ && synth_ && synth_->saving()) {
    do {
      while (synth_->saving()) {
        synth_->pollLoad();
        if (web_) web_->pumpUi(*synth_, 0.0, status_.cpuPercent, 0.0f, 0.0f);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
      }
    } while (app_->smpScreen().saveDueTake());
    if (web_) web_->letAnswersGo(300);
  }
  stopWeb();
  if (!app_) return;
  const std::string line = app_->writeRecovery();
  if (!line.empty()) std::fprintf(stderr, "%s: %s\n", program_.c_str(), line.c_str());
  synth_->flushSaves();
}

void Session::stopWeb() {
  webStart_.reset();  // v0.99.38: still being started: waited for, then given up
  if (web_) {
    if (synth_) web_->releaseWebKeys(*synth_);  // v0.99.6: no PC-keyboard note rings on
    web_->stop();
    web_.reset();
    std::fprintf(stderr, "%s: web: stopped\n", program_.c_str());
  }
  platform_.webRunning = false;
  platform_.webPin.clear();
  platform_.webActive = 0;
  ++platform_.webVersion;
}

void Session::syncWeb(double ms) {
  if (!synth_ || !app_) return;
  const og::DeviceSettings& d = synth_->device();
  const int wantPort = opt_.webPort > 0 ? opt_.webPort : d.webPort;
  const bool wantOn = d.webEnabled;

  if (!wantOn) {
    webFailedOnToggle_ = false;
    if (!platform_.webError.empty()) {
      platform_.webError.clear();
      ++platform_.webVersion;
    }
    if ((web_ || webStart_) && !synth_->saving()) stopWeb();  // v0.99.29 (S1): after a save running
    return;
  }

  // Port changed while running: restart cleanly on new port.
  if ((web_ || webStart_) && webLastPort_ != wantPort && !synth_->saving()) {
    stopWeb();
    webFailedOnToggle_ = false;
  }

  if (!web_ && !webStart_ && !webFailedOnToggle_) {
    WebServerConfig cfg;
    cfg.paths = paths_;
    cfg.fontDir = fontDir_;
    cfg.langDir = langDir_;
    cfg.bindAddr = "0.0.0.0";
    cfg.port = wantPort;
    cfg.wifiKeepalive = opt_.webWifiKeepalive;
    cfg.uiWake = webWake_;  // v0.99.9.2
    webLastPort_ = wantPort;
    webStart_ = std::make_unique<WebStart>();
    webStart_->server = std::make_unique<WebServer>();
    webStart_->server->setKeyRouter(&app_->playScreen().router());  // v0.99.6: the PC keyboard plays like the device's
    auto start = [w = webStart_.get(), cfg, wake = webWake_] {
      try {
        w->ok = w->server->start(cfg, &w->error);
      } catch (const std::exception& e) {  // no memory, no thread: said as any other reason
        w->error = e.what();
      }
      w->done.store(true, std::memory_order_release);
      if (wake) wake();  // the next frame takes it at once
    };
    if (splash_) {  // v0.99.38: under the start screen, which is drawn meanwhile
      webStart_->thread = std::thread([start, core = opt_.audioCpu] {
        keepOffCpu(core);
        start();
      });
    } else {
      start();
    }
  }
  if (webStart_) {
    if (!webStart_->done.load(std::memory_order_acquire)) return;
    if (webStart_->thread.joinable()) webStart_->thread.join();
    std::unique_ptr<WebServer> srv = std::move(webStart_->server);
    const std::string err = webStart_->error;
    const bool ok = webStart_->ok;
    webStart_.reset();
    if (!ok) {
      webFailedOnToggle_ = true;
      platform_.webRunning = false;
      platform_.webPort = wantPort;
      platform_.webError = err;
      platform_.webUrl.clear();
      platform_.webMdnsUrl.clear();
      platform_.webPin.clear();
      ++platform_.webVersion;
      std::fprintf(stderr, "%s: web: failed to start on port %d: %s\n", program_.c_str(), wantPort, err.c_str());
      app_->showNotice(og::ui::trf("web.start_failed", {err}), ms, 4500, true);
      return;
    }
    web_ = std::move(srv);
    webVersionSeen_ = 0;
    const WebStatus st = web_->status();
    std::fprintf(stderr, "%s: web: listening on %s%s (PIN %s)\n", program_.c_str(), st.lanUrl.c_str(),
                 st.mdnsUrl.empty() ? "" : (" / " + st.mdnsUrl).c_str(), og::formatPinSpaced(st.pin).c_str());
  }

  if (!web_) return;

  if (app_->takeWebNewPinRequest()) {
    const std::string newPin = web_->regeneratePin();
    std::fprintf(stderr, "%s: web: regenerated PIN %s\n", program_.c_str(), og::formatPinSpaced(newPin).c_str());
    app_->showNotice(og::ui::trf("web.pin_new", {og::formatPinSpaced(newPin)}), ms, 3000);
  }
  if (app_->takeWebRevokeRequest()) {
    const int n = web_->revokeAllSessions();
    std::fprintf(stderr, "%s: web: revoked %d remembered session(s)\n", program_.c_str(), n);
    app_->showNotice(n > 0 ? og::ui::trf("web.revoked", {std::to_string(n)}) : og::ui::tr("web.revoked_none"), ms, 2500);
  }

  const float peak = engine_.display().peekOutputPeak();
  web_->pumpUi(*synth_, ms, status_.cpuPercent, peak, peak);
  if (web_->takeFilesDirty()) {
    app_->smpScreen().markFilesDirty();
  }

  const WebStatus st = web_->status();
  if (st.version != webVersionSeen_ || st.activeClients != platform_.webActive) {
    webVersionSeen_ = st.version;
    platform_.webRunning = st.running;
    platform_.webPort = st.port;
    platform_.webUrl = st.lanUrl;
    platform_.webMdnsUrl = st.mdnsUrl;
    platform_.webPin = st.pin;
    platform_.webError = st.error;
    platform_.webRemembered = st.rememberedCount;
    platform_.webActive = st.activeClients;
    platform_.webLatestClient = st.latestClient;
    ++platform_.webVersion;
  }
}

void Session::stopAudio() {
  if (audio_) audio_->stop();
  audio_ = nullptr;
  audioOn_ = false;
  audioRetry_ = false;
}

// v0.98.0.1 --script: one step at a time. A key goes down, 60 ms later up,
// 90 ms later the next step; the actions pass through Input like real keys.
void Session::runScript(double ms) {
  if (scriptAt_ >= script_.size() || ms < scriptDue_) return;
  const ScriptStep& st = script_[scriptAt_];
  switch (st.kind) {
    case ScriptStep::Kind::Tap:
      if (!scriptDown_) {
        for (og::ui::Key m : st.mods) input_.keyDown(m, ms, actions_);
        input_.keyDown(st.key, ms, actions_);
        scriptDown_ = true;
        scriptDue_ = ms + (st.holdMs > 0.0 ? st.holdMs : 60.0);
        return;  // the same step again: the release
      }
      input_.keyUp(st.key, ms, actions_);
      for (og::ui::Key m : st.mods) input_.keyUp(m, ms, actions_);
      scriptDown_ = false;
      scriptDue_ = ms + 90.0;
      break;
    case ScriptStep::Kind::Shot:
      shotDue_ = true;  // taken by draw(), after the screen is drawn
      scriptDue_ = ms + 90.0;
      break;
    case ScriptStep::Kind::Wait: scriptDue_ = ms + st.waitMs; break;
    case ScriptStep::Kind::Quit: quit_ = true; break;
  }
  ++scriptAt_;
}

void Session::keyEvent(og::ui::Key k, bool down, double ms) {
  keyEvent(k, down, ms, app_->playScreen().router().route(k, down, ms));
}

void Session::keyEvent(og::ui::Key k, bool down, double ms, const og::ui::KeyRouter::Routed& r) {
  // v0.99.36: the key that ends the start screen, and its release (the router
  // sends none of them to the engine: handleKeys()).
  const size_t i = static_cast<size_t>(k);
  if (i < splashKeys_.size() && k != og::ui::Key::None && (down ? splash_ != nullptr : splashKeys_[i])) {
    splashKeys_[i] = down;
    if (down) {
      splash_.reset();
      splashDone_ = true;
    }
    keySeq_ = r.seq;
    return;
  }
  if (down)
    input_.keyDown(k, ms, actions_, r.routed, r.note);
  else
    input_.keyUp(k, ms, actions_, r.routed);
  keySeq_ = r.seq;
}

void Session::handleKeys(double ms) {
  runScript(ms);
  input_.tick(ms, actions_);
  for (const og::ui::KeyAction& a : actions_) app_->handle(a, ms);
  if (app_->takeQuitRequest()) quit_ = true;  // v0.98.3: ESC held, then Enter
  actions_.clear();
  // v0.98.2: how the keys play now, then every key so far counts as handled.
  if (splash_)
    app_->playScreen().router().publish(og::ui::KeyRouter::View::Off);
  else
    app_->publishKeys();
  app_->playScreen().router().processed(keySeq_);
}

void Session::midi(uint8_t status, uint8_t data1, uint8_t data2, double ms, bool routed) {
  if (opt_.logMidi) logMidiMessage(status, data1, data2, ms);  // v0.97.1.2: what the controller really sends
  app_->midi(status, data1, data2, ms, routed);
}

bool Session::pumpMidi(double ms) {
  const std::string& want = synth_->device().midiPort;
  if (want != midiWanted_) {
    midiWanted_ = want;
    midiIn_->setWanted(want);
  }
  {  // v0.98.6.1: CLOCK IN's port, OUT (port, channel, GM program), the Grove DIN
    const og::DeviceSettings& d = synth_->device();
    const std::string clock = d.clockInOn ? "+" + d.clockInPort : std::string();
    if (!midiApplied_ || clock != midiClock_) {
      midiClock_ = clock;
      midiIn_->setClockSource(d.clockInOn, d.clockInPort);
    }
    const std::string out = d.outOn ? "+" + d.outPort + "\n" + std::to_string(d.outChannel) + "\n" + std::to_string(d.outProgram)
                                    : std::string();
    if (!midiApplied_ || out != midiOut_) {
      midiOut_ = out;
      midiIn_->setOut(d.outOn, d.outPort, d.outChannel, d.outProgram);
    }
    midiIn_->setGroveDin(d.groveDin);
    midiIn_->setBle(d.ble);  // v0.98.6.3
    midiIn_->setBleLowLatency(d.bleLowLatency);  // v0.98.6.3.1
    midiApplied_ = true;
  }
  bool played = false, ports = false;
  MidiInputEvent e;
  while (midiIn_->pop(e)) {
    switch (e.type) {
      case MidiInputEvent::Type::Message:
        if (midiObserver_) midiObserver_(e);
        if ((e.status & 0xF0) == 0x90 && e.data2 > 0) played = true;
        // On the frame clock (read on another thread, never after this frame).
        midi(e.status, e.data1, e.data2, std::min(e.ms, ms), e.routed);
        if (e.status < 0xF8) midiLastMs_ = ms;  // the header's lamp: not the clock
        break;
      case MidiInputEvent::Type::Added: {
        const std::string dev = midiIn_->deviceName(e.source);
        if (opt_.logMidi) std::printf("midi: + %s (%s)\n", midiIn_->portName(e.source).c_str(), dev.c_str());
        // v0.98.6.2: not the USB MIDI device's port (there all the time; the platform tells of a host).
        // v0.98.8.5: nor the Grove DIN's: the unit cannot be detected, the port is there while
        // SET > MIDI > GROVE DIN is on (it was told at every start as if a device had been plugged in).
        if (++midiDevices_[dev] == 1 && dev != "USB (PC)" && dev != "DIN") {
          if (dev == "BLE")  // v0.98.6.3: a phone over BLE-MIDI (v0.98.6.3.1: the port is "BLE")
            app_->showNotice(og::ui::trf("midi.ble_connected", {midiIn_->bleStatus().peer}), ms, 2500);
          else
            app_->showNotice(og::ui::trf("midi.connected", {dev}), ms, 2500);
        }
        ports = true;
        break;
      }
      case MidiInputEvent::Type::Removed: {
        const std::string dev = midiIn_->deviceName(e.source);
        if (opt_.logMidi) std::printf("midi: - %s (%s)\n", midiIn_->portName(e.source).c_str(), dev.c_str());
        auto it = midiDevices_.find(dev);
        if (it != midiDevices_.end() && --it->second <= 0) {
          midiDevices_.erase(it);
          if (dev == "BLE")
            app_->showNotice(og::ui::tr("midi.ble_disconnected"), ms, 2500);
          else if (dev != "USB (PC)" && dev != "DIN")
            app_->showNotice(og::ui::trf("midi.disconnected", {dev}), ms, 2500);
        }
        midiIn_->forget(e.source);
        ports = true;
        break;
      }
      case MidiInputEvent::Type::Outputs:  // v0.98.6.1
        platform_.midiOutPorts = midiIn_->outPorts();
        break;
    }
  }
  {  // v0.98.6.3: BLE-MIDI's state for SET > MIDI > BLE
    const uint32_t v = midiIn_->bleVersion();
    if (v != bleVersion_) {
      bleVersion_ = v;
      const BleStatus s = midiIn_->bleStatus();
      platform_.ble = static_cast<int>(s.state);
      platform_.blePeer = s.peer;
      platform_.bleError = s.error;
      platform_.bleWarning = !s.warning.empty();
      platform_.bleConn = s.bleConn;
      ++platform_.bleVersion;
      ports = true;
    }
  }
  if (ports) {
    platform_.midiPorts = midiIn_->ports();
    if (opt_.logMidi) std::fflush(stdout);
  }
  // What SET shows as the port in use: every port (ALL), or SET's when it is there.
  platform_.midiOpen.clear();
  if (!want.empty()) {
    for (const std::string& p : platform_.midiPorts)
      if (p == want) platform_.midiOpen = p;
  } else if (!platform_.midiPorts.empty()) {
    platform_.midiOpen = "ALL";
  }
  return played || ports;
}

void Session::screenshot() {
  og::ui::saveScreenshotInBackground(canvas(), shotBase(opt_.shots), program_);  // v0.99.29 (S1)
}

void Session::logKeyPress(int code, double pressedMs, double frameMs) {
  std::printf("key %-3d pressed %10.1f ms, handled in frame %ld at %10.1f ms\n", code, pressedMs, logFrame_, frameMs);
}

// v0.99.36: the start screen's frame, over the app's. The logo is drawn, then
// stands for 2.5 s; when a patch is still loading or the sound is not open yet
// it stands until they are; then the app's screen comes through.
bool Session::drawSplash(double ms) {
  if (splashDone_) {
    splashDone_ = false;
    return true;
  }
  SplashRun& s = *splash_;
  const double c0 = clockMs();
  if (s.logo.joinable()) s.logo.join();
  const double c1 = clockMs();
  parts_.wait = c1 - c0;
  if (s.last < 0.0) s.last = ms;
  app_->delayNotice(ms - s.last);
  s.sec += std::min(ms - s.last, SplashRun::kStepMs) / 1000.0;
  s.last = ms;
  const double sec = s.sec;
  if (s.fadeAt < 0.0 && sec >= og::ui::Splash::kFadeAtSec && !synth_->loading() && !audioRetry_) s.fadeAt = sec;
  const float left = s.fadeAt < 0.0 ? 1.0f : og::ui::Splash::left(sec, s.fadeAt);
  if (left <= 0.0f) {
    splash_.reset();
    return true;
  }
  parts_.logoSec = sec;
  s.art.draw(s.canvas, sec);
  if (left < 1.0f) s.canvas.mixOver(canvas_, 1.0f - left);
  parts_.art = clockMs() - c1;
  return true;
}

bool Session::draw(double ms) {
  retryAudio(ms);  // v0.98.11.5
  status_.cpuPercent = audioOn_ ? static_cast<int>(audio_->load() * 100.0f + 0.5f) : -1;
  parts_ = {};
  const double c0 = clockMs();
  syncWeb(ms);     // v0.99.0: Web editor lifecycle + UI command bridge
  parts_.web = clockMs() - c0;
  platform_.audio = audioOn_;
  platform_.sampleRate = opt_.sampleRate;
  platform_.period = opt_.period;
  platform_.audioMs = audioOn_ ? audio_->load() * 1000.0 * opt_.period / opt_.sampleRate : -1.0;
  app_->setPlatform(platform_);
  if (opt_.logKeys) {
    const uint32_t adv = engine_.stats().lyricAdvances;
    if (adv != logAdvances_) std::printf("  frame %ld at %10.1f ms: %u syllable advance(s)\n", logFrame_, ms, adv - logAdvances_);
    logAdvances_ = adv;
    ++logFrame_;
    std::fflush(stdout);
  }
  if (app_->takeScreenshotRequest()) screenshot();
  // v0.96.4: the microphone is open only while the patch listens to it.
  // v0.98.8: or while SMP > REC wants it.
  // v0.99.10: the engine readies the live input's ring before it comes.
  engine_.setLiveInput(micWanted());
  if (audioOn_) audio_->setMic(micWanted());
  status_.mic = audioOn_ ? audio_->mic() : -1;
  // v0.98.6: "MIDI" while a port SET listens to is there, lit while receiving.
  status_.midi = platform_.midiOpen.empty() ? 0 : ms - midiLastMs_ < 300.0 ? 2 : 1;
  app_->setStatus(status_);
  const double c1 = clockMs();
  bool drew = app_->draw(canvas_, ms);
  parts_.app = clockMs() - c1;
  if (splash_ || splashDone_) drew = drawSplash(ms);
  if (web_ && synth_) {
    const float peak = engine_.display().peekOutputPeak();
    web_->refreshState(*synth_, ms, status_.cpuPercent, peak, peak);
  }
  if (shotDue_) {  // v0.98.0.1 --script "shot": the screen as it is now
    shotDue_ = false;
    screenshot();
  }
  return drew;
}

}  // namespace og::platform
