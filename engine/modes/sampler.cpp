// Sampler mode, SPEC 6.6: one-shot / loop / ping-pong, start / end, loop
// range with crossfade, reverse, multi-sample zones (key and velocity
// ranges, root key, fine) chosen from one zone group. Samples are stored at
// the engine rate with octave mip levels, read with 4-point Hermite
// interpolation. v0.5: playback speed and a position offset (matrix and
// GLITCH Chaos targets; position jumps are crossfaded).
#include <algorithm>
#include <cmath>

#include "core/dsp_util.h"
#include "modes/mode.h"
#include "modes/play_offset.h"

namespace og {
namespace {

const char* const kPlayNames[3] = {"oneshot", "loop", "pingpong"};
enum Play { OneShot, Loop, PingPong };
enum P { Group, PlayMode, Start, End, LoopStart, LoopEnd, XfadeMs, Reverse, Speed, Position, kCount };

const ParamDesc kParams[kCount] = {
    labelled(pInt("group", 0.0f, 3.0f, 0.0f), "GROUP", ParamUnit::Number1),  // v0.98.8.5: shown 1 .. 4
    pEnum("play_mode", kPlayNames, 3, OneShot),
    pFloat("start", 0.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f),
    pFloat("end", 0.0f, 1.0f, 1.0f),
    pFloat("loop_start", 0.0f, 1.0f, 0.25f, ParamScale::Linear, 1.0f),
    pFloat("loop_end", 0.0f, 1.0f, 0.75f, ParamScale::Linear, 1.0f),
    pFloat("loop_xfade_ms", 0.0f, 500.0f, 10.0f),
    pBool("reverse", 0.0f),
    // v0.5
    pFloat("speed", 0.25f, 4.0f, 1.0f, ParamScale::Log, 2.0f, true),
    pFloat("position", -1.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f, true),
};
const ParamLayout kLayout = {kParams, kCount, {Start, LoopStart, LoopEnd, Speed, Position, -1, -1, -1, -1}};

constexpr int kEdgeFade = 64;  // samples of fade at the playback ends

struct State {
  const SampleZone* zone;
  double pos;        // frames (level 0)
  double rate;       // frames per sample (>= 0)
  double drate;
  int dir;           // +1 / -1
  int play;
  double s, e;       // play range (frames)
  double ls, le;     // loop range
  double xf;         // crossfade length (frames)
  float gain;
  PlayOffset offset;  // position offset (frames)
  bool done;
  bool fresh;
};

size_t workFloats(double) { return 0; }

void computeRanges(State& st, const float* p, double frames, double sr) {
  st.s = std::clamp(static_cast<double>(p[Start]), 0.0, 1.0) * frames;
  st.e = std::clamp(static_cast<double>(p[End]), 0.0, 1.0) * frames;
  if (st.e < st.s + 16.0) st.e = std::min(frames, st.s + 16.0);
  st.ls = std::clamp(static_cast<double>(p[LoopStart]) * frames, st.s, st.e);
  st.le = std::clamp(static_cast<double>(p[LoopEnd]) * frames, st.s, st.e);
  if (st.le < st.ls + 64.0) st.le = std::min(st.e, st.ls + 64.0);
  if (st.le < st.ls + 64.0) st.ls = std::max(st.s, st.le - 64.0);
  const double len = st.le - st.ls;
  st.xf = std::min({static_cast<double>(p[XfadeMs]) * sr / 1000.0, len * 0.5, st.ls - st.s});
  if (st.xf < 0.0) st.xf = 0.0;
}

double rateFor(const SampleZone& z, double pitch) {
  return std::exp2((pitch - z.root - z.fine / 100.0) / 12.0);
}

void noteOn(ModeVoiceState& ms, const ModeContext& ctx) {
  State& st = ms.as<State>();
  if (ctx.legato && st.zone) return;  // keep playing; control() follows the pitch
  st = State{};
  const float* p = ctx.params;
  st.zone = ctx.res ? ctx.res->findZone(static_cast<int>(p[Group]), ctx.note,
                                        std::clamp(static_cast<int>(std::lround(ctx.velocity * 127.0f)), 1, 127))
                    : nullptr;
  if (!st.zone) {
    st.done = true;
    return;
  }
  st.play = static_cast<int>(p[PlayMode]);
  st.dir = p[Reverse] >= 0.5f ? -1 : 1;
  computeRanges(st, p, static_cast<double>(st.zone->data->frames()), ctx.sampleRate);
  st.pos = st.dir > 0 ? st.s : st.e - 1.0;
  st.gain = st.zone->gain;
  st.fresh = true;
}

void control(ModeVoiceState& ms, const ModeContext& ctx) {
  State& st = ms.as<State>();
  if (!st.zone) return;
  // Loop points follow modulation; the start point is used at note-on only.
  const double keepS = st.s;
  computeRanges(st, ctx.params, static_cast<double>(st.zone->data->frames()), ctx.sampleRate);
  st.s = keepS;
  const double target = rateFor(*st.zone, ctx.pitch) * std::clamp(static_cast<double>(ctx.params[Speed]), 0.25, 4.0);
  st.offset.control(std::clamp(static_cast<double>(ctx.params[Position]), -1.0, 1.0) * (st.e - st.s), ctx.period,
                    st.fresh);
  if (st.fresh) {
    st.rate = target;
    st.drate = 0.0;
    st.fresh = false;
  } else {
    st.drate = (target - st.rate) / ctx.period;
  }
}

// v0.98.8.6: the level being read (16-bit data, its scale and length),
// looked up again only when the level changes.
struct LevelRead {
  int level = -1;
  const int16_t* p[2] = {nullptr, nullptr};
  float scale = 0.0f;
  int64_t frames = 0;
  void set(const SampleData& d, int l, bool stereo) {
    if (l == level) return;
    level = l;
    p[0] = d.data(l, 0);
    p[1] = stereo ? d.data(l, 1) : p[0];
    scale = d.scale(l);
    frames = d.frames(l);
  }
};

inline float readAt(const LevelRead& d, int ch, double pos, int level) {
  const double x = std::ldexp(pos, -level);
  const int64_t i = static_cast<int64_t>(std::floor(x));
  if (i < -1 || i > d.frames) return 0.0f;
  return hermite(d.p[ch] + i, static_cast<float>(x - static_cast<double>(i)), d.scale);
}

bool render(ModeVoiceState& ms, const PatchResources&, float* l, float* r, int n) {
  State& st = ms.as<State>();
  if (st.done || !st.zone) {
    std::fill(l, l + n, 0.0f);
    return false;
  }
  const SampleData& sd = *st.zone->data;
  const bool stereo = sd.channels() > 1;
  const double len = st.le - st.ls;
  const int top = sd.levels() - 1;  // v0.98.8.6: the levels made; a missing one is asked for
  LevelRead d;
  int wanted = 0;
  for (int i = 0; i < n; ++i) {
    if (st.done) {
      l[i] = 0.0f;
      if (stereo) r[i] = 0.0f;
      continue;
    }
    int level = sampleLevelFor(st.rate);
    if (level > top) {
      wanted = std::max(wanted, level);
      level = top;
    }
    d.set(sd, level, stereo);
    float a, b;
    if (st.offset.cur == 0.0 && st.offset.xf == 0) {
      a = readAt(d, 0, st.pos, level);
      b = stereo ? readAt(d, 1, st.pos, level) : a;
    } else {
      // Position offset: read elsewhere in the play range (wrapped).
      const double p1 = wrapInRange(st.pos + st.offset.cur, st.s, st.e);
      a = readAt(d, 0, p1, level);
      b = stereo ? readAt(d, 1, p1, level) : a;
      if (st.offset.xf > 0) {
        const float w = st.offset.weight();
        const double p0 = wrapInRange(st.pos + st.offset.prev, st.s, st.e);
        const float a0 = readAt(d, 0, p0, level);
        const float b0 = stereo ? readAt(d, 1, p0, level) : a0;
        a = a0 + w * (a - a0);
        b = b0 + w * (b - b0);
      }
    }
    st.offset.step();
    float g = st.gain;
    if (st.play == Loop && st.xf > 0.0) {
      // Crossfade the end of the loop with the material before its start.
      double t = -1.0;
      if (st.dir > 0 && st.pos > st.le - st.xf) t = (st.pos - (st.le - st.xf)) / st.xf;
      if (st.dir < 0 && st.pos < st.ls + st.xf) t = ((st.ls + st.xf) - st.pos) / st.xf;
      if (t >= 0.0) {
        const double other = st.pos - st.dir * len;
        const float ta = static_cast<float>(t);
        const float a2 = readAt(d, 0, other, level);
        const float b2 = stereo ? readAt(d, 1, other, level) : a2;
        a += ta * (a2 - a);
        b += ta * (b2 - b);
      }
    }
    if (st.play == OneShot) {
      // Short fades at both ends of the play range.
      const double edge = st.dir > 0 ? st.e - st.pos : st.pos - st.s;
      if (edge < kEdgeFade) g *= static_cast<float>(std::max(0.0, edge) / kEdgeFade);
    }
    l[i] = a * g;
    if (stereo) r[i] = b * g;

    st.pos += st.dir * st.rate;
    st.rate += st.drate;
    switch (st.play) {
      case OneShot:
        if (st.pos >= st.e || st.pos < st.s) st.done = true;
        break;
      case Loop:
        if (st.dir > 0 && st.pos >= st.le) st.pos -= len;
        if (st.dir < 0 && st.pos < st.ls) st.pos += len;
        break;
      case PingPong:
        if (st.dir > 0 && st.pos >= st.le) {
          st.pos = 2.0 * st.le - st.pos;
          st.dir = -1;
        } else if (st.dir < 0 && st.pos < st.ls) {
          st.pos = 2.0 * st.ls - st.pos;
          st.dir = 1;
        }
        break;
    }
  }
  if (wanted > top) sd.ask(wanted);
  return stereo;
}

// CPU cost (og_bench --calibrate on the CardputerZero, governor performance (1000 MHz), v0.98.2).
// Mono samples cost less (SPEC 19 decision 16). The author's decision says
// "half"; og_bench --calibrate measured mono = 0.65 x stereo, so the
// measured values are used (reported to the author). Unknown resources
// count as stereo.
bool monoSamples(const float* p, const PatchResources* res) {
  const int g = static_cast<int>(p[Group]);
  return res && res->groupHasZones(g) && !res->groupHasStereo(g);
}

float cpuCost(const float* p, const PatchResources* res) { return monoSamples(p, res) ? 232.0f : 338.1f; }

// Stereo when a sample of the group is stereo (or the resources are unknown).
bool stereoOut(const float* p, const PatchResources* res) { return !monoSamples(p, res); }

// v0.90: the play position for the screen (0..1 of the zone's sample).
void display(const ModeVoiceState& ms, const float*, const PatchResources&, ModeDisplay& out) {
  const State& s = ms.as<State>();
  if (s.zone && s.zone->data && s.zone->data->frames() > 0)
    out.pos = static_cast<float>(s.pos / static_cast<double>(s.zone->data->frames()));
}

}  // namespace

extern const ModeOps kSamplerModeOps = {
    "sampler", &kLayout, cpuCost, true, workFloats, noteOn, control, render, stereoOut, display,
};

}  // namespace og
