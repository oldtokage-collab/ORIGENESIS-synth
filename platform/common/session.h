// What the simulator (platform/sdl) and the device (platform/zero) share of
// their main programs (v0.98.0, taken out of platform/sdl/main.cpp): the
// command line, the start-up (fonts, engine, patches, settings, language),
// and the frame (keys -> app -> header status -> screen). A platform adds its
// window or panel, its keyboard, its audio driver and its MIDI ports.
//
// One frame of a platform's loop:
//
//   session.input().keyDown(key, ms, session.actions());   // its key events
//   session.handleKeys(ms);
//   session.pumpMidi(ms);                                   // v0.98.6: MIDI in (its transports feed midiInput())
//   if (session.draw(ms)) show(session.canvas());
#pragma once

#include <thread>
#include <array>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "app.h"
#include "midi_input.h"
#include "audio_driver.h"
#include "core/engine.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "key_script.h"
#include "paths.h"
#include "play.h"
#include "set.h"
#include "splash.h"
#include "synth.h"
#include "web_server.h"
#include "widgets.h"

namespace og::platform {

struct Options {
  std::string fonts;
  std::string shots = "screenshots";
  std::string patches;  // folder of patch files, resources next to them (instead of --data)
  std::string data;     // data folder (default: build/data)
  std::string factory;  // v0.98.13: read-only factory seed folder (--factory DIR)
  bool resetSettings = false;  // v0.98.13: --reset-settings (back up and reset settings.json, then exit)
  std::string lang;     // v0.95: "en", "ja", "zh-Hans", ... (default: settings.json, else English)
  og::ui::KeyboardSettings keyboard;
  bool keyboardGiven = false;  // v0.97.1: --glitch over SET's settings
  int keyMap = -1, keyScale = -1, keyRoot = -1;  // v0.98.4: --keys / --scale-name / --root: the first patch's scale lock
  bool periodGiven = false;    // v0.97.1: --period over SET > AUDIO > BUFFER
  bool audio = true;
  int sampleRate = 48000;
  int period = 256;      // frames per audio callback
  bool logKeys = false;  // v0.96.7: print when key presses arrive (investigation)
  bool logMidi = false;  // v0.97.1.2: print every MIDI message (a MIDI monitor)
  float chordWindowMs = -1.0f;  // v0.96.8: --chord-window (< 0: settings.json)
  std::string script;           // v0.98.0.1: --script, keys pressed by the program (key_script.h)
  int splash = -1;              // v0.99.36: the start screen: 1 --splash, 0 --no-splash, -1: unless --script presses the keys
  // v0.98.1: the platform's audio buffer for a data folder that has no
  // settings.json yet (a fresh install); 0 = the settings' own default
  // (256 x 2). The device uses 128 x 3 (SPEC 19 #106).
  int freshBuffer = 0, freshPeriods = 0;
  // v0.99.0: Web editor port override (--web-port PORT; 0 = settings.json / 8910)
  // and Linux unprivileged ICMP Wi-Fi keepalive (enabled on Cardputer Zero).
  int webPort = 0;
  bool webWifiKeepalive = false;
  int audioCpu = -1;  // v0.99.38: the audio thread's core (og_zero), for the threads that keep off it
};

// Reads argv[i] (and its value) when it is one of the shared options; `i` is
// left on the last word read. False: not a shared option (the platform's own,
// or unknown).
bool parseSharedOption(int argc, char** argv, int& i, Options& o);
// The shared options' part of a usage text.
extern const char* const kSharedUsage;
// v0.98.13: headless --reset-settings handler (backs up settings.json, writes
// platform defaults keeping favorites/author/language when readable, prints
// summary, returns process exit code 0 or 1).
int runResetSettingsCli(const char* program, const Options& o, const char* argv0);

class Session {
 public:
  // `program`: the name in front of messages ("og_sim").
  Session(const char* program, const Options& options);
  ~Session();
  Session(const Session&) = delete;
  Session& operator=(const Session&) = delete;

