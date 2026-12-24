// ORIGENESIS on the device (M5Stack Cardputer Zero): the screens on the panel
// and the device's keys (v0.98.0), the sound through ALSA (v0.98.1).
//
//   og_zero [--display auto|drm|fb] [--full-frames] [--kbd PATH] [--no-keys]
//           [--brightness 0..100|-1] [--fps N] [--perf]
//           [--audio alsa|ma|null] [--periods N] [--rt-priority N] [--audio-cpu N]
//           [--mic-record SECONDS] [--mic-limit DB] [--no-mlock]
//           [--block-log FILE] [--no-key-thread] [--no-midi] [--midi-through] [--no-imu] [--imu-log]
//           [--fault-trace] [--heap-default] [--no-pin] [--memlock-limit MB] [--touch-map AT[:LEN]]
//           [--hold-clock on|heavy|off]
//           [--no-camera]
//           [--frame-log FILE]
//           [--tour] [--tour-seconds S] [--tour-part all|screens|patches] [--report FILE]
//           [--display-test]
//           + the options shared with the simulator (platform/common/session.h)
//
// Started through scripts/zero/run.sh (SSH) or launch.sh (M5's launcher, v0.98.3);
// both have PipeWire let go of the sound card (v0.98.11.4: it keeps running)
// and put everything back when the program ends, however it ends; run.sh
// also stops the launcher.
// Ctrl+C (or SIGTERM / SIGHUP) ends it, and on the device ESC held, then
// Enter (v0.98.3). Clean-up: scripts/zero/og_session.sh.
//
// One loop, about 30 frames a second (UI_SPEC 16.1), woken at once by a key
// or the headphone socket: keys -> app -> draw -> the changed rectangle to
// the panel. The sound has a thread of its own (audio_alsa.h).
#include <algorithm>
#include <cerrno>
#include <ctime>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <exception>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <unistd.h>

#include "audio_alsa.h"
#include "audio_ma.h"
#include "config.h"
#include "core/patch.h"
#include "display.h"
#include "frame_log.h"
#include "heap.h"
#include "i18n.h"
#include "keys_evdev.h"
#include "mem_pin.h"
#include "touch_map.h"
#include "code_pin.h"
#include "memlock.h"
#include "null_audio.h"
#include "screen_diff.h"
#include "screen_sleep.h"
#include "session.h"
#include "block_log.h"
#include "clock_hold.h"
#include "key_thread.h"
#include "camera_process.h"
#include "imu_thread.h"
#include "midi_alsa.h"
#include "midi_thread.h"
#include "midi_uart.h"
#ifdef OG_HAVE_BLE
#include "midi_ble.h"
#endif
#include "sound.h"
#include "sound_levels.h"
#include "system.h"
#include "tour.h"
#include "gfx/theme.h"
#include "widgets.h"

static_assert(og::zero::kVolumeMinDb == og::ui::kVolumeDisplayMinDb, "the 0..100 display spans the device's volume");

namespace {

volatile std::sig_atomic_t gStop = 0;
void onSignal(int) { gStop = 1; }

struct ZeroOptions {
  std::string display = "auto";  // auto (DRM, else fbdev) | drm | fb
  std::string displayPath;       // --display-path: the DRM card or the fb device
  bool partial = true;           // --full-frames: send the whole screen every time
  std::string kbd = og::zero::kKeyboardPath;
  bool keys = true;
  bool keyThread = true;         // v0.98.2: --no-key-thread reads the keys between frames, as before (to compare)
  bool midi = true;              // v0.98.6: --no-midi: no MIDI input (to compare)
  bool midiThrough = false;      // v0.98.6: --midi-through: also Midi Through 14:0 (tests send to it)
  bool imu = true;               // v0.98.7: --no-imu: the PAD only
  bool camera = true;            // v0.98.10.1: --no-camera: as a machine without one
  bool cameraLean = false;       // v0.98.10.1: --camera-lean (og_camera --lean)
  bool cameraWarmup = false;     // v0.98.10.1: --camera-warmup (og_camera --warmup before the sound)
  bool imuLog = false;           // v0.98.7: --imu-log: the tilt every 0.2 s (to check the directions)
  int brightness = 80;           // percent while running; -1: leave it
  double fps = 30.0;
  bool perf = false;             // one line of measurements a second
  std::string frameLog;          // v0.99.38 --frame-log FILE: the first 30 s of frames, what each took (frame_log.h)
  bool tour = false;
  double tourSeconds = 4.0;
  std::string tourPart = "all";  // all | screens | patches
  std::string report;
  bool displayTest = false;
  // v0.98.1: the sound.
  std::string audio = "alsa";    // alsa | ma (miniaudio's ALSA backend) | null (no sound, the engine against the clock)
  int periods = 0;               // periods in the output buffer (0: settings.json, 2 by default)
  int rtPriority = 20;           // SCHED_FIFO for the audio thread (0: none)
  int audioCpu = 3;              // the audio thread's core (-1: any)
  double micRecord = 0.0;        // --mic-record S: keep the microphone's first S seconds (the latency measurement)
  bool memLock = true;           // v0.98.1.1: --no-mlock leaves the program's memory unlocked (to compare)
  std::string blockLog;           // v0.98.2 --block-log FILE: the long process() calls and the device around them
  bool faultTrace = false;       // v0.99.5 --fault-trace: with --block-log, every page fault of the audio thread (fault_trace.h)
  og::zero::ClockHoldMode holdClock = og::zero::ClockHoldMode::On;  // --hold-clock [on|heavy|off] (clock_hold.h)
  bool holdClockGiven = false;   // the option goes before SET > AUDIO CLOCK HOLD
  bool pin = true;               // v0.99.5: --no-pin leaves the audio thread's memory unpinned (mlock only, as before)
  int memlockLimitMb = 0;        // v0.99.5 --memlock-limit MB: lowers RLIMIT_MEMLOCK first (8: the Store's limit, to measure)
  double touchAt = 0.0;          // rt-code-pin --touch-map AT[:LEN]: AT s after the sound starts, LEN s (3) with the UI asleep,
  double touchLen = 3.0;         //   the pages touched (touch_map.h), to <block log>.touch; measurement only
  int micLimit = og::zero::kSpeakerMicLimitDb;  // v0.98.1.2 --mic-limit: the speaker's limit with a microphone patch (measuring; -18 by default, v0.98.11.9)
  int exitWith = 0;              // v0.98.3 --exit-with PID: end when that process has gone (the start script)
};

// v0.98.3 (SPEC 19 #111): the battery's thresholds. At kBatteryLow % a notice
// in the header (once, again after charging); at kBatterySave % the
// settings are saved (the volume keys' last presses) and the notice says so.
constexpr int kBatteryLow = 15, kBatterySave = 5;

// v0.98.1: the output volume og_zero owns (UI_SPEC 5.2, SPEC 19 #106), the
// speaker / headphones switch and the mono fold for the speaker.
class Output {
 public:
  Output(og::platform::Session& s, og::platform::AudioDriver* audio, int micLimitDb)
      : s_(s), audio_(audio), micLimitDb_(micLimitDb) {}

  void open() {
    std::string e;
    if (!mixer_.open(og::zero::kAlsaCard, &e)) {
      std::fprintf(stderr, "og_zero: %s (the volume keys do nothing)\n", e.c_str());
      return;
    }
    jack_.open();
    noticedHeadphones_ = headphones();
    lastSettingsRev_ = s_.synth().settingsRevision();
    applyMic();
    apply();
  }
  // Puts back the controls it changed.
  void close() { mixer_.close(); }
  int jackFd() const { return jack_.fd(); }
  bool headphones() const { return jack_.inserted(); }
  // v0.99.9.2: the socket's raw switch changes, for the block log.
  std::vector<og::platform::JackDebounce::RawChange> takeJackChanges() { return jack_.takeChanges(); }

