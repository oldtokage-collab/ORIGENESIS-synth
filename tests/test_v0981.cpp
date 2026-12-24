// v0.98.1: the device's sound apart from ALSA itself: the output volume
// og_zero owns (fn + A / S / D, UI_SPEC 5.2), its place in settings.json, the
// mono fold for the speaker and the peak meter of the audio drivers, the
// microphone ring shared by the miniaudio and the ALSA driver.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "settings.h"
#include "wav.h"
#include "audio_driver.h"
#include "mic_ring.h"
#include "session.h"
#include "sound_levels.h"
#include "test.h"

using namespace og;
using og::ui::Key;

namespace {

struct Rig {
  platform::Session s;
  double ms = 0.0;
  static platform::Options options() {
    platform::Options o;
    o.patches = std::string(OG_SOURCE_DIR) + "/patches/factory";
    o.fonts = std::string(OG_SOURCE_DIR) + "/assets/fonts";
    o.lang = "en";
    o.splash = 0;  // v0.99.36: the keys and the frames are the app's
    o.audio = false;
    return o;
  }
  Rig() : s("test", options()) { REQUIRE(s.init("")); }
  void tap(Key k, const std::vector<Key>& mods = {}) {
    for (Key m : mods) s.input().keyDown(m, ms, s.actions());
    s.input().keyDown(k, ms, s.actions());
    s.handleKeys(ms);
    ms += 30.0;
    s.input().keyUp(k, ms, s.actions());
    for (Key m : mods) s.input().keyUp(m, ms, s.actions());
    s.handleKeys(ms);
    ms += 30.0;
  }
};

// The shared part of a driver, without a device.
class TestDriver : public platform::AudioDriver {
 public:
  const char* name() const override { return "test"; }
  bool start(Engine&, int, int, std::string*) override { return true; }
  void stop() override {}
  void setMic(bool) override {}
  int mic() const override { return 0; }
  float load() const override { return 0.0f; }
  platform::BlockTimes takeBlockTimes() override { return {}; }
};

}  // namespace

TEST(platform_sound, dac_volume_steps) {
  // ES8389 DAC: 0.5 dB a step, 191 = 0 dB, 0 = silent.
  CHECK_EQ(zero::dacRawFromDb(0, false), 191);
  CHECK_EQ(zero::dacRawFromDb(zero::kVolumeSpeakerDb, false), 165);     // -13 dB
  CHECK_EQ(zero::dacRawFromDb(zero::kVolumeHeadphonesDb, false), 151);  // -20 dB
  CHECK_EQ(zero::dacRawFromDb(-60, false), 71);
  CHECK_EQ(zero::dacRawFromDb(-90, false), 71);  // not below the bottom of the range
  CHECK_EQ(zero::dacRawFromDb(6, false), 191);   // never above 0 dB
  CHECK_EQ(zero::dacRawFromDb(-13, true), 0);    // muted
  CHECK_EQ(zero::stepVolumeDb(-13, 1), -11);
  CHECK_EQ(zero::stepVolumeDb(-13, -3), -19);
  CHECK_EQ(zero::stepVolumeDb(-1, 1), 0);
  CHECK_EQ(zero::stepVolumeDb(-59, -1), -60);
}

TEST(platform_sound, settings_keep_periods_and_volumes) {
  Settings s;
  CHECK_EQ(s.device.periods, 2);
  CHECK_EQ(s.device.volumeSpeaker, -6);  // v0.98.11.8 (was -13)
  CHECK_EQ(s.device.volumeHeadphones, -13);  // v0.98.11.8 (was -20)
  s.device.periods = 3;
  s.device.volumeSpeaker = -7;
  s.device.volumeHeadphones = -31;
  Settings r;
  REQUIRE(settingsFromJson(settingsToJson(s), r).ok);
  CHECK(r.device == s.device);
  // A file of v0.97.1 .. v0.98.0 (buffer only): the defaults.
  Settings old;
  REQUIRE(settingsFromJson("{\"format\": 4, \"audio\": {\"buffer\": 128}}", old).ok);
  CHECK_EQ(old.device.buffer, 128);
  CHECK_EQ(old.device.periods, 2);
  CHECK_EQ(old.device.volumeSpeaker, -6);
  // Out of range: held to the range.
  Settings bad;
  REQUIRE(settingsFromJson("{\"audio\": {\"periods\": 9, \"volume_speaker\": 5, \"volume_headphones\": -100}}", bad).ok);
  CHECK_EQ(bad.device.periods, 4);
  CHECK_EQ(bad.device.volumeSpeaker, 0);
  CHECK_EQ(bad.device.volumeHeadphones, -60);
}

