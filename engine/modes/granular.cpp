// Granular mode, SPEC 6.5. Source: a sample slot or the live input (the
// last few seconds of the microphone). Position + jitter, grain size
// 5..500 ms, density 1..200 grains/s, pitch (semitones, key tracking or
// fixed) + jitter, pan spread, window (Hann / Tukey / triangle), reverse
// probability, freeze. At most 32 grains per voice and 256 in total; new
// grains beyond that are dropped.
#include <algorithm>
#include <cmath>

#include "core/dsp_util.h"
#include "modes/mode.h"

namespace og {
namespace {

const char* const kSourceNames[2] = {"sample", "live"};
const char* const kWindowNames[3] = {"hann", "tukey", "triangle"};
enum Window { Hann, Tukey, Triangle };
enum P {
  Source, Sample, Position, Speed, Jitter, SizeMs, Density, Pitch, PitchJitter, KeyTrack, Spread,
  WindowShape, ReverseProb, Freeze, kCount
};

const ParamDesc kParams[kCount] = {
    pEnum("source", kSourceNames, 2, 0),
    pInt("sample", 1.0f, static_cast<float>(kNumSampleSlots), 1.0f),  // v0.98.8.6: 1..48
    pFloat("position", 0.0f, 1.0f, 0.3f, ParamScale::Linear, 1.0f, true),
    // v0.99.11: playhead speed (-2x..+2x, default 1x). Independent of grain pitch.
    labelled(pFloat("speed", -2.0f, 2.0f, 1.0f, ParamScale::Linear, 2.0f),
             "SPEED", ParamUnit::Ratio, 0.05f, 0.25f),
    pFloat("jitter", 0.0f, 1.0f, 0.1f, ParamScale::Linear, 1.0f),
    pFloat("size_ms", 5.0f, 500.0f, 80.0f, ParamScale::Log, 4.0f, true),
    pFloat("density", 1.0f, 200.0f, 30.0f, ParamScale::Log, 4.0f, true),
    pFloat("pitch", -24.0f, 24.0f, 0.0f, ParamScale::Linear, 24.0f),
    pFloat("pitch_jitter", 0.0f, 12.0f, 0.0f, ParamScale::Linear, 12.0f),
    pBool("key_track", 1.0f),
    pFloat("spread", 0.0f, 1.0f, 0.5f, ParamScale::Linear, 1.0f),
    pEnum("window", kWindowNames, 3, Hann),
    pFloat("reverse_prob", 0.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f),
    pBool("freeze", 0.0f),
};
const ParamLayout kLayout = {
    kParams, kCount, {Position, Jitter, SizeMs, Density, Pitch, Spread, PitchJitter, ReverseProb, Speed}};

constexpr int kMaxGrains = 32;
constexpr int kMaxTotalGrains = 256;

struct Grain {
  double pos;      // source position in frames of its mip level (absolute index for live)
  float inc;       // frames of its level per sample (negative = reverse)
  int left;        // samples left
  float ph, phInc; // window phase 0..1
  float gl, gr;
  uint8_t level;
  uint8_t window;
};

struct State {
  Grain g[kMaxGrains];
  int active;
  uint32_t rng;
  const SampleZone* zone;
  const LiveInput* live;
  ModeShared* shared;
  int slot;
  double untilNext;     // samples to the next grain onset
  double playOffset;    // accumulated playhead offset in frames (sample source)
  double liveBackOff;   // accumulated extra delay in frames (live source, >= 0)
  int64_t time;         // absolute time of the next sample
  // Values from the last control update.
  float position, speed, jitter, sizeSamples, interval, pitchSemis, pitchJitter, spread, reverseProb;
  float norm;
  int window;
  bool liveSource, freeze;
  double sr;
  int levelCap;  // v0.98.8.6: the levels made when this block started (render())
};

inline float rnd01(uint32_t& s) {
  s ^= s << 13;
  s ^= s >> 17;
  s ^= s << 5;
  return static_cast<float>(s >> 8) * (1.0f / 16777216.0f);
}

size_t workFloats(double) { return 0; }

void noteOn(ModeVoiceState& ms, const ModeContext& ctx) {
  State& st = ms.as<State>();
  if (ctx.legato) return;
  st = State{};
  st.rng = ctx.seed ? ctx.seed : 1u;
  st.time = ctx.time;
  st.sr = ctx.sampleRate;
  st.untilNext = 0.0;  // first grain right away
}

void control(ModeVoiceState& ms, const ModeContext& ctx) {
  State& st = ms.as<State>();
  const float* p = ctx.params;
  st.time = ctx.time;
  st.sr = ctx.sampleRate;
  st.liveSource = p[Source] >= 0.5f;
  st.zone = ctx.res ? ctx.res->sample(static_cast<int>(p[Sample])) : nullptr;
  st.live = ctx.live;
  st.shared = ctx.shared;
  st.slot = ctx.slot;
  st.position = p[Position];
  st.speed = p[Speed];
  st.jitter = p[Jitter];
  st.sizeSamples = static_cast<float>(p[SizeMs] * ctx.sampleRate / 1000.0);
  st.interval = static_cast<float>(ctx.sampleRate / p[Density]);
  const int root = st.zone && !st.liveSource ? st.zone->root : 60;
  const float fine = st.zone && !st.liveSource ? st.zone->fine / 100.0f : 0.0f;
  st.pitchSemis = p[Pitch] + (p[KeyTrack] >= 0.5f ? static_cast<float>(ctx.pitch - root) : 0.0f) - fine;
  st.pitchJitter = p[PitchJitter];
  st.spread = p[Spread];
  st.reverseProb = p[ReverseProb];
  st.window = static_cast<int>(p[WindowShape]);
  st.freeze = p[Freeze] >= 0.5f;
  // Keep the level steady whatever the overlap (density x size).
  // (1.5: the windows halve the average grain amplitude.)
  st.norm = 1.5f / std::sqrt(std::max(1.0f, p[Density] * p[SizeMs] / 1000.0f));
}

inline float windowAt(int w, float ph) {
  switch (w) {
    case Tukey: {  // flat top, raised-cosine edges (alpha 0.5)
      if (ph < 0.25f) return 0.5f - 0.5f * sineLookup(ph * 2.0f + 0.25f);
      if (ph > 0.75f) return 0.5f - 0.5f * sineLookup((1.0f - ph) * 2.0f + 0.25f);
      return 1.0f;
    }
    case Triangle: return 1.0f - std::fabs(2.0f * ph - 1.0f);
    default: return 0.5f - 0.5f * sineLookup(ph + 0.25f);  // Hann
  }
}

void spawn(State& st) {
  if (st.active >= kMaxGrains) return;
  // The total over all voices is read at the moment of the spawn (the audio
  // thread renders the voices one after another, so the counts are exact).
  // At the limit, which voice gets a grain depends on the render order.
  if (st.shared) {
    const int others = st.shared->totalGrains() - st.shared->grains[static_cast<size_t>(st.slot)];
    if (others + st.active >= kMaxTotalGrains) return;
  }
  const bool live = st.liveSource && st.live && st.live->size > 0;
  const SampleData* d = live ? nullptr : (st.zone ? st.zone->data : nullptr);
  if (!live && !d) return;
  Grain& g = st.g[st.active];
  const float semis = st.pitchSemis + st.pitchJitter * (rnd01(st.rng) * 2.0f - 1.0f);
  float rate = std::exp2(semis / 12.0f);
  const bool reverse = rnd01(st.rng) < st.reverseProb;
  const int len = std::max(16, static_cast<int>(st.sizeSamples));
  const float span = static_cast<float>(len) * rate;  // source frames covered by the grain
  const float jit = st.jitter * 0.25f * (rnd01(st.rng) * 2.0f - 1.0f);
  if (live) {
    // Position 1 = the most recent input, 0 = the oldest. Grains only read
    // the past: the read never overtakes the write head.
    // v0.99.11: live input caps effective speed at +1.0x; slower/reverse/frozen
    // playback advances `liveBackOff` into the past and wraps inside [minDelay, maxDelay).
    const double size = static_cast<double>(st.live->size);
    const double minDelay = (reverse ? span : std::max(0.0f, span - len)) + 4.0;
    const double maxDelay = std::max(minDelay + 1.0, size - span - 8.0);
    double back = (1.0 - (st.position + jit)) * size;
    if (st.liveBackOff > 0.0) {
      const double range = maxDelay - minDelay;
      double rel = (back + st.liveBackOff) - minDelay;
      rel = std::fmod(rel, range);
      if (rel < 0.0) rel += range;
      back = minDelay + rel;
    } else {
      back = std::clamp(back, minDelay, maxDelay);
    }
    double start = static_cast<double>(st.time) - back;
    if (reverse) start += span;
    g.pos = start;
    g.level = 0;
    rate = std::min(rate, 4.0f);
  } else {
    const double frames = static_cast<double>(d->frames());
    double center = (st.position + jit) * frames + st.playOffset;
    center = std::fmod(center, frames);
    if (center < 0.0) center += frames;
    double start = reverse ? center + span : center;
    start = std::clamp(start, 0.0, frames - 1.0);
    // v0.98.8.6: within the levels this block reads; a missing one is asked for.
    const int want = sampleLevelFor(rate);
    g.level = static_cast<uint8_t>(std::max(0, std::min(want, st.levelCap - 1)));
    if (want > g.level) d->ask(want);
    g.pos = std::ldexp(start, -g.level);
  }
  g.inc = std::ldexp(reverse ? -rate : rate, live ? 0 : -g.level);
  g.left = len;
  g.ph = 0.0f;
  g.phInc = 1.0f / static_cast<float>(len);
  float pl = 0.7071f, pr = 0.7071f;
  panGains(st.spread * (rnd01(st.rng) * 2.0f - 1.0f), pl, pr);
  g.gl = pl * st.norm;
  g.gr = pr * st.norm;
  g.window = static_cast<uint8_t>(st.window);
  ++st.active;
  if (st.shared) st.shared->grains[static_cast<size_t>(st.slot)] = static_cast<int16_t>(st.active);
}

bool render(ModeVoiceState& ms, const PatchResources&, float* l, float* r, int n) {
  State& st = ms.as<State>();
  const bool live = st.liveSource && st.live && st.live->size > 0;
  const SampleData* d = live ? nullptr : (st.zone ? st.zone->data : nullptr);
  // v0.98.8.6: the levels' pointers once per block. A grain's level was made
  // when it started (a grain of another zone's level that is not made here
  // reads nothing: frames -1).
  SampleLevels lv;
  if (d) lv = SampleLevels(*d);
  st.levelCap = lv.count;
  // v0.99.11: branchless per-sample playhead step. FREEZE always stops the playhead;
  // live input caps effective speed at +1.0x so the read head never overtakes the write head.
  const double sampleStep = (live || st.freeze) ? 0.0 : static_cast<double>(st.speed);
  const double liveStep = live ? (1.0 - (st.freeze ? 0.0 : std::min(1.0, static_cast<double>(st.speed)))) : 0.0;
  for (int i = 0; i < n; ++i) {
    // Grain onsets: density with +-30 % random spacing (no comb artefacts).
    st.untilNext -= 1.0;
    if (st.untilNext <= 0.0) {
      spawn(st);
      st.untilNext += st.interval * (0.7 + 0.6 * rnd01(st.rng));
    }
    float sl = 0.0f, sr = 0.0f;
    for (int k = 0; k < st.active;) {
      Grain& g = st.g[k];
      float x = 0.0f;
      if (live) {
        const int64_t i0 = static_cast<int64_t>(std::floor(g.pos));
        const float fr = static_cast<float>(g.pos - static_cast<double>(i0));
        const float a = st.live->at(i0), b = st.live->at(i0 + 1);
        x = a + (b - a) * fr;
      } else if (d) {
        // Positions stay >= -span near the start; truncation is fine there
        // (the guard samples are zero).
        const int64_t i0 = static_cast<int64_t>(g.pos);
        const size_t l = g.level;
        if (i0 >= 0 && i0 <= lv.frames[l]) {
          const float fr = static_cast<float>(g.pos - static_cast<double>(i0));
          x = hermite(lv.data[l][0] + i0, fr, lv.scale[l]);
          if (lv.stereo) x = 0.5f * (x + hermite(lv.data[l][1] + i0, fr, lv.scale[l]));
        }
      }
      const float w = windowAt(g.window, g.ph);
      sl += x * w * g.gl;
      sr += x * w * g.gr;
      g.pos += g.inc;
      g.ph += g.phInc;
      if (--g.left <= 0) {
        st.g[k] = st.g[st.active - 1];  // remove (order does not matter)
        --st.active;
        if (st.shared) st.shared->grains[static_cast<size_t>(st.slot)] = static_cast<int16_t>(st.active);
      } else {
        ++k;
      }
    }
    l[i] = sl;
    r[i] = sr;
    st.playOffset += sampleStep;
    st.liveBackOff += liveStep;
    ++st.time;
  }
  if (st.shared) st.shared->grains[static_cast<size_t>(st.slot)] = static_cast<int16_t>(st.active);
  return true;
}

// CPU cost (og_bench --calibrate on the CardputerZero, governor performance (1000 MHz), v0.98.2): per grain in flight
// (density x size, at most 32).
float cpuCost(const float* p, const PatchResources*) {
  const float grains = std::min(static_cast<float>(kMaxGrains), p[Density] * p[SizeMs] / 1000.0f + 1.0f);
  return 189.9f + 109.9f * grains;
}

bool stereoOut(const float*, const PatchResources*) { return true; }

// v0.90 / v0.99.11: the live moving playhead and the sounding grains for the screen.
void display(const ModeVoiceState& ms, const float*, const PatchResources&, ModeDisplay& out) {
  const State& s = ms.as<State>();
  if (s.liveSource) {
    if (s.live && s.live->size > 0) {
      double u = static_cast<double>(s.position) - s.liveBackOff / static_cast<double>(s.live->size);
      u = std::fmod(u, 1.0);
      if (u < 0.0) u += 1.0;
      out.pos = static_cast<float>(u);
    } else {
      out.pos = s.position;
    }
    return;
  }
  if (!s.zone || !s.zone->data || s.zone->data->frames() <= 0) {
    out.pos = s.position;
    return;
  }
  const SampleData& d = *s.zone->data;
  const double totalFrames = static_cast<double>(d.frames());
  double u = static_cast<double>(s.position) + s.playOffset / totalFrames;
  u = std::fmod(u, 1.0);
  if (u < 0.0) u += 1.0;
  out.pos = static_cast<float>(u);
  // v0.98.8.6.1 (Gemini's review #1): a grain of the slot played before may
  // be on a level this slot has not made (SAMPLE moved while it sounds).
  const int made = d.levels();
  for (int i = 0; i < s.active && out.grains < ModeDisplay::kMaxGrains; ++i) {
    const Grain& g = s.g[i];
    if (g.level >= made) continue;
    const double frames = static_cast<double>(d.frames(g.level));
    if (frames <= 0.0) continue;
    out.grainPos[static_cast<size_t>(out.grains)] = static_cast<float>(g.pos / frames);
    out.grainLen[static_cast<size_t>(out.grains)] = static_cast<float>(s.sizeSamples / static_cast<double>(d.frames()));
    ++out.grains;
  }
}

}  // namespace

extern const ModeOps kGranularModeOps = {
    "granular", &kLayout, cpuCost, true, workFloats, noteOn, control, render, stereoOut, display,
};

}  // namespace og