  void tick(double ms) {
    if (!mixer_.isOpen()) return;
    // v0.98.2 (UI_SPEC 3.1): the volume in the header, always.
    og::ui::VolumeStatus& vs = s_.status().volume;
    vs.shown = true;
    vs.headphones = headphones();
    vs.muted = muted_;
    vs.db = og::zero::outputVolumeDb(volumeDb(), headphones(), micPatch_, micLimitDb_);
    vs.limited = vs.db != volumeDb();
    vs.inDb = s_.synth().device().volumeInDb;  // v0.98.2.1: SET > AUDIO VOLUME DISPLAY
    if (jack_.poll(ms)) {
      // The kernel switches the speaker and the microphone input itself at
      // each change of the socket; take its values as the ones to put back,
      // then ours. v0.99.9.2: only once the switch has stayed put for 500 ms
      // (JackDebounce), so the kernel is done by then; a bounce back to the
      // state before sets ours again too (the kernel switched meanwhile), with
      // no notice.
      for (const char* n : {"Speaker Switch", "PGAL Select", "PGAR Select"}) mixer_.forget(n);
      reapplyAt_ = ms;
      if (headphones() != noticedHeadphones_) {
        noticedHeadphones_ = headphones();
        notice(ms);
      }
    }
    if (reapplyAt_ > 0.0 && ms >= reapplyAt_) {
      reapplyAt_ = -1.0;
      applyMic();
      apply();
      warnMic(ms);
    }
    // v0.98.13: settings reset changed volume / mic / speaker EQ outside Output:
    // drop any pending debounced volume write, unmute, and re-apply immediately.
    const uint32_t rev = s_.synth().settingsRevision();
    if (rev != lastSettingsRev_) {
      lastSettingsRev_ = rev;
      saveAt_ = -1.0;
      muted_ = false;
      applyMic();
      apply();
    }
    // v0.98.1.2: SET > AUDIO MIC / MIC GAIN changed.
    {
      const og::DeviceSettings& d = s_.synth().device();
      if (d.micBuiltIn != micBuiltIn_ || d.micGain(headphones() && !d.micBuiltIn) != micGainDb_) applyMic();
      if (saveAt_ <= 0.0 && (volumeDb() != appliedVolDb_ || d.speakerEq != appliedSpeakerEq_)) apply();
    }
    // v0.98.1.2: a patch that listens to the microphone, with the speaker:
    // the speaker's volume is held down (howling) and a notice says so.
    const bool micPatch = s_.micWanted();  // v0.98.8: SMP > REC with the microphone too
    if (micPatch != micPatch_) {
      micPatch_ = micPatch;
      apply();
      warnMic(ms);
    }
    // v0.98.11.9 (SPEC 19 #149): playing such a patch on the speaker (the
    // first note after silence) shows the notice again, at most every 30 s.
    {
      const int voices = s_.synth().engine().activeVoices();
      if (micPatch_ && !headphones() && voices > 0 && micVoices_ == 0 && ms - micWarnedAt_ >= kMicWarnEveryMs) warnMic(ms);
      micVoices_ = voices;
    }
    int steps = 0;
    bool mute = false;
    if (s_.app().takeVolumeRequest(steps, mute)) {
      og::DeviceSettings d = saveAt_ > 0.0 ? device_ : s_.synth().device();  // the presses not saved yet count
      int& db = headphones() ? d.volumeHeadphones : d.volumeSpeaker;
      if (steps != 0) {
        db = og::zero::stepVolumeDb(db, steps);
        muted_ = false;  // a volume key ends the mute
        device_ = d;
        saveAt_ = ms + 1000.0;  // once the keys rest (a held key repeats 30 times a second)
      }
      if (mute) muted_ = !muted_;
      apply(&d);
      notice(ms, &d);
    }
    if (saveAt_ > 0.0 && ms >= saveAt_) flush();
  }
  // v0.98.3: the volume keys' last presses saved now (the end, a flat battery).
  void flush() {
    if (saveAt_ <= 0.0) return;
    saveAt_ = -1.0;
    og::DeviceSettings d = s_.synth().device();
    d.volumeSpeaker = device_.volumeSpeaker;
    d.volumeHeadphones = device_.volumeHeadphones;
    s_.synth().setDevice(d);  // saves settings.json
  }

 private:
  // The volume of the output in use, from `d` (default: the saved settings).
  int volumeDb(const og::DeviceSettings* d = nullptr) const {
    const og::DeviceSettings& v = d ? *d : (saveAt_ > 0.0 ? device_ : s_.synth().device());
    return headphones() ? v.volumeHeadphones : v.volumeSpeaker;
  }
  void applyMic() {
    const og::DeviceSettings& d = s_.synth().device();
    micBuiltIn_ = d.micBuiltIn;
    const bool headset = headphones() && !micBuiltIn_;
    micGainDb_ = d.micGain(headset);  // v0.98.11.9: the headset's microphone has a gain of its own
    og::zero::applyMicInput(mixer_, headset, micGainDb_);
    std::printf("og_zero: microphone: %s, gain %d dB\n", headset ? "the headset's (the socket's line)" : "built-in (differential)",
                micGainDb_);
    og::ui::PlatformInfo& p = s_.platformInfo();
    p.micControl = true;
    p.micHeadset = headset;
  }
  // The notice for a patch with the microphone and the speaker: on choosing
  // such a patch, or pulling the headphones out while it plays (it replaces
  // the socket's own notice).
  void warnMic(double ms) {
    if (!micPatch_ || headphones()) return;
    // v0.98.11.9: the looper's words and amber ("earphones recommended").
    s_.app().showNotice(og::ui::trf("header.mic_speaker", {volumeText(micLimitDb_)}), ms, 3000, true);
    micWarnedAt_ = ms;
  }
  // v0.98.2.1: a volume as SET > AUDIO VOLUME DISPLAY shows it ("78" or "-13 dB").
  std::string volumeText(int db) const { return og::ui::volumeText(db, s_.synth().device().volumeInDb, true); }
  void apply(const og::DeviceSettings* d = nullptr) {
    appliedVolDb_ = volumeDb(d);
    appliedSpeakerEq_ = s_.synth().device().speakerEq;
    og::zero::applyOutput(mixer_, headphones(), og::zero::outputVolumeDb(appliedVolDb_, headphones(), micPatch_, micLimitDb_), muted_);
    // The speaker hangs on the left output alone (M5's device tree): without
    // headphones the engine's speaker path (v0.98.3.1: (L + R) / 2 before
    // its own limiter, the speaker gain and the SPEAKER EQ) feeds both.
    s_.engine().setSpeakerOutput(!headphones());
    s_.engine().setSpeakerEq(appliedSpeakerEq_);
  }
  void notice(double ms, const og::DeviceSettings* d = nullptr) {
    const std::string out = og::ui::tr(headphones() ? "header.out_headphones" : "header.out_speaker");
    const int v = volumeDb(d);
    const std::string db = volumeText(v), limit = volumeText(micLimitDb_);
    std::string text;
    if (muted_)
      text = og::ui::trf("header.muted", {out});
    else if (og::zero::outputVolumeDb(v, headphones(), micPatch_, micLimitDb_) != v)
      text = og::ui::trf("header.volume_limited", {db, out, limit});  // v0.98.1.2: held down for the microphone
    else
      text = og::ui::trf("header.volume", {db, out});
    s_.app().showNotice(text, ms);
  }

