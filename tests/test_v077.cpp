// v0.77: spectrogram export (SPEC 11.2) and the Image Synth "db" level curve.
#include <cmath>
#include <string>
#include <vector>

#include "core/dsp_util.h"
#include "core/patch.h"
#include "core/spectrogram.h"
#include "modes/imagesynth.h"
#include "modes/mode_render.h"
#include "test.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;
constexpr double kPi = 3.14159265358979323846;

const ParamLayout& isLayout() { return *modeOps(SynthMode::ImageSynth).layout; }

void setP(std::array<float, kMaxModeParams>& p, const char* key, float v) {
  p[static_cast<size_t>(isLayout().find(key))] = v;
}

std::vector<float> sines(const std::vector<std::pair<double, double>>& fa, double seconds, double from = 0.0) {
  std::vector<float> x(static_cast<size_t>(seconds * kSr), 0.0f);
  for (size_t i = static_cast<size_t>(from * kSr); i < x.size(); ++i) {
    double v = 0.0;
    for (const auto& [f, a] : fa) v += a * std::sin(2.0 * kPi * f * i / kSr);
    x[i] = static_cast<float>(v);
  }
  return x;
}

double rms(const std::vector<float>& x, size_t from, size_t to) {
  double e = 0.0;
  for (size_t i = from; i < to; ++i) e += static_cast<double>(x[i]) * x[i];
  return std::sqrt(e / static_cast<double>(to - from));
}

// Brightness (red) of Image Synth row r (0 = top) of a spectrogram, column c.
float rowBright(const Spectrogram& sp, int rows, int r, int c, int channel = 0) {
  const int g = r * ImageGrid::kRows / rows;
  return sp.image.channel(c, g, channel);
}

ImageSynthPitch pitch64() {
  ImageSynthPitch p;
  p.rows = 64;
  p.lowHz = 100.0f;
  p.highHz = 6400.0f;
  return p;
}

}  // namespace

TEST(spectro, imagesynth_db_curve) {
  initDspTables();  // Image Synth reads the sine table (the engine builds it)
  // One lit row at brightness 1 and 0.5: 45 dB apart with db_range 90; the
  // default curve is still gamma.
  auto params = defaultModeParams(SynthMode::ImageSynth);
  CHECK(params[static_cast<size_t>(isLayout().find("level_curve"))] == 0.0f);
  CHECK(params[static_cast<size_t>(isLayout().find("db_range"))] == 90.0f);
  setP(params, "rows", 0);  // 32
  setP(params, "level_curve", 1);
  setP(params, "stereo", 0);
  setP(params, "threshold", 0.0f);
  auto level = [&](float v) -> double {
    ImageData img;
    img.width = 8;
    img.height = ImageGrid::kRows;
    img.channels = 1;
    img.pixels.assign(static_cast<size_t>(8) * ImageGrid::kRows, 0.0f);
    for (int g = 60; g < 64; ++g)  // one of the 32 rows (4 pixel rows)
      for (int x = 0; x < 8; ++x) img.pixels[static_cast<size_t>(g) * 8 + x] = v;
    ImageGrid grid;
    grid.build(img);
    PatchResources res;
    res.images[0] = &grid;
    AudioData a;
    if (!renderModeNote(SynthMode::ImageSynth, params.data(), res, 60.0, 0.5, kSr, a)) return 0.0;
    return rms(a.samples[0], 4800, 19200);
  };
  const double full = level(1.0f), half = level(0.5f);
  // A row at full brightness plays a sine of amplitude norm (RMS norm / sqrt 2).
  CHECK_NEAR(20.0 * std::log10(full), 20.0 * std::log10(imageSynthRowNorm(32) / std::sqrt(2.0)), 0.3);
  CHECK_NEAR(20.0 * std::log10(full / half), 45.0, 0.3);
}

TEST(spectro, sine_lights_its_row) {
  for (int mapping : {0, 1}) {
    SpectrogramSettings s;
    s.pitch = pitch64();
    s.pitch.mapping = mapping;
    s.pitch.lowNote = 40.0f;
    const int b = 30;  // row from the bottom
    const double f = imageSynthRowFrequency(s.pitch, b);
    const std::vector<float> x = sines({{f, 0.5}}, 1.0);
    Spectrogram sp;
    REQUIRE(analyzeSpectrogram(x.data(), x.data(), x.size(), kSr, s, sp));
    CHECK(sp.image.width == 50 && sp.image.height == ImageGrid::kRows && sp.image.channels == 3);
    const int r = 64 - 1 - b;  // from the top
    const float lit = rowBright(sp, 64, r, 25);
    CHECK_NEAR(lit, 1.0f, 1e-6);
    for (int other = 0; other < 64; ++other) {
      if (std::abs(other - r) <= 1) continue;
      CHECK(rowBright(sp, 64, other, 25) < lit - 20.0f / 90.0f);  // >= 20 dB darker
    }
    CHECK(sp.image.channel(25, r * 2, 0) == sp.image.channel(25, r * 2, 1));  // mono: R = G
    CHECK(sp.image.channel(25, r * 2, 2) == 0.0f);                            // B reserved
    // The amplitude of a sine on its row is measured as such.
    CHECK_NEAR(20.0 * std::log10(sp.peak), 20.0 * std::log10(0.5), 0.5);
  }
}