TEST(platform_sound, fresh_data_folder_gets_the_platform_buffer) {
  namespace fs = std::filesystem;
  const std::string dir = std::string(OG_TEST_TMP_DIR) + "/v0981_fresh";
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir, ec);
  platform::Options o;
  o.data = dir;
  o.fonts = std::string(OG_SOURCE_DIR) + "/assets/fonts";
  o.lang = "en";
  o.splash = 0;  // v0.99.36: the keys and the frames are the app's
  o.audio = false;
  o.freshBuffer = 128;
  o.freshPeriods = 3;
  {
    platform::Session s("test", o);
    REQUIRE(s.init(""));
    CHECK_EQ(s.synth().device().buffer, 128);  // no settings.json: the platform's
    CHECK_EQ(s.synth().device().periods, 3);
  }
  REQUIRE(fs::exists(dir + "/settings.json"));
  // The file decides from now on: a value chosen in SET stays.
  Settings saved;
  REQUIRE(loadSettingsFile(dir + "/settings.json", saved).ok);
  saved.device.buffer = 512;
  saved.device.periods = 2;
  REQUIRE(saveSettingsFile(dir + "/settings.json", saved));
  {
    platform::Session s("test", o);
    REQUIRE(s.init(""));
    CHECK_EQ(s.synth().device().buffer, 512);
    CHECK_EQ(s.synth().device().periods, 2);
  }
  fs::remove_all(dir, ec);
}

TEST(platform_sound, volume_keys_reach_the_platform) {
  Rig r;
  int steps = 0;
  bool mute = false;
  CHECK(!r.s.app().takeVolumeRequest(steps, mute));
  r.tap(Key::D, {Key::Fn});
  r.tap(Key::D, {Key::Fn});
  r.tap(Key::S, {Key::Fn});
  REQUIRE(r.s.app().takeVolumeRequest(steps, mute));
  CHECK_EQ(steps, 1);
  CHECK(!mute);
  CHECK(!r.s.app().takeVolumeRequest(steps, mute));  // taken
  r.tap(Key::A, {Key::Fn});
  REQUIRE(r.s.app().takeVolumeRequest(steps, mute));
  CHECK_EQ(steps, 0);
  CHECK(mute);
  // Held: the key repeats (Input's repeat), every repeat a step.
  r.s.input().keyDown(Key::Fn, r.ms, r.s.actions());
  r.s.input().keyDown(Key::S, r.ms, r.s.actions());
  for (int i = 0; i < 30; ++i) {
    r.s.handleKeys(r.ms);
    r.ms += 20.0;
  }
  r.s.input().keyUp(Key::S, r.ms, r.s.actions());
  r.s.input().keyUp(Key::Fn, r.ms, r.s.actions());
  r.s.handleKeys(r.ms);
  REQUIRE(r.s.app().takeVolumeRequest(steps, mute));
  CHECK(steps < -1);
  // Not notes: nothing sounds.
  CHECK_EQ(r.s.engine().activeVoices(), 0);
}

TEST(platform_sound, volume_keys_work_while_typing) {
  Rig r;
  while (r.s.app().tab() != ui::Tab::Patch) r.tap(Key::Tab);
  r.tap(Key::N, {Key::Sym});  // "/": the search field
  r.s.draw(r.ms);
  REQUIRE(r.s.app().status().textEntry);
  r.tap(Key::D, {Key::Fn});
  int steps = 0;
  bool mute = false;
  REQUIRE(r.s.app().takeVolumeRequest(steps, mute));
  CHECK_EQ(steps, 1);
}

TEST(platform_sound, notice_in_the_header) {
  Rig r;
  r.s.app().showNotice("VOL -11 dB · SPEAKER", r.ms, 1500.0);
  r.s.draw(r.ms);
  CHECK(r.s.app().status().notice == "VOL -11 dB · SPEAKER");
  r.ms += 2000.0;
  r.s.draw(r.ms);
  CHECK(r.s.app().status().notice.empty());
}

TEST(platform_sound, peak) {
  // v0.98.3.1: the speaker's (L + R) / 2 is the engine's (test_v09831); the
  // driver only measures the peak and leaves the samples as they are.
  TestDriver d;
  std::vector<float> l = {0.5f, -0.25f, 0.0f}, r = {-0.5f, 0.75f, 0.1f};
  d.finishBlock(l.data(), r.data(), 3);
  CHECK_EQ(l[0], 0.5f);
  CHECK_EQ(r[1], 0.75f);
  CHECK(std::fabs(d.takePeak() - 0.75f) < 1e-6f);
  CHECK_EQ(d.takePeak(), 0.0f);  // taken
}