  og::platform::Session& s_;
  og::platform::AudioDriver* audio_;
  og::zero::Mixer mixer_;
  og::zero::HeadphoneJack jack_;
  bool muted_ = false;  // not saved: every start is heard
  int micLimitDb_;            // v0.98.1.2: the speaker's limit with a microphone patch
  bool micPatch_ = false;     // the patch listens to the microphone
  int micVoices_ = 0;         // v0.98.11.9: voices sounding at the last frame
  double micWarnedAt_ = -1e9;  // v0.98.11.9: when the notice was last shown
  static constexpr double kMicWarnEveryMs = 30000.0;
  bool micBuiltIn_ = false;   // the microphone settings applied
  int micGainDb_ = -1;
  uint32_t lastSettingsRev_ = 0;
  int appliedVolDb_ = -999;
  bool appliedSpeakerEq_ = false;
  double reapplyAt_ = -1.0, saveAt_ = -1.0;
  bool noticedHeadphones_ = false;  // v0.99.9.2: the state the last notice told
  og::DeviceSettings device_;  // the volumes not saved yet
};

using og::platform::Display;
using og::platform::ScreenRect;

std::unique_ptr<Display> openDisplay(const ZeroOptions& z, bool quiet = false) {
  const int w = og::ui::kScreenW, h = og::ui::kScreenH;
  std::string e;
  std::unique_ptr<Display> d;
  if (z.display != "fb") {
    d = og::zero::openDrmDisplay(z.display == "drm" ? z.displayPath : "", w, h, &e);
    if (!d && !quiet) std::fprintf(stderr, "og_zero: DRM display: %s\n", e.c_str());
    if (!d && z.display == "drm") return nullptr;
  }
  if (!d) {
    d = og::zero::openFbDisplay(z.display == "fb" ? z.displayPath : "", w, h, &e);
    if (!d && !quiet) std::fprintf(stderr, "og_zero: fbdev display: %s\n", e.c_str());
  }
  return d;
}

// --display-test: how fast the panel takes frames, for the whole screen and
// for parts of it, through DRM and through fbdev. Every update changes every
// pixel of its rectangle. The panel's real updates are counted by the SPI
// transfers (DMA interrupts; a transfer carries up to 64 KB).
int displayTest() {
  const int w = og::ui::kScreenW, h = og::ui::kScreenH;
  struct Area {
    const char* name;
    ScreenRect r;
  };
  const Area areas[] = {{"whole screen 320 x 170", {0, 0, w, h}},
                        {"band 320 x 40", {0, 60, w, 100}},
                        {"scope area 208 x 96", {8, 30, 216, 126}},
                        {"small 64 x 24", {120, 70, 184, 94}}};
  std::vector<uint32_t> px(static_cast<size_t>(w) * h, 0);
  std::printf("# og_zero --display-test\n\n5 s per row; every update changes every pixel of its area. \"written\": updates the program\n"
              "made per second. \"on the panel\": updates that reached the panel per second. Through DRM the call\n"
              "returns when the panel has the pixels, so it is the same number; through fbdev the kernel sends\n"
              "later at its own pace and the number is counted from the SPI transfers (DMA interrupts: one for a\n"
              "small update, two for a larger one).\n\n"
              "| display | area | bytes sent | written / s | on the panel / s | ms per call | SPI interrupts / s | program CPU |\n"
              "|---|---|---|---|---|---|---|---|\n");
  for (const char* which : {"drm", "fb"}) {
    ZeroOptions z;
    z.display = which;
    std::unique_ptr<Display> d = openDisplay(z);
    if (!d) continue;
    d->present(px.data(), {0, 0, w, h});
    usleep(300000);
    const long idle0 = og::zero::dmaInterrupts();
    usleep(1000000);
    const double idleRate = static_cast<double>(og::zero::dmaInterrupts() - idle0);  // other DMA users, per second
    for (const Area& a : areas) {
      for (double asked : {0.0, 30.0}) {  // 0: as fast as it goes
        if (asked > 0.0 && d->synchronous()) continue;  // DRM blocks: "as fast as it goes" is the answer
        if (asked == 0.0 && !d->synchronous()) asked = 200.0;  // fbdev never blocks: write much faster than it sends
        const long irq0 = og::zero::dmaInterrupts();
        const double t0 = og::zero::monotonicSeconds(), c0 = og::zero::processCpuSeconds();
        int n = 0;
        double busy = 0.0;
        while (og::zero::monotonicSeconds() - t0 < 5.0 && !gStop) {
          const uint32_t colour = 0x102030u * static_cast<uint32_t>(n + 1) ^ 0x00A5F00Fu;
          for (int y = a.r.y0; y < a.r.y1; ++y)
            for (int x = a.r.x0; x < a.r.x1; ++x) px[static_cast<size_t>(y) * w + x] = (colour + static_cast<uint32_t>(x * 0x040201 + y * 0x010204)) & 0xFFFFFFu;
          const double p0 = og::zero::monotonicSeconds();
          d->present(px.data(), a.r);
          busy += og::zero::monotonicSeconds() - p0;
          ++n;
          if (asked > 0.0) {
            const double due = t0 + n / asked - og::zero::monotonicSeconds();
            if (due > 0.0) usleep(static_cast<useconds_t>(due * 1e6));
          }
        }
        if (!d->synchronous()) usleep(200000);  // let the last one go out
        const double el = og::zero::monotonicSeconds() - t0;
        const double cpu = og::zero::processCpuSeconds() - c0;
        const double irqs = static_cast<double>(og::zero::dmaInterrupts() - irq0) - idleRate * el;
        // fbdev sends whole rows; DRM the rectangle.
        const int bytes = (d->synchronous() ? a.r.width() : w) * a.r.height() * 2;
        const double irqRate = std::max(0.0, irqs) / el;
        const double onPanel = d->synchronous() ? n / el : irqRate / (bytes > 32768 ? 2.0 : 1.0);
        std::printf("| %s | %s | %d | %.1f | %.1f | %.2f | %.0f | %.0f %% |\n", d->name(), a.name, bytes, n / el, onPanel,
                    1000.0 * busy / std::max(1, n), irqRate, 100.0 * cpu / el);
        std::fflush(stdout);
      }
    }
    std::fill(px.begin(), px.end(), 0u);
    d->present(px.data(), {0, 0, w, h});
    usleep(200000);
  }
  return 0;
}

int run(int argc, char** argv) {
  const double startSec = og::zero::monotonicSeconds();  // v0.98.3: the start-up time
  // v0.99.4: large blocks always mapped on their own (returned to the OS when
  // freed). Set before any thread starts; the audio thread never allocates.
  // v0.99.5: --heap-default keeps glibc's own (dynamic) threshold, to compare.
  bool heapDefault = false;
  for (int i = 1; i < argc; ++i)
    if (std::string(argv[i]) == "--heap-default") heapDefault = true;
  const std::string heapLine = heapDefault ? "heap: glibc default (dynamic mmap threshold, --heap-default)"
                               : og::platform::configureHeap() ? "heap: M_MMAP_THRESHOLD fixed at 512 KiB"
                                                               : "heap: M_MMAP_THRESHOLD not set";
  og::platform::Options opt;
  opt.freshBuffer = 128;  // v0.98.1 (SPEC 19 #106): the device's buffer, 128 x 3, until SET / settings.json says otherwise
  opt.freshPeriods = 3;
  opt.webWifiKeepalive = true;  // v0.99.0: unprivileged ICMP gateway keepalive while Web Editor is ON
  ZeroOptions z;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if (a == "--display") z.display = next();
    else if (a == "--display-path") z.displayPath = next();
    else if (a == "--full-frames") z.partial = false;
    else if (a == "--kbd") z.kbd = next();
    else if (a == "--no-keys") z.keys = false;
    else if (a == "--no-key-thread") z.keyThread = false;
    else if (a == "--no-midi") z.midi = false;
    else if (a == "--midi-through") z.midiThrough = true;
    else if (a == "--no-imu") z.imu = false;
    else if (a == "--no-camera") z.camera = false;
    else if (a == "--camera-lean") z.cameraLean = true;
    else if (a == "--camera-warmup") z.cameraWarmup = true;
    else if (a == "--imu-log") z.imuLog = true;
    else if (a == "--brightness") z.brightness = std::atoi(next().c_str());
    else if (a == "--fps") z.fps = std::clamp(std::atof(next().c_str()), 1.0, 120.0);
    else if (a == "--perf") z.perf = true;
    else if (a == "--block-log") z.blockLog = next();
    else if (a == "--frame-log") z.frameLog = next();     // v0.99.38
    else if (a == "--fault-trace") z.faultTrace = true;   // v0.99.5
    else if (a == "--no-pin") z.pin = false;              // v0.99.5
    else if (a == "--hold-clock") {
      const std::string v = next();
      z.holdClockGiven = true;
      z.holdClock = v == "heavy" ? og::zero::ClockHoldMode::Heavy : v == "on" ? og::zero::ClockHoldMode::On : og::zero::ClockHoldMode::Off;
    }
    else if (a == "--touch-map") {                        // rt-code-pin (measurement only)
      const std::string v = next();
      z.touchAt = std::clamp(std::atof(v.c_str()), 1.0, 600.0);
      const size_t colon = v.find(':');
      if (colon != std::string::npos) z.touchLen = std::clamp(std::atof(v.c_str() + colon + 1), 0.2, 30.0);
    }
    else if (a == "--memlock-limit") z.memlockLimitMb = std::clamp(std::atoi(next().c_str()), 1, 1024);  // v0.99.5
    else if (a == "--heap-default") {                     // v0.99.5 (read above, before anything allocates)
    }
    else if (a == "--tour") z.tour = true;
    else if (a == "--tour-seconds") z.tourSeconds = std::clamp(std::atof(next().c_str()), 0.5, 60.0);
    else if (a == "--tour-part") z.tourPart = next();
    else if (a == "--report") z.report = next();
    else if (a == "--display-test") z.displayTest = true;
    else if (a == "--audio") z.audio = next();
    else if (a == "--periods") z.periods = std::clamp(std::atoi(next().c_str()), 2, 4);
    else if (a == "--rt-priority") z.rtPriority = std::clamp(std::atoi(next().c_str()), 0, 99);
    else if (a == "--audio-cpu") z.audioCpu = std::clamp(std::atoi(next().c_str()), -1, 3);
    else if (a == "--mic-record") z.micRecord = std::clamp(std::atof(next().c_str()), 1.0, 120.0);
    else if (a == "--no-mlock") z.memLock = false;
    else if (a == "--exit-with") z.exitWith = std::atoi(next().c_str());
    else if (a == "--mic-limit") z.micLimit = std::clamp(std::atoi(next().c_str()), og::zero::kVolumeMinDb, og::zero::kVolumeMaxDb);
    else if (!og::platform::parseSharedOption(argc, argv, i, opt)) {
      std::fprintf(stderr,
                   "usage: og_zero [--display auto|drm|fb] [--display-path DEV] [--full-frames]\n"
                   "  [--kbd PATH] [--no-keys] [--brightness 0..100|-1] [--fps N] [--perf]\n"
                   "  [--audio alsa|ma|null] [--periods 2..4] [--rt-priority N] [--audio-cpu N]\n"
                   "  [--mic-record SECONDS] [--mic-limit DB] [--no-mlock] [--block-log FILE] [--frame-log FILE] [--no-key-thread]\n"
                   "  [--fault-trace] [--heap-default] [--no-pin] [--memlock-limit MB] [--touch-map AT[:LEN]]\n"
                   "  [--no-midi] [--midi-through] [--no-imu] [--imu-log] [--no-camera]\n"
                   "  [--hold-clock on|heavy|off] [--exit-with PID]\n"
                   "  [--tour] [--tour-seconds S] [--report FILE] [--display-test]\n%s",
                   og::platform::kSharedUsage);
      return 2;
    }
  }
  if (opt.resetSettings) {
    return og::platform::runResetSettingsCli("og_zero", opt, argc > 0 ? argv[0] : "");
  }
  if (z.audio != "alsa" && z.audio != "ma" && z.audio != "null") {
    std::fprintf(stderr, "og_zero: --audio alsa|ma|null\n");
    return 2;
  }

