// Image Synth mode, SPEC 6.8 (MetaSynth style): an image is both score and
// spectrum. x = time (left to right), y = frequency (top = high), brightness
// = level of that frequency, colour (RGB images) = R left / G right (B is
// reserved). 32 / 64 / 96 / 128 rows (the image is resampled), up to 1024
// columns. Pitch mapping: continuous (log between low and high), semitones,
// or a scale; the played key transposes the whole image (the base key plays
// it as drawn). Duration in seconds or beats, start / end column, loop,
// amplitude interpolation between columns. Each row is a sine (default) or a
// shared wave table.
//
// Rows are summed with the recurrence sine bank (SineBank), so the cost is
// proportional to the row count.
#include <algorithm>
#include <cmath>

#include "core/dsp_util.h"
#include "core/scales.h"
#include "core/sine_bank.h"
#include "modes/imagesynth.h"
#include "modes/mode.h"

namespace og {
namespace {

constexpr int kMaxRows = 128;
const int kRowCounts[4] = {32, 64, 96, 128};
const char* const kRowNames[4] = {"32", "64", "96", "128"};
const char* const kMappingNames[3] = {"continuous", "semitone", "scale"};
const char* const kStereoNames[2] = {"mono", "rgb"};
const char* const kLevelCurveNames[2] = {"gamma", "db"};
// v0.98.8.6.1 (SPEC 19 #133): how long the picture plays. FIXED: the play
// range lasts DURATION (BEATS); BY WIDTH: DURATION is the whole file's width,
// a crop of the sides plays only what is left (append-only).
const char* const kTimeModeNames[2] = {"fixed", "by_width"};
enum Mapping { Continuous, Semitone, ScaleMap };
enum LevelCurve { GammaCurve, DbCurve };
enum P {
  Image, Rows, MappingP, ScaleP, LowHz, HighHz, LowNote, BaseKey, Duration, Sync, Beats,
  Start, End, Loop, Position, Spread, Gamma, Threshold, Stereo, RowWave,
  LevelCurveP, DbRange,  // v0.77 (appended)
  TimeMode,              // v0.98.8.6.1 (appended)
  kCount
};

const ParamDesc kParams[kCount] = {
    pInt("image", 1.0f, 4.0f, 1.0f),
    pEnum("rows", kRowNames, 4, 1),
    pEnum("mapping", kMappingNames, 3, Continuous),
    pEnum("scale", kScaleNames, kScaleCount, 1, false, scaleFromAlias),
    pFloat("low_hz", 20.0f, 2000.0f, 55.0f, ParamScale::Log),
    pFloat("high_hz", 200.0f, 20000.0f, 7040.0f, ParamScale::Log),
    pInt("low_note", 0.0f, 127.0f, 36.0f),
    pInt("base_key", 0.0f, 127.0f, 60.0f),
    pFloat("duration", 0.1f, 60.0f, 4.0f, ParamScale::Log),
    pBool("sync", 0.0f),
    pFloat("beats", 0.25f, 64.0f, 8.0f),
    pFloat("start", 0.0f, 1.0f, 0.0f),
    pFloat("end", 0.0f, 1.0f, 1.0f),
    pBool("loop", 1.0f),
    pFloat("position", -1.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f, true),
    pFloat("spread", 0.25f, 2.0f, 1.0f, ParamScale::Linear, 1.0f, true),
    pFloat("gamma", 0.5f, 4.0f, 2.0f),
    pFloat("threshold", 0.0f, 0.5f, 0.02f),
    pEnum("stereo", kStereoNames, 2, 1),
    pWaveRef("row_wave"),
    // Brightness -> level (v0.77): gamma (v^gamma) or dB (brightness 1 = 0 dB,
    // 0 = -db_range dB), the inverse of the spectrogram export (SPEC 11.2).
    pEnum("level_curve", kLevelCurveNames, 2, GammaCurve),
    pFloat("db_range", 30.0f, 120.0f, 90.0f),
    // v0.98.8.6.1: FIXED is the default, so patches and cards without the
    // key play as before; the CH screen sets BY WIDTH when Image Synth is chosen.
    labelled(pEnum("time_mode", kTimeModeNames, 2, 0), "TIME"),
};
const ParamLayout kLayout = {kParams, kCount, {Position, Spread, -1, -1, -1, -1, -1, -1, -1}};

struct State {
  SineBank bank;
  // Wave-table rows (row_wave != 0): phases and amplitude ramps in work memory.
  uint32_t* wph;
  uint32_t* winc;
  float *waL, *wdL, *waR, *wdR;
  int wcount;
  int wlevel;
  const MipWave* wave;
  float* baseFreq;  // kMaxRows: row frequencies before transposition (cached)
  float freqKey[7]; // parameter snapshot of the cache
  double pos;     // progress through the play range at the period start (unwrapped)
  bool stereo;
  bool fresh;
  bool useWave;
};

size_t workFloats(double) { return SineBank::floatsFor(kMaxRows) + 7 * kMaxRows; }

void noteOn(ModeVoiceState& ms, const ModeContext& ctx) {
  State& s = ms.as<State>();
  if (ctx.legato) return;
  s = State{};
  s.bank.attach(ms.work, kMaxRows);
  s.bank.resetPeriod();
  float* extra = ms.work + SineBank::floatsFor(kMaxRows);
  s.wph = reinterpret_cast<uint32_t*>(extra);
  s.winc = s.wph + kMaxRows;
  s.waL = extra + 2 * kMaxRows;
  s.wdL = s.waL + kMaxRows;
  s.waR = s.wdL + kMaxRows;
  s.wdR = s.waR + kMaxRows;
  s.baseFreq = s.wdR + kMaxRows;
  for (float& k : s.freqKey) k = NAN;
  uint32_t rng = ctx.seed ? ctx.seed : 1u;
  for (int k = 0; k < kMaxRows; ++k) {
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    s.bank.setPhase(k, rng);  // random phases: no peak when many rows start together
    s.wph[k] = rng * 2654435761u;
    s.waL[k] = s.waR[k] = s.wdL[k] = s.wdR[k] = 0.0f;
  }
  s.fresh = true;
}

// Frequency (Hz, before transposition) of row b counted from the bottom.
double rowFreq(const float* p, int b, int rows) {
  ImageSynthPitch ip;
  ip.rows = rows;
  ip.mapping = static_cast<int>(p[MappingP]);
  ip.scale = static_cast<int>(p[ScaleP]);
  ip.lowHz = p[LowHz];
  ip.highHz = p[HighHz];
  ip.lowNote = p[LowNote];
  ip.spread = p[Spread];
  return imageSynthRowFrequency(ip, b);
}

void control(ModeVoiceState& ms, const ModeContext& ctx) {
  State& s = ms.as<State>();
  const float* p = ctx.params;
  const ImageGrid* grid = ctx.res ? ctx.res->image(static_cast<int>(p[Image])) : nullptr;
  const int rows = kRowCounts[std::clamp(static_cast<int>(p[Rows]), 0, 3)];
  s.wave = ctx.res ? ctx.res->wave(static_cast<int>(p[RowWave])) : nullptr;
  s.useWave = s.wave != nullptr;
  s.stereo = grid && grid->color() && p[Stereo] >= 0.5f;

  // Time: the play range lasts `duration` seconds (or `beats` at the tempo).
  // v0.98.8.6.1 TIME BY WIDTH: times the share of the file's width the
  // picture keeps (a crop of the sides plays shorter); with SYNC the beats
  // so made are rounded to a sixteenth note (at least one).
  const bool sync = p[Sync] >= 0.5f;
  double beats = p[Beats], seconds = p[Duration];
  if (grid && p[TimeMode] >= 0.5f) {
    const double share = std::clamp(static_cast<double>(grid->widthShare()), 0.01, 1.0);
    if (sync)
      beats = std::max(0.25, std::round(beats * share * 4.0) / 4.0);
    else
      seconds *= share;
  }
  const double durSamples = std::max(1.0, (sync ? beats * 60.0 / ctx.tempo : seconds) * ctx.sampleRate);
  if (!s.fresh) s.pos += ctx.period / durSamples;
  double u = s.pos + ctx.period / durSamples + p[Position];
  bool silent = !grid;
  if (p[Loop] >= 0.5f) {
    u -= std::floor(u);
  } else if (u >= 1.0 || u < 0.0) {
    silent = true;
  }
  const double transpose = std::exp2((ctx.pitch - p[BaseKey]) / 12.0);
  {
    const float key[7] = {static_cast<float>(rows), p[MappingP], p[ScaleP], p[LowHz], p[HighHz], p[LowNote], p[Spread]};
    bool same = true;
    for (int i = 0; i < 7; ++i) same = same && key[i] == s.freqKey[i];
    if (!same) {
      for (int r = 0; r < rows; ++r) s.baseFreq[r] = static_cast<float>(rowFreq(p, rows - 1 - r, rows));
      for (int i = 0; i < 7; ++i) s.freqKey[i] = key[i];
    }
  }
  const float gamma = p[Gamma];
  const double nyq = ctx.sampleRate * 0.48;
  // 1.4 / sqrt(rows): a column with every row at full brightness has an RMS
  // of about 1 (random phases); real pictures are much sparser.
  const float norm = imageSynthRowNorm(rows);
  const float thr = p[Threshold];
  const bool db = static_cast<int>(p[LevelCurveP]) == DbCurve;
  const float dbScale = p[DbRange] * (std::log2(10.0f) / 20.0f);  // dB -> log2 of the amplitude
  float col = 0.0f;
  int c0 = 0, c1 = 0;
  if (grid) {
    const float a = clampf(p[Start], 0.0f, 1.0f), b = clampf(p[End], 0.0f, 1.0f);
    col = (a + (b - a) * static_cast<float>(u)) * static_cast<float>(grid->cols() - 1);
    c0 = std::clamp(static_cast<int>(col), 0, grid->cols() - 1);
    c1 = std::min(c0 + 1, grid->cols() - 1);
  }
  const float cf = col - static_cast<float>(c0);
  auto level = [&](int plane, int r) {
    const float v0 = grid->rowValue(plane, rows, r, c0);
    const float v1 = grid->rowValue(plane, rows, r, c1);
    const float v = v0 + (v1 - v0) * cf;  // interpolation between columns
    if (v <= thr) return 0.0f;
    if (db) return std::exp2(dbScale * (v - 1.0f)) * norm;
    if (gamma == 2.0f) return v * v * norm;
    if (gamma == 1.0f) return v * norm;
    return std::pow(v, gamma) * norm;
  };
  int maxLevel = 0;
  for (int r = 0; r < rows; ++r) {
    const double f = s.baseFreq[r] * transpose;
    float aL = 0.0f, aR = 0.0f;
    if (!silent && f < nyq) {
      if (s.stereo) {
        aL = level(ImageGrid::Red, r);
        aR = level(ImageGrid::Green, r);
      } else {
        aL = aR = level(ImageGrid::Luma, r);
      }
    }
    const uint32_t inc = f < nyq ? static_cast<uint32_t>(f / ctx.sampleRate * 4294967296.0) : 0u;
    if (s.useWave) {
      // Wave-table rows: plain phase accumulators (render() advances them).
      s.winc[r] = inc;
      if (s.fresh) {
        s.waL[r] = aL;
        s.waR[r] = aR;
        s.wdL[r] = s.wdR[r] = 0.0f;
      } else {
        s.wdL[r] = (aL - s.waL[r]) / static_cast<float>(ctx.period);
        s.wdR[r] = (aR - s.waR[r]) / static_cast<float>(ctx.period);
      }
      maxLevel = std::max(maxLevel, MipWave::levelFor(static_cast<double>(inc) / 4294967296.0));
    } else {
      s.bank.update(r, inc, aL, aR, ctx.period, s.fresh);
    }
  }
  s.wcount = rows;
  s.wlevel = maxLevel;
  if (!s.useWave) {
    for (int r = rows; r < s.bank.count(); ++r) s.bank.update(r, 0u, 0.0f, 0.0f, ctx.period, s.fresh);
    s.bank.setCount(std::max(rows, s.bank.count()));
    s.bank.endUpdate(ctx.period);
  }
  s.fresh = false;
}

bool render(ModeVoiceState& ms, const PatchResources&, float* l, float* r, int n) {
  State& s = ms.as<State>();
  std::fill(l, l + n, 0.0f);
  if (s.stereo) std::fill(r, r + n, 0.0f);
  if (!s.useWave) {
    s.bank.render(l, s.stereo ? r : nullptr, n);
    return s.stereo;
  }
  // Wave-table rows (one mip level for all rows: the highest row's).
  constexpr double kToCycles = 1.0 / 4294967296.0;
  for (int k = 0; k < s.wcount; ++k) {
    uint32_t ph = s.wph[k];
    const uint32_t inc = s.winc[k];
    float aL = s.waL[k], aR = s.waR[k];
    if (aL == 0.0f && aR == 0.0f && s.wdL[k] == 0.0f && s.wdR[k] == 0.0f) {
      s.wph[k] = ph + inc * static_cast<uint32_t>(n);
      continue;
    }
    for (int i = 0; i < n; ++i) {
      const float v = s.wave->read(s.wlevel, ph * kToCycles);
      l[i] += v * aL;
      if (s.stereo) r[i] += v * aR;
      ph += inc;
      aL += s.wdL[k];
      aR += s.wdR[k];
    }
    s.wph[k] = ph;
    s.waL[k] = aL;
    s.waR[k] = aR;
  }
  return s.stereo;
}

// CPU cost (og_bench --calibrate on the CardputerZero, governor performance (1000 MHz), v0.98.2):
// per row (sine bank), with the factory photo (1024 x 683, colour: stereo
// rows). The photo costs 1355 ns a voice before the rows where a 256-column
// grey test image costs 280: the grid is read across its rows, column by
// column, and a wide picture leaves the cache (the estimate takes a photo
// of that size, the resources being unknown to it). GAMMA other than 1 / 2
// adds a pow() per row (+6.6 ns), the dB curve an exp2() (+4.2 ns).
// Wave-table rows read a table per row and sample (estimated x2).
float cpuCost(const float* p, const PatchResources*) {
  const float rows = static_cast<float>(kRowCounts[std::clamp(static_cast<int>(p[Rows]), 0, 3)]);
  const bool db = static_cast<int>(p[LevelCurveP]) == DbCurve;
  const float level = db ? 4.2f : (p[Gamma] == 1.0f || p[Gamma] == 2.0f) ? 0.0f : 6.6f;
  return 1355.0f + rows * ((p[RowWave] >= 1.0f ? 56.3f : 28.1f) + level);
}

bool stereoOut(const float* p, const PatchResources*) { return p[Stereo] >= 0.5f; }

// v0.90: the column being played for the screen (0..1 of the picture).
void display(const ModeVoiceState& ms, const float* p, const PatchResources&, ModeDisplay& out) {
  const State& s = ms.as<State>();
  double u = s.pos + p[Position];
  if (p[Loop] >= 0.5f) u -= std::floor(u);
  if (u < 0.0 || u > 1.0) return;
  out.pos = static_cast<float>(p[Start] + u * (p[End] - p[Start]));
}

}  // namespace

double imageSynthRowFrequency(const ImageSynthPitch& p, int b) {
  const float spread = p.spread;
  switch (p.mapping) {
    case Semitone: return 440.0 * std::exp2((p.lowNote + b * spread - 69.0) / 12.0);
    case ScaleMap: {
      const double st = scaleDegreeOffset(p.scale, b) * spread;
      return 440.0 * std::exp2((p.lowNote + st - 69.0) / 12.0);
    }
    default: {
      const double lo = std::log2(static_cast<double>(p.lowHz));
      const double hi = std::log2(std::max(static_cast<double>(p.highHz), static_cast<double>(p.lowHz) * 1.01));
      const double centre = 0.5 * (lo + hi);
      const double l = lo + (hi - lo) * b / std::max(1, p.rows - 1);
      return std::exp2(centre + (l - centre) * spread);
    }
  }
}

extern const ModeOps kImageSynthModeOps = {
    "imagesynth", &kLayout, cpuCost, true, workFloats, noteOn, control, render, stereoOut, display,
};

}  // namespace og
