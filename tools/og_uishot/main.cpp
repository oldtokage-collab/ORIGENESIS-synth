// og_uishot: draws UI screens after a key sequence and saves them as PNG
// (1x and 3x), without a window. For the screenshots of each version
// (devdocs/screens/vX.Y/) and the drawing snapshots of the tests
// (UI_SPEC 16.3).
//
//   og_uishot --out DIR [--fonts DIR] [--sound] [--data DIR] [--patches DIR] [--patch N] [--lang CODE]
//             [--settings DIR] [--midi-port NAME] [--imu | --imu-angles X,Y] [--camera-mock FILE]
//             [--keys piano|scale] [--scale-name NAME] [--root 0..11]
//             NAME=KEYS ...
//
// KEYS: comma-separated key presses, each pressed and released, with
// optional modifiers: "tab,tab,x,enter", "shift+tab", "fn+f", "4". v0.97.1:
// "midi:B0:74:64" sends a MIDI message (hex status, data); --settings DIR reads
// (and writes) DIR/settings.json; --midi-port NAME shows NAME as the open port;
// with --sound, SET > INFO shows the engine's measured time. A token
// "down:K" / "up:K" only presses / releases K, "wait:MS" lets time pass.
// v0.98.10.1: --camera-mock FILE: the machine has a camera that shows FILE
// (ui::StillCamera); a photo is a copy of FILE in the data folder's
// Images/Camera/ (so use a scratch --data folder).
// v0.98.8.6: "sleep:MS" waits MS ms of real time (a worker thread's job, such
// as AUTO's octave check), then lets 50 ms pass.
// With --sound the engine runs (offline, on this thread) with the factory
// patches of the data folder (build/data, or --data DIR; v0.91.1) or the
// patches of --patches DIR, so PLAY shows the sound; --patch N (v0.97) starts
// from patch N (1 = the first) instead of the first; 50 ms pass after every key. Every
// screen starts from a fresh app (and engine).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "app.h"
#include "i18n.h"
#include "core/engine.h"
#include "core/scales.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "gfx/theme.h"
#include "input/input.h"
#include "material_lists.h"
#include "shot.h"
#include "synth.h"

namespace {

using og::ui::Key;

Key keyByName(const std::string& n) {
  for (int i = 1; i < static_cast<int>(Key::kCount); ++i)
    if (n == og::ui::keyName(static_cast<Key>(i))) return static_cast<Key>(i);
  return Key::None;
}

struct Run {
  og::ui::App* app = nullptr;
  og::Engine* engine = nullptr;
  og::ui::Canvas canvas;
  og::ui::Input in;
  double ms = 0.0;
  std::vector<float> l = std::vector<float>(256), r = std::vector<float>(256);
  og::ui::PlatformInfo platform;  // v0.97.1
  og::ui::VolumeStatus volume;     // v0.98.2: --volume (the device's header)
  int cpuOverride = -1;            // --cpu N
  int batteryOverride = -1;        // --battery N
  double engineMs = 0.0;
  long engineFrames = 0;

  // Lets `dt` ms pass: the engine renders, the UI draws at 30 fps.
  void pass(double dt) {
    const double end = ms + dt;
    while (ms < end) {
      const double step = std::min(end - ms, 1000.0 / 30.0);
      if (engine) {
        int frames = static_cast<int>(step * 48.0);
        while (frames > 0) {
          const int n = std::min(frames, 256);
          const auto t0 = std::chrono::steady_clock::now();
          engine->process(l.data(), r.data(), n);
          engineMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
          engineFrames += n;
          frames -= n;
        }
        platform.audio = true;
        platform.audioMs = engineFrames > 0 ? engineMs * 256.0 / static_cast<double>(engineFrames) : -1.0;
        platform.cpuPercent = static_cast<int>(std::lround(100.0 * platform.audioMs / (256.0 / 48.0)));
      }
      if (cpuOverride >= 0) platform.cpuPercent = cpuOverride;
      if (batteryOverride >= 0) platform.battery = batteryOverride;
      app->setPlatform(platform);
      app->setStatus([&] {
        og::ui::HeaderStatus h = app->status();
        h.cpuPercent = platform.cpuPercent;
        if (batteryOverride >= 0) h.battery = batteryOverride;
        h.volume = volume;
        return h;
      }());
      ms += step;
      app->draw(canvas, ms);
    }
  }