  struct sigaction sa {};
  sa.sa_handler = onSignal;
  sigaction(SIGINT, &sa, nullptr);
  sigaction(SIGTERM, &sa, nullptr);
  sigaction(SIGHUP, &sa, nullptr);

  // v0.98.0.1: one og_zero at a time. A second one would get neither the
  // panel (the first is its DRM master) nor the keys (the first grabbed them)
  // and would run on unseen. The lock goes when the program ends, however.
  const int lockFd = ::open("/tmp/og_zero.lock", O_CREAT | O_RDWR | O_CLOEXEC, 0600);
  if (lockFd >= 0 && ::flock(lockFd, LOCK_EX | LOCK_NB) != 0) {
    std::fprintf(stderr, "og_zero: already running (it has the screen and the keys). Stop it first:  pkill -TERM -x og_zero\n");
    return 3;
  }

  og::zero::Backlight backlight;  // put back by its destructor
  if (z.brightness >= 0 && !backlight.set(z.brightness)) std::fprintf(stderr, "og_zero: no backlight to set\n");

  if (z.displayTest) return displayTest();

  // v0.98.3: the panel first, so it shows something while the patches load.
  // v0.99.36: the ground of the start screen; the logo is drawn from the first
  // frame on, when the sound runs already.
  std::unique_ptr<Display> display = openDisplay(z);
  if (!display) return 1;
  og::zero::FrameLog frameLog;  // v0.99.38
  if (!z.frameLog.empty()) frameLog.open(z.frameLog);
  auto sinceStart = [&] { return 1000.0 * (og::zero::monotonicSeconds() - startSec); };
  auto loadingScreen = [&](const og::ui::Canvas& c) {
    display->present(c.pixels().data(), {0, 0, og::ui::kScreenW, og::ui::kScreenH});
    std::printf("og_zero: loading screen %.0f ms after the start\n", sinceStart());
    frameLog.mark("the ground is on the panel", sinceStart());
  };
  if (opt.splash < 0 && (z.tour || z.micRecord > 0.0)) opt.splash = 0;  // v0.99.36: they press keys and measure
  opt.audioCpu = z.audioCpu;  // v0.99.38
  og::platform::Session session("og_zero", opt);
  if (!session.init(argc > 0 ? argv[0] : "", loadingScreen)) return 1;
  session.synth().setWorkerAvoidCpu(z.audioCpu);
  frameLog.mark("the session is ready (patches scanned)", sinceStart());

  // v0.98.10.1 (SPEC 11, 19 #139): the camera is og_camera, next to og_zero,
  // started only while IMG > CAMERA is open. Looking for the camera takes
  // libcamera a moment: on a thread of its own, the keys show when found.
  // A program that ends while og_zero writes to it must not end og_zero.
  signal(SIGPIPE, SIG_IGN);
  std::string selfDir = ".";
  {
    char exe[4096];
    const ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (n > 0) {
      exe[n] = '\0';
      selfDir = exe;
      selfDir = selfDir.substr(0, selfDir.find_last_of('/'));
    }
  }
  og::zero::CameraProcess camera(selfDir + "/og_camera", z.audioCpu);
  if (z.camera) {
    camera.setLean(z.cameraLean);
    // --camera-warmup: here, before the sound starts (adds the camera's start to og_zero's).
    camera.probe(z.cameraWarmup, z.cameraWarmup);
    session.app().setCamera(&camera);
  }
  bool cameraLogged = !z.camera;

  // v0.98.1.1 (SPEC 19 #107): what the audio thread runs through stays in
  // memory while big patches load (memlock.h).
  // v0.98.10 (SPEC 19 #139): then the engine's own memory, when the limit
  // allows it (install.sh: 64 MiB); the looper's planes when they come.
  // v0.99.5 --memlock-limit: the limit lowered first (lowering needs no
  // rights), to run as on a device left as delivered (8 MiB).
  if (z.memlockLimitMb > 0) {
    rlimit rl{};
    getrlimit(RLIMIT_MEMLOCK, &rl);
    const rlim_t want = static_cast<rlim_t>(z.memlockLimitMb) * 1024 * 1024;
    if (rl.rlim_cur == RLIM_INFINITY || rl.rlim_cur > want) rl.rlim_cur = want;
    if (setrlimit(RLIMIT_MEMLOCK, &rl) != 0)
      std::fprintf(stderr, "og_zero: --memlock-limit: %s\n", std::strerror(errno));
  }
  std::string memLockLine = "memory: not locked (--no-mlock)";
  og::zero::LockReport memLock;
  og::zero::EngineLock engineLock;
  bool looperLocked = false;
  auto lockLine = [](const og::zero::LockReport& lr) {
    char b[96];
    std::snprintf(b, sizeof b, "memory locked: %.1f of %.1f MB (", static_cast<double>(lr.locked) / 1048576.0,
                  static_cast<double>(lr.limit) / 1048576.0);
    return b + lr.parts + ")" + (lr.skipped.empty() ? "" : "; not locked: " + lr.skipped);
  };
  // v0.99.5 (mem_pin.h): the pages the audio thread reads pinned, so that
  // the kernel's compaction leaves them in place: the program's data now,
  // the engine's memory and each patch's material from here on (the engine
  // says when), the sound driver's and the heap's once the sound runs. A pin
  // that fails leaves that memory as before; without io_uring, mlock alone.
  og::zero::MemPin pinner;
  struct PinDetach {  // the engine lets go of the pinner before it goes (any return)
    og::Engine& engine;
    ~PinDetach() { engine.setMemoryPinner(nullptr); }
  } pinDetach{session.engine()};
  std::string pinLine = "pinning: off (--no-pin)";
  if (z.pin) {
    rlimit rl{};
    getrlimit(RLIMIT_MEMLOCK, &rl);
    const size_t limit = rl.rlim_cur == RLIM_INFINITY ? SIZE_MAX : static_cast<size_t>(rl.rlim_cur);
    std::string why;
    if (pinner.open(limit, &why)) {
      // v0.99.10 (code_pin.h): the code the audio thread runs, first.
      const og::zero::CodeRanges code = og::zero::audioCodeRanges();
      pinner.pinCode(code.ranges);
      pinner.pinProgram();
      session.engine().setMemoryPinner(&pinner);
      pinLine = "pinning: io_uring (code: " + (code.parts.empty() ? std::string("none found") : code.parts) +
                "; the rest once the sound runs)";
    } else {
      pinLine = "pinning: not available (" + why + "); memory locked only";
    }
  }
  // v0.99.10 (memlock.h, LockPlan): with the pins, mlock takes what they
  // could not (the audio thread's first), never a pinned page, and follows
  // the pins as they change (the main loop). Without them, as before:
  // og_zero and the libraries' code, then the engine's memory.
  og::zero::LockPlan lockPlan;
  uint64_t lockPlanRev = 0;
  const bool planned = z.memLock && pinner.isOpen();
  std::string libcAudioLine;
  auto updateLockPlan = [&](std::string* libcAudioDesc = nullptr) {
    std::vector<og::zero::LockItem> items;
    for (const auto& u : pinner.unpinnedRanges()) {
      og::zero::LockItem it;
      it.lo = u.lo;
      it.hi = u.hi;
      // v0.99.10: the audio thread's own heap is audio data; the rest of the
      // heap comes after libasound and the audio-path libc range.
      const bool later = u.cls == og::PinClass::OtherHeap;
      it.rank = u.cls == og::PinClass::Code ? og::zero::LockRank::kAudioCode
                                            : later ? og::zero::LockRank::kOtherHeap : og::zero::LockRank::kAudioData;
      it.what = u.cls == og::PinClass::Code ? "audio code" : later ? "heap" : "audio data";
      items.push_back(it);
    }
    og::zero::programLockItems(items, libcAudioDesc);
    lockPlan.update(std::move(items), pinner.pinnedRanges(), memLock);
    lockPlanRev = pinner.revision();
  };
  if (planned) {
    updateLockPlan(&libcAudioLine);
    memLockLine = lockLine(memLock);
  } else if (z.memLock) {
    memLock = og::zero::lockProgramMemory();
    std::vector<std::pair<const void*, size_t>> ranges;
    session.engine().memoryRanges(ranges);
    engineLock.lock(ranges, memLock);
    memLockLine = lockLine(memLock);
  }


