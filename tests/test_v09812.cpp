// v0.98.1.2: the device's microphone. Its settings (SET > AUDIO MIC / MIC
// GAIN, settings.json), the gain and the speaker limit og_zero applies, and
// the GATE of 19 Vocoder Mic Talk against the room's noise at the new gain
// (SPEC 19 #108).
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "app.h"
#include "core/engine.h"
#include "core/patch.h"
#include "gfx/canvas.h"
#include "gfx/font.h"
#include "input/input.h"
#include "modes/vocoder.h"
#include "settings.h"
#include "sound_levels.h"
#include "synth.h"
#include "test.h"

using namespace og;
using og::ui::Key;

namespace {

constexpr double kSr = 48000.0;
constexpr double kTwoPi = 6.283185307179586;
namespace fs = std::filesystem;

ui::Fonts& fonts() {
  static ui::Fonts f;
  static bool once = false;
  if (!once) {
    once = true;
    f.load(std::string(OG_SOURCE_DIR) + "/assets/fonts");
  }
  return f;
}

std::string dataDir(const char* name) {
  const std::string d = std::string(OG_TEST_TMP_DIR) + "/" + name;
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d + "/Patches", ec);
  fs::copy_file(std::string(OG_SOURCE_DIR) + "/tests/fixtures/factory_v0.98/19_Vocoder_Mic_Talk.json", d + "/Patches/19_Vocoder_Mic_Talk.json");
  return d;
}

struct Rig {
  Engine engine;
  ui::Synth synth{engine};
  std::unique_ptr<ui::App> app;
  ui::Input in;
  ui::Canvas canvas;
  double ms = 0.0;
  explicit Rig(const std::string& data) {
    engine.prepare(kSr);
    synth.scanData(data);
    synth.setSettingsDir(data);
    synth.selectPatch(0);
    app = std::make_unique<ui::App>(fonts(), &synth);
  }
  void tap(Key k) {
    std::vector<ui::KeyAction> acts;
    in.keyDown(k, ms, acts);
    in.keyUp(k, ms + 5.0, acts);
    for (const auto& a : acts) app->handle(a, ms);
    ms += 30.0;
    app->draw(canvas, ms);
  }
  // SET > AUDIO, into the page, down to `row`.
  void toAudioRow(int row) {
    while (app->tab() != ui::Tab::Set) tap(Key::Tab);
    for (int i = 0; i < 3; ++i) tap(Key::X);  // MIDI, KEYBOARD, IMU/PAD, AUDIO (v0.98.4: SCALE went to PERF > KEY)
    tap(Key::Enter);
    for (int i = 0; i < row; ++i) tap(Key::X);
  }
};

// Gaussian-like noise (the sum of four uniforms) at `rmsDb` dBFS.
std::vector<float> noise(int frames, double rmsDb, uint32_t seed) {
  std::vector<float> x(static_cast<size_t>(frames));
  const double a = std::pow(10.0, rmsDb / 20.0) / std::sqrt(4.0 / 12.0);
  for (float& v : x) {
    double s = 0.0;
    for (int k = 0; k < 4; ++k) {
      seed = seed * 1664525u + 1013904223u;
      s += (seed >> 8) / 16777216.0 - 0.5;
    }
    v = static_cast<float>(a * s);
  }
  return x;
}

// Speech-like: a 160 Hz pulse train through a soft vowel, in syllables of
// 250 ms with 250 ms of the room between them, at `rmsDb` while sounding.
std::vector<float> syllables(int frames, double rmsDb, const std::vector<float>& room) {
  std::vector<float> x(room);
  x.resize(static_cast<size_t>(frames), 0.0f);
  const double amp = std::pow(10.0, rmsDb / 20.0) * std::sqrt(2.0);
  for (int i = 0; i < frames; ++i) {
    const double t = i / kSr;
    if (std::fmod(t, 0.5) >= 0.25) continue;
    const double ph = std::fmod(t * 160.0, 1.0);
    x[static_cast<size_t>(i)] += static_cast<float>(amp * (std::sin(kTwoPi * 160.0 * t) * 0.6 + std::sin(kTwoPi * 700.0 * t) * 0.3 * (ph < 0.5 ? 1.0 : 0.5)));
  }
  return x;
}