  bool play(const std::string& keys, std::string& err) {
    std::stringstream ss(keys);
    std::string tok;
    std::vector<og::ui::KeyAction> acts;
    while (std::getline(ss, tok, ',')) {
      if (tok.empty()) continue;
      if (tok.rfind("midi:", 0) == 0) {  // v0.97.1: midi:B0:74:64[:ms]
        unsigned st = 0, d1 = 0, d2 = 0;
        double waitMs = 50.0;
        std::sscanf(tok.c_str() + 5, "%x:%u:%u:%lf", &st, &d1, &d2, &waitMs);
        app->midi(static_cast<uint8_t>(st), static_cast<uint8_t>(d1), static_cast<uint8_t>(d2), ms);
        if (waitMs > 0.0) pass(waitMs);
        continue;
      }
      if (tok.rfind("wait:", 0) == 0) {
        pass(std::atof(tok.c_str() + 5));
        continue;
      }
      if (tok.rfind("sleep:", 0) == 0) {  // v0.98.8.6
        std::this_thread::sleep_for(std::chrono::milliseconds(std::atoi(tok.c_str() + 6)));
        pass(50.0);
        continue;
      }
      int mode = 0;  // 0 press + release, 1 down only, 2 up only
      if (tok.rfind("down:", 0) == 0) {
        mode = 1;
        tok = tok.substr(5);
      } else if (tok.rfind("up:", 0) == 0) {
        mode = 2;
        tok = tok.substr(3);
      }
      std::vector<Key> mods;
      size_t p;
      while ((p = tok.find('+')) != std::string::npos) {
        const Key m = keyByName(tok.substr(0, p));
        if (m == Key::None) {
          err = "unknown key: " + tok.substr(0, p);
          return false;
        }
        mods.push_back(m);
        tok = tok.substr(p + 1);
      }
      const Key k = keyByName(tok);
      if (k == Key::None) {
        err = "unknown key: " + tok;
        return false;
      }
      acts.clear();
      for (Key m : mods) in.keyDown(m, ms, acts);
      if (mode != 2) in.keyDown(k, ms, acts);
      if (mode != 1) in.keyUp(k, ms + 10.0, acts);
      for (Key m : mods) in.keyUp(m, ms + 10.0, acts);
      for (const auto& a : acts) app->handle(a, ms);
      pass(50.0);
    }
    return true;
  }
};

void usage() {
  std::fprintf(stderr,
               "usage: og_uishot --out DIR [--fonts DIR] [--sound] [--patches DIR]\n"
               "                 [--keys piano|scale] [--scale-name NAME] [--root 0..11] NAME=KEYS ...\n");
}

}  // namespace