  og::zero::EvdevKeys keys;
  if (z.keys) {
    std::string e;
    if (!keys.open(z.kbd, &e)) std::fprintf(stderr, "og_zero: keyboard: %s (running without keys)\n", e.c_str());
  }

  // v0.98.1: the sound. ALSA directly (the default), miniaudio's ALSA backend
  // (the first stage, kept as a spare), or none (v0.98.0's engine against the
  // clock).
  const int periods = z.periods > 0 ? z.periods : session.synth().device().periods;
  og::zero::ClockHold clockHold;  // before the driver: it outlives the audio thread
  std::unique_ptr<og::platform::AudioDriver> driver;
  og::zero::AlsaDriver* alsa = nullptr;
  if (z.audio == "alsa") {
    og::zero::AlsaConfig ac;
    ac.periods = periods;
    ac.rtPriority = z.rtPriority;
    ac.cpu = z.audioCpu;
    ac.lockStack = z.memLock;
    ac.spread = !z.blockLog.empty();
    clockHold.enable(z.holdClockGiven || session.synth().device().clockHold);
    if (clockHold.start(z.holdClock, z.audioCpu)) ac.clockHold = &clockHold;
    auto d = std::make_unique<og::zero::AlsaDriver>(ac);
    alsa = d.get();
    if (z.micRecord > 0.0) alsa->recordMic(z.micRecord);
    driver = std::move(d);
  } else if (z.audio == "ma") {
    auto d = std::make_unique<og::platform::MiniaudioDriver>();
    d->setAlsaDevice(og::zero::kAlsaDevice, periods);
    driver = std::move(d);
  } else {
    driver = std::make_unique<og::platform::NullAudio>();
  }
  // The mixer before the first sample: the volume, the speaker, the mono fold.
  Output output(session, z.audio == "null" ? nullptr : driver.get(), z.micLimit);
  // v0.99.9.2: a Web command (an audition, a Web key, a knob) wakes the frame
  // wait at once instead of waiting for the next frame (up to 33 ms).
  const int webWake = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
  if (webWake >= 0)
    session.setWebWake([webWake] {
      const uint64_t one = 1;
      (void)!::write(webWake, &one, sizeof one);
    });
  if (z.audio != "null") output.open();
  session.startAudio(driver.get());
  frameLog.mark(session.audio() ? "the sound runs" : "no sound yet", sinceStart());
  og::zero::BlockLog blockLog;  // v0.98.2
  og::zero::FaultTrace faultTrace;  // v0.99.5 (--fault-trace)
  std::vector<og::zero::FaultTrace::Fault> faultList;
  if (!z.blockLog.empty() && session.audio() && !blockLog.open(z.blockLog, z.audioCpu, 1e6 * session.period() / 48000.0))
    std::fprintf(stderr, "og_zero: --block-log: cannot write %s\n", z.blockLog.c_str());
  og::platform::AudioDriver& audio = *driver;

  const int w = og::ui::kScreenW, h = og::ui::kScreenH;
  std::vector<uint32_t> shown(static_cast<size_t>(w) * h, 0xFF000000u);  // nothing shown yet: the first frame is sent whole
  og::zero::Perf perf;
  std::unique_ptr<og::zero::Tour> tour;
  if (z.tour) tour = std::make_unique<og::zero::Tour>(session, perf, display->name(), z.partial, z.tourSeconds, z.tourPart != "patches", z.tourPart != "screens");

  std::printf("og_zero: %s v%s, display %s, keyboard %s, audio %s (period %d), %s\n", og::config::kProductName, og::config::kVersion,
              display->name(), keys.fd() >= 0 ? z.kbd.c_str() : "none", session.audio() ? audio.describe().c_str() : "off",
              session.period(), output.headphones() ? "headphones" : "speaker");
  std::printf("og_zero: %s\n", memLockLine.c_str());
  if (!libcAudioLine.empty()) std::printf("og_zero: %s\n", libcAudioLine.c_str());
  std::printf("og_zero: cpu governor: %s\n", og::zero::cpuGovernor().c_str());  // v0.98.10 (og_session.sh, install.sh)
  std::printf("og_zero: %s\n", clockHold.describe().c_str());
  std::printf("og_zero: %s\n", heapLine.c_str());  // v0.99.5
  std::printf("og_zero: %s\n", pinLine.c_str());   // v0.99.5
  std::fflush(stdout);
  // --mic-record: the key presses' own times, next to the microphone's.
  std::string keyTimes;

  const double t0 = og::zero::monotonicSeconds();
  auto nowMs = [&] { return (og::zero::monotonicSeconds() - t0) * 1000.0; };
  og::zero::ScreenSleep screenSleep;  // v0.98.3: SET > DISPLAY SCREEN OFF
  // The backlight goes off only when og_zero set it (--brightness) and no
  // tour measures the screen.
  const bool canSleep = z.brightness >= 0 && !z.tour;
  double lastKeyMs = 0.0;
  og::zero::KeyThread keyThread;  // v0.98.2 (SPEC 19 #109): the keys apart from the screen
  if (z.keyThread && keys.fd() >= 0) keyThread.start(keys, session.app().playScreen().router(), t0, opt.logKeys, &screenSleep);
  std::printf("og_zero: keys read %s\n", keyThread.running() ? "by their own thread (the notes go to the engine at once)" : "between frames");
  frameLog.mark("the keys play", sinceStart());
  // v0.98.6 (SPEC 15): MIDI in by its own thread; the transports are the ways in.
  og::zero::MidiThread midiThread;
  if (z.midi) {
    std::vector<std::unique_ptr<og::platform::MidiTransport>> transports;
    transports.push_back(std::make_unique<og::zero::AlsaSeqMidi>(z.midiThrough));
    transports.push_back(std::make_unique<og::zero::GroveDinMidi>());  // v0.98.6.1: while SET > MIDI > OUT GROVE DIN is on
#ifdef OG_HAVE_BLE
    transports.push_back(std::make_unique<og::zero::BleMidi>());  // v0.98.6.3: while SET > MIDI > BLE MIDI is on
    {
      og::platform::BleStatus off;
      off.state = og::platform::BleStatus::Off;
      off.bleConn = og::zero::BleMidi::connRunning();
      session.midiInput().setBleStatus(off);
    }
#endif
    if (midiThread.start(session.midiInput(), std::move(transports), t0))
      std::printf("og_zero: MIDI in: %s\n", midiThread.report().c_str());
  }
  // v0.98.7 (SPEC 13): the IMU by its own thread (100 Hz); none: the PAD.
  og::zero::ImuThread imu;
  if (z.imu) {
    imu.start(z.audioCpu);
    std::printf("og_zero: %s\n", imu.describe().c_str());
  }
  double imuLogAt = 0.0, imuPerfMs = 0.0, imuPerfCpu = 0.0;
  // --mic-record: a MIDI note's time is when the MIDI thread read it (key
  // 1000 + the note, for latency.py).
  if (z.micRecord > 0.0)
    session.setMidiObserver([&](const og::platform::MidiInputEvent& e) {
      if ((e.status & 0xF0) != 0x90 || e.data2 == 0) return;
      char line[96];
      const double sec = t0 + e.ms / 1000.0;
      std::snprintf(line, sizeof line, "key %d %.6f %.6f\n", 1000 + e.data1, sec, sec);
      keyTimes += line;
    });
  const double frameMs = 1000.0 / z.fps;
  double batteryAt = -1e9, perfAt = 0.0, parentAt = 0.0;
  bool batteryWarned = false, batterySaved = false, readyShown = false;
  og::platform::BlockTimes perfBlocks;
  frameLog.mark("the first frame", sinceStart());