  // Fonts first (false with a message when they are missing), then the
  // engine, the patches of the data folder, the settings, the language and
  // the first patch.
  // v0.98.3: `loading` (may be empty) is called once the fonts and the
  // language are there, before the patches load: a platform shows its
  // loading screen with them.
  // v0.99.36: it gets the ground of the start screen, to show; the logo is
  // drawn over it from the first draw() on.
  bool init(const char* argv0, const std::function<void(const og::ui::Canvas&)>& loading = {});
  // Starts `driver` (the caller's, alive until stopAudio()) with the period
  // of --period or SET > AUDIO. Null, --no-audio or a driver that does not
  // start: no engine thread.
  void startAudio(AudioDriver* driver);
  void stopAudio();
  // v0.98.11.6: at the end, before stopAudio(): the unsaved patch edits and
  // loop kept for recovery (UI_SPEC 5.5), one line in the log.
  void finish();
  bool audioOn() const { return audioOn_; }
  AudioDriver* audio() { return audioOn_ ? audio_ : nullptr; }

  // --- the frame ---
  og::ui::Input& input() { return input_; }
  // v0.98.2 (SPEC 19 #109): one key from the platform, through the KeyRouter
  // (the keys that make sound go to the engine at once) and on to Input. The
  // second form takes a key the platform's key thread has routed already.
  void keyEvent(og::ui::Key k, bool down, double ms);
  void keyEvent(og::ui::Key k, bool down, double ms, const og::ui::KeyRouter::Routed& r);
  std::vector<og::ui::KeyAction>& actions() { return actions_; }
  // The repeats due at `ms`, then every action to the app.
  void handleKeys(double ms);
  // One MIDI message (--log-midi prints it). `routed`: its sound went to the
  // engine already (og::ui::MidiRouter).
  void midi(uint8_t status, uint8_t data1, uint8_t data2, double ms, bool routed = false);
  // v0.98.6: MIDI input. The platform's transports feed midiInput() (on its
  // MIDI thread, or this one); pumpMidi() hands what came to the app on this
  // thread, keeps SET's port list, tells of instruments plugged in or out and
  // gives the input SET's port. True when a note was played or a port came
  // or went (the screen wakes; the clock alone does not).
  MidiInput& midiInput() { return *midiIn_; }
  bool pumpMidi(double ms);
  // Sees every MIDI message pumpMidi() hands on (og_zero --mic-record).
  void setMidiObserver(std::function<void(const MidiInputEvent&)> f) { midiObserver_ = std::move(f); }
  // The platform's facts (SET) and the header status to the app, the
  // microphone, a screenshot asked for by fn + J, then the screen. True when
  // canvas() was drawn again.
  bool draw(double ms);
  // v0.99.38 (og_zero --frame-log): what took the last draw() its time (ms).
  struct FrameParts {
    double web = 0.0, app = 0.0, wait = 0.0, art = 0.0;
    double logoSec = -1.0;  // where the start screen is, -1: none
  };
  const FrameParts& frameParts() const { return parts_; }

  og::Engine& engine() { return engine_; }
  og::ui::Synth& synth() { return *synth_; }
  og::ui::App& app() { return *app_; }
  // v0.99.36: what to show: the app's screen, or the start screen over it.
  og::ui::Canvas& canvas() { return splash_ ? splash_->canvas : canvas_; }
  bool splashOn() const { return splash_ != nullptr; }
  // Battery / charging are the platform's to set; the rest is filled by draw().
  og::ui::HeaderStatus& status() { return status_; }
  // MIDI ports, sensors: the platform's to set.
  og::ui::PlatformInfo& platformInfo() { return platform_; }
  const Options& options() const { return opt_; }
  int period() const { return opt_.period; }
  // v0.98.0.1: the key script (--script) asked to end the program; v0.98.3:
  // or the user did (ESC held, then Enter).
  bool quitRequested() const { return quit_; }
  // v0.98.8: the microphone is wanted: the patch listens to it, or SMP > REC
  // records it (the device also holds the speaker down then).
  // v0.99.17: or a matrix row reads MIC LEVEL.
  bool micWanted() const {
    return og::usesLiveInput(synth_->patch()) || og::usesMicLevel(synth_->patch()) || app_->micWanted();
  }

  // v0.99.0: Web editor server (nullptr while OFF -> 0 memory, 0 threads).
  WebServer* webServer() { return web_.get(); }
  // v0.99.9.2: how the Web server wakes the program's frame wait (called on an
  // HTTP thread). Set once before the first frame.
  void setWebWake(std::function<void()> wake) { webWake_ = std::move(wake); }
  void stopWeb();