int main(int argc, char** argv) {
  og::ui::MaterialLists::setInline(true);  // v0.98.11.2: the screens show the lists at once
  std::string out, fontsDir, patchesDir, dataDir, factoryDir;
  int patchNumber = 1;
  int cpuOverride = -1, batteryOverride = -1;
  double bpmOverride = -1.0;
  std::string settingsDir, midiPort;  // v0.97.1
  int64_t diskFreeMb = -1;            // v0.98.13: --disk-free MB (for low-space shot)
  int resetProgPhase = -1, resetProgDone = 0, resetProgTotal = 48;  // --reset-progress
  bool kbGiven = false;
  int keyMap = -1, keyScale = -1, keyRoot = -1;  // v0.98.4: --keys / --scale-name / --root
  bool sound = false, imu = false, arpStep = false;
  double settleMs = 200.0;
  bool tapeShot = false;  // v0.98.5: --tape
  float imuX = 12.0f, imuY = -9.0f;  // v0.98.7: --imu's tilt (degrees)
  std::string cameraMock;            // v0.98.10.1
  og::ui::Synth::TapeView tapeView;
  std::string lang = "en";
  std::string themeArg;  // v0.99.25: --theme glow|offwhite|cud|hc
  int bigKnobArg = -1;   // v0.99.26: --big-knob on|off (-1 = default)
  bool lizardShot = false;  // v0.99.27: --lizard (force screen-edge lizard visible)
  og::ui::KeyboardSettings kb;
  std::vector<std::string> shots;
  og::ui::VolumeStatus vol;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if (a == "--out")
      out = next();
    else if (a == "--fonts")
      fontsDir = next();
    else if (a == "--settings" && i + 1 < argc)
      settingsDir = argv[++i];
    else if (a == "--midi-port" && i + 1 < argc)
      midiPort = argv[++i];
    else if (a == "--patch" && i + 1 < argc)
      patchNumber = std::max(1, std::atoi(argv[++i]));
    else if (a == "--sound")
      sound = true;
    else if (a == "--volume") {  // v0.98.2: speaker|headphones:DB[:mute][:limit]
      const std::string v = next();
      vol.shown = true;
      vol.headphones = v.rfind("headphones", 0) == 0;
      const size_t c = v.find(':');
      vol.db = c == std::string::npos ? -13 : std::atoi(v.c_str() + c + 1);
      vol.muted = v.find(":mute") != std::string::npos;
      vol.limited = v.find(":limit") != std::string::npos;
      vol.inDb = v.find(":db") != std::string::npos;  // v0.98.2.1: VOLUME DISPLAY dB
    }
    else if (a == "--tape") {  // v0.98.5: stopping|stopped|starting:SPEED[:PROGRESS] (needs --sound)
      const std::string v = next();
      const size_t c1 = v.find(':');
      const std::string ph = v.substr(0, c1);
      tapeView.phase = ph == "stopped"    ? og::ui::Synth::TapeView::Stopped
                       : ph == "starting" ? og::ui::Synth::TapeView::Starting
                                          : og::ui::Synth::TapeView::Stopping;
      if (c1 != std::string::npos) {
        tapeView.speed = static_cast<float>(std::atof(v.c_str() + c1 + 1));
        const size_t c2 = v.find(':', c1 + 1);
        if (c2 != std::string::npos) tapeView.progress = static_cast<float>(std::atof(v.c_str() + c2 + 1));
      }
      tapeShot = true;
    } else if (a == "--camera-mock") {
      cameraMock = next();
    } else if (a == "--imu") {
      imu = true;  // draw the IMU (the device) instead of the PAD
    } else if (a == "--imu-angles") {  // v0.98.7: X,Y degrees of tilt (implies --imu)
      imu = true;
      std::sscanf(next().c_str(), "%f,%f", &imuX, &imuY);
    }
    else if (a == "--arp-step")
      arpStep = true;  // ARP pattern STEP (PERF comes with v0.93)
    else if (a == "--settle")
      settleMs = std::atof(next().c_str());
    else if (a == "--data") {
      dataDir = next();
      sound = true;
    } else if (a == "--factory") {
      factoryDir = next();
    } else if (a == "--disk-free") {
      diskFreeMb = std::atoll(next().c_str());
    } else if (a == "--reset-progress") {
      int ph = 1, dn = 30, tot = 48;
      std::sscanf(next().c_str(), "%d:%d:%d", &ph, &dn, &tot);
      resetProgPhase = ph;
      resetProgDone = dn;
      resetProgTotal = tot;
    } else if (a == "--theme") {  // v0.99.25: glow | offwhite | cud | high_contrast | hc
      themeArg = next();
    } else if (a == "--big-knob") {  // v0.99.26: on | off
      const std::string v = next();
      bigKnobArg = (v == "off" || v == "0" || v == "false") ? 0 : 1;
    } else if (a == "--lizard") {  // v0.99.27: force screen-edge lizard visible
      lizardShot = true;
    } else if (a == "--lang") {  // v0.95: "en" (default), "ja", "zh-Hans", "zh-Hant"
      lang = next();
    } else if (a == "--patches") {
      patchesDir = next();
      sound = true;
    } else if (a == "--keys") {
      keyMap = next() == "scale" ? 1 : 0;  // v0.98.4: the patch's scale lock MAP (PERF > KEY)
    } else if (a == "--scale-name") {
      const int s = og::scaleFromAlias(next().c_str());
      if (s >= 0) keyScale = s;
    } else if (a == "--root") {
      keyRoot = std::atoi(next().c_str()) % 12;
    } else if (a == "--cpu") {
      cpuOverride = std::atoi(next().c_str());
    } else if (a == "--battery") {
      batteryOverride = std::atoi(next().c_str());
    } else if (a == "--bpm") {
      bpmOverride = std::atof(next().c_str());
    } else if (a.find('=') != std::string::npos)
      shots.push_back(a);
    else {
      usage();
      return 2;
    }
  }
  if (out.empty() || shots.empty()) {
    usage();
    return 2;
  }
  og::ui::Fonts fonts;
  std::string err;
  if (!fonts.load(og::ui::findFontDir(fontsDir, argv[0]), &err)) {
    std::fprintf(stderr, "og_uishot: %s\n", err.c_str());
    return 1;
  }
  const std::string data = og::ui::findDataDir(dataDir);
  og::ui::setLanguage(og::ui::findLangDir(data), lang, &err);
  fonts.setCjkFirst(og::ui::languageFont());
  std::error_code ec;
  std::filesystem::create_directories(out, ec);
  for (const std::string& s : shots) {
    const size_t eq = s.find('=');
    const std::string name = s.substr(0, eq), keys = s.substr(eq + 1);
    std::unique_ptr<og::Engine> engine;
    std::unique_ptr<og::ui::Synth> synth;
    if (sound) {
      engine = std::make_unique<og::Engine>();
      engine->prepare(48000.0);
      synth = std::make_unique<og::ui::Synth>(*engine);
      if (!factoryDir.empty()) synth->setFactoryDir(factoryDir);
      if (!settingsDir.empty()) synth->setSettingsDir(settingsDir);
      if ((patchesDir.empty() ? synth->scanData(data) : synth->scanPatches(patchesDir)) > 0)
        synth->selectPatch(patchNumber - 1);
      else
        synth->useInitPatch();
    }
    og::ui::App app(fonts, synth.get());
    if (!themeArg.empty()) {
      og::UiTheme th = og::UiTheme::Glow;
      if (og::uiThemeFromName(themeArg.c_str(), th)) {
        if (synth && settingsDir.empty()) {
          og::DeviceSettings d = synth->device();
          d.uiTheme = th;
          synth->setDevice(d);
        }
        og::ui::theme::apply(th);
      }
    }
    if (bigKnobArg >= 0 && synth && settingsDir.empty()) {
      og::DeviceSettings d = synth->device();
      d.bigKnob = bigKnobArg != 0;
      synth->setDevice(d);
    }
    std::unique_ptr<og::ui::StillCamera> camera;  // v0.98.10.1
    if (!cameraMock.empty()) {
      camera = std::make_unique<og::ui::StillCamera>(cameraMock);
      app.setCamera(camera.get());
    }
    if (kbGiven || settingsDir.empty()) app.playScreen().setKeyboard(kb);
    if (synth && (keyMap >= 0 || keyScale >= 0 || keyRoot >= 0)) {
      og::KeySettings k = synth->keySettings();
      if (keyMap >= 0) k.lock = keyMap ? og::ScaleLock::Map : og::ScaleLock::Off;
      if (keyScale >= 0) k.scale = keyScale;
      if (keyRoot >= 0) k.root = keyRoot;
      synth->setKeySettings(k, false);
    }
    if (tapeShot && synth) synth->setTapeViewForShot(tapeView);
    if (arpStep && synth) synth->setArpPattern(og::ArpPattern::Step);
    if (bpmOverride > 0.0 && synth) synth->setTempo(bpmOverride);
    Run run;
    run.app = &app;
    run.volume = vol;
    run.cpuOverride = cpuOverride;
    run.batteryOverride = batteryOverride;
    if (!midiPort.empty()) {
      run.platform.midiPorts = {midiPort};
      run.platform.midiOpen = midiPort;
    }
    run.engine = engine.get();
    if (imu) {  // v0.98.7: the device's IMU, held at one angle
      run.platform.imu = true;
      run.platform.imuX = imuX;
      run.platform.imuY = imuY;
    }
    if (camera) run.platform.camera = true;  // v0.98.10.2
    if (diskFreeMb >= 0) og::ui::MaterialLists::setFreeBytesForTest(diskFreeMb * 1024LL * 1024LL);  // v0.99.35: SMP too
    if (diskFreeMb >= 0) app.setScreen().setDiskSpaceOverrideForTest(static_cast<uint64_t>(diskFreeMb) * 1024ULL * 1024ULL);
    if (!run.play(keys, err)) {
      std::fprintf(stderr, "og_uishot: %s: %s\n", name.c_str(), err.c_str());
      return 1;
    }
    if (resetProgPhase >= 0) {
      app.setScreen().setResetProgressForShot(static_cast<og::ResetPhase>(resetProgPhase), resetProgDone, resetProgTotal);
    }
    if (lizardShot) app.lizard().forceShow(true);
    if (settleMs > 0.0) run.pass(settleMs);  // after any soft key flash
    app.draw(run.canvas, run.ms, true);
    if (!og::ui::saveScreenshot(run.canvas, out + "/" + name, &err)) {
      std::fprintf(stderr, "og_uishot: %s\n", err.c_str());
      return 1;
    }
    std::printf("%s/%s_1x.png, _3x.png\n", out.c_str(), name.c_str());
  }
  return 0;
}