  while (!gStop) {
    const double ms = nowMs();
    // One key: `handed` is when its note went on (the key thread routed it,
    // or this frame took it), `r` the key thread's routing (null: route here).
    auto handKey = [&](og::ui::Key k, bool down, double seconds, double handed, const og::ui::KeyRouter::Routed* r) {
      // The key's own time on the frame clock (never after this frame).
      const double keyMs = std::min(ms, (seconds - t0) * 1000.0);
      lastKeyMs = ms;
      if (opt.logKeys && down) session.logKeyPress(og::zero::scanForKey(k), keyMs, ms);
      if (z.micRecord > 0.0 && down) {
        char line[96];
        std::snprintf(line, sizeof line, "key %d %.6f %.6f\n", og::zero::scanForKey(k), seconds, handed);
        keyTimes += line;  // the key's event time, and when it was handed on (monotonic s)
      }
      if (r)
        session.keyEvent(k, down, keyMs, *r);
      else
        session.keyEvent(k, down, keyMs);
    };
    if (keyThread.running()) {
      og::zero::KeyMsg m;
      while (keyThread.pop(m)) handKey(m.key, m.down, m.eventSec, m.routed.routed ? m.readSec : t0 + ms / 1000.0, &m.routed);
    } else {
      keys.read(
          [&](og::ui::Key k, bool down, double seconds) {
            if (!screenSleep.filter(k, down)) handKey(k, down, seconds, t0 + ms / 1000.0, nullptr);
          },
          opt.logKeys);
    }
    // v0.98.3: the screen's sleep. A key woke it (that key was swallowed),
    // or the time without keys has passed.
    if (screenSleep.takeWake()) {
      lastKeyMs = ms;
      backlight.set(z.brightness);
    }
    {
      const int offSec = session.synth().device().screenOffSec;
      if (canSleep && offSec > 0 && !screenSleep.asleep() && ms - lastKeyMs >= offSec * 1000.0) {
        screenSleep.sleep();
        backlight.set(0);
      }
    }
    // v0.98.3: the start script has gone (killed): end too, so the clean-up
    // after og_zero runs and the launcher gets its screen back.
    if (z.exitWith > 0 && ms - parentAt >= 500.0) {
      parentAt = ms;
      if (::kill(z.exitWith, 0) != 0 && errno == ESRCH) {
        std::fprintf(stderr, "og_zero: the start script (pid %d) has gone: ending\n", z.exitWith);
        break;
      }
    }
    if (tour && !tour->step(ms)) break;
    session.handleKeys(ms);
    // v0.98.6: MIDI (its sound went to the engine on the MIDI thread); a note
    // played or an instrument plugged in or out wakes the screen.
    if (midiThread.running()) midiThread.clearWake();
    if (session.pumpMidi(ms)) {
      lastKeyMs = ms;
      if (screenSleep.asleep()) {
        screenSleep.wake();
        backlight.set(z.brightness);
      }
    }
    if (session.quitRequested()) break;  // v0.98.0.1: --script "quit"
    output.tick(ms);  // v0.98.1: the volume keys, the headphone socket
    {  // v0.99.9.2: every raw change of the headphone socket, and the state taken
      static bool jackWas = output.headphones();
      const double now = og::zero::monotonicSeconds();
      for (const auto& c : output.takeJackChanges())
        if (blockLog.isOpen()) blockLog.event(now - (ms - c.ms) / 1000.0, std::string("jack raw ") + (c.in ? "in" : "out"));
      if (output.headphones() != jackWas) {
        jackWas = output.headphones();
        std::printf("og_zero: headphones %s (the socket stayed %.0f ms)\n", jackWas ? "in" : "out",
                    og::platform::JackDebounce::kSettleMs);
        if (blockLog.isOpen()) blockLog.event(now, std::string("jack ") + (jackWas ? "in" : "out"));
      }
    }

    {  // v0.98.6.2: the USB MIDI device (USB-C2, the switch on Slave): SET shows it, a notice when a host comes or goes
      static double usbAt = -1e9;
      static int usbWas = -2;
      if (ms - usbAt >= 500.0) {
        usbAt = ms;
        const int u = og::zero::usbGadgetState();
        session.platformInfo().usbGadget = u;
        if (usbWas != -2 && (u == 1) != (usbWas == 1)) {
          session.app().showNotice(og::ui::tr(u == 1 ? "midi.usb_connected" : "midi.usb_disconnected"), ms, 2500);
          std::printf("og_zero: USB MIDI device %s\n", u == 1 ? "in use by a host" : "no longer in use");
          std::fflush(stdout);
        }
        usbWas = u;
      }
    }
    // v0.98.10: the looper's planes (allocated on the first fn+Q) join the lock.
    if (z.memLock && !looperLocked && engineLock.locked() > 0 && session.engine().looperAllocated()) {
      looperLocked = true;
      const size_t before = memLock.locked;
      memLock.parts.clear();
      memLock.skipped.clear();
      std::vector<std::pair<const void*, size_t>> ranges;
      session.engine().memoryRanges(ranges);
      engineLock.lock(ranges, memLock);
      std::printf("og_zero: looper memory: %+.1f MB locked (%.1f of %.1f MB)%s\n", static_cast<double>(memLock.locked - before) / 1048576.0,
                  static_cast<double>(memLock.locked) / 1048576.0, static_cast<double>(memLock.limit) / 1048576.0,
                  memLock.skipped.empty() ? "" : ("; not locked: " + memLock.skipped).c_str());
      std::fflush(stdout);
    }
    if (ms - batteryAt > 5000.0) {
      batteryAt = ms;
      const og::zero::Battery b = og::zero::readBattery();
      if (b.present) {
        session.status().battery = b.percent;
        session.status().charging = b.charging;
        // v0.98.3: low, then very low (the settings saved, in case it goes).
        if (b.charging || b.percent > kBatteryLow + 2) batteryWarned = batterySaved = false;
        if (!b.charging && b.percent <= kBatterySave && !batterySaved) {
          batterySaved = batteryWarned = true;
          output.flush();
          session.app().showNotice(og::ui::trf("header.battery_critical", {std::to_string(b.percent)}), ms, 5000);
          std::printf("og_zero: battery %d %%: settings saved\n", b.percent);
          std::fflush(stdout);
        } else if (!b.charging && b.percent <= kBatteryLow && !batteryWarned) {
          batteryWarned = true;
          session.app().showNotice(og::ui::trf("header.battery_low", {std::to_string(b.percent)}), ms, 5000);
        }
      }
    }

    {  // v0.98.7: the tilt for the app (SET > IMU/PAD); the IMU gone: the PAD
      og::ui::PlatformInfo& pi = session.platformInfo();
      pi.imu = imu.running() && imu.present();
      pi.camera = z.camera && camera.present();  // v0.98.10.1
      if (!cameraLogged) {
        const std::string d = camera.describe();
        if (d != "camera: looking") {
          cameraLogged = true;
          std::printf("og_zero: %s\n", d.c_str());
          std::fflush(stdout);
        }
      }
      pi.imuX = imu.x();
      pi.imuY = imu.y();
      pi.imuShake = imu.shake();
      imu.setSmooth(session.synth().device().tiltSmooth);
      if (z.imuLog && imu.running() && ms - imuLogAt >= 200.0) {
        imuLogAt = ms;
        const og::ui::Tilt& t = session.app().tilt();
        std::printf("imu: x %+7.2f deg  y %+7.2f deg  shake %.3f  tilt %+.3f %+.3f  gyro sign %d\n", static_cast<double>(imu.x()),
                    static_cast<double>(imu.y()), static_cast<double>(imu.shake()), static_cast<double>(t.x()),
                    static_cast<double>(t.y()), imu.gyroSign());
        std::fflush(stdout);
      }
    }
    const double d0 = nowMs();
    const bool drew = session.draw(ms);
    const double d1 = nowMs();
    bool presented = false;
    int dirty = 0;
    double presentMs = 0.0;
    // Asleep: drawn (the app's frame work goes on) but not sent; `shown`
    // keeps what the panel still holds, so the first frame awake sends the
    // difference.
    if (drew && !screenSleep.asleep()) {
      ScreenRect r = og::platform::diffAndStore(session.canvas().pixels().data(), shown.data(), w, h);
      if (!r.empty()) {
        if (!z.partial) r = ScreenRect{0, 0, w, h};
        display->present(session.canvas().pixels().data(), r);
        presentMs = nowMs() - d1;
        presented = true;
        dirty = r.area();
        if (!readyShown) {  // v0.98.3: the first screen (PLAY) is on the panel
          readyShown = true;
          timespec now{};
          clock_gettime(CLOCK_REALTIME, &now);  // to compare with the start script's `date`
          std::printf("og_zero: ready %.0f ms after the start (at %ld.%09ld)\n", 1000.0 * (og::zero::monotonicSeconds() - startSec),
                      static_cast<long>(now.tv_sec), static_cast<long>(now.tv_nsec));
          std::fflush(stdout);
        }
      }
    }
    perf.frame(drew, d1 - d0, presented, presentMs, dirty);
    {  // v0.99.1.1: log on UI thread whenever MasterFx auto-resets after non-finite audio
      static uint32_t lastFxResets = 0;
      const uint32_t fxr = session.engine().stats().fxResets;
      if (fxr != lastFxResets) {
        std::printf("og_zero: master FX reset after non-finite audio (%u)\n", fxr);
        std::fflush(stdout);
        lastFxResets = fxr;
      }
    }
    // v0.99.5 (mem_pin.h): once the sound runs (and again after each start
    // of it: its buffers are made anew), the driver's buffers and the audio
    // thread's stack, and the heap's pages as they are then. The heap's pages
    // are pinned again after a malloc_trim() and, at most every 5 s, after a
    // patch change.
    if (pinner.isOpen()) {
      static int pinnedTid = 0;
      static bool pinSummaryShown = false;
      static unsigned trims = og::platform::heapTrimCount();
      static uint64_t heapRev = session.synth().patchRevision();
      static double heapAt = 0.0;
      const int tid = audio.audioThreadId();
      if (tid > 0 && tid != pinnedTid) {
        static char driverOwner = 0;
        std::vector<std::pair<const void*, size_t>> ranges;
        audio.memoryRanges(ranges);
        pinner.pin(&driverOwner, ranges, og::PinClass::Program);
        // v0.99.10: the audio thread's own heap (libasound's data, made
        // there) with the audio data; the rest of the heap last. When it has
        // none of its own, the whole heap as before.
        const bool own = pinner.pinAudioHeap(audio.audioHeapProbe());
        char b[120];
        if (own)
          std::snprintf(b, sizeof b, "the audio thread's own heap %.2f MB", static_cast<double>(pinner.audioHeapBytes()) / 1048576.0);
        else
          std::snprintf(b, sizeof b, "the audio thread has no heap of its own (the whole heap as the audio thread's)");
        std::printf("og_zero: pin: %s\n", b);
        blockLog.event(og::zero::monotonicSeconds(), std::string("pin ") + b);
        if (pinnedTid == 0) pinner.pinHeapNow(own ? og::PinClass::OtherHeap : og::PinClass::Heap);
        pinnedTid = tid;
      }
      if (og::platform::heapTrimCount() != trims ||
          (session.synth().patchRevision() != heapRev && ms - heapAt >= 5000.0)) {
        trims = og::platform::heapTrimCount();
        heapRev = session.synth().patchRevision();
        heapAt = ms;
        pinner.refreshHeap();
      }
      const std::vector<std::string> lines = pinner.takeLog();
      for (const std::string& l : lines) {
        std::printf("og_zero: pin: %s\n", l.c_str());
        blockLog.event(og::zero::monotonicSeconds(), "pin " + l);
      }
      if (pinnedTid > 0 && !pinSummaryShown) {
        pinSummaryShown = true;
        std::printf("og_zero: %s\n", pinner.summary().c_str());
        blockLog.event(og::zero::monotonicSeconds(), "pin " + pinner.summary());
      }
      // v0.99.10: mlock follows the pins (what they let go is locked, what
      // they took is unlocked); said when what is locked changes.
      if (planned && pinner.revision() != lockPlanRev) {
        updateLockPlan();
        const std::string line = lockLine(memLock);
        if (line != memLockLine) {
          memLockLine = line;
          std::printf("og_zero: %s\n", line.c_str());
          blockLog.event(og::zero::monotonicSeconds(), "lock " + line);
          std::fflush(stdout);
        }
      }
      if (!lines.empty()) std::fflush(stdout);
    }

    if (!z.holdClockGiven) clockHold.enable(session.synth().device().clockHold);  // SET > AUDIO CLOCK HOLD
    if (blockLog.isOpen()) {  // v0.98.2
      static double blockLogAt = 0.0;
      static const char* holdShown = "off";
      if (const char* now = clockHold.state(); now != holdShown) {
        holdShown = now;
        blockLog.event(og::zero::monotonicSeconds(), std::string("clock_hold ") + now);
      }
      // v0.99.5: the patch changed (a load, an init, a save or an edit: Synth::patchRevision()).
      // Not resources(): it is the same member every time.
      static uint64_t shownRev = 0;
      if (session.synth().patchRevision() != shownRev) {
        shownRev = session.synth().patchRevision();
        // v0.99.10.3: and how much of the patch objects (with the objects
        // holding their material) is pinned, page by page.
        std::string objPin;
        if (pinner.isOpen()) {
          og::MemRanges obj;
          session.engine().patchObjectRanges(obj);
          size_t all = 0, got = 0;
          for (const auto& r : obj) {
            const uintptr_t b = reinterpret_cast<uintptr_t>(r.first) & ~uintptr_t{4095};
            const uintptr_t e = (reinterpret_cast<uintptr_t>(r.first) + r.second + 4095) & ~uintptr_t{4095};
            for (uintptr_t a = b; a < e; a += 4096) {
              ++all;
              if (pinner.isPinned(a)) ++got;
            }
          }
          objPin = " obj_pages=" + std::to_string(got) + "/" + std::to_string(all);
        }
        blockLog.event(og::zero::monotonicSeconds(),
                       "patch_in \"" + session.synth().patchName() + "\" rev=" + std::to_string(shownRev) +
                           (pinner.isOpen() ? " pin_kb=" + std::to_string(pinner.pinnedBytes() / 1024) + "/" +
                                                  std::to_string(pinner.wantedBytes() / 1024)
                                            : std::string()) +
                           objPin);
      }
      // v0.99.5 (--fault-trace): watch the audio thread once it runs.
      static bool faultTraceTried = false;
      if (z.faultTrace && !faultTraceTried && audio.audioThreadId() > 0) {
        faultTraceTried = true;
        std::string err;
        if (faultTrace.open(audio.audioThreadId(), &err))
          blockLog.event(og::zero::monotonicSeconds(), "fault_trace on");
        else
          blockLog.event(og::zero::monotonicSeconds(), "fault_trace off (" + err + ")");
      }
      if (faultTrace.isOpen()) {
        faultList.clear();
        faultTrace.drain(faultList, og::zero::monotonicSeconds());
        blockLog.faults(faultList, session.engine(), session.synth().resources(), &pinner);
      }
      blockLog.drain(*session.audio(), session.synth().patchName());
      if (ms - blockLogAt >= 1000.0) {
        blockLogAt = ms;
        blockLog.second(og::zero::monotonicSeconds(), session.synth().patchName(), session.engine(), session.synth().resources(), &pinner);
      }
    }

    // rt-code-pin (--touch-map, measurement only): AT s after the sound
    // starts, the pages touched in LEN s while this thread sleeps (the other
    // threads wait for input), i.e. what the audio thread touches.
    if (z.touchAt > 0.0 && !z.blockLog.empty()) {
      static double soundSince = 0.0;
      static bool touchDone = false;
      if (soundSince == 0.0 && audio.audioThreadId() > 0) soundSince = og::zero::monotonicSeconds();
      if (!touchDone && soundSince > 0.0 && og::zero::monotonicSeconds() - soundSince >= z.touchAt) {
        touchDone = true;
        std::vector<og::zero::TouchMap::Range> ranges;
        auto add = [&ranges](const char* what, const std::vector<std::pair<const void*, size_t>>& rs) {
          for (const auto& r : rs)
            ranges.push_back({what, reinterpret_cast<uintptr_t>(r.first), reinterpret_cast<uintptr_t>(r.first) + r.second});
        };
        og::MemRanges rs;
        const std::pair<og::PinClass, const char*> classes[] = {{og::PinClass::Core, "engine.core"},
                                                                {og::PinClass::Voices, "engine.voices"},
                                                                {og::PinClass::Delay, "engine.delay"},
                                                                {og::PinClass::Rings, "engine.rings"},
                                                                {og::PinClass::Looper, "engine.looper"}};
        for (const auto& [cls, what] : classes) {
          rs.clear();
          session.engine().memoryRanges(rs, cls);
          add(what, rs);
        }
        rs.clear();
        if (session.synth().resources()) og::resourceRanges(*session.synth().resources(), rs);
        add("material", rs);
        rs.clear();
        audio.memoryRanges(rs);
        add("driver", rs);
        og::zero::TouchMap touch;
        std::string why;
        blockLog.event(og::zero::monotonicSeconds(), "touch_map begin");
        if (touch.begin(&why)) {
          const double t0 = og::zero::monotonicSeconds();
          const long ns = static_cast<long>(z.touchLen * 1e9);
          timespec ts{ns / 1000000000L, ns % 1000000000L};
          while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
          }
          const double took = og::zero::monotonicSeconds() - t0;
          std::string line;
          touch.end(z.blockLog + ".touch", ranges, took, &line);
          std::printf("og_zero: %s\n", line.c_str());
          blockLog.event(og::zero::monotonicSeconds(), "touch_map end");
        } else {
          std::printf("og_zero: touch map: %s\n", why.c_str());
          blockLog.event(og::zero::monotonicSeconds(), "touch_map failed");
        }
        std::fflush(stdout);
      }
    }

