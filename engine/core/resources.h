// Engine-side data for samples, images and multi-frame wave tables
// (SPEC 6.3, 6.5-6.7, 8.1). Built off the audio thread (in preparePatch());
// the audio thread only reads them.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "core/wavetable.h"

namespace og {

// Decoded audio as loaded from a file (any rate, 1 or 2 channels).
struct AudioData {
  int channels = 0;
  double sampleRate = 0.0;
  std::vector<std::vector<float>> samples;  // [channel][frame]
  size_t frames() const { return samples.empty() ? 0 : samples[0].size(); }
};

// Decoded image (row-major, top row first). Pixels are 0..1.
struct ImageData {
  int width = 0;
  int height = 0;
  int channels = 0;           // 1 (gray) or 3 (RGB)
  std::vector<float> pixels;  // width * height * channels
  // v0.98.3.1: the file's own size (a large photo is shrunk as it is read;
  // 0 = the same as width / height).
  int fileWidth = 0;
  int fileHeight = 0;
  // Brightness (Rec. 601 luma for RGB).
  float luma(int x, int y) const;
  float channel(int x, int y, int c) const;
};

// Sample slots of a patch (SPEC 6.6, 6.7; v0.98.8.6: 48, room for a tape set
// of 35 notes and more, SPEC 19 #132).
inline constexpr int kNumSampleSlots = 48;

// High-quality windowed-sinc resampling (off the audio thread only).
std::vector<float> resample(const std::vector<float>& in, double inRate, double outRate,
                            const std::atomic<bool>* cancel = nullptr);
// v0.98.8.5.1: `inSize` samples from `in` (EDIT's PITCH reads S..E of the sound, no copy).
std::vector<float> resample(const float* in, size_t inSize, double inRate, double outRate,
                            const std::atomic<bool>* cancel = nullptr);

// A sample ready for playback at the engine rate, with mip levels for
// pitching up: level k is low-passed and decimated by 2^k. Every level has
// kGuard zero samples before and after the data, so cubic interpolation can
// read +-2 samples beyond the ends without checks.
//
// v0.98.8.6 (SPEC 19 #132): every level is kept as 16-bit integers with a
// scale (value = data * scale; 1 / 32768 when the level peaks within full
// scale, so a 16-bit file at the engine rate is kept exactly), and the
// levels above 0 are made only when needed: build() makes the ones the patch
// can reach (prepare decides, sampleLevelsFor()), and a reader that needs a
// missing one reads the highest made one below it and asks for it (ask());
// the app builds what was asked for off the audio thread (buildAsked()).
// A made level never changes or moves while the object lives, so the audio
// thread can read it while another level is being made.
class SampleData {
 public:
  static constexpr int kLevels = 4;
  static constexpr int kGuard = 4;

  SampleData() = default;
  SampleData(const SampleData&) = delete;
  SampleData& operator=(const SampleData&) = delete;

  // Converts to `engineRate`, keeps up to 2 channels, makes levels
  // 0 .. levels - 1 now (1..kLevels). Allocates.
  void build(const AudioData& in, double engineRate, int levels = kLevels,
             const std::atomic<bool>* cancel = nullptr);

  int channels() const { return channels_; }
  // Frames of level 0 (the engine-rate sample).
  int64_t frames() const { return frames0_; }
  // Levels made so far (1..kLevels; 0 for an empty sample). One acquire load:
  // levels below it can be read.
  int levels() const { return made_.load(std::memory_order_acquire); }
  // The following take a level below levels().
  int64_t frames(int level) const { return lv_[static_cast<size_t>(level)]->frames; }
  const int16_t* data(int level, int ch) const {
    return lv_[static_cast<size_t>(level)]->ch[static_cast<size_t>(ch)].data() + kGuard;
  }
  float scale(int level) const { return lv_[static_cast<size_t>(level)]->scale; }
  float at(int ch, int64_t i) const { return static_cast<float>(data(0, ch)[i]) * scale(0); }  // level 0

  // Audio thread (no allocation, no lock): asks for level `level` (one
  // compare-exchange; nothing when it was asked for before).
  void ask(int level) const {
    int a = asked_.load(std::memory_order_relaxed);
    while (a < level + 1 && !asked_.compare_exchange_weak(a, level + 1, std::memory_order_relaxed)) {
    }
  }
  // The level to read for `want` within the levels made (asks for the
  // missing one). Audio thread.
  int use(int want) const {
    const int m = levels();
    if (want < m) return want;
    ask(want);
    return m - 1;
  }
  // Off the audio thread (allocates; safe while the audio thread reads):
  // makes the levels up to `count` / the ones asked for. True if any was made.
  bool ensureLevels(int count, const std::atomic<bool>* cancel = nullptr) const;
  bool missingAsked() const { return asked_.load(std::memory_order_relaxed) > levels(); }
  bool buildAsked() const { return ensureLevels(asked_.load(std::memory_order_relaxed)); }
  // Bytes held by the levels made.
  size_t bytes() const;