  // Saves the screen (PNG, 1x and 3x) to --shots.
  void screenshot();
  // --log-keys: one line for a key press (`code`: the platform's key number;
  // `pressedMs`: its own time on the frame clock).
  void logKeyPress(int code, double pressedMs, double frameMs);

 private:
  std::string program_;
  Options opt_;
  og::ui::Fonts fonts_;
  og::Engine engine_;
  std::unique_ptr<og::ui::Synth> synth_;
  std::unique_ptr<og::ui::App> app_;
  std::unique_ptr<MidiInput> midiIn_;   // v0.98.6
  og::AppPaths paths_;                  // v0.99.0: resolved data/factory/web paths
  std::string fontDir_, langDir_;       // v0.99.0: passed to WebServer on demand
  std::unique_ptr<WebServer> web_;      // v0.99.0: allocated ONLY while Web Editor is ON
  std::function<void()> webWake_;       // v0.99.9.2
  bool webFailedOnToggle_ = false;
  int webLastPort_ = 0;
  uint32_t webVersionSeen_ = 0;
  // v0.99.38: the server being started. With thousands of material files that
  // takes a second or more (it looks for unfinished uploads); under the start
  // screen a thread does it, so that the logo is drawn meanwhile.
  struct WebStart {
    std::unique_ptr<WebServer> server;
    std::string error;
    bool ok = false;
    std::atomic<bool> done{false};
    std::thread thread;
    ~WebStart() {
      if (thread.joinable()) thread.join();
    }
  };
  std::unique_ptr<WebStart> webStart_;
  void syncWeb(double ms);
  std::string midiWanted_ = "\x01";  // the port given to midiIn_ ("" = all; this: none yet)
  std::map<std::string, int> midiDevices_;  // instrument -> its ports the app has heard of
  double midiLastMs_ = -1e9;
  uint32_t bleVersion_ = 0;  // v0.98.6.3: the BLE-MIDI state SET was given
  bool midiApplied_ = false;              // v0.98.6.1: SET's clock / out given to midiIn_ once
  std::string midiClock_, midiOut_;       // ... as last given
  std::function<void(const MidiInputEvent&)> midiObserver_;
  og::ui::Canvas canvas_;
  // v0.99.36 (LOGO_SPLASH_SPEC): the start screen. Only the picture: the sound,
  // MIDI and the Web Editor start as without it. A key ends it and does nothing
  // else (its release neither). Gone after the fade, with its memory.
  struct SplashRun {
    og::ui::Splash art;
    og::ui::Canvas canvas;
    std::thread logo;  // prepareLogo(), while the patches load
    // v0.99.38: its own clock, `sec`: a frame moves it on by kStepMs at most, so
    // that a wait (a slow card) holds the drawing up and skips none of it.
    static constexpr double kStepMs = 50.0;
    double sec = 0.0, last = -1.0, fadeAt = -1.0;
    ~SplashRun() {
      if (logo.joinable()) logo.join();
    }
  };
  std::unique_ptr<SplashRun> splash_;
  bool splashDone_ = false;  // it has just gone: the app's screen is to be shown
  std::array<bool, static_cast<size_t>(og::ui::Key::kCount)> splashKeys_{};  // pressed on it
  bool drawSplash(double ms);
  FrameParts parts_;
  og::ui::Input input_;
  uint32_t keySeq_ = 0;  // v0.98.2: the last key handed to the app (KeyRouter::processed)
  og::ui::HeaderStatus status_;
  og::ui::PlatformInfo platform_;
  std::vector<og::ui::KeyAction> actions_;
  AudioDriver* audio_ = nullptr;
  bool audioOn_ = false;
  // v0.98.11.5: the card was busy at the start: tried again every second
  // (without waiting) and said on the screen, until it opens.
  bool audioRetry_ = false;
  double audioRetryAt_ = -1.0, audioRetryFrom_ = -1.0;
  void retryAudio(double ms);
  // --script: the steps, the one running, when the next thing is due.
  std::vector<ScriptStep> script_;
  size_t scriptAt_ = 0;
  bool scriptDown_ = false;   // the step's key is held
  double scriptDue_ = 500.0;  // the first step half a second after the start
  bool shotDue_ = false, quit_ = false;
  void runScript(double ms);
  long logFrame_ = 0;
  uint32_t logAdvances_ = 0;
};

}  // namespace og::platform
