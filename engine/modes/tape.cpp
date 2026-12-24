// Tape mode, SPEC 6.7: your own sounds played like Mellotron tapes (no
// Mellotron recordings are included). One sample over the whole keyboard or
// several zones (nearest root wins); finite tape length (stops at the end,
// no loop); fixed per-key variation from the patch seed (pitch, level,
// tone); wow / flutter, tone loss, saturation, hiss, dropouts (TapeColor);
// a short onset delay and soft attack; motor load (more keys held = a
// little slower); "age" raises wobble, dropouts and dullness; key-up either
// stops with a short fade or leaves the release to the amp envelope.
// v0.5: playback speed, a position offset (jumps crossfaded) and extra
// dropouts (GLITCH Chaos targets).
#include <algorithm>
#include <cmath>

#include "core/dsp_util.h"
#include "fx/tape_color.h"
#include "modes/mode.h"
#include "modes/play_offset.h"

namespace og {
namespace {

const char* const kReleaseNames[2] = {"stop", "envelope"};
enum P {
  Group, TapeLength, Start, KeyVar, Wow, Flutter, Tone, Saturation, Hiss, Age,
  Motor, AttackMs, OnsetMs, ReleaseMode, Speed, Position, Dropout, Rewind, kCount
};

const ParamDesc kParams[kCount] = {
    labelled(pInt("group", 0.0f, 3.0f, 0.0f), "GROUP", ParamUnit::Number1),  // v0.98.8.5: shown 1 .. 4
    pFloat("tape_length", 0.0f, 30.0f, 8.0f),  // seconds; 0 = unlimited
    pFloat("start", 0.0f, 0.9f, 0.0f, ParamScale::Linear, 0.9f),
    pFloat("key_var", 0.0f, 1.0f, 0.3f, ParamScale::Linear, 1.0f),
    pFloat("wow", 0.0f, 1.0f, 0.3f, ParamScale::Linear, 1.0f),
    pFloat("flutter", 0.0f, 1.0f, 0.3f, ParamScale::Linear, 1.0f),
    pFloat("tone", 0.0f, 1.0f, 0.6f, ParamScale::Linear, 1.0f),
    pFloat("saturation", 0.0f, 1.0f, 0.3f, ParamScale::Linear, 1.0f),
    pFloat("hiss", 0.0f, 1.0f, 0.1f, ParamScale::Linear, 1.0f),
    pFloat("age", 0.0f, 1.0f, 0.2f, ParamScale::Linear, 1.0f),
    pFloat("motor", 0.0f, 1.0f, 0.5f),
    pFloat("attack_ms", 1.0f, 200.0f, 15.0f),
    pFloat("onset_ms", 0.0f, 30.0f, 6.0f),
    pEnum("release_mode", kReleaseNames, 2, 0),
    // v0.5 (no matrix target slot left: Chaos only)
    pFloat("speed", 0.25f, 4.0f, 1.0f, ParamScale::Log, 2.0f, true),
    pFloat("position", -1.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f, true),
    pFloat("dropout", 0.0f, 1.0f, 0.0f, ParamScale::Linear, 1.0f, true),
    // v0.96.7: how fast a released key's tape returns to its head: 0 = at
    // once (INSTANT), else x2 .. x32 the playing speed (a spring; a well kept
    // tape keyboard brings 8 s of tape back in about half a second, x16).
    zeroNamed(labelled(pFloat("rewind", 0.0f, 32.0f, 0.0f), "REWIND", ParamUnit::Ratio, 1.0f, 4.0f), "INSTANT", 2.0f),
};
const ParamLayout kLayout = {kParams, kCount,
                             {Wow, Flutter, Tone, Age, Saturation, Hiss, KeyVar, Start, -1}};

constexpr double kStopFadeMs = 15.0;
constexpr double kEndFadeMs = 10.0;
constexpr double kDcBlockHz = 5.0;  // v0.96.8: the output loses its DC
// v0.98.11.7: speed loss per extra key at MOTOR 1 (was 0.006: MOTOR 50 % and
// two keys -5.2 cents, now -1.5 cents). How slowly the motor follows:
// kTapeMotorTimeSec (mode.h).
constexpr float kMotorPerKey = 0.0017f;

struct State {
  const SampleZone* zone;
  TapeColor color;
  double pos, endPos;   // frames (level 0)
  double rate, drate;   // pitch rate (without wow / motor)
  // v0.98.11.7: the motor: its speed, the loss per unit of load (MOTOR), the
  // engine's shared load and the engine sample this voice renders next.
  float motor, motorAmt, ownLoad;
  const ModeShared* motorShared;
  int64_t t;
  float gain;           // zone gain x key variation
  float attack, attackInc;
  float stopGain, stopStep;
  int onsetLeft;
  int endFade;          // samples of the end fade
  double startPos;      // where the tape started (position offset range)
  PlayOffset offset;    // position offset (frames)
  bool done, stopping, fresh;
  float keyCents, keyTone;
  // v0.96.7 REWIND: the key's tape this voice owns (ModeShared::tapeKeys).
  ModeShared::TapeKey* tape;
  // v0.96.8: DC blocker on the output (one pole, about 5 Hz).
  float dcCoef;
  float dcX[2], dcY[2];
  uint32_t owner;
};

uint32_t hash32(uint32_t x) {
  x ^= x >> 16;
  x *= 0x7FEB352Du;
  x ^= x >> 15;
  x *= 0x846CA68Bu;
  x ^= x >> 16;
  return x;
}
float hashBi(uint32_t x) { return static_cast<float>(hash32(x) >> 8) * (2.0f / 16777216.0f) - 1.0f; }

size_t workFloats(double) { return 0; }

TapeColorParams colorParams(const float* p) {
  TapeColorParams c;
  c.wow = p[Wow];
  c.flutter = p[Flutter];
  c.tone = p[Tone];
  c.saturation = p[Saturation];
  c.hiss = p[Hiss];
  c.age = p[Age];
  c.dropout = p[Dropout];
  return c;
}

void noteOn(ModeVoiceState& ms, const ModeContext& ctx) {
  State& st = ms.as<State>();
  if (ctx.legato && st.zone) return;
  st = State{};
  const float* p = ctx.params;
  st.zone = ctx.res ? ctx.res->findZone(static_cast<int>(p[Group]), ctx.note,
                                        std::clamp(static_cast<int>(std::lround(ctx.velocity * 127.0f)), 1, 127))
                    : nullptr;
  if (!st.zone) {
    st.done = true;
    return;
  }
  // Per-key variation: fixed for (patch seed, key), so the same patch always
  // has the same "tape set".
  const uint32_t k = ctx.patchSeed * 0x9E3779B1u + static_cast<uint32_t>(ctx.note) * 0x85EBCA77u;
  const float var = p[KeyVar];
  st.keyCents = 12.0f * var * hashBi(k);
  st.keyTone = 0.2f * var * hashBi(k + 1);
  const float keyDb = 2.0f * var * hashBi(k + 2);
  st.gain = st.zone->gain * dbToGain(keyDb);
  st.color.reset(ctx.sampleRate, hash32(k + 3));

  const double frames = static_cast<double>(st.zone->data->frames());
  st.pos = std::clamp(static_cast<double>(p[Start]), 0.0, 0.9) * frames;
  st.startPos = st.pos;
  st.endPos = frames;
  if (p[TapeLength] > 0.0f) st.endPos = std::min(frames, st.pos + p[TapeLength] * ctx.sampleRate);
  // v0.96.7 REWIND: the key's tape may still be on its way back to the head.
  // It returns at a constant speed from where its last sound ended (a spring:
  // the motor load does not slow it), each key a little faster or slower
  // with KEY VAR (up to +-20 %); the tape plays from there and runs out
  // sooner.
  if (ctx.shared && ctx.note >= 0 && ctx.note < 128) {
    ModeShared::TapeKey& tk = ctx.shared->tapeKeys[static_cast<size_t>(ctx.slot % 3)][static_cast<size_t>(ctx.note)];
    if (p[Rewind] > 0.0f && tk.offset > 0.0) {
      const double speed = std::max(2.0, static_cast<double>(p[Rewind])) * (1.0 + 0.2 * var * hashBi(k + 5));
      const double back = speed * static_cast<double>(std::max<int64_t>(0, ctx.time - tk.time));
      st.pos = std::min(st.endPos, st.startPos + std::max(0.0, tk.offset - back));
    }
    tk.owner = ++ctx.shared->tapeOwners;
    tk.offset = 0.0;  // playing: written again when its sound ends
    st.tape = &tk;
    st.owner = tk.owner;
  }
  st.endFade = static_cast<int>(kEndFadeMs * ctx.sampleRate / 1000.0);
  // Onset: a few ms of delay (varies per key) and a soft attack.
  st.onsetLeft = static_cast<int>(p[OnsetMs] * (0.6f + 0.4f * (hashBi(k + 4) + 1.0f) * 0.5f) *
                                  ctx.sampleRate / 1000.0);
  st.attackInc = static_cast<float>(1000.0 / (std::max(1.0f, p[AttackMs]) * ctx.sampleRate));
  st.stopGain = 1.0f;
  st.motor = 1.0f;
  st.dcCoef = static_cast<float>(1.0 - kTwoPi * kDcBlockHz / ctx.sampleRate);
  st.fresh = true;
}

void control(ModeVoiceState& ms, const ModeContext& ctx) {
  State& st = ms.as<State>();
  if (!st.zone) return;
  const float* p = ctx.params;
  st.color.setParams(colorParams(p), st.keyTone);
  // Motor load (v0.98.11.7): every extra key held slows the motor a little;
  // one motor for all voices (the engine's load, ModeShared), so a new voice
  // starts at the speed the others run at.
  st.motorAmt = p[Motor] * kMotorPerKey;
  st.motorShared = ctx.shared;
  st.ownLoad = static_cast<float>(std::max(0, ctx.heldKeys - 1));  // without the engine's (tests)
  st.t = ctx.time;
  const double target =
      std::exp2((ctx.pitch - st.zone->root - st.zone->fine / 100.0 + st.keyCents / 100.0) / 12.0) *
      std::clamp(static_cast<double>(p[Speed]), 0.25, 4.0);
  st.offset.control(std::clamp(static_cast<double>(p[Position]), -1.0, 1.0) * (st.endPos - st.startPos), ctx.period,
                    st.fresh);
  if (st.fresh) {
    st.rate = target;
    st.drate = 0.0;
    st.fresh = false;
  } else {
    st.drate = (target - st.rate) / ctx.period;
  }
  // v0.96.7 REWIND: after key-up, where the tape is now; the last record
  // before the voice ends is where its sound ended (STOP: the short fade;
  // ENVELOPE: the amp release). A newer voice on the key owns it instead.
  if (!ctx.held && st.tape && st.tape->owner == st.owner) {
    st.tape->offset = std::max(0.0, std::min(st.pos, st.endPos) - st.startPos);
    st.tape->time = ctx.time;
  }
  if (!ctx.held && !st.stopping && p[ReleaseMode] < 0.5f) {
    st.stopping = true;
    st.stopStep = static_cast<float>(1000.0 / (kStopFadeMs * ctx.sampleRate));
  }
}

bool render(ModeVoiceState& ms, const PatchResources&, float* l, float* r, int n) {
  State& st = ms.as<State>();
  if (st.done || !st.zone) {
    std::fill(l, l + n, 0.0f);
    return false;
  }
  const SampleData& sd = *st.zone->data;
  const bool stereo = sd.channels() > 1;
  const int top = sd.levels() - 1;  // v0.98.8.6: the levels made; a missing one is asked for
  // The level being read, looked up again only when it changes.
  int curLevel = -1;
  const int16_t* d0 = nullptr;
  const int16_t* d1 = nullptr;
  float sc = 0.0f;
  int wanted = 0;
  for (int i = 0; i < n; ++i) {
    // v0.98.11.7: the channel's motor, every sample (also during the onset,
    // so the voice keeps step with the shared motor whatever the blocks).
    float load = st.ownLoad;
    if (const ModeShared* sh = st.motorShared; sh && sh->tapeLoadBuf) {
      const int64_t k = st.t - sh->tapeLoadStart;
      load = k >= 0 && k < sh->tapeLoadN ? sh->tapeLoadBuf[k] : sh->tapeLoad;
    }
    ++st.t;
    st.motor = 1.0f - st.motorAmt * load;
    if (st.done || st.onsetLeft > 0) {
      if (st.onsetLeft > 0) --st.onsetLeft;
      l[i] = 0.0f;
      if (stereo) r[i] = 0.0f;
      continue;
    }
    const double speed = st.rate * st.color.tick() * st.motor;
    int level = sampleLevelFor(speed);
    if (level > top) {
      wanted = std::max(wanted, level);
      level = top;
    }
    if (level != curLevel) {
      curLevel = level;
      d0 = sd.data(level, 0);
      d1 = stereo ? sd.data(level, 1) : d0;
      sc = sd.scale(level);
    }
    auto read = [&](double pos, float& a, float& b) {
      const double x = std::ldexp(pos, -level);
      const int64_t idx = static_cast<int64_t>(x);
      const float fr = static_cast<float>(x - static_cast<double>(idx));
      a = hermite(d0 + idx, fr, sc);
      b = stereo ? hermite(d1 + idx, fr, sc) : a;
    };
    float a, b;
    if (st.offset.cur == 0.0 && st.offset.xf == 0) {
      read(st.pos, a, b);
    } else {
      // Position offset inside the part of the tape that plays (wrapped).
      read(wrapInRange(st.pos + st.offset.cur, st.startPos, st.endPos - 1.0), a, b);
      if (st.offset.xf > 0) {
        const float w = st.offset.weight();
        float a0, b0;
        read(wrapInRange(st.pos + st.offset.prev, st.startPos, st.endPos - 1.0), a0, b0);
        a = a0 + w * (a - a0);
        b = b0 + w * (b - b0);
      }
    }
    st.offset.step();
    // Envelope of the tape itself: soft attack, end of tape, key-up stop.
    float g = st.gain * st.attack;
    if (st.attack < 1.0f) st.attack = std::min(1.0f, st.attack + st.attackInc);
    const double left = st.endPos - st.pos;
    if (left < st.endFade * speed) g *= static_cast<float>(std::max(0.0, left / (st.endFade * speed)));
    if (st.stopping) {
      g *= st.stopGain;
      st.stopGain -= st.stopStep;
      if (st.stopGain <= 0.0f) st.done = true;
    }
    // v0.96.8: without its DC (the saturation of an uneven wave leaves some).
    const float yl = st.color.color(a, 0) * g;
    l[i] = yl - st.dcX[0] + st.dcCoef * st.dcY[0];
    st.dcX[0] = yl;
    st.dcY[0] = l[i];
    if (stereo) {
      const float yr = st.color.color(b, 1) * g;
      r[i] = yr - st.dcX[1] + st.dcCoef * st.dcY[1];
      st.dcX[1] = yr;
      st.dcY[1] = r[i];
    }
    st.pos += speed;
    st.rate += st.drate;
    if (st.pos >= st.endPos) st.done = true;  // the tape stops at its end
  }
  if (wanted > top) sd.ask(wanted);
  return stereo;
}

// CPU cost (og_bench --calibrate on the CardputerZero, governor performance (1000 MHz), v0.98.2): tape character
// (wobble, tone, saturation, hiss, dropouts) on every sample.
// Mono samples cost less (SPEC 19 decision 16). The author's decision says
// "half"; og_bench --calibrate measured mono = 0.83 x stereo (the tape
// character runs per sample for both), so the measured values are used
// (reported to the author). Unknown resources count as stereo.
bool monoSamples(const float* p, const PatchResources* res) {
  const int g = static_cast<int>(p[Group]);
  return res && res->groupHasZones(g) && !res->groupHasStereo(g);
}

float cpuCost(const float* p, const PatchResources* res) { return monoSamples(p, res) ? 490.5f : 631.2f; }

// Stereo when a sample of the group is stereo (or the resources are unknown).
bool stereoOut(const float* p, const PatchResources* res) { return !monoSamples(p, res); }

// v0.90: the play head for the screen (0..1 of the tape's sample).
void display(const ModeVoiceState& ms, const float*, const PatchResources&, ModeDisplay& out) {
  const State& s = ms.as<State>();
  if (s.zone && s.zone->data && s.zone->data->frames() > 0)
    out.pos = static_cast<float>(s.pos / static_cast<double>(s.zone->data->frames()));
}

}  // namespace

extern const ModeOps kTapeModeOps = {
    "tape", &kLayout, cpuCost, true, workFloats, noteOn, control, render, stereoOut, display,
};

}  // namespace og