    if (z.perf && !tour && ms - perfAt >= 1000.0) {
      perfAt = ms;
      const og::zero::PerfSnapshot p = perf.take();
      if (session.audio()) perfBlocks = session.audio()->takeBlockTimes();
      const og::zero::Memory m = og::zero::readMemory();
      // v0.98.7: the IMU thread's share of one core since the last line.
      const double imuCpu = imu.cpuSeconds();
      const double imuPct = imuPerfMs > 0.0 && ms > imuPerfMs ? 100.0 * (imuCpu - imuPerfCpu) * 1000.0 / (ms - imuPerfMs) : 0.0;
      imuPerfMs = ms;
      imuPerfCpu = imuCpu;
      std::printf("perf: drawn %4.1f/s sent %4.1f/s  gap %4.1f ms  draw %4.1f/%4.1f ms  send %4.1f/%4.1f ms  screen %3.0f %%  ui %3.0f %%  prog %3.0f %%"
                  "  block %4.0f/%4.0f us late %u xruns %u  rss %.1f MB  %.1f C %d MHz  imu %.1f %%\n",
                  p.drawsPerSec, p.presentsPerSec, p.gapMaxMs, p.drawMeanMs, p.drawMaxMs, p.presentMeanMs, p.presentMaxMs, p.dirtyPercent,
                  p.uiCpuPercent, p.processCpuPercent, perfBlocks.meanUs, perfBlocks.maxUs, perfBlocks.late,
                  session.audio() ? session.audio()->xruns() : 0u, m.rssMb, og::zero::cpuTemperature(), og::zero::cpuMHz(), imuPct);
      std::fflush(stdout);
    }

