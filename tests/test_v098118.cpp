// v0.98.11.8 (SPEC 19 #148): loudness. The fixed trim per mode, the factory
// patches keeping their loudness, the preview at kPreviewGainDb, AUTO's level
// for a tape set and the new output volume defaults.
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "config.h"
#include "core/dsp_util.h"
#include "core/engine.h"
#include "core/patch.h"
#include "core/types.h"
#include "file_util.h"
#include "patch_json.h"
#include "settings.h"
#include "tapeset.h"
#include "test.h"
#include "wav.h"

using namespace og;

namespace {

namespace fs = std::filesystem;
constexpr double kSr = 48000.0;

fs::path freshDir(const char* name) {
  const fs::path d = fs::path(OG_TEST_TMP_BASE) / name;
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d / "Tapes");
  return d;
}

// A tone of `amp` (peak) for `sec` seconds with 0.1 s of silence before it.
std::vector<float> tone(float amp, double hz, double sec) {
  std::vector<float> x(static_cast<size_t>((sec + 0.1) * kSr), 0.0f);
  for (size_t i = static_cast<size_t>(0.1 * kSr); i < x.size(); ++i)
    x[i] = amp * static_cast<float>(std::sin(6.283185307 * hz * static_cast<double>(i) / kSr));
  return x;
}

}  // namespace

TEST(loudness, mode_trims_are_the_table) {
  initDspTables();
  const float want[] = {0, 0, 0, 0, 9.5f, 6, 5.5f, 8, 8.5f, 0, 2, 9, -4, 11};
  REQUIRE(sizeof(want) / sizeof(want[0]) == static_cast<size_t>(kSynthModeCount));
  for (int m = 0; m < kSynthModeCount; ++m) {
    CHECK_NEAR(kModeTrimDb[m], want[m], 1e-6);
    CHECK_NEAR(gainToDb(modeTrimGain(m)), want[m], 1e-3);
  }
  CHECK_NEAR(modeTrimGain(-1), 1.0, 0.0);
  CHECK_NEAR(modeTrimGain(99), 1.0, 0.0);
}

TEST(loudness, factory_patches_keep_their_level) {
  // gain_db + the mode's trim of every sounding channel = the gain_db of
  // v0.98.11.7 (so the factory patches sound as loud as before).
  struct Old {
    const char* file;
    float gainDb;
  };
  const Old olds[] = {
      {"01_VA_Warm_Pad", 3},         {"02_VA_Acid_Bass", -3.5f},    {"03_FM_Electric_Piano", 5.5f},
      {"04_FM_Glass_Bells", 2},      {"05_Wavetable_Motion_Pad", -1.5f}, {"06_Additive_Morph_Organ", -4},
      {"07_Granular_Voice_Cloud", 12}, {"08_Sampler_Soft_Keys", 12}, {"09_Tape_Flute", -1.5f},
      {"10_ImageSynth_Ruins", 7.5f}, {"11_ImageFilter_Rhythm_Pad", 0.5f}, {"12_Vector_Tilt_Pad", -4},
      {"13_Vector_Path_Bells", -1},  {"14_West_Tilt_Metal", 8},     {"15_West_Wood_Pong", 6.5f},
      {"16_Modal_Tilt_Bell", 11},    {"17_Modal_Glass_Bow", 9},     {"18_Vocoder_Robot_Choir", 4.5f},
      {"19_Vocoder_Mic_Talk", 6},
  };
  for (const Old& o : olds) {
    std::string text;
    REQUIRE(readTextFile(std::string(OG_SOURCE_DIR) + "/tests/fixtures/factory_v0.98/" + o.file + ".json", text));
    Patch p;
    REQUIRE(patchFromJson(text, p).ok);
    int sounding = 0;
    for (const ChannelPatch& c : p.channels) {
      if (!c.enabled || c.level <= 0.0f) continue;
      ++sounding;
      CHECK_NEAR(p.gainDb + kModeTrimDb[static_cast<int>(c.mode)], o.gainDb, 1e-4);
    }
    CHECK(sounding >= 1);
  }
}

TEST(loudness, preview_at_its_gain) {
  Engine e;
  e.prepare(kSr, 128);
  Patch p = makeInitPatch();
  e.setPatch(p);
  std::vector<float> clip(4800, 0.5f);
  PreviewClip c;
  c.left = clip.data();
  c.frames = static_cast<int64_t>(clip.size());
  c.id = 3;
  std::vector<float> l(128), r(128);
  e.process(l.data(), r.data(), 128);
  CHECK(e.setPreview(c));
  for (int i = 0; i < 4; ++i) e.process(l.data(), r.data(), 128);
  CHECK_NEAR(gainToDb(l[64] / 0.5f), config::kPreviewGainDb, 0.05);
  CHECK_NEAR(gainToDb(r[64] / 0.5f), config::kPreviewGainDb, 0.05);
}

