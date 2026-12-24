// Wavetable mode, SPEC 6.3: up to 64 frames x 2048 samples with per-octave
// band-limited mipmaps; Position morphs continuously between frames (linear
// between frames, linear within a frame). Tables come from the patch's
// table slots (built-in, WAV, or an image: one frame per row). Without a
// table the built-in "basic" table (sine -> triangle -> saw -> square) is
// used.
#include <algorithm>
#include <cmath>
#include <mutex>

#include "core/dsp_util.h"
#include "modes/mode.h"

namespace og {
namespace {

enum P { Table, Position, kCount };
const ParamDesc kParams[kCount] = {
    pInt("table", 1.0f, 4.0f, 1.0f),
    pFloat("position", 0.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f, true),
};
const ParamLayout kLayout = {kParams, kCount, {Position, -1, -1, -1, -1, -1, -1, -1, -1}};

const WavetableData& defaultTable() {
  static WavetableData* t = nullptr;
  static std::once_flag once;
  std::call_once(once, [] {
    auto* w = new WavetableData();
    std::vector<float> frames;
    builtinTable("basic", frames);
    w->build(frames.data(), static_cast<int>(frames.size() / kWaveSize));
    t = w;  // process lifetime
  });
  return *t;
}

struct State {
  const WavetableData* table;
  double phase;
  double inc, dinc;
  float pos, dpos;
  int level;
  bool fresh;
};

size_t workFloats(double) {
  defaultTable();  // built here, off the audio thread (Engine::prepare)
  return 0;
}

void noteOn(ModeVoiceState& ms, const ModeContext& ctx) {
  State& st = ms.as<State>();
  if (ctx.legato) return;
  st = State{};
  st.fresh = true;
}

void control(ModeVoiceState& ms, const ModeContext& ctx) {
  State& st = ms.as<State>();
  const WavetableData* t = ctx.res ? ctx.res->table(static_cast<int>(ctx.params[Table])) : nullptr;
  st.table = t ? t : &defaultTable();
  const double incT = std::min(modeNoteToInc(ctx.pitch, ctx.sampleRate), 0.49);
  st.level = MipWave::levelFor(incT);
  const float posT = clampf(ctx.params[Position], 0.0f, 1.0f);
  if (st.fresh) {
    st.inc = incT;
    st.pos = posT;
    st.dinc = 0.0;
    st.dpos = 0.0f;
    st.fresh = false;
  } else {
    st.dinc = (incT - st.inc) / ctx.period;
    st.dpos = (posT - st.pos) / static_cast<float>(ctx.period);
  }
}

bool render(ModeVoiceState& ms, const PatchResources&, float* l, float*, int n) {
  State& st = ms.as<State>();
  const WavetableData& t = *st.table;
  const int frames = t.frameCount();
  const int size = WavetableData::levelSize(st.level);
  const double fsize = static_cast<double>(size);
  for (int i = 0; i < n; ++i) {
    const float fp = clampf(st.pos, 0.0f, 1.0f) * static_cast<float>(frames - 1);
    const int f0 = std::min(static_cast<int>(fp), std::max(0, frames - 2));
    const float ff = frames > 1 ? fp - static_cast<float>(f0) : 0.0f;
    const double x = st.phase * fsize;
    const int idx = static_cast<int>(x);
    const float fr = static_cast<float>(x - idx);
    const float* a = t.frame(st.level, f0);
    float v = a[idx] + (a[idx + 1] - a[idx]) * fr;
    if (ff > 0.0f) {
      const float* b = t.frame(st.level, f0 + 1);
      const float w = b[idx] + (b[idx + 1] - b[idx]) * fr;
      v += ff * (w - v);
    }
    l[i] = v;
    st.phase += st.inc;
    st.phase -= static_cast<double>(static_cast<int>(st.phase));
    st.inc += st.dinc;
    st.pos += st.dpos;
  }
  return false;
}

// CPU cost (og_bench --calibrate on the CardputerZero, governor performance (1000 MHz), v0.98.2).
float cpuCost(const float*, const PatchResources*) { return 126.8f; }

bool stereoOut(const float*, const PatchResources*) { return false; }

// v0.90: the modulated position for the screen.
void display(const ModeVoiceState&, const float* p, const PatchResources&, ModeDisplay& out) { out.value = p[Position]; }

}  // namespace

extern const ModeOps kWavetableModeOps = {
    "wavetable", &kLayout, cpuCost, true, workFloats, noteOn, control, render, stereoOut, display,
};

}  // namespace og