// The output RMS of 19 Vocoder Mic Talk (one note held) over the input,
// leaving out the first 300 ms (the note's start).
double vocoderRms(const std::vector<float>& input, float gate) {
  Rig r(dataDir("v09812_gate"));
  Patch p = r.synth.patch();
  for (ChannelPatch& c : p.channels)
    if (c.mode == SynthMode::Vocoder) c.params[static_cast<size_t>(vocoder::gateParam())] = gate;
  r.engine.setPatch(p);
  std::vector<float> l(128), rr(128);
  for (int i = 0; i < 40; ++i) r.engine.process(l.data(), rr.data(), 128);  // the patch change
  r.synth.noteOn(48, 0.8f);
  double acc = 0.0;
  int n = 0;
  const int skip = static_cast<int>(0.3 * kSr);
  for (size_t at = 0; at + 128 <= input.size(); at += 128) {
    r.engine.process(l.data(), rr.data(), 128, input.data() + at);
    if (static_cast<int>(at) < skip) continue;
    for (int i = 0; i < 128; ++i, ++n) acc += 0.5 * (l[static_cast<size_t>(i)] * l[static_cast<size_t>(i)] + rr[static_cast<size_t>(i)] * rr[static_cast<size_t>(i)]);
  }
  return 20.0 * std::log10(std::sqrt(acc / std::max(n, 1)) + 1e-12);
}

}  // namespace

TEST(platform_mic, settings_round_trip_and_defaults) {
  Settings s;
  CHECK(!s.device.micBuiltIn);
  CHECK_EQ(s.device.micGainDb, 36);
  s.device.micBuiltIn = true;
  s.device.micGainDb = 30;
  const std::string j = settingsToJson(s);
  CHECK(j.find("\"mic_input\": \"builtin\"") != std::string::npos);
  CHECK(j.find("\"mic_gain\": 30") != std::string::npos);
  Settings back;
  REQUIRE(settingsFromJson(j, back).ok);
  CHECK(back.device == s.device);
  // A file from v0.98.1 (no microphone fields): AUTO, 36 dB.
  Settings old;
  REQUIRE(settingsFromJson("{\"format\": 4, \"audio\": {\"buffer\": 128, \"periods\": 3}}", old).ok);
  CHECK(!old.device.micBuiltIn);
  CHECK_EQ(old.device.micGainDb, 36);
  // The PGA's 3 dB steps, 0 .. 42.
  for (const auto& [in, out] : std::vector<std::pair<int, int>>{{37, 36}, {40, 39}, {44, 42}, {-5, 0}, {0, 0}, {42, 42}}) {
    DeviceSettings d;
    d.micGainDb = in;
    sanitize(d);
    CHECK_EQ(d.micGainDb, out);
  }
}

TEST(platform_mic, gain_and_speaker_limit) {
  CHECK_EQ(zero::micPgaRaw(0), 0);
  CHECK_EQ(zero::micPgaRaw(24), 8);  // M5's saved value
  CHECK_EQ(zero::micPgaRaw(zero::kMicGainDefaultDb), 12);
  CHECK_EQ(zero::micPgaRaw(42), 14);
  CHECK_EQ(zero::micPgaRaw(60), 14);
  CHECK_EQ(DeviceSettings{}.micGainDb, zero::kMicGainDefaultDb);
  // The limit holds only for the speaker with a microphone patch.
  CHECK_EQ(zero::kSpeakerMicLimitDb, -18);  // v0.98.11.9: measured (howling from -12 dB with a chord / at 5 cm)
  CHECK_EQ(zero::outputVolumeDb(0, false, true), zero::kSpeakerMicLimitDb);
  CHECK_EQ(zero::outputVolumeDb(-13, false, true), -18);  // v0.98.11.9: under the default -6 too
  CHECK_EQ(zero::outputVolumeDb(-20, false, true), -20);
  CHECK_EQ(zero::outputVolumeDb(-30, false, true), -30);
  CHECK_EQ(zero::outputVolumeDb(-13, true, true), -13);
  CHECK_EQ(zero::outputVolumeDb(-13, false, false), -13);
}