TEST(spectro, stereo_time_and_columns) {
  SpectrogramSettings s;
  s.pitch = pitch64();
  const double f = imageSynthRowFrequency(s.pitch, 20);
  const std::vector<float> l = sines({{f, 0.3}}, 2.0, 1.0);  // starts at 1 s, left only
  const std::vector<float> r(l.size(), 0.0f);
  Spectrogram sp;
  REQUIRE(analyzeSpectrogram(l.data(), r.data(), l.size(), kSr, s, sp));
  CHECK(sp.cols == 100);
  const int row = 63 - 20;
  CHECK(rowBright(sp, 64, row, 90, 0) > 0.99f);
  CHECK(rowBright(sp, 64, row, 90, 1) == 0.0f);  // right silent
  CHECK(rowBright(sp, 64, row, 10, 0) == 0.0f);  // before the sine
  CHECK_NEAR(sp.seconds, 2.0, 1e-9);
  s.cols = 5000;
  REQUIRE(analyzeSpectrogram(l.data(), r.data(), l.size(), kSr, s, sp));
  CHECK(sp.cols == ImageGrid::kMaxCols);
  s.pitch.rows = 50;
  std::string err;
  CHECK(!analyzeSpectrogram(l.data(), r.data(), l.size(), kSr, s, sp, &err) && !err.empty());
}

TEST(spectro, rows_read_back_exactly) {
  // Every Image Synth row count reads the written rows back unchanged.
  for (int rows : kImageSynthRowCounts) {
    SpectrogramSettings s;
    s.pitch = pitch64();
    s.pitch.rows = rows;
    const std::vector<float> x =
        sines({{imageSynthRowFrequency(s.pitch, rows / 3), 0.4}, {imageSynthRowFrequency(s.pitch, rows / 2), 0.05}}, 0.5);
    Spectrogram sp;
    REQUIRE(analyzeSpectrogram(x.data(), x.data(), x.size(), kSr, s, sp));
    ImageGrid g;
    g.build(sp.image);
    for (int r = 0; r < rows; r += 7) {
      CHECK_NEAR(g.rowValue(ImageGrid::Red, rows, r, 10), rowBright(sp, rows, r, 10), 1e-6);
    }
  }
}

TEST(spectro, round_trip_through_image_synth) {
  initDspTables();
  // Three partials 10 and 20 dB apart -> picture -> Image Synth (db curve,
  // same settings) -> picture again: same rows, same level steps.
  SpectrogramSettings s;
  s.pitch = pitch64();
  const int rowsB[3] = {12, 30, 47};
  std::vector<std::pair<double, double>> fa;
  const double amps[3] = {0.3, 0.3 / std::sqrt(10.0), 0.03};
  for (int i = 0; i < 3; ++i) fa.push_back({imageSynthRowFrequency(s.pitch, rowsB[i]), amps[i]});
  const std::vector<float> x = sines(fa, 1.5);
  Spectrogram sp;
  REQUIRE(analyzeSpectrogram(x.data(), x.data(), x.size(), kSr, s, sp));
  ImageGrid grid;
  grid.build(sp.image);
  auto params = defaultModeParams(SynthMode::ImageSynth);
  setP(params, "rows", 1);  // 64
  setP(params, "low_hz", s.pitch.lowHz);
  setP(params, "high_hz", s.pitch.highHz);
  setP(params, "duration", static_cast<float>(sp.seconds));
  setP(params, "loop", 0);
  setP(params, "level_curve", 1);
  setP(params, "db_range", s.dbRange);
  PatchResources res;
  res.images[0] = &grid;
  AudioData a;
  REQUIRE(renderModeNote(SynthMode::ImageSynth, params.data(), res, 60.0, sp.seconds, kSr, a));
  const std::vector<float>& rl = a.samples[0];
  const std::vector<float>& rr = a.samples.size() > 1 ? a.samples[1] : a.samples[0];
  Spectrogram back;
  REQUIRE(analyzeSpectrogram(rl.data(), rr.data(), rl.size(), kSr, s, back));
  const int c = back.cols / 2;
  for (int i = 0; i < 3; ++i) {
    const int r = 63 - rowsB[i];
    CHECK_NEAR(rowBright(back, 64, r, c), rowBright(sp, 64, r, c), 1.5f / 90.0f);  // within 1.5 dB
  }
  // The loudest row replays at Image Synth's full-brightness level (plus some
  // power of the faint neighbouring rows, which the analysis spread there).
  CHECK_NEAR(20.0 * std::log10(back.peak), 20.0 * std::log10(imageSynthRowNorm(64)), 1.5);
  // Replay gain: peak / norm, the centre pan law (+3 dB) and the -6 dB headroom.
  Spectrogram unit;
  unit.peak = imageSynthRowNorm(64);
  CHECK_NEAR(spectrogramReplayGainDb(unit, 64), 3.0103 + 6.0, 1e-3);
}

TEST(spectro, combine_images) {
  ImageData a, b;
  a.width = 4;
  a.height = b.height = 2;
  a.channels = b.channels = 3;
  b.width = 6;
  a.pixels.assign(4 * 2 * 3, 0.6f);
  b.pixels.assign(6 * 2 * 3, 0.5f);
  ImageData out;
  REQUIRE(combineImages({a, b}, ImageCombine::Add, out));
  CHECK(out.width == 6);
  CHECK(out.channel(1, 1, 0) == 1.0f);   // clamped
  CHECK(out.channel(5, 0, 1) == 0.5f);   // only b there
  REQUIRE(combineImages({a, b}, ImageCombine::Max, out));
  CHECK(out.channel(0, 0, 2) == 0.6f);
  REQUIRE(combineImages({a, b}, ImageCombine::Screen, out));
  CHECK_NEAR(out.channel(0, 0, 0), 0.8f, 1e-6);
  ImageData c = a;
  c.height = 3;
  c.pixels.assign(4 * 3 * 3, 0.0f);
  CHECK(!combineImages({a, c}, ImageCombine::Add, out));
}