TEST(loudness, tape_level_gain_rules) {
  // Loud: cut down to the target, whatever the peak.
  CHECK_NEAR(tapeLevelGain(-6.0f, -0.1f), -4.0, 1e-6);
  CHECK_NEAR(tapeLevelGain(-1.0f, 0.0f), -9.0, 1e-6);
  CHECK_NEAR(tapeLevelGain(5.0f, 0.0f), kTapeLevelMaxCutDb, 1e-6);  // at most -12 (a float file over full scale)
  // Quiet: raised only while the peak stays at or below -3 dBFS.
  CHECK_NEAR(tapeLevelGain(-14.0f, -12.0f), 4.0, 1e-6);
  CHECK_NEAR(tapeLevelGain(-14.0f, -5.0f), 2.0, 1e-6);
  CHECK_NEAR(tapeLevelGain(-14.0f, -0.5f), 0.0, 1e-6);
  CHECK_NEAR(tapeLevelGain(-25.0f, -20.0f), kTapeLevelMaxRaiseDb, 1e-6);  // at most +6
  // Rounded to 0.5 dB, under 1 dB left alone; silence: nothing.
  CHECK_NEAR(tapeLevelGain(-10.6f, -6.0f), 0.0, 1e-6);
  CHECK_NEAR(tapeLevelGain(-8.7f, -1.0f), -1.5, 1e-6);
  CHECK_NEAR(tapeLevelGain(-240.0f, -240.0f), 0.0, 1e-6);
}

TEST(loudness, tape_level_of_a_file_skips_silence) {
  // A sine of peak 0.5 (RMS -9.03 dBFS) after 0.1 s of silence and before 1 s
  // of silence: the silence does not count.
  std::vector<float> x = tone(0.5f, 440.0, 1.0);
  x.resize(x.size() + static_cast<size_t>(kSr), 0.0f);
  float lv = 0.0f, pk = 0.0f;
  REQUIRE(measureTapeSamples({x}, static_cast<int>(kSr), lv, pk));
  CHECK_NEAR(lv, -9.03, 0.15);
  CHECK_NEAR(pk, -6.02, 0.05);
  std::vector<float> silent(48000, 0.0f);
  CHECK(!measureTapeSamples({silent}, static_cast<int>(kSr), lv, pk));
  // A tape that swells: quiet (peak 0.1) for its first 2 s, loud (0.9) after.
  // The level is that of the first 2 s; the peak is the loud end's.
  std::vector<float> swell = tone(0.1f, 440.0, 1.9);
  const std::vector<float> loud = tone(0.9f, 440.0, 1.5);
  swell.insert(swell.end(), loud.begin() + static_cast<long>(0.1 * kSr), loud.end());
  REQUIRE(measureTapeSamples({swell}, static_cast<int>(kSr), lv, pk));
  CHECK_NEAR(lv, -23.0, 0.3);
  CHECK_NEAR(pk, -0.92, 0.05);
  CHECK_NEAR(tapeLevelGain(lv, pk), 0.0, 1e-6);  // not cut for its end, not raised (peak)
}

TEST(loudness, auto_level_is_one_gain_for_the_set) {
  const fs::path d = freshDir("auto_level");
  // A quiet set: RMS -23 / -21 / -19 dBFS, the loudest peak -16 dBFS.
  std::vector<TapeEntry> tapes;
  const float amps[] = {0.1f, 0.126f, 0.158f};
  const int roots[] = {48, 60, 72};
  for (int i = 0; i < 3; ++i) {
    const std::string rel = "Tapes/q_" + std::to_string(roots[i]) + ".wav";
    REQUIRE(writeWavMono((d / rel).string(), tone(amps[i], 220.0 * (i + 1), 1.0), 48000, WavFormat::Float32));
    TapeEntry t;
    t.source = rel;
    t.root = roots[i];
    tapes.push_back(t);
  }
  TapeLevel lv = autoTapeLevel(d.string(), tapes);
  CHECK_EQ(lv.measured, 3);
  CHECK_NEAR(lv.levelDb, -21.0, 0.2);   // the median
  CHECK_NEAR(lv.peakDb, -16.0, 0.1);    // the loudest
  CHECK_NEAR(lv.gainDb, 6.0, 1e-6);     // +11 wanted, at most +6 (the peak would allow +13)
  // A loud set with peaks at full scale: only cut.
  std::vector<TapeEntry> loud;
  for (int i = 0; i < 2; ++i) {
    const std::string rel = "Tapes/l_" + std::to_string(i) + ".wav";
    REQUIRE(writeWavMono((d / rel).string(), tone(0.99f, 330.0, 1.0), 48000, WavFormat::Float32));
    TapeEntry t;
    t.source = rel;
    t.root = 60 + 12 * i;
    loud.push_back(t);
  }
  lv = autoTapeLevel(d.string(), loud);
  CHECK_NEAR(lv.levelDb, -3.1, 0.2);
  CHECK_NEAR(lv.gainDb, -7.0, 1e-6);
  // Files that cannot be read: nothing measured, no gain.
  std::vector<TapeEntry> missing(1);
  missing[0].source = "Tapes/none.wav";
  lv = autoTapeLevel(d.string(), missing);
  CHECK_EQ(lv.measured, 0);
  CHECK_NEAR(lv.gainDb, 0.0, 0.0);
}

TEST(loudness, output_volume_defaults) {
  Settings s;
  CHECK_EQ(s.device.volumeSpeaker, -6);
  CHECK_EQ(s.device.volumeHeadphones, -13);
}