    if (frameLog.taking()) {  // v0.99.38
      og::zero::FrameLog::Frame f;
      f.at = 1000.0 * (t0 - startSec) + ms;
      f.before = d0 - ms;
      f.draw = d1 - d0;
      f.send = presentMs;
      f.after = nowMs() - d1 - presentMs;
      f.parts = session.frameParts();
      frameLog.frame(f);
    }

    // The rest of the frame: sleep, woken at once by a key or the socket.
    const double left = frameMs - (nowMs() - ms);
    if (left > 0.5) {
      pollfd pfd[4];
      int n = 0;
      if (midiThread.running()) pfd[n++] = pollfd{midiThread.wakeFd(), POLLIN, 0};
      if (keyThread.running())
        pfd[n++] = pollfd{keyThread.wakeFd(), POLLIN, 0};
      else if (keys.fd() >= 0)
        pfd[n++] = pollfd{keys.fd(), POLLIN, 0};
      if (output.jackFd() >= 0) pfd[n++] = pollfd{output.jackFd(), POLLIN, 0};
      if (webWake >= 0) pfd[n++] = pollfd{webWake, POLLIN, 0};  // v0.99.9.2
      poll(pfd, static_cast<nfds_t>(n), static_cast<int>(left));
    }
    if (webWake >= 0) {  // v0.99.9.2: empty it (the command is taken by the next frame's pumpUi)
      uint64_t woken;
      (void)!::read(webWake, &woken, sizeof woken);
    }
  }

  if (!frameLog.write()) std::fprintf(stderr, "og_zero: --frame-log: cannot write %s\n", z.frameLog.c_str());
  if (blockLog.isOpen()) {
    if (faultTrace.isOpen()) {  // v0.99.5
      faultList.clear();
      faultTrace.drain(faultList, og::zero::monotonicSeconds() + 1.0);
      blockLog.faults(faultList, session.engine(), session.synth().resources(), &pinner);
    }
    blockLog.drain(*session.audio(), session.synth().patchName());
    if (faultTrace.isOpen())
      blockLog.event(og::zero::monotonicSeconds(), "fault_trace switch_records=" + std::to_string(faultTrace.switchesSeen()));
    {
      const og::EngineStats es = session.engine().stats();
      blockLog.event(og::zero::monotonicSeconds(), "xruns " + std::to_string(session.audio()->xruns()) + " peak_voices " +
                                                       std::to_string(es.peakVoices) + " steals " + std::to_string(es.steals) +
                                                       " faded " + std::to_string(es.fades) + " dropped_events " +
                                                       std::to_string(es.droppedEvents));
    }
    if (const og::platform::BlockSpread* sp = session.audio()->blockSpread()) blockLog.spread(*sp);
    blockLog.close(session.audio()->blockRecordsLost(), faultTrace.lost());
  }
  faultTrace.close();
  if (imu.running()) {  // v0.98.7
    const double secs = og::zero::monotonicSeconds() - startSec;
    std::printf("og_zero: IMU: %llu samples (%.1f a second), %llu failed reads, longest read %.1f ms, CPU %.2f %% of a core, gyro sign %d\n",
                static_cast<unsigned long long>(imu.samples()), secs > 0.0 ? static_cast<double>(imu.samples()) / secs : 0.0,
                static_cast<unsigned long long>(imu.errors()), imu.readMaxMs(), secs > 0.0 ? 100.0 * imu.cpuSeconds() / secs : 0.0,
                imu.gyroSign());
    imu.stop();
  }
  const uint32_t xruns = session.audio() ? session.audio()->xruns() : 0;
  const std::string ran = session.audio() ? session.audio()->describe() : std::string("off");
  output.flush();  // v0.98.3: the settings saved at the end (the volume keys' last presses)
  session.finish();  // v0.98.11.6: unsaved things kept for recovery (the audio thread still runs)
  session.stopAudio();
  clockHold.stop();
  output.close();
  if (z.audio != "null") std::printf("og_zero: %s; output underruns: %u\n", ran.c_str(), xruns);
  if (alsa) std::printf("og_zero: %s\n", alsa->faultReport().c_str());
  if (z.holdClock != og::zero::ClockHoldMode::Off) std::printf("og_zero: %s\n", clockHold.describe().c_str());
  {  // v0.99.1.1: diagnostic summary when any non-finite audio or FX recovery occurred
    const og::EngineStats es = session.engine().stats();
    if (es.nonFiniteSamples > 0 || es.fxResets > 0) {
      std::printf("og_zero: audio safety: non-finite samples %u, master FX resets %u\n",
                  es.nonFiniteSamples, es.fxResets);
    }
  }
  {  // v0.98.3.1: the patch preparations (on the worker) and the most memory used
    const og::ui::Synth::PrepStats ps = session.synth().prepStats();
    const og::zero::Memory m = og::zero::readMemory();
    std::printf("og_zero: patches prepared: %d loads (longest %.0f ms), %d edits (longest %.0f ms, mean %.0f ms); "
                "memory: peak %.1f MB, now %.1f MB\n",
                ps.loads, ps.loadMaxMs, ps.edits, ps.editMaxMs, ps.edits ? ps.editSumMs / ps.edits : 0.0, m.peakMb, m.rssMb);
  }
  if (alsa && z.micRecord > 0.0) {
    const std::string base = opt.data.empty() ? std::string("mic_record") : opt.data + "/mic_record";
    if (alsa->saveRecording(base + ".wav", base + ".txt", keyTimes))
      std::printf("og_zero: microphone recording: %s.wav / .txt\n", base.c_str());
  }
  if (tour) {
    std::string report = tour->report();
    if (!display->synchronous())
      report += "\nNote: through fbdev \"sent / s\" is how often the program wrote; the kernel sends to the panel at its own\n"
                "pace (about 15 a second when written 30 times a second, og_zero --display-test).\n";
    std::fputs(report.c_str(), stdout);
    if (!z.report.empty()) std::ofstream(z.report) << report;
  }
  // A black screen before the panel goes back to whoever had it.
  std::vector<uint32_t> black(static_cast<size_t>(w) * h, 0u);
  display->present(black.data(), {0, 0, w, h});
  return 0;
}

}  // namespace

// v0.99.29 (R7): the last catch: the reason goes to the log, and what is open
// (display, sound, keyboard) is closed on the way out.
int main(int argc, char** argv) {
  try {
    return run(argc, argv);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "og_zero: stopped: %s\n", e.what());
  } catch (...) {
    std::fprintf(stderr, "og_zero: stopped: unknown error\n");
  }
  return 1;
}