TEST(platform_mic, set_rows_on_the_device_only) {
  Rig r(dataDir("v09812_set"));
  r.toAudioRow(1);  // MIC
  r.tap(Key::C);
  // The simulator: the rows stay as they are and say why.
  CHECK(!r.synth.device().micBuiltIn);
  CHECK(!r.app->setScreen().message().empty());
  // The device (the platform sets the codec).
  ui::PlatformInfo p = r.app->platform();
  p.micControl = true;
  r.app->setPlatform(p);
  r.tap(Key::C);
  CHECK(r.synth.device().micBuiltIn);
  r.tap(Key::Z);
  CHECK(!r.synth.device().micBuiltIn);
  r.tap(Key::X);  // MIC GAIN
  r.tap(Key::Z);
  CHECK_EQ(r.synth.device().micGainDb, 33);
  for (int i = 0; i < 10; ++i) r.tap(Key::C);
  CHECK_EQ(r.synth.device().micGainDb, 42);
}

TEST(platform_mic, mic_talk_gate_against_the_room) {
  // 19 Vocoder Mic Talk at MIC GAIN 36 dB (mic check 2, devdocs v0.98.1):
  // the room -60.6 dBFS, a voice at 30 cm -39 dBFS (built-in microphone).
  const int frames = static_cast<int>(3.0 * kSr);
  const std::vector<float> room = noise(frames, -60.6, 7u);
  const std::vector<float> voice = syllables(frames, -39.0, room);
  float gate = -1.0f;
  {
    Rig r(dataDir("v09812_gate"));
    for (const ChannelPatch& c : r.synth.patch().channels)
      if (c.mode == SynthMode::Vocoder) gate = c.params[static_cast<size_t>(vocoder::gateParam())];
  }
  CHECK_NEAR(gate, 0.55f, 1e-6);
  const double quiet = vocoderRms(room, gate);
  const double talk = vocoderRms(voice, gate);
  CHECK(quiet < -80.0);       // the room does not open the gate
  CHECK(talk > quiet + 40.0);  // the voice does
  // The old value (0.3, made for 24 dB) lets the room through at 36 dB.
  std::printf("  gate %.2f: room %.1f dB, voice %.1f dB; gate 0.30: room %.1f dB\n", static_cast<double>(gate), quiet, talk,
              vocoderRms(room, 0.3f));
  CHECK(vocoderRms(room, 0.3f) > quiet + 30.0);
}

// v0.98.11.9 (SPEC 19 #149): the headset's microphone has a gain of its own.
TEST(platform_mic, headset_gain_of_its_own) {
  Settings s;
  CHECK_EQ(s.device.micGainHeadsetDb, 42);
  CHECK_EQ(s.device.micGainHeadsetDb, zero::kMicGainHeadsetDefaultDb);
  CHECK_EQ(s.device.micGain(false), 36);
  CHECK_EQ(s.device.micGain(true), 42);
  s.device.micGainHeadsetDb = 39;
  const std::string j = settingsToJson(s);
  CHECK(j.find("\"mic_gain_headset\": 39") != std::string::npos);
  Settings back;
  REQUIRE(settingsFromJson(j, back).ok);
  CHECK(back.device == s.device);
  // A file from before (no "mic_gain_headset"): 42 dB, the built-in one's kept.
  Settings old;
  REQUIRE(settingsFromJson("{\"format\": 4, \"audio\": {\"mic_gain\": 30}}", old).ok);
  CHECK_EQ(old.device.micGainDb, 30);
  CHECK_EQ(old.device.micGainHeadsetDb, 42);
  DeviceSettings d;
  d.micGainHeadsetDb = 44;
  sanitize(d);
  CHECK_EQ(d.micGainHeadsetDb, 42);
  // SET > AUDIO MIC GAIN changes the gain of the microphone in use.
  Rig r(dataDir("v098119_headset"));
  ui::PlatformInfo p = r.app->platform();
  p.micControl = true;
  p.micHeadset = true;
  r.app->setPlatform(p);
  r.toAudioRow(2);
  r.tap(Key::Z);
  CHECK_EQ(r.synth.device().micGainHeadsetDb, 39);
  CHECK_EQ(r.synth.device().micGainDb, 36);
  p.micHeadset = false;
  r.app->setPlatform(p);
  r.tap(Key::Z);
  CHECK_EQ(r.synth.device().micGainHeadsetDb, 39);
  CHECK_EQ(r.synth.device().micGainDb, 33);
  // The PERF / SMP rows: the synth's own idea of the microphone in use.
  r.synth.setMicHeadset(true);
  CHECK_EQ(r.synth.micGainDb(), 39);
  r.synth.stepMicGain(3);
  CHECK_EQ(r.synth.device().micGainHeadsetDb, 42);
  r.synth.setMicHeadset(false);
  CHECK_EQ(r.synth.micGainDb(), 33);
}