  // v0.98.2.1: every page read once (touchPages).
  void touch() const;
  template <typename F>
  void eachBuffer(F&& f) const {  // v0.98.2.1; f(pointer, bytes)
    const int m = levels();
    for (int l = 0; l < m; ++l)
      for (int c = 0; c < channels_; ++c) {
        const std::vector<int16_t>& v = lv_[static_cast<size_t>(l)]->ch[static_cast<size_t>(c)];
        f(static_cast<const void*>(v.data()), v.size() * sizeof(int16_t));
      }
  }
  // v0.99.5 (pinning): this object and its levels' own objects (not their
  // samples: eachBuffer), which the audio thread reads too. f(pointer, bytes)
  template <typename F>
  void eachHeader(F&& f) const {
    f(static_cast<const void*>(this), sizeof(*this));
    const int m = levels();
    for (int l = 0; l < m; ++l) f(static_cast<const void*>(lv_[static_cast<size_t>(l)].get()), sizeof(Level));
  }
  bool empty() const { return channels_ == 0; }

 private:
  struct Level {
    std::array<std::vector<int16_t>, 2> ch;  // kGuard zeros, frames, kGuard zeros
    int64_t frames = 0;
    float scale = 1.0f / 32768.0f;
  };
  // Quantizes `chans` (frames each) into a new level.
  void store(int level, const std::vector<std::vector<float>>& chans) const;
  int channels_ = 0;
  int64_t frames0_ = 0;
  mutable std::array<std::unique_ptr<Level>, kLevels> lv_;  // set once each, before made_ grows
  mutable std::atomic<int> made_{0};
  mutable std::atomic<int> asked_{0};  // highest level asked for + 1
  mutable std::mutex build_;           // builders only (never the audio thread)
};

// v0.98.8.6: the levels made, read once per block by the audio thread's
// readers (the pointers then come from the stack, not through the levels).
// A level not made has frames -1 (every read of it is out of range).
struct SampleLevels {
  int count = 0;
  bool stereo = false;
  std::array<std::array<const int16_t*, 2>, SampleData::kLevels> data{};
  std::array<int64_t, SampleData::kLevels> frames{-1, -1, -1, -1};
  std::array<float, SampleData::kLevels> scale{};
  SampleLevels() = default;
  explicit SampleLevels(const SampleData& d) {
    count = d.levels();
    stereo = d.channels() > 1;
    for (int l = 0; l < count; ++l) {
      const size_t k = static_cast<size_t>(l);
      data[k][0] = d.data(l, 0);
      data[k][1] = stereo ? d.data(l, 1) : data[k][0];
      frames[k] = d.frames(l);
      scale[k] = d.scale(l);
    }
  }
};

// 4-point Hermite interpolation; p points at x[0], frac in [0,1).
inline float hermite(const float* p, float frac) {
  const float xm1 = p[-1], x0 = p[0], x1 = p[1], x2 = p[2];
  const float c1 = 0.5f * (x1 - xm1);
  const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
  const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
  return ((c3 * frac + c2) * frac + c1) * frac + x0;
}
// v0.98.8.6: the same on 16-bit data, times `scale`. With a power-of-two
// scale the result is bit for bit hermite() of the scaled values.
inline float hermite(const int16_t* p, float frac, float scale) {
  const float xm1 = p[-1], x0 = p[0], x1 = p[1], x2 = p[2];
  const float c1 = 0.5f * (x1 - xm1);
  const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
  const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
  return (((c3 * frac + c2) * frac + c1) * frac + x0) * scale;
}

// Mip level of a sample for a playback rate (1 = original pitch).
inline int sampleLevelFor(double rate) {
  int l = 0;
  double r = rate < 0.0 ? -rate : rate;
  while (r > 1.5 && l < SampleData::kLevels - 1) {
    r *= 0.5;
    ++l;
  }
  return l;
}

// Multi-frame wave table (SPEC 6.3): up to 64 frames of kWaveSize samples,
// each with per-octave band-limited mip levels. Level L keeps harmonics
// <= 1024 >> L and is stored with levelSize(L) samples (+1 guard sample).
class WavetableData {
 public:
  static constexpr int kMaxFrames = 64;

  // `frames`: count * kWaveSize samples. Allocates.
  void build(const float* frames, int count);

