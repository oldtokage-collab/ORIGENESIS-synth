#include "core/voice.h"

#include <algorithm>
#include <cmath>

#include "core/channel_mod.h"
#include "mod/lfo.h"

namespace og {
namespace {

constexpr int kCtrl = config::kControlInterval;
constexpr float kInvCtrl = 1.0f / static_cast<float>(kCtrl);

// The modes whose channel the engine finishes on the sum of the voices (both slots, LEVEL, PAN):
// Engine::processVocoder, Engine::processGrand.
inline bool finishedByEngine(SynthMode m) { return m == SynthMode::Vocoder || m == SynthMode::Grand; }

// The pitch the note is meant to reach (ModeContext::keyPitch).
inline double channelKeyPitch(const ChannelPatch& cp, double target) {
  return (cp.keyTrack ? target + cp.transpose : static_cast<double>(cp.fixedNote)) + cp.fine / 100.0;
}

}  // namespace

void Voice::prepare(double sampleRate, const VoiceWork& work, int index) {
  sampleRate_ = sampleRate;
  index_ = index;
  for (int c = 0; c < config::kNumChannels; ++c) {
    ch_[c].mode.work = work.mode[c];
    ch_[c].mode.workSize = work.modeSize;
    for (int s = 0; s < config::kNumProcSlots; ++s) {
      ch_[c].slot[s].work = work.slot[c][s];
      ch_[c].slot[s].workSize = work.slotSize;
    }
  }
  kill();
}

void Voice::kill() {
  state_ = State::Idle;
  keyHeld_ = sustained_ = false;
  finishing_ = false;
  pendingReleased_ = false;
  dyingLen_ = dyingLeft_ = 0;
  for (ChannelVoice& cv : ch_) {
    cv.amp.reset(0.0f);
    cv.gL = cv.gR = cv.dgL = cv.dgR = cv.gT = cv.dgT = cv.gTEnd = 0.0f;
    cv.on = false;
    cv.old = nullptr;
    cv.fadeLeft = 0;
  }
  for (EnvelopeRunner& e : env_) e.reset(0.0f);
  ctrlLeft_ = 0;
  startedWith_ = nullptr;
}

bool Voice::fadeChannel(int channel, const PreparedPatch* old, int periods) {
  ChannelVoice& cv = ch_[static_cast<size_t>(channel)];
  if (state_ == State::Idle || !cv.on || cv.old) return false;
  cv.old = old;
  cv.fadeLeft = std::max(1, periods);
  return true;
}

void Voice::scaleChannel(int channel, float l, float r) {
  ChannelVoice& cv = ch_[static_cast<size_t>(channel)];
  cv.gL *= l;
  cv.dgL *= l;
  cv.gR *= r;
  cv.dgR *= r;
}

void Voice::fadeOut(int periods) {
  if (state_ != State::Active || dyingLen_ > 0) return;
  keyHeld_ = sustained_ = false;
  dyingLen_ = dyingLeft_ = std::max(1, periods);
}

float Voice::loudness(const PreparedPatch& pp) const {
  float sum = 0.0f;
  for (size_t c = 0; c < ch_.size(); ++c) {
    const ChannelVoice& cv = ch_[c];
    if (!cv.on) continue;
    const ModeOps& mo = modeOps((cv.old ? *cv.old : pp).patch.channels[c].mode);
    const float g = std::max(cv.gT, cv.gTEnd);
    sum += g * g * (mo.loudness ? mo.loudness(cv.mode) : 0.02f);
  }
  return sum;
}

bool Voice::uses(const PreparedPatch* p) const {
  if (state_ == State::Idle || !p) return false;
  if (startedWith_ == p) return true;
  for (const ChannelVoice& cv : ch_)
    if (cv.old == p) return true;
  return false;
}

EnvelopeRunner::Context Voice::envContext(const PreparedPatch& pp, const EngineShared& sh) const {
  EnvelopeRunner::Context ctx;
  ctx.sampleRate = sampleRate_;
  ctx.tempo = sh.tempo;
  ctx.velocity = velocity_;
  ctx.adsr = &pp.patch.masterAdsr;
  return ctx;
}

void Voice::start(const PreparedPatch& pp, const EngineShared& sh, const NoteStart& ns,
                  bool fromCurrent) {
  startNow(pp, sh, ns, fromCurrent && state_ != State::Idle, sh.now);
}

void Voice::startChannel(const PreparedPatch& pp, const EngineShared& sh, int c, bool keep, int64_t now) {
  ChannelVoice& cv = ch_[c];
  const ChannelPatch& cp = pp.patch.channels[c];
  cv.on = true;
  cv.old = nullptr;
  cv.fadeLeft = 0;
  if (!keep) {
    cv.gL = cv.gR = cv.dgL = cv.dgR = cv.gT = cv.dgT = cv.gTEnd = 0.0f;
    cv.amp.reset(0.0f);
  }
  cv.atOnce = !keep && cp.mode == SynthMode::Grand;
  cv.live = cp.params;
  for (int s = 0; s < config::kNumProcSlots; ++s) cv.slotLive[s] = cp.slots[s].params;
  cv.chaosN = 0;

  const PatchResources& activeRes = sh.activeRes ? *sh.activeRes : pp.res;
  const int chNote = cp.keyTrack ? note_ : static_cast<int>(cp.fixedNote);
  const double chPitch =
      (cp.keyTrack ? (pitch_ + cp.transpose + static_cast<double>(sh.pitchBend) * sh.bendRange)
                   : static_cast<double>(cp.fixedNote)) +
      cp.fine / 100.0;
  ModeContext mc;
  mc.sampleRate = sampleRate_;
  mc.tempo = sh.tempo;
  mc.note = chNote;
  mc.velocity = velocity_;
  mc.pitch = chPitch;
  mc.keyPitch = channelKeyPitch(cp, pitchTarget_);
  mc.period = kCtrl;
  mc.params = cv.live.data();
  mc.env = envValue_.data();
  mc.res = &activeRes;
  mc.seed = seed_ * 2654435761u + static_cast<uint32_t>(c) * 97u;
  mc.legato = keep;
  mc.held = true;
  mc.heldKeys = sh.heldKeys;
  mc.time = now;
  mc.patchSeed = pp.patch.seed;
  mc.live = &sh.live;
  mc.shared = sh.modeShared;
  mc.slot = index_ * config::kNumChannels + c;
  mc.hasSyllable = syllable_.on;
  mc.syllable = syllable_.syllable;
  mc.syllableSerial = syllable_.serial;
  mc.syllableLegato = syllable_.legato;
  modeOps(cp.mode).noteOn(cv.mode, mc);
  if (!keep) {
    for (int s = 0; s < config::kNumProcSlots; ++s) {
      ProcContext pc;
      pc.sampleRate = sampleRate_;
      pc.note = chNote;
      pc.velocity = velocity_;
      pc.pitch = chPitch;
      pc.period = kCtrl;
      pc.params = cv.slotLive[s].data();
      pc.res = &activeRes;
      procOps(cp.slots[s].type).reset(cv.slot[s], pc);
    }
  }
  cv.amp.start(cp.amp.env, envContext(pp, sh), keep, true);
}

void Voice::startNow(const PreparedPatch& pp, const EngineShared& sh, const NoteStart& ns,
                     bool fromCurrent, int64_t now) {
  state_ = State::Active;
  startedWith_ = &pp;
  for (ChannelVoice& cv : ch_) {  // v0.97.1.4: a new note never fades with an old patch
    cv.old = nullptr;
    cv.fadeLeft = 0;
  }
  note_ = ns.note;
  velocity_ = clampf(ns.velocity, 0.0f, 1.0f);
  age_ = ns.age;
  seed_ = ns.seed;
  syllable_ = ns.syllable;
  keyHeld_ = true;
  sustained_ = false;
  finishing_ = false;
  pendingReleased_ = false;
  stealGain_ = stealTarget_ = 1.0f;
  stealStep_ = 0.0f;
  dyingLen_ = dyingLeft_ = 0;
  Rng rng(ns.seed);
  random_ = rng.bi();
  if (!fromCurrent) {
    noteStart_ = now;
    mod_.clear();  // the LFO rate modulation reads the last matrix result
  }

  pitchTarget_ = static_cast<double>(ns.note);
  if (ns.glideFrom >= 0.0 && ns.glideMs > 0.0f) {
    pitch_ = ns.glideFrom;
    glidePerSample_ = (pitchTarget_ - pitch_) / (ns.glideMs * sampleRate_ / 1000.0);
  } else {
    pitch_ = pitchTarget_;
    glidePerSample_ = 0.0;
  }

  const EnvelopeRunner::Context ectx = envContext(pp, sh);
  uint32_t mask = pp.usedEnvMask;
  for (int i = 0; mask; ++i, mask >>= 1) {
    if (mask & 1u) {
      env_[i].start(pp.patch.envelopes[i], ectx, fromCurrent);
      envValue_[i] = env_[i].value();
    }
  }
  // Poly LFO phases.
  for (int i = 0; i < config::kNumLfos; ++i) {
    const LfoPatch& l = pp.patch.lfos[i];
    if (!l.poly || fromCurrent) continue;
    lfoPhase_[i] = l.keyRestart ? l.phase : sh.lfo[i].phaseAt(now);
  }

  for (int c = 0; c < config::kNumChannels; ++c) {
    ChannelVoice& cv = ch_[c];
    const ChannelPatch& cp = pp.patch.channels[c];
    const bool wasOn = cv.on;
    const float sg = pp.channelOn[c] ? channelSplitGain(cp, note_, velocity_) : 0.0f;
    if (sg <= 0.0f) {
      // v0.99.13: if mono retrigger crossed out of this channel's split zone,
      // keep it alive for one control period so control() ramps gains to zero
      // click-free before turning cv.on off.
      if (fromCurrent && wasOn &&
          (std::fabs(cv.gL) > 1e-6f || std::fabs(cv.gR) > 1e-6f || std::fabs(cv.gT) > 1e-6f)) {
        cv.on = true;
      } else {
        cv.on = false;
        cv.gL = cv.gR = cv.dgL = cv.dgR = cv.gT = cv.dgT = cv.gTEnd = 0.0f;
        cv.amp.reset(0.0f);
      }
      continue;
    }
    startChannel(pp, sh, c, fromCurrent && wasOn, now);
  }
  ctrlLeft_ = 0;  // control update on the next sample
}

void Voice::legatoTo(const PreparedPatch& pp, const EngineShared& sh, int note, double glideFrom, float glideMs,
                     const VoiceSyllable* syllable) {
  note_ = note;
  if (syllable) syllable_ = *syllable;
  pitchTarget_ = static_cast<double>(note);
  if (glideFrom >= 0.0 && glideMs > 0.0f) {
    pitch_ = glideFrom;
    glidePerSample_ = (pitchTarget_ - pitch_) / (glideMs * sampleRate_ / 1000.0);
  } else {
    pitch_ = pitchTarget_;
    glidePerSample_ = 0.0;
  }
  keyHeld_ = true;
  sustained_ = false;
  // v0.99.13: cross split boundaries cleanly in Mono Legato.
  bool zoneChanged = false;
  for (int c = 0; c < config::kNumChannels; ++c) {
    ChannelVoice& cv = ch_[c];
    if (cv.old) continue;
    const ChannelPatch& cp = pp.patch.channels[c];
    const float sg = pp.channelOn[c] ? channelSplitGain(cp, note_, velocity_) : 0.0f;
    if (!cv.on && sg > 0.0f) {
      startChannel(pp, sh, c, false, sh.now);
      zoneChanged = true;
    } else if (cv.on && sg <= 0.0f) {
      zoneChanged = true;
    }
  }
  if (zoneChanged) ctrlLeft_ = 0;
}

void Voice::steal(const NoteStart& ns) {
  pending_ = ns;
  pendingReleased_ = false;
  note_ = ns.note;
  age_ = ns.age;
  keyHeld_ = true;
  sustained_ = false;
  if (state_ == State::Idle) {
    state_ = State::Stealing;
    stealGain_ = stealTarget_ = 0.0f;
    ctrlLeft_ = 0;
    return;
  }
  dyingLen_ = dyingLeft_ = 0;  // already fading: from where it is
  if (state_ != State::Stealing) {
    state_ = State::Stealing;
    const double fade = std::max(1.0, config::kStealFadeMs * sampleRate_ / 1000.0);
    stealStep_ = static_cast<float>(kCtrl / fade);
    ctrlLeft_ = 0;
  }
}

void Voice::release(const PreparedPatch& pp, const EngineShared& sh) {
  keyHeld_ = false;
  sustained_ = false;
  if (state_ == State::Stealing) {
    pendingReleased_ = true;
    return;
  }
  if (state_ != State::Active) return;
  const EnvelopeRunner::Context ctx = envContext(pp, sh);
  for (int c = 0; c < config::kNumChannels; ++c) {
    if (ch_[c].on) ch_[c].amp.release(pp.patch.channels[c].amp.env, ctx);
  }
  uint32_t mask = pp.usedEnvMask;
  for (int i = 0; mask; ++i, mask >>= 1) {
    if (mask & 1u) env_[i].release(pp.patch.envelopes[i], ctx);
  }
}

void Voice::control(const PreparedPatch& pp, const EngineShared& sh, int64_t now) {
  // Voice stealing: when the fade has reached zero, start the pending note.
  if (state_ == State::Stealing) {
    stealGain_ = stealTarget_;
    if (stealGain_ <= 0.0f) {
      const bool rel = pendingReleased_;
      startNow(pp, sh, pending_, false, now);
      if (rel) release(pp, sh);
    } else {
      stealTarget_ = std::max(0.0f, stealGain_ - stealStep_);
    }
  }

  if (finishing_ && state_ == State::Active) {
    kill();
    return;
  }
  if (dyingLen_ > 0) {  // GRAND: given up for another note (fadeOut)
    if (dyingLeft_ == 0) {
      kill();
      return;
    }
    --dyingLeft_;
    stealTarget_ = 0.5f - 0.5f * std::cos(static_cast<float>(kPi) * static_cast<float>(dyingLeft_) / static_cast<float>(dyingLen_));
  }

  const EnvelopeRunner::Context ctx = envContext(pp, sh);
  float ampTarget[config::kNumChannels] = {};
  float splitGain[config::kNumChannels] = {};
  bool allDone = true;
  for (int c = 0; c < config::kNumChannels; ++c) {
    ChannelVoice& cv = ch_[c];
    if (!cv.on) continue;
    if (cv.old) {  // v0.97.1.4: fading after a morph (the old patch's channel)
      allDone = false;
      continue;
    }
    const float sg = channelSplitGain(pp.patch.channels[c], note_, velocity_);
    splitGain[c] = sg;
    if (sg <= 0.0f && std::fabs(cv.gL) < 1e-6f && std::fabs(cv.gR) < 1e-6f && std::fabs(cv.gT) < 1e-6f) {
      cv.on = false;
      cv.amp.reset(0.0f);
      cv.gL = cv.gR = cv.dgL = cv.dgR = cv.gT = cv.dgT = cv.gTEnd = 0.0f;
      continue;
    }
    ampTarget[c] = cv.amp.advance(pp.patch.channels[c].amp.env, ctx, kCtrl);
    if (!cv.amp.done() || sg <= 0.0f) {
      // A note that has died away by itself needs no voice, whatever its envelope does (GRAND).
      const ModeOps& mo = modeOps(pp.patch.channels[c].mode);
      if (sg <= 0.0f || !mo.finished || !mo.finished(cv.mode)) allDone = false;
    }
  }
  finishing_ = allDone;

  // Free envelopes (matrix sources and mode / slot references).
  uint32_t mask = pp.usedEnvMask;
  for (int i = 0; mask; ++i, mask >>= 1) {
    if (mask & 1u) envValue_[i] = env_[i].advance(pp.patch.envelopes[i], ctx, kCtrl);
  }

  // Modulation sources and matrix (values at the end of the period).
  if (pp.plan.numActive > 0) {
    auto set = [this](ModSource s, float v) { src_.v[static_cast<size_t>(s)] = v; };
    for (int i = 0; i < config::kNumFreeEnvelopes; ++i) {
      src_.v[static_cast<size_t>(ModSource::Env1) + i] = envValue_[i];
    }
    const int64_t tEnd = now + kCtrl;
    uint32_t lmask = pp.usedLfoMask;
    for (int i = 0; lmask; ++i, lmask >>= 1) {
      if (!(lmask & 1u)) continue;
      const LfoPatch& l = pp.patch.lfos[i];
      double phase;
      uint32_t salt;
      if (l.poly) {
        // Rate modulation (v0.7): per voice, from the matrix of the last
        // update (one control period behind).
        const float rm = mod_.v[static_cast<size_t>(ModDest::Lfo1Rate) + static_cast<size_t>(i)];
        lfoPhase_[i] += lfoRate(l, sh.tempo) / sampleRate_ * kCtrl * (rm != 0.0f ? std::exp2(kLfoRateModOctaves * rm) : 1.0);
        phase = lfoPhase_[i];
        salt = seed_ ^ (0x51ED27u * static_cast<uint32_t>(i + 1));
      } else {
        phase = sh.lfo[i].phaseAt(tEnd);
        salt = pp.patch.seed ^ (0x51ED27u * static_cast<uint32_t>(i + 1));
      }
      const PatchResources& activeRes = sh.activeRes ? *sh.activeRes : pp.res;
      float v = lfoValue(l, phase, salt, activeRes.wave(l.userWave));
      if (l.fadeMs > 0.0f) {
        const double fade = l.fadeMs * sampleRate_ / 1000.0;
        v *= static_cast<float>(std::min(1.0, static_cast<double>(tEnd - noteStart_) / fade));
      }
      src_.v[static_cast<size_t>(ModSource::Lfo1) + i] = v;
    }
    set(ModSource::Velocity, velocity_);
    set(ModSource::NoteNumber, (static_cast<float>(note_) - 60.0f) / 64.0f);
    set(ModSource::Aftertouch, sh.aftertouch);
    set(ModSource::ModWheel, sh.modWheel);
    set(ModSource::PitchBend, sh.pitchBend);
    set(ModSource::RandomPerNote, random_);
    set(ModSource::Sustain, sh.sustain);  // v0.99.18
    static const ModSource kExt[kExternalSourceCount] = {
        ModSource::ImuTiltX,         ModSource::ImuTiltY,  ModSource::ImuShake,
        ModSource::CameraBrightness, ModSource::CameraHue, ModSource::CameraMotion,
        ModSource::MicLevel};
    for (int i = 0; i < kExternalSourceCount; ++i) set(kExt[i], sh.external[static_cast<size_t>(i)]);
    src_.cc = sh.cc.data();
    evaluateModMatrix(pp.patch.matrix, pp.plan, src_, mod_);
  } else {
    mod_.clear();
  }
  std::array<ChannelMod, config::kNumChannels> cm;
  gatherChannelMods(mod_, cm);

  // Portamento.
  if (glidePerSample_ != 0.0) {
    pitch_ += glidePerSample_ * kCtrl;
    if ((glidePerSample_ > 0.0 && pitch_ >= pitchTarget_) ||
        (glidePerSample_ < 0.0 && pitch_ <= pitchTarget_)) {
      pitch_ = pitchTarget_;
      glidePerSample_ = 0.0;
    }
  }

  const double bend = static_cast<double>(sh.pitchBend) * sh.bendRange;
  for (int c = 0; c < config::kNumChannels; ++c) {
    ChannelVoice& cv = ch_[c];
    if (!cv.on) continue;
    if (cv.old) {
      // v0.97.1.4: a straight fade of the gains it had (reaching 0 at the end
      // of the last period), then the channel stops.
      if (cv.fadeLeft <= 0) {
        cv.on = false;
        cv.old = nullptr;
        cv.gL = cv.gR = cv.dgL = cv.dgR = cv.gT = cv.dgT = cv.gTEnd = 0.0f;
        continue;
      }
      const float k = static_cast<float>(cv.fadeLeft - 1) / static_cast<float>(cv.fadeLeft);
      cv.dgL = (cv.gL * k - cv.gL) * kInvCtrl;
      cv.dgR = (cv.gR * k - cv.gR) * kInvCtrl;
      cv.gT = cv.gTEnd;
      cv.gTEnd = cv.gT * k;
      cv.dgT = (cv.gTEnd - cv.gT) * kInvCtrl;
      --cv.fadeLeft;
      continue;
    }
    const ChannelPatch& cp = pp.patch.channels[c];

    const float level = clampf(cp.level + cm[c].level, 0.0f, 1.0f);
    const float velGain = 1.0f - cp.amp.velSens + cp.amp.velSens * velocity_;
    const float sg = splitGain[c];
    // v0.96.4: the gain before LEVEL / PAN / MUTE. A VOCODER channel sums its
    // carriers with it, mono (the engine applies LEVEL and PAN after the
    // synthesis); another channel's VOCODER listens with it (the tap).
    const float gPre = ampTarget[c] * velGain * sg * stealTarget_;
    const bool vocoder = cp.mode == SynthMode::Vocoder;
    const bool grand = cp.mode == SynthMode::Grand;  // the same, in stereo
    // v0.98.11.8: the mode's fixed trim (kModeTrimDb) on what goes out, not on gPre.
    float g = ampTarget[c] * level * velGain * sg * stealTarget_ * modeTrimGain(static_cast<int>(cp.mode));
    if (cp.mute) g = 0.0f;
    float pl, pr;
    panGains(cp.pan + cp.amp.pan + cm[c].pan, pl, pr);
    cv.dgL = ((vocoder || grand ? gPre : g * pl) - cv.gL) * kInvCtrl;
    cv.dgR = ((vocoder ? 0.0f : grand ? gPre : g * pr) - cv.gR) * kInvCtrl;
    cv.gT = cv.gTEnd;  // exact, whether or not the tap ran
    cv.gTEnd = gPre;
    cv.dgT = (gPre - cv.gT) * kInvCtrl;

    if (cv.atOnce) {
      cv.atOnce = false;
      cv.gL = cv.gR = cv.gT = gPre;
      cv.dgL = cv.dgR = cv.dgT = 0.0f;
    }

    const int chNote = cp.keyTrack ? note_ : static_cast<int>(cp.fixedNote);
    const double chPitch =
        (cp.keyTrack ? (pitch_ + cp.transpose + bend) : static_cast<double>(cp.fixedNote)) +
        cp.fine / 100.0 + cm[c].pitch;

    // GLITCH Chaos (SPEC 10.3): restore the parameters overridden at the
    // last update, then apply the overrides of the running event as the base
    // value (modulation is added on top).
    for (int k = 0; k < cv.chaosN; ++k) {
      const int i = cv.chaosParam[static_cast<size_t>(k)];
      const int s = cv.chaosSlot[static_cast<size_t>(k)];
      if (s < 0) {
        cv.live[static_cast<size_t>(i)] = cp.params[static_cast<size_t>(i)];
      } else {
        cv.slotLive[static_cast<size_t>(s)][static_cast<size_t>(i)] = cp.slots[s].params[static_cast<size_t>(i)];
      }
    }
    cv.chaosN = 0;
    const ChaosState* chaos = (sh.chaos && sh.chaos->activeAt(now)) ? sh.chaos : nullptr;
    if (chaos) {
      for (int k = 0; k < chaos->count; ++k) {
        const ChaosOverride& o = chaos->items[static_cast<size_t>(k)];
        if (o.channel != c) continue;
        if (o.slot < 0) {
          cv.live[static_cast<size_t>(o.param)] = o.value;
        } else {
          cv.slotLive[static_cast<size_t>(o.slot)][static_cast<size_t>(o.param)] = o.value;
        }
        cv.chaosParam[static_cast<size_t>(cv.chaosN)] = o.param;
        cv.chaosSlot[static_cast<size_t>(cv.chaosN)] = o.slot;
        ++cv.chaosN;
      }
    }
    auto baseValue = [&](int slot, int i) {
      float b = slot < 0 ? cp.params[static_cast<size_t>(i)] : cp.slots[slot].params[static_cast<size_t>(i)];
      if (chaos) {
        for (int k = 0; k < chaos->count; ++k) {
          const ChaosOverride& o = chaos->items[static_cast<size_t>(k)];
          if (o.channel == c && o.slot == slot && o.param == i) b = o.value;
        }
      }
      return b;
    };

    // Mode: apply the modulation targets to the live parameters.
    const ModeOps& mo = modeOps(cp.mode);
    const ParamLayout& ml = *mo.layout;
    for (int k = 0; k < kModeTargets; ++k) {
      const int i = ml.target(k, cp.params.data());
      if (i < 0) continue;
      cv.live[static_cast<size_t>(i)] = ml.modulate(i, baseValue(-1, i), cm[c].mode[static_cast<size_t>(k)]);
    }
    const PatchResources& activeRes = sh.activeRes ? *sh.activeRes : pp.res;
    ModeContext mc;
    mc.sampleRate = sampleRate_;
    mc.tempo = sh.tempo;
    mc.note = chNote;
    mc.velocity = velocity_;
    mc.pitch = chPitch;
    mc.keyPitch = channelKeyPitch(cp, pitchTarget_);
    mc.period = kCtrl;
    mc.params = cv.live.data();
    mc.env = envValue_.data();
    mc.res = &activeRes;
    mc.seed = seed_ * 2654435761u + static_cast<uint32_t>(c) * 97u;
    mc.held = keyHeld_ || sustained_ || dyingLen_ > 0;
    mc.heldKeys = sh.heldKeys;
    mc.time = now;
    mc.patchSeed = pp.patch.seed;
    mc.live = &sh.live;
    mc.shared = sh.modeShared;
    mc.slot = index_ * config::kNumChannels + c;
    mc.hasSyllable = syllable_.on;
    mc.syllable = syllable_.syllable;
    mc.syllableSerial = syllable_.serial;
    mc.syllableLegato = syllable_.legato;
    mo.control(cv.mode, mc);

    // Processing slots.
    for (int s = 0; s < config::kNumProcSlots; ++s) {
      const ProcSlotPatch& sp = cp.slots[s];
      if (sp.type == ProcType::Off || isChannelLevelProc(sp.type) || finishedByEngine(cp.mode)) continue;  // VOCODER: the slots run after the synthesis
      const ProcOps& po = procOps(sp.type);
      const ParamLayout& pl2 = *po.layout;
      for (int k = 0; k < kProcTargets; ++k) {
        const int i = pl2.targets[static_cast<size_t>(k)];
        if (i < 0) continue;
        cv.slotLive[s][static_cast<size_t>(i)] =
            pl2.modulate(i, baseValue(s, i), cm[c].slot[s][static_cast<size_t>(k)]);
      }
      ProcContext pc;
      pc.sampleRate = sampleRate_;
      pc.note = chNote;
      pc.velocity = velocity_;
      pc.pitch = chPitch;
      pc.period = kCtrl;
      pc.params = cv.slotLive[s].data();
      pc.res = &activeRes;
      po.control(cv.slot[s], pc);
    }
  }
}

void Voice::render(const PreparedPatch& pp, const EngineShared& sh, const ChannelBuses& buses,
                   int offset, int n) {
  while (n > 0 && state_ != State::Idle) {
    if (ctrlLeft_ <= 0) {
      control(pp, sh, sh.blockStart + offset);
      ctrlLeft_ = kCtrl;
      if (state_ == State::Idle) return;
    }
    const int m = std::min(n, ctrlLeft_);
    for (int c = 0; c < config::kNumChannels; ++c) {
      ChannelVoice& cv = ch_[c];
      if (!cv.on) continue;
      // v0.97.1.4: a channel fading after a morph renders with its old patch.
      const PreparedPatch& cpp = cv.old ? *cv.old : pp;
      const PatchResources& cres = (!cv.old && sh.activeRes) ? *sh.activeRes : cpp.res;
      const ChannelPatch& cp = cpp.patch.channels[c];
      float* bl = bufL_.data();
      float* br = bufR_.data();
      const ModeOps& mo = modeOps(cp.mode);
      float* board = mo.renderSend ? buses.board[c] : nullptr;
      bool stereo = true;
      if (board) mo.renderSend(cv.mode, cres, bl, br, bufS_.data(), m);
      else stereo = mo.render(cv.mode, cres, bl, br, m);
      for (int s = 0; s < config::kNumProcSlots; ++s) {
        const ProcType t = cp.slots[s].type;
        if (t == ProcType::Off || isChannelLevelProc(t) || finishedByEngine(cp.mode)) continue;
        procOps(t).process(cv.slot[s], cres, bl, stereo ? br : nullptr, m);
      }
      if (board) {
        // GRAND: the send, and only the weight for a VOCODER that listens (Engine::processGrand
        // gives it the finished sound).
        float* tw = buses.tap[c] && buses.tapW[c] ? buses.tapW[c] + offset : nullptr;
        board += offset;
        float gt = cv.gT;
        for (int i = 0; i < m; ++i) {
          board[i] += bufS_[static_cast<size_t>(i)] * gt;
          if (tw) tw[i] += cp.keyTrack ? gt * gt : gt;
          gt += cv.dgT;
        }
        cv.gT = gt;
      } else if (float* t = buses.tap[c]) {
        t += offset;
        float* tw = buses.tapW[c] ? buses.tapW[c] + offset : nullptr;
        float gt = cv.gT;
        const float dt = cv.dgT;
        const bool sqW = cp.keyTrack;
        for (int i = 0; i < m; ++i) {
          t[i] += (stereo ? 0.5f * (bl[i] + br[i]) : bl[i]) * gt;
          if (tw) tw[i] += sqW ? gt * gt : gt;
          gt += dt;
        }
        cv.gT = gt;
      }
      float* l = buses.l[c] + offset;
      float* r = buses.r[c] + offset;
      float gl = cv.gL, gr = cv.gR;
      const float dl = cv.dgL, dr = cv.dgR;
      if (stereo) {
        for (int i = 0; i < m; ++i) {
          l[i] += bl[i] * gl;
          r[i] += br[i] * gr;
          gl += dl;
          gr += dr;
        }
      } else {
        for (int i = 0; i < m; ++i) {
          const float x = bl[i];
          l[i] += x * gl;
          r[i] += x * gr;
          gl += dl;
          gr += dr;
        }
      }
      cv.gL = gl;
      cv.gR = gr;
    }
    ctrlLeft_ -= m;
    offset += m;
    n -= m;
  }
}

}  // namespace og