// v0.98.1.1: readWav() finds the chunks first and reads the samples in
// pieces; the layouts it read before still read the same.
namespace {
void putTag(std::string& s, const char* t) { s.append(t, 4); }
void put32(std::string& s, uint32_t v) {
  for (int i = 0; i < 4; ++i) s.push_back(static_cast<char>((v >> (8 * i)) & 0xFF));
}
void put16(std::string& s, uint16_t v) {
  s.push_back(static_cast<char>(v & 0xFF));
  s.push_back(static_cast<char>(v >> 8));
}
std::string writeFile(const std::string& name, const std::string& bytes) {
  const std::string path = std::string(OG_TEST_TMP_DIR) + "/" + name;
  std::FILE* f = std::fopen(path.c_str(), "wb");
  std::fwrite(bytes.data(), 1, bytes.size(), f);
  std::fclose(f);
  return path;
}
}  // namespace

TEST(wav, read_in_pieces_any_chunk_order) {
  // 16-bit stereo, 40000 frames (more than one 64 KB piece), a LIST chunk of
  // odd length before "fmt ", another chunk after "data".
  const uint32_t frames = 40000;
  std::string data;
  for (uint32_t i = 0; i < frames; ++i) {
    put16(data, static_cast<uint16_t>(static_cast<int16_t>((i % 2000) * 16 - 16000)));
    put16(data, static_cast<uint16_t>(static_cast<int16_t>(-static_cast<int>(i % 1000) * 8)));
  }
  std::string body;
  putTag(body, "WAVE");
  putTag(body, "LIST");
  put32(body, 5);
  body += "abcde";
  body.push_back('\0');  // pad byte
  putTag(body, "fmt ");
  put32(body, 16);
  put16(body, 1);
  put16(body, 2);
  put32(body, 44100);
  put32(body, 44100 * 4);
  put16(body, 4);
  put16(body, 16);
  putTag(body, "data");
  put32(body, static_cast<uint32_t>(data.size()));
  body += data;
  putTag(body, "smpl");
  put32(body, 4);
  body += "1234";
  std::string file;
  putTag(file, "RIFF");
  put32(file, static_cast<uint32_t>(body.size()));
  file += body;
  WavData w;
  std::string err;
  REQUIRE(readWav(writeFile("v0981_pieces.wav", file), w, &err));
  CHECK_EQ(w.channels, 2);
  CHECK_EQ(w.sampleRate, 44100);
  REQUIRE(w.samples.size() == 2 && w.samples[0].size() == frames);
  for (uint32_t i : {0u, 1u, 16383u, 16384u, 39999u}) {
    CHECK_EQ(w.samples[0][i], static_cast<int16_t>((i % 2000) * 16 - 16000) / 32768.0f);
    CHECK_EQ(w.samples[1][i], static_cast<int16_t>(-static_cast<int>(i % 1000) * 8) / 32768.0f);
  }
  // Cut short inside the data: the whole frames that are there.
  WavData cut;
  REQUIRE(readWav(writeFile("v0981_cut.wav", file.substr(0, file.size() - 12 - 1001)), cut, &err));
  CHECK_EQ(cut.samples[0].size(), static_cast<size_t>(frames - 251));
  // Not a WAV, and a missing file.
  WavData bad;
  CHECK(!readWav(writeFile("v0981_bad.wav", "RIFX1234WAVE"), bad, &err));
  CHECK(!readWav(std::string(OG_TEST_TMP_DIR) + "/v0981_none.wav", bad, &err));
}

TEST(platform_sound, mic_ring_margin_and_catch_up) {
  platform::MicRing ring;
  ring.allocate(4096);
  ring.restart(128);
  std::vector<float> in(2048), out(128);
  for (size_t i = 0; i < in.size(); ++i) in[i] = static_cast<float>(i + 1);
  // Less than a block and a period of margin: silence.
  ring.write(in.data(), 200);
  ring.read(out.data(), 128);
  CHECK_EQ(out[0], 0.0f);
  // Enough: the samples in order.
  ring.write(in.data() + 200, 100);
  ring.read(out.data(), 128);
  CHECK_EQ(out[0], 1.0f);
  CHECK_EQ(out[127], 128.0f);
  ring.read(out.data(), 128);
  CHECK_EQ(out[0], 129.0f);
  // Far behind (more than four periods waiting): it skips ahead, so the
  // delay stays bounded at a block and a period.
  ring.write(in.data() + 300, 1000);
  ring.read(out.data(), 128);
  CHECK_EQ(out[0], 1300.0f - 256.0f + 1.0f);
  // Run dry: silence until the margin is there again.
  ring.read(out.data(), 128);
  ring.read(out.data(), 128);
  CHECK_EQ(out[0], 0.0f);
}