  int frameCount() const { return count_; }
  static int levelSize(int level) {
    const int n = 4096 >> level;
    return n > kWaveSize ? kWaveSize : (n < 64 ? 64 : n);
  }
  void touch() const { touchPages(data_.data(), data_.size()); }  // v0.98.2.1
  template <typename F>
  void eachBuffer(F&& f) const { f(data_.data(), data_.size()); }  // v0.98.2.1
  const float* frame(int level, int f) const {
    return data_.data() + offset_[static_cast<size_t>(level)] +
           static_cast<size_t>(f) * static_cast<size_t>(levelSize(level) + 1);
  }
  bool empty() const { return count_ == 0; }

 private:
  int count_ = 0;
  std::array<size_t, kWaveLevels> offset_{};
  std::vector<float> data_;
};

// An image prepared for Image Synth / Image Filter (SPEC 6.8, 6.9): resampled
// to kRows rows (area average / linear) and at most kMaxCols columns, with
// four planes: brightness (luma), red, green and (v0.76, for the develop
// step) blue. Values 0..1.
class ImageGrid {
 public:
  static constexpr int kRows = 128;
  static constexpr int kMaxCols = 1024;
  enum Plane { Luma = 0, Red = 1, Green = 2, Blue = 3 };
  static constexpr int kPlanes = 4;

  void build(const ImageData& img);  // allocates
  // v0.99.4 (Web PAINT): columns c0 .. c1 - 1 made again from `img`, which has
  // the size of the image the grid was built from (only some pixels
  // changed). The result is the same as build(img), bit for bit.
  void rebuildColumns(const ImageData& img, int c0, int c1);
  // From red / green / blue planes ([row][col], kRows x cols each), e.g. a
  // developed image; the brightness plane uses the same weights as
  // ImageData::luma(). Allocates only when the size grows.
  void buildFromRgb(int cols, bool color, const float* red, const float* green, const float* blue);
  // The brightness plane as a grey image (cols x kRows), e.g. for wave
  // tables made from a developed image slot ("image:N", v0.76).
  ImageData toImage() const;
  int cols() const { return cols_; }
  void touch() const { touchPages(data_.data(), data_.size()); }  // v0.98.2.1
  template <typename F>
  void eachBuffer(F&& f) const { f(data_.data(), data_.size()); }  // v0.98.2.1
  bool color() const { return color_; }
  bool empty() const { return cols_ == 0; }
  // v0.98.8.6.1 (SPEC 19 #133): the picture's width / height as it looks
  // (the file's, times what a crop keeps; 0 = not known), and the share of
  // the file's width it shows (1 = all; a crop of the sides makes it less).
  // The grid itself is always kRows rows: these say what it stands for. The
  // screens draw at `aspect`; Image Synth's TIME BY WIDTH plays `widthShare`
  // of DURATION.
  float aspect() const { return aspect_; }
  float widthShare() const { return widthShare_; }
  void setShape(float aspect, float widthShare) {
    aspect_ = aspect;
    widthShare_ = widthShare;
  }
  float at(int plane, int row, int col) const {
    return data_[(static_cast<size_t>(plane) * kRows + row) * cols_ + col];
  }
  // Row r (0 = top) of an image seen with `rows` rows (rows <= kRows): the
  // average of the grid rows it covers.
  float rowValue(int plane, int rows, int r, int col) const;

 private:
  int cols_ = 0;
  bool color_ = false;
  float aspect_ = 0.0f;      // v0.98.8.6.1
  float widthShare_ = 1.0f;  // v0.98.8.6.1
  std::vector<float> data_;  // [plane][row][col]
  void fillColumns(const ImageData& img, int c0, int c1);
};

// Image -> wave table frames (SPEC 6.3): `rows` rows taken at equal spacing
// from top to bottom, each row's brightness resampled to one cycle.
enum class TableNormalize : uint8_t {
  Off = 0,
  Row = 1,     // every frame peaks at 1
  Global = 2,  // the loudest frame peaks at 1
};
inline constexpr int kTableNormalizeCount = 3;
constexpr bool isValidTableNormalize(int v) { return v >= 0 && v < kTableNormalizeCount; }

std::vector<float> tableFromImage(const ImageData& img, int rows, bool dcRemove, TableNormalize norm);
// WAV-style table: consecutive kWaveSize-sample frames (up to 64), mono mix.
std::vector<float> tableFromAudio(const AudioData& a, TableNormalize norm);
// Built-in tables ("builtin:<name>"): basic, pwm, harmonics, formant.
bool builtinTable(const std::string& name, std::vector<float>& frames);
// Built-in samples ("builtin:<name>"): sine, pluck, noise (synthesized; for
// tests and examples without files).
bool builtinSample(const std::string& name, AudioData& out);

}  // namespace og
