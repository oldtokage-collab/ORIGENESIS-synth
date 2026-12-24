#include "perform/looper.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>

namespace og {

namespace {
inline int64_t dueSample(double t) { return static_cast<int64_t>(std::ceil(t - 1e-9)); }
}  // namespace

const char* looperSourceName(LooperSource s) {
  switch (s) {
    case LooperSource::Synth: return "SYNTH";
    case LooperSource::Mic: return "MIC";
    case LooperSource::SynthMic: return "SYNTH+MIC";
  }
  return "SYNTH";
}

const char* looperLengthName(LooperLength l) {
  switch (l) {
    case LooperLength::Bars1: return "1 BAR";
    case LooperLength::Bars2: return "2 BARS";
    case LooperLength::Bars4: return "4 BARS";
    case LooperLength::Bars8: return "8 BARS";
    case LooperLength::Free: return "FREE";
  }
  return "2 BARS";
}

int looperBarsOf(LooperLength l) {
  switch (l) {
    case LooperLength::Bars1: return 1;
    case LooperLength::Bars2: return 2;
    case LooperLength::Bars4: return 4;
    case LooperLength::Bars8: return 8;
    case LooperLength::Free: return 0;
  }
  return 2;
}

LooperLength looperLengthForBars(int bars) {
  switch (bars) {
    case 1: return LooperLength::Bars1;
    case 2: return LooperLength::Bars2;
    case 4: return LooperLength::Bars4;
    case 8: return LooperLength::Bars8;
    default: return LooperLength::Free;
  }
}

int fitLooperBars(int wantedBars, double bpm, double maxSeconds) {
  const double safeBpm = std::max(20.0, bpm);
  static constexpr int kChoices[4] = {8, 4, 2, 1};
  for (int b : kChoices) {
    if (b > wantedBars) continue;
    if (static_cast<double>(b) * 4.0 * 60.0 / safeBpm <= maxSeconds + 1e-6) return b;
  }
  return 1;
}

const char* looperQuantizeName(LooperQuantize q) {
  switch (q) {
    case LooperQuantize::Off: return "OFF";
    case LooperQuantize::Beat: return "BEAT";
    case LooperQuantize::Bar: return "BAR";
  }
  return "BEAT";
}

const char* looperClickName(LooperClick c) {
  switch (c) {
    case LooperClick::Off: return "OFF";
    case LooperClick::Rec: return "REC";
    case LooperClick::On: return "ON";
  }
  return "OFF";
}

const char* looperCountInName(LooperCountIn c) {
  switch (c) {
    case LooperCountIn::Off: return "OFF";
    case LooperCountIn::Bar1: return "1 BAR";
  }
  return "OFF";
}

void applyLooperField(LooperSettings& s, LooperField f, float value) {
  const int iv = static_cast<int>(std::lround(value));
  switch (f) {
    case LooperField::Source:
      s.source = static_cast<LooperSource>(std::clamp(iv, 0, kLooperSourceCount - 1));
      break;
    case LooperField::Length:
      s.length = static_cast<LooperLength>(std::clamp(iv, 0, kLooperLengthCount - 1));
      break;
    case LooperField::Quantize:
      s.quantize = static_cast<LooperQuantize>(std::clamp(iv, 0, kLooperQuantizeCount - 1));
      break;
    case LooperField::Feedback:
      s.feedback = std::clamp(iv, 0, 100);
      break;
    case LooperField::Level:
      s.level = std::clamp(iv, 0, 100);
      break;
    case LooperField::Mute:
      s.mute = value >= 0.5f;
      break;
    case LooperField::Click:
      s.click = static_cast<LooperClick>(std::clamp(iv, 0, kLooperClickCount - 1));
      break;
    case LooperField::ClickLevel:
      s.clickLevel = std::clamp(iv, 0, 100);
      break;
    case LooperField::CountIn:
      s.countIn = static_cast<LooperCountIn>(std::clamp(iv, 0, kLooperCountInCount - 1));
      break;
  }
}

void Looper::prepare(double sampleRate) {
  sampleRate_ = std::max(8000.0, sampleRate);
  smoothCoef_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.004 * sampleRate_)));
  decayN_ = -1;
  preWritePos_ = 0;
  preFilled_ = 0;
  reset();
}

void Looper::reset() {
  adoptStorage();
  state_ = LooperState::Empty;
  waitStart_ = -1;
  waitNote_ = false;
  waitClock_ = false;
  waitClockBeat_ = false;
  waitArpBar_ = false;
  waitFreeGrid_ = false;
  waitBeat_ = false;
  recIntoOverdub_ = false;
  countOrigin_ = -1;
  pickupStart_ = -1;
  pickupLen_ = 0;
  len_ = 0;
  recTargetLen_ = 0;
  writePos_ = 0;
  playPos_ = 0;
  recBars_ = 0;
  lay_ = LooperLayers{};
  fillCursor_ = 0;
  layers_ = 0;
  hasUndo_ = false;
  odArmed_ = false;
  seamPos_ = -1;
  seamLen_ = 0;
  seamLinear_ = false;
  seamApplyN_ = 0;
  outGain_ = 0.0f;
  muteGain_ = set_.mute ? 0.0f : 1.0f;
  levelGain_ = static_cast<float>(set_.level) * 0.01f;
  odGain_ = 0.0f;
  odClosing_ = false;
  undoXfLeft_ = 0;
  clearFadeLeft_ = 0;
  lastOutL_ = lastOutR_ = 0.0f;
  hasDeferredCmd_ = false;
  waveScanCol_ = 0;
  waveDirtyCols_ = 0;
  ++serial_;
  for (auto& w : pub_.wave) w.store(0, std::memory_order_relaxed);
  publishAtomics();
}

void Looper::adoptStorage() {
  LooperStorage* s = storageIn_.exchange(nullptr, std::memory_order_acq_rel);
  if (s) {
    storage_ = s;
    preWritePos_ = 0;
    preFilled_ = 0;
    pub_.storage.store(s, std::memory_order_release);
  }
}

void Looper::setSettings(const LooperSettings& s) {
  if (s.source != set_.source || (s.quantize == LooperQuantize::Off && set_.quantize != LooperQuantize::Off)) {
    preWritePos_ = 0;
    preFilled_ = 0;
  }
  set_ = s;
  pub_.muted.store(set_.mute, std::memory_order_relaxed);
}

void Looper::pushPreRoll(float inL, float inR) {
  // v0.98.9.3 (C2): also during the count-in, for the pickup at its end.
  if (!storage_ || storage_->maxPreFrames <= 0 ||
      (set_.quantize == LooperQuantize::Off && state_ != LooperState::CountIn))
    return;
  int16_t* dst = storage_->preRoll.data() + 2 * preWritePos_;
  dst[0] = floatToLooperQ14(inL);
  dst[1] = floatToLooperQ14(inR);
  if (++preWritePos_ >= storage_->maxPreFrames) preWritePos_ = 0;
  if (preFilled_ < storage_->maxPreFrames) ++preFilled_;
}

float Looper::peakDecay(int n) {
  if (n != decayN_) {
    decayN_ = n;
    decay_ = std::exp(-static_cast<float>(n) / (0.08f * static_cast<float>(sampleRate_)));
  }
  return decay_;
}

void Looper::startClearFade() {
  if (std::fabs(lastOutL_) > 1e-6f || std::fabs(lastOutR_) > 1e-6f) {
    clearFadeLeft_ = kLooperFadeFrames;
  }
}

void Looper::stopPlayback() {
  finishSeam();  // v0.98.9.3 (P2): what cycle 1 gathered so far, faded out by its end
  odClosing_ = false;
  odGain_ = 0.0f;
  odArmed_ = false;
  startClearFade();
  state_ = LooperState::Stop;
  outGain_ = 0.0f;
  publishAtomics();
}

void Looper::consolidateStep(int budget) {
  if (!storage_ || len_ <= 0) return;
  if (lay_.prevPending) {
    int16_t* dst = storage_->plane[lay_.base].data();
    const int16_t* src = storage_->plane[lay_.write].data();
    const int64_t end = std::min(len_, lay_.prevFill + static_cast<int64_t>(budget));
    for (int64_t p = lay_.prevFill; p < end; ++p) {
      if (!LooperLayers::inRun(p, lay_.prevOdStart, lay_.prevOdWritten, len_) && !lay_.written(p)) {
        dst[2 * p] = src[2 * p];
        dst[2 * p + 1] = src[2 * p + 1];
      }
    }
    lay_.prevFill = end;
    if (end >= len_) {
      lay_.prevPending = false;
      if (odArmed_) beginOverdub();
    }
    return;
  }
  if (fillCursor_ >= len_ || lay_.odWritten <= 0) return;
  int16_t* dst = storage_->plane[lay_.write].data();
  const int16_t* src = storage_->plane[lay_.base].data();
  const int64_t end = std::min(len_, fillCursor_ + static_cast<int64_t>(budget));
  for (int64_t p = fillCursor_; p < end; ++p) {
    if (!lay_.written(p)) {
      dst[2 * p] = src[2 * p];
      dst[2 * p + 1] = src[2 * p + 1];
    }
  }
  fillCursor_ = end;
}

void Looper::startRecAt(double tempoNow, int keepPickup) {
  if (!storage_ || storage_->maxFrames <= 0) return;
  waitStart_ = -1;
  waitNote_ = false;
  waitClock_ = false;
  waitClockBeat_ = false;
  waitArpBar_ = false;
  waitFreeGrid_ = false;
  waitBeat_ = false;
  countOrigin_ = -1;
  pickupStart_ = -1;
  pickupLen_ = keepPickup;
  recIntoOverdub_ = false;
  recTempo_ = std::max(20.0, tempoNow);
  const int wanted = looperBarsOf(set_.length);
  if (wanted > 0) {
    recBars_ = fitLooperBars(wanted, recTempo_, kLooperMaxSeconds);
    const double frames = static_cast<double>(recBars_) * 4.0 * 60.0 / recTempo_ * sampleRate_;
    recTargetLen_ = std::clamp<int64_t>(dueSample(frames), 64, storage_->maxFrames);
  } else {
    recBars_ = 0;
    recTargetLen_ = storage_->maxFrames;
  }
  len_ = 0;
  writePos_ = 0;
  playPos_ = 0;
  lay_ = LooperLayers{};
  fillCursor_ = 0;
  layers_ = 1;
  hasUndo_ = false;
  odArmed_ = false;
  seamPos_ = -1;
  outGain_ = 0.0f;
  odGain_ = 0.0f;
  odClosing_ = false;
  undoXfLeft_ = 0;
  state_ = LooperState::Rec;
  for (auto& w : pub_.wave) w.store(0, std::memory_order_relaxed);
  ++serial_;
  publishAtomics();
}

void Looper::startRecWithPreRoll(double tempoNow, int preFrames) {
  startRecAt(tempoNow, 0);
  if (state_ != LooperState::Rec || !storage_ || preFrames <= 0) return;
  const int copyN = static_cast<int>(
      std::min<int64_t>(preFrames, std::min<int64_t>(preFilled_, std::min<int64_t>(storage_->maxPreFrames, recTargetLen_ - 1))));
  if (copyN <= 0) return;
  const int cap = storage_->maxPreFrames;
  const int startIdx = (preWritePos_ - copyN + cap * 2) % cap;
  int16_t* dst = storage_->plane[0].data();
  const int16_t* src = storage_->preRoll.data();
  for (int i = 0; i < copyN; ++i) {
    const int k = (startIdx + i) % cap;
    dst[2 * i] = src[2 * k];
    dst[2 * i + 1] = src[2 * k + 1];
    const int col = std::clamp(static_cast<int>(static_cast<int64_t>(i) * kLooperWaveCols / std::max<int64_t>(1, recTargetLen_)),
                               0, kLooperWaveCols - 1);
    const float pk = std::max(std::fabs(looperQ14ToFloat(dst[2 * i])), std::fabs(looperQ14ToFloat(dst[2 * i + 1])));
    const uint8_t pk8 = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(pk * 255.0f)), 0, 255));
    if (pk8 > pub_.wave[static_cast<size_t>(col)].load(std::memory_order_relaxed))
      pub_.wave[static_cast<size_t>(col)].store(pk8, std::memory_order_relaxed);
  }
  writePos_ = copyN;
  publishAtomics();
}

void Looper::capturePickupAtRecStart(int64_t recSample, double tempoNow) {
  int keep = 0;
  if (pickupStart_ >= 0 && recSample > pickupStart_ && storage_ && storage_->maxPreFrames > 0) {
    const int want = static_cast<int>(
        std::min<int64_t>(recSample - pickupStart_, std::min<int64_t>(preFilled_, storage_->maxPreFrames)));
    if (want > 0) {
      const int cap = storage_->maxPreFrames;
      const int startIdx = (preWritePos_ - want + cap * 2) % cap;
      int16_t* dst = storage_->pickup.data();
      const int16_t* src = storage_->preRoll.data();
      for (int i = 0; i < want; ++i) {
        const int k = (startIdx + i) % cap;
        dst[2 * i] = src[2 * k];
        dst[2 * i + 1] = src[2 * k + 1];
      }
      keep = want;
    }
  }
  startRecAt(tempoNow, keep);
}

Looper::StepResult Looper::beginQuantizedStart(int64_t now, double tempoNow, const LooperGrid& grid) {
  StepResult r;
  if (!storage_ || storage_->maxFrames <= 0) return r;
  if (set_.quantize == LooperQuantize::Off || !grid.audible) {
    startRecAt(tempoNow, 0);
    r.startedTransport = true;
    r.rebaseFreeGrid = !grid.arpRunning && !grid.onClock;
    return r;
  }
  const bool byBar = set_.quantize == LooperQuantize::Bar;
  const int64_t prevB = byBar ? grid.prevBar : grid.prevBeat;
  const int64_t nextB = byBar ? grid.nextBarGrid : grid.nextBeat;
  if (prevB < 0 || nextB <= now) {
    startRecAt(tempoNow, 0);
    r.startedTransport = true;
    return r;
  }
  const int64_t pastDist = now - prevB;
  const int64_t futDist = nextB - now;
  const double beatFrames = 60.0 / std::max(20.0, tempoNow) * sampleRate_;
  // Q5(a): BEAT max = min(0.3 s, 0.5 beat); BAR max = min(0.3 s, 0.5 bar = 2 beats).
  const int64_t maxPre = std::min<int64_t>(
      storage_->maxPreFrames,
      static_cast<int64_t>(std::llround((byBar ? 2.0 : 0.5) * beatFrames)));

  // Wait for nextB. v0.98.9.3 (G2): a wait on the free grid follows tempo changes
  // (Engine::runPerform retimes it); (P3) the notice says whether it is a beat or a bar.
  auto waitForNext = [&](bool keepPickup) {
    state_ = LooperState::Waiting;
    waitStart_ = grid.onClock ? -1 : nextB;
    waitNote_ = false;
    waitClock_ = grid.onClock && byBar;
    waitClockBeat_ = grid.onClock && !byBar;
    waitArpBar_ = grid.arpRunning && byBar;
    waitFreeGrid_ = !grid.onClock && !grid.arpRunning;
    waitFreeBar_ = byBar;
    waitBeat_ = !byBar;
    // Q4: keep [now, nextB) for the loop-tail pickup when it is short enough.
    pickupStart_ = (keepPickup && futDist <= maxPre) ? now : -1;
    recIntoOverdub_ = false;
    recBars_ = set_.length == LooperLength::Free
                   ? 0
                   : fitLooperBars(looperBarsOf(set_.length), std::max(20.0, tempoNow), kLooperMaxSeconds);
    publishAtomics();
    return r;
  };

  if (pastDist <= futDist) {
    if (pastDist == 0) {
      startRecAt(tempoNow, 0);
      r.startedTransport = true;
      return r;
    }
    // v0.98.9.3 (P1): never from the past when CLOCK OUT is about to send MIDI Start
    // (the receiver would start late by pastDist for good): the next boundary instead.
    if (!grid.clockOut && pastDist <= maxPre && pastDist <= preFilled_) {
      startRecWithPreRoll(tempoNow, static_cast<int>(pastDist));
      r.startedTransport = true;
      return r;
    }
    // Further back than preroll holds (or CLOCK OUT): wait for the next boundary.
    return waitForNext(grid.clockOut);
  }

  // Nearest boundary is in the future: align Beat 1 to nextB.
  return waitForNext(true);
}

void Looper::finishRecToPlay(int64_t finalLen, int64_t extraRecorded) {
  if (!storage_ || finalLen <= 0) {
    reset();
    return;
  }
  len_ = std::clamp<int64_t>(finalLen, 64, storage_->maxFrames);
  int16_t* p0 = storage_->plane[0].data();
  const int pickupN = static_cast<int>(std::min<int64_t>(pickupLen_, len_ / 2));
  pickupLen_ = 0;

  if (pickupN > 0) {
    // v0.98.9.2 (Q4) .. v0.98.9.3 (P2): add the early pickup [t_0, t_B) into the loop tail
    // [len_ - pickupN, len_ - 1] (faded in over its first samples) on top of the take's own
    // tail, which is kept whole: pickup[pickupN - 1] = in(t_B - 1) leads into
    // plane[0][0] = in(t_B) (v0.98.9.2 faded the tail to silence over its last 64 samples).
    const int16_t* pk = storage_->pickup.data();
    const int mIn = std::min(kLooperSeamFrames, pickupN);
    for (int k = 0; k < pickupN; ++k) {
      const float inFade = k < mIn ? (static_cast<float>(k) + 0.5f) / static_cast<float>(mIn) : 1.0f;
      const int64_t pos = len_ - pickupN + k;
      for (int c = 0; c < 2; ++c) {
        const float oldV = looperQ14ToFloat(p0[2 * pos + c]);
        const float puV = looperQ14ToFloat(pk[2 * k + c]);
        p0[2 * pos + c] = floatToLooperQ14(oldV + puV * inFade);
      }
    }
  } else {
    // No pickup: nothing in the tail leads into the head, which fades in over 64 samples.
    const int m = static_cast<int>(std::min<int64_t>(kLooperSeamFrames, len_));
    for (int k = 0; k < m; ++k) {
      const float a = (static_cast<float>(k) + 0.5f) / static_cast<float>(m);
      for (int c = 0; c < 2; ++c) p0[2 * k + c] = floatToLooperQ14(a * looperQ14ToFloat(p0[2 * k + c]));
    }
  }
  // v0.98.9.3 (P2): the seam. What sounded past the take's end (the extra frames of a late
  // press, then the live input of cycle 1) is added into the head, fading out over up to
  // 0.3 s (the preroll's length, at most half the loop), with or without a pickup, so a note
  // held across the end rings on into the head instead of stopping 64 samples after the
  // wrap. Into an OVERDUB (REC -> OVERDUB) only 64 samples, linear: the overdub records
  // the live input itself from there.
  seamLinear_ = recIntoOverdub_;
  seamLen_ = seamLinear_ ? std::min<int64_t>(kLooperSeamFrames, len_)
                         : std::min<int64_t>(storage_->maxPreFrames, len_ / 2);
  const int64_t extra = std::max<int64_t>(0, extraRecorded);
  const int64_t pre = std::min(extra, seamLen_);
  seamApplyN_ = 0;
  if (seamLinear_) {
    for (int64_t k = 0; k < pre; ++k) {
      const float g = 1.0f - (static_cast<float>(k) + 0.5f) / static_cast<float>(seamLen_);
      for (int c = 0; c < 2; ++c) {
        const float tail = looperQ14ToFloat(p0[2 * (len_ + k) + c]);
        const float head = looperQ14ToFloat(p0[2 * k + c]);
        p0[2 * k + c] = floatToLooperQ14(head + g * tail);
      }
    }
  } else {
    int16_t* sb = storage_->pickup.data();  // free again: the pickup is baked above
    for (int64_t k = 0; k < 2 * pre; ++k) sb[k] = p0[2 * len_ + k];
  }
  playPos_ = extra % len_;
  seamPos_ = extra < seamLen_ ? extra : -1;
  if (seamPos_ < 0 && !seamLinear_) applySeam(pre);
  // The loop's output starts from silence: a ramp where the head starts at full level.
  outGain_ = (pickupN > 0 || extra > 0) ? 0.0f : 1.0f;
  lay_ = LooperLayers{};
  lay_.len = len_;
  fillCursor_ = len_;
  layers_ = 1;
  hasUndo_ = false;
  odArmed_ = false;
  waveScanCol_ = 0;
  waveDirtyCols_ = kLooperWaveCols;
  ++serial_;
  if (recIntoOverdub_) {
    recIntoOverdub_ = false;
    state_ = LooperState::Play;
    beginOverdub();
  } else {
    state_ = LooperState::Play;
  }
  publishAtomics();
}

void Looper::applySeam(int64_t n) {
  if (!storage_ || n <= 0) return;
  n = std::min<int64_t>(n, std::min<int64_t>(len_, storage_->maxPreFrames));
  int16_t* p0 = storage_->plane[0].data();
  const int16_t* sb = storage_->pickup.data();
  // g(k) = 0.5 + 0.5 cos(pi (k + 0.5) / n) by rotation (no cos per sample on the audio thread).
  const double step = 3.141592653589793 / static_cast<double>(n);
  const double cr = std::cos(step), sr = std::sin(step);
  double cs = std::cos(0.5 * step), sn = std::sin(0.5 * step);
  for (int64_t k = 0; k < n; ++k) {
    const float g = static_cast<float>(0.5 + 0.5 * cs);
    for (int c = 0; c < 2; ++c) {
      const float head = looperQ14ToFloat(p0[2 * k + c]);
      p0[2 * k + c] = floatToLooperQ14(head + g * looperQ14ToFloat(sb[2 * k + c]));
    }
    const double nc = cs * cr - sn * sr;
    sn = sn * cr + cs * sr;
    cs = nc;
  }
  ++serial_;
  waveScanCol_ = 0;
  waveDirtyCols_ = kLooperWaveCols;
}

void Looper::finishSeam() {
  if (seamLinear_) {
    seamPos_ = -1;
    return;
  }
  const int64_t n = seamApplyN_ > 0 ? seamApplyN_ : std::max<int64_t>(0, seamPos_);
  seamPos_ = -1;
  seamApplyN_ = 0;
  if (n > 0) applySeam(n);
}

void Looper::beginOverdub() {
  if (!storage_ || len_ <= 0) return;
  // v0.98.9.3 (P2): an OVERDUB started during cycle 1's tail records the live input itself:
  // what was gathered goes into the head now, before the layers start.
  if (!seamLinear_) finishSeam();
  if (lay_.prevPending && (lay_.undone || lay_.odWritten > 0)) {
    odArmed_ = true;
    publishAtomics();
    return;
  }
  odArmed_ = false;
  if (lay_.undone) {
    lay_.undone = false;
  } else if (lay_.odWritten > 0) {
    if (fillCursor_ < len_) {
      lay_.prevPending = true;
      lay_.prevFill = fillCursor_;
      lay_.prevOdStart = lay_.odStart;
      lay_.prevOdWritten = lay_.odWritten;
    }
    lay_.base = lay_.write;
    lay_.write = 1 - lay_.base;
  } else {
    lay_.write = 1 - lay_.base;
  }
  lay_.odStart = playPos_;
  lay_.odWritten = 0;
  fillCursor_ = 0;
  hasUndo_ = true;
  ++layers_;
  odGain_ = 0.0f;
  odClosing_ = false;
  state_ = LooperState::Overdub;
  outGain_ = 1.0f;
  ++serial_;
  publishAtomics();
}

Looper::StepResult Looper::commandEx(LooperCommand cmd, int64_t now, double tempoNow, const LooperGrid& grid) {
  Busy busy(*this);
  adoptStorage();
  StepResult res;
  if (exportHold_.load(std::memory_order_seq_cst)) {
    if (cmd == LooperCommand::PlayStop && state_ == LooperState::Play) {
      stopPlayback();
      return res;
    }
    hasDeferredCmd_ = true;
    deferredCmd_ = cmd;
    deferredTempo_ = tempoNow;
    deferredGrid_ = grid;
    return res;
  }

  switch (cmd) {
    case LooperCommand::Trigger: {
      switch (state_) {
        case LooperState::Empty: {
          if (!storage_ || storage_->maxFrames <= 0) return res;
          // v0.98.9.2 (§2): 1-bar count-in when ARP/STEP is stopped and external clock is inactive.
          if (set_.countIn == LooperCountIn::Bar1 && !grid.arpRunning && !grid.onClock) {
            state_ = LooperState::CountIn;
            countOrigin_ = now;
            countTempo_ = std::max(20.0, tempoNow);
            const int64_t barLen = std::max<int64_t>(64, dueSample(4.0 * 60.0 / countTempo_ * sampleRate_));
            waitStart_ = now + barLen;
            waitNote_ = false;
            waitClock_ = false;
            waitClockBeat_ = false;
            waitArpBar_ = false;
            waitFreeGrid_ = false;
            waitBeat_ = false;
            // v0.98.9.3 (C2): the pickup at the count-in's end, as QUANTIZE = BAR keeps it
            // (min(0.3 s, 2 beats)); the preroll fills during the count-in even with QUANTIZE = OFF.
            if (set_.quantize == LooperQuantize::Off) {
              preWritePos_ = 0;
              preFilled_ = 0;
            }
            pickupStart_ = std::max(now, waitStart_ - std::min<int64_t>(
                                                         storage_->maxPreFrames,
                                                         static_cast<int64_t>(std::llround(2.0 * 60.0 / countTempo_ * sampleRate_))));
            pickupLen_ = 0;
            recIntoOverdub_ = false;
            recBars_ = set_.length == LooperLength::Free
                           ? 0
                           : fitLooperBars(looperBarsOf(set_.length), countTempo_, kLooperMaxSeconds);
            publishAtomics(now);
            res.rebaseFreeGrid = true;
            return res;
          }
          if (set_.length == LooperLength::Free) {
            return beginQuantizedStart(now, tempoNow, grid);
          }
          const int bars = fitLooperBars(looperBarsOf(set_.length), std::max(20.0, tempoNow), kLooperMaxSeconds);
          auto wait = [&](int64_t at, bool note, bool clock, bool arpBar) {
            state_ = LooperState::Waiting;
            waitStart_ = at;
            waitNote_ = note;
            waitClock_ = clock;
            waitClockBeat_ = false;
            waitArpBar_ = arpBar;
            pickupStart_ = -1;
            recIntoOverdub_ = false;
            recBars_ = bars;
            publishAtomics();
          };
          if (grid.onClock) {
            wait(-1, false, true, false);
            return res;
          }
          if (grid.arpRunning && grid.nextBar >= 0) {
            if (grid.nextBar <= now) {
              startRecAt(tempoNow, 0);
              res.startedTransport = true;
              return res;
            }
            wait(grid.nextBar, false, false, true);
            return res;
          }
          if (set_.source == LooperSource::Mic) {
            return beginQuantizedStart(now, tempoNow, grid);
          }
          wait(-1, true, false, false);
          if (!grid.audible) res.rebaseFreeGrid = true;  // CLICK = ON starts Beat 1 right on entering Waiting
          return res;
        }
        case LooperState::CountIn:
          // v0.98.9.2 (§2): pressing fn+Q again during count-in cancels to EMPTY.
          reset();
          return res;
        case LooperState::Waiting:
          // Second press while waiting starts recording at once.
          startRecAt(tempoNow, 0);
          res.startedTransport = true;
          res.rebaseFreeGrid = !grid.arpRunning && !grid.onClock;
          return res;
        case LooperState::Rec: {
          if (set_.length != LooperLength::Free) {
            recIntoOverdub_ = !recIntoOverdub_;
            publishAtomics();
            return res;
          }
          if (writePos_ < 64) {
            reset();
            return res;
          }
          if (set_.quantize == LooperQuantize::Off || recTargetLen_ < storage_->maxFrames) {
            finishRecToPlay(writePos_, 0);
            return res;
          }
          const double unit = (set_.quantize == LooperQuantize::Bar ? 4.0 : 1.0) * 60.0 / recTempo_ * sampleRate_;
          const int maxUnits = std::max(1, static_cast<int>(std::floor(static_cast<double>(storage_->maxFrames) / unit + 1e-9)));
          const int units = std::clamp(static_cast<int>(std::llround(static_cast<double>(writePos_) / unit)), 1, maxUnits);
          const int64_t target = std::clamp<int64_t>(dueSample(units * unit), 64, storage_->maxFrames);
          if (set_.quantize == LooperQuantize::Bar) recBars_ = units;
          if (target > writePos_) {
            recTargetLen_ = target;
          } else {
            finishRecToPlay(target, writePos_ - target);
          }
          return res;
        }
        case LooperState::Play:
          if (odArmed_) {
            odArmed_ = false;
            publishAtomics();
            return res;
          }
          beginOverdub();
          return res;
        case LooperState::Overdub:
          odClosing_ = !odClosing_;
          return res;
        case LooperState::Stop:
          playPos_ = 0;
          outGain_ = 0.0f;
          state_ = LooperState::Play;
          publishAtomics();
          res.startedTransport = true;
          return res;
      }
      return res;
    }

    case LooperCommand::PlayStop: {
      switch (state_) {
        case LooperState::CountIn:
        case LooperState::Waiting:
        case LooperState::Rec:
          reset();
          return res;
        case LooperState::Play:
        case LooperState::Overdub:
          stopPlayback();
          return res;
        case LooperState::Stop:
          playPos_ = 0;
          outGain_ = 0.0f;
          state_ = LooperState::Play;
          publishAtomics();
          res.startedTransport = true;
          return res;
        case LooperState::Empty:
          return res;
      }
      return res;
    }

    case LooperCommand::Undo: {
      odArmed_ = false;
      if (!hasUndo_ || len_ <= 0) return res;
      if (state_ == LooperState::Overdub) {
        odClosing_ = false;
        odGain_ = 0.0f;
        state_ = LooperState::Play;
        undoFromUndone_ = false;
        undoXfLeft_ = kLooperFadeFrames;
        lay_.undone = true;
        layers_ = std::max(1, layers_ - 1);
        waveScanCol_ = 0;
        waveDirtyCols_ = kLooperWaveCols;
        ++serial_;
        publishAtomics();
        return res;
      }
      if (state_ == LooperState::Play || state_ == LooperState::Stop) {
        undoFromUndone_ = lay_.undone;
        undoXfLeft_ = state_ == LooperState::Play ? kLooperFadeFrames : 0;
        lay_.undone = !lay_.undone;
        layers_ = std::max(1, layers_ + (lay_.undone ? -1 : 1));
        waveScanCol_ = 0;
        waveDirtyCols_ = kLooperWaveCols;
        ++serial_;
        publishAtomics();
      }
      return res;
    }

    case LooperCommand::Clear: {
      startClearFade();
      const int keepFade = clearFadeLeft_;
      const float kl = lastOutL_, kr = lastOutR_;
      reset();
      clearFadeLeft_ = keepFade;
      lastOutL_ = kl;
      lastOutR_ = kr;
      return res;
    }
  }
  return res;
}

Looper::StepResult Looper::onNoteOn(int64_t now, double tempoNow, const LooperGrid& grid) {
  Busy busy(*this);
  adoptStorage();
  if (state_ == LooperState::Waiting && waitNote_) {
    return beginQuantizedStart(now, tempoNow, grid);
  }
  return {};
}

bool Looper::onDownbeat(int64_t now, double tempoNow) {
  Busy busy(*this);
  if (state_ == LooperState::Waiting && (waitClock_ || waitClockBeat_)) {
    capturePickupAtRecStart(now, tempoNow);
    return true;
  }
  return false;
}

bool Looper::onClockBeat(int64_t now, double tempoNow) {
  Busy busy(*this);
  if (state_ == LooperState::Waiting && waitClockBeat_) {
    capturePickupAtRecStart(now, tempoNow);
    return true;
  }
  return false;
}

Looper::StepResult Looper::onBarGridStopped(int64_t now, double tempoNow, const LooperGrid& grid) {
  Busy busy(*this);
  if (state_ != LooperState::Waiting || waitNote_) return {};
  if (waitClock_ || waitClockBeat_ || (waitArpBar_ && waitStart_ > now)) {
    waitStart_ = -1;
    waitClock_ = false;
    waitClockBeat_ = false;
    waitArpBar_ = false;
    waitFreeGrid_ = false;
    waitBeat_ = false;
    pickupStart_ = -1;
    // v0.98.9.2 (§4): MIC-only has no synth notes, so align/start from `now` instead of waiting for a note.
    if (set_.source == LooperSource::Mic) {
      return beginQuantizedStart(now, tempoNow, grid);
    }
    waitNote_ = true;
    publishAtomics();
  }
  return {};
}

Looper::StepResult Looper::countInToArpBar(int64_t now, double tempoNow, const LooperGrid& grid) {
  Busy busy(*this);
  StepResult r;
  if (state_ != LooperState::CountIn || !grid.arpRunning || grid.nextBar < 0) return r;
  countOrigin_ = -1;
  if (grid.nextBar <= now) {
    startRecAt(tempoNow, 0);
    r.startedTransport = true;
    return r;
  }
  state_ = LooperState::Waiting;
  waitStart_ = grid.nextBar;
  waitNote_ = false;
  waitClock_ = false;
  waitClockBeat_ = false;
  waitArpBar_ = true;
  waitFreeGrid_ = false;
  waitBeat_ = false;
  pickupStart_ = -1;
  pickupLen_ = 0;
  recIntoOverdub_ = false;
  recBars_ = set_.length == LooperLength::Free
                 ? 0
                 : fitLooperBars(looperBarsOf(set_.length), std::max(20.0, tempoNow), kLooperMaxSeconds);
  publishAtomics();
  return r;
}

Looper::WaitFor Looper::waitingFor() const {
  if (state_ != LooperState::Waiting) return WaitFor::None;
  if (waitNote_) return WaitFor::Note;
  if (waitClockBeat_ || (waitStart_ >= 0 && waitBeat_)) return WaitFor::Beat;
  if (waitClock_) return WaitFor::Clock;
  return WaitFor::Bar;
}

void Looper::panic() {
  if (state_ == LooperState::CountIn || state_ == LooperState::Waiting || state_ == LooperState::Rec) {
    reset();
  } else if (state_ == LooperState::Play || state_ == LooperState::Overdub) {
    stopPlayback();
  }
}

int64_t Looper::nextWakeTime() const {
  if (waitingOnTime() || (state_ == LooperState::CountIn && waitStart_ >= 0)) return waitStart_;
  return INT64_MAX;
}

Looper::StepResult Looper::advanceTime(int64_t now, double tempoNow) {
  Busy busy(*this);
  adoptStorage();
  StepResult r;
  if (state_ == LooperState::CountIn && waitStart_ >= 0 && now >= waitStart_) {
    capturePickupAtRecStart(now, countTempo_);  // v0.98.9.3 (C2)
    r.startedTransport = true;
  } else if (state_ == LooperState::Waiting && waitingOnTime() && now >= waitStart_) {
    capturePickupAtRecStart(now, tempoNow);
    r.startedTransport = true;
  }
  return r;
}

void Looper::refreshWaveStep(int cols) {
  if (!storage_ || len_ <= 0) return;
  for (int k = 0; k < cols; ++k) {
    const int c = (waveScanCol_ + k) % kLooperWaveCols;
    const int64_t a = len_ * c / kLooperWaveCols;
    const int64_t b = std::max(a + 1, len_ * (c + 1) / kLooperWaveCols);
    const int64_t step = std::max<int64_t>(1, (b - a) / 32);
    float pk = 0.0f;
    for (int64_t p = a; p < b; p += step) {
      const int pl = audiblePlaneAt(p);
      const int16_t* s = storage_->plane[pl].data() + 2 * p;
      pk = std::max(pk, std::max(std::fabs(looperQ14ToFloat(s[0])), std::fabs(looperQ14ToFloat(s[1]))));
    }
    pub_.wave[static_cast<size_t>(c)].store(
        static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(pk * 255.0f)), 0, 255)),
        std::memory_order_relaxed);
  }
  waveScanCol_ = (waveScanCol_ + cols) % kLooperWaveCols;
}

bool Looper::process(float* l, float* r, const float* mic, int n, int64_t now, double tempoNow) {
  Busy busy(*this);
  adoptStorage();
  const bool hold = exportHold_.load(std::memory_order_seq_cst);
  bool startedTransport = false;
  if (hasDeferredCmd_ && !hold) {
    hasDeferredCmd_ = false;
    startedTransport = command(deferredCmd_, now, deferredTempo_, deferredGrid_);
  }

  const bool wantInputMeter = set_.source != LooperSource::Synth;
  const bool wantPreRoll = storage_ && storage_->maxPreFrames > 0 &&
                           (set_.quantize != LooperQuantize::Off || state_ == LooperState::CountIn);
  constexpr float kMicScale = 0.70710678f;  // mono mic into L & R at equal power
  const float decay = peakDecay(n);

  if (state_ == LooperState::Empty && clearFadeLeft_ == 0) {
    float pk = 0.0f;
    if (wantPreRoll) {
      // v0.98.9.2 (Q5b): fill preroll while allocated & QUANTIZE != OFF without touching (l, r).
      for (int i = 0; i < n; ++i) {
        const float rawMic = (mic && std::isfinite(mic[i])) ? mic[i] * kMicScale : 0.0f;
        if (wantInputMeter) pk = std::max(pk, std::fabs(rawMic));
        float inL = 0.0f, inR = 0.0f;
        switch (set_.source) {
          case LooperSource::Synth:
            inL = l[i];
            inR = r[i];
            break;
          case LooperSource::Mic:
            inL = inR = rawMic;
            break;
          case LooperSource::SynthMic:
            inL = l[i] + rawMic;
            inR = r[i] + rawMic;
            break;
        }
        pushPreRoll(inL, inR);
      }
    } else if (wantInputMeter && mic) {
      for (int i = 0; i < n; ++i)
        if (std::isfinite(mic[i])) pk = std::max(pk, std::fabs(mic[i]) * kMicScale);
    }
    inPeakEnv_ = std::max(pk, inPeakEnv_ * decay);
    if (inPeakEnv_ < 1e-5f) inPeakEnv_ = 0.0f;
    outPeakEnv_ *= decay;
    if (outPeakEnv_ < 1e-5f) outPeakEnv_ = 0.0f;
    pub_.inPeak.store(inPeakEnv_, std::memory_order_relaxed);
    pub_.outPeak.store(outPeakEnv_, std::memory_order_relaxed);
    return startedTransport;
  }

  const float targetMute = set_.mute ? 0.0f : 1.0f;
  const float targetLevel = static_cast<float>(set_.level) * 0.01f;
  const float fb = static_cast<float>(set_.feedback) * 0.01f;
  const float odStep = 1.0f / static_cast<float>(kLooperSeamFrames);
  const float outStep = 1.0f / static_cast<float>(kLooperFadeFrames);

  float blkInPeak = 0.0f, blkOutPeak = 0.0f;

  if (!hold && (state_ == LooperState::Play || state_ == LooperState::Stop || state_ == LooperState::Overdub)) {
    const int budget = odArmed_          ? kLooperArmedFillFrames
                       : lay_.prevPending ? kLooperPrevFillFrames
                                          : std::max(kLooperFillFrames, n * 8);
    consolidateStep(budget);
    if (seamApplyN_ > 0) {  // v0.98.9.3 (P2)
      applySeam(seamApplyN_);
      seamApplyN_ = 0;
    }
  }

  for (int i = 0; i < n; ++i) {
    const int64_t t = now + i;
    if (state_ == LooperState::CountIn && waitStart_ >= 0 && t >= waitStart_) {
      capturePickupAtRecStart(t, countTempo_);  // v0.98.9.3 (C2)
      startedTransport = true;
    } else if (state_ == LooperState::Waiting && waitingOnTime() && t >= waitStart_) {
      capturePickupAtRecStart(t, tempoNow);
      startedTransport = true;
    }

    // Extract recording source BEFORE adding loop playback into (l[i], r[i]).
    const float synL = l[i], synR = r[i];
    const float rawMic = (mic && std::isfinite(mic[i])) ? mic[i] * kMicScale : 0.0f;
    float inL = 0.0f, inR = 0.0f;
    switch (set_.source) {
      case LooperSource::Synth:
        inL = synL;
        inR = synR;
        break;
      case LooperSource::Mic:
        inL = inR = rawMic;
        break;
      case LooperSource::SynthMic:
        inL = synL + rawMic;
        inR = synR + rawMic;
        break;
    }
    blkInPeak = std::max(blkInPeak, std::max(std::fabs(inL), std::fabs(inR)));

    muteGain_ += (targetMute - muteGain_) * smoothCoef_;
    if (std::fabs(targetMute - muteGain_) < 1e-5f) muteGain_ = targetMute;
    levelGain_ += (targetLevel - levelGain_) * smoothCoef_;
    if (std::fabs(targetLevel - levelGain_) < 1e-5f) levelGain_ = targetLevel;

    float loopL = 0.0f, loopR = 0.0f;

    if (state_ == LooperState::Rec && storage_) {
      int16_t* dst = storage_->plane[0].data() + 2 * writePos_;
      dst[0] = floatToLooperQ14(inL);
      dst[1] = floatToLooperQ14(inR);
      const int col = std::clamp(static_cast<int>(writePos_ * kLooperWaveCols / std::max<int64_t>(1, recTargetLen_)),
                                 0, kLooperWaveCols - 1);
      const uint8_t pk8 = static_cast<uint8_t>(
          std::clamp(static_cast<int>(std::lround(std::max(std::fabs(inL), std::fabs(inR)) * 255.0f)), 0, 255));
      if (pk8 > pub_.wave[static_cast<size_t>(col)].load(std::memory_order_relaxed))
        pub_.wave[static_cast<size_t>(col)].store(pk8, std::memory_order_relaxed);
      ++writePos_;
      if (writePos_ >= recTargetLen_) {
        finishRecToPlay(recTargetLen_, 0);
      }
    } else if ((state_ == LooperState::Play || state_ == LooperState::Overdub) && storage_ && len_ > 0) {
      if (outGain_ < 1.0f) outGain_ = std::min(1.0f, outGain_ + outStep);

      const int pl = audiblePlaneAt(playPos_);
      const int16_t* cur = storage_->plane[pl].data() + 2 * playPos_;
      float baseL = looperQ14ToFloat(cur[0]);
      float baseR = looperQ14ToFloat(cur[1]);

      if (undoXfLeft_ > 0) {
        const int oldPl = lay_.planeAt(playPos_, undoFromUndone_);
        const int16_t* oldS = storage_->plane[oldPl].data() + 2 * playPos_;
        const float a = static_cast<float>(undoXfLeft_) / static_cast<float>(kLooperFadeFrames);
        baseL = baseL * (1.0f - a) + looperQ14ToFloat(oldS[0]) * a;
        baseR = baseR * (1.0f - a) + looperQ14ToFloat(oldS[1]) * a;
        --undoXfLeft_;
      }

      if (!seamLinear_ && seamPos_ >= 0 && seamPos_ < seamLen_ && playPos_ == seamPos_) {
        // v0.98.9.3 (P2): gather the live input (the take's tail going on) for the head;
        // the output plays the head as it is (the live input is heard as it is).
        int16_t* sb = storage_->pickup.data() + 2 * seamPos_;
        sb[0] = floatToLooperQ14(inL);
        sb[1] = floatToLooperQ14(inR);
        loopL = baseL;
        loopR = baseR;
        if (++seamPos_ >= seamLen_) {
          seamPos_ = -1;
          seamApplyN_ = seamLen_;  // added at the next call (not while an export reads)
        }
      } else if (seamLinear_ && seamPos_ >= 0 && seamPos_ < seamLen_ && seamPos_ < len_ && playPos_ == seamPos_ &&
                 !hold) {
        // REC -> OVERDUB: the live input added into the head as it plays, over 64 samples.
        const float g = 1.0f - (static_cast<float>(seamPos_) + 0.5f) / static_cast<float>(seamLen_);
        int16_t* p0 = storage_->plane[0].data() + 2 * seamPos_;
        const float hL = looperQ14ToFloat(p0[0]);
        const float hR = looperQ14ToFloat(p0[1]);
        p0[0] = floatToLooperQ14(hL + g * inL);
        p0[1] = floatToLooperQ14(hR + g * inR);
        baseL = looperQ14ToFloat(p0[0]);
        baseR = looperQ14ToFloat(p0[1]);
        loopL = (1.0f - g) * hL;  // the head's output fades in meanwhile (as in v0.98.9.1)
        loopR = (1.0f - g) * hR;
        if (++seamPos_ >= seamLen_) seamPos_ = -1;
      } else {
        loopL = baseL;
        loopR = baseR;
      }

      if (state_ == LooperState::Overdub) {
        if (odClosing_) {
          odGain_ = std::max(0.0f, odGain_ - odStep);
        } else if (odGain_ < 1.0f) {
          odGain_ = std::min(1.0f, odGain_ + odStep);
        }
        const float fbEff = 1.0f - (1.0f - fb) * odGain_;
        const float newL = baseL * fbEff + inL * odGain_;
        const float newR = baseR * fbEff + inR * odGain_;
        if (lay_.pendingPrev(playPos_)) {
          int16_t* b = storage_->plane[lay_.base].data() + 2 * playPos_;
          const int16_t* w = storage_->plane[lay_.write].data() + 2 * playPos_;
          b[0] = w[0];
          b[1] = w[1];
        }
        int16_t* dst = storage_->plane[lay_.write].data() + 2 * playPos_;
        dst[0] = floatToLooperQ14(newL);
        dst[1] = floatToLooperQ14(newR);
        ++lay_.odWritten;
        if (odClosing_ && odGain_ <= 0.0f) {
          odClosing_ = false;
          state_ = LooperState::Play;
          waveScanCol_ = 0;
          waveDirtyCols_ = kLooperWaveCols;
        }
      }

      const float g = outGain_ * muteGain_ * levelGain_;
      const float addL = loopL * g;
      const float addR = loopR * g;
      l[i] += addL;
      r[i] += addR;
      lastOutL_ = addL;
      lastOutR_ = addR;
      blkOutPeak = std::max(blkOutPeak, std::max(std::fabs(addL), std::fabs(addR)));

      if (++playPos_ >= len_) playPos_ = 0;
    }

    if (wantPreRoll) pushPreRoll(inL, inR);

    if (clearFadeLeft_ > 0) {
      const float a = static_cast<float>(clearFadeLeft_) / static_cast<float>(kLooperFadeFrames);
      l[i] += lastOutL_ * a;
      r[i] += lastOutR_ * a;
      if (--clearFadeLeft_ == 0) lastOutL_ = lastOutR_ = 0.0f;
    }
  }

  if (state_ == LooperState::Overdub) {
    refreshWaveStep(4);
  } else if (waveDirtyCols_ > 0 && (state_ == LooperState::Play || state_ == LooperState::Stop)) {
    const int step = std::min(waveDirtyCols_, 12);
    refreshWaveStep(step);
    waveDirtyCols_ -= step;
  }

  inPeakEnv_ = std::max(blkInPeak, inPeakEnv_ * decay);
  outPeakEnv_ = std::max(blkOutPeak, outPeakEnv_ * decay);
  if (inPeakEnv_ < 1e-5f) inPeakEnv_ = 0.0f;
  if (outPeakEnv_ < 1e-5f) outPeakEnv_ = 0.0f;
  pub_.inPeak.store(inPeakEnv_, std::memory_order_relaxed);
  pub_.outPeak.store(outPeakEnv_, std::memory_order_relaxed);
  publishAtomics(now + n);
  return startedTransport;
}

void Looper::publishAtomics(int64_t curSample) {
  pub_.state.store(static_cast<uint8_t>(state_), std::memory_order_relaxed);
  pub_.recTempo.store(recTempo_, std::memory_order_relaxed);
  pub_.bars.store(recBars_, std::memory_order_relaxed);
  pub_.layers.store(layers_, std::memory_order_relaxed);
  pub_.undoAvail.store(hasUndo_ && !lay_.undone, std::memory_order_relaxed);
  pub_.redoAvail.store(hasUndo_ && lay_.undone, std::memory_order_relaxed);
  pub_.recIntoOd.store(recIntoOverdub_, std::memory_order_relaxed);
  pub_.muted.store(set_.mute, std::memory_order_relaxed);
  pub_.serial.store(serial_, std::memory_order_relaxed);

  float prog = 0.0f;
  double secs = 0.0;
  int curBar = 1, curBeat = 1, countNum = 0;
  if (state_ == LooperState::CountIn && countOrigin_ >= 0 && waitStart_ > countOrigin_) {
    const int64_t span = std::max<int64_t>(1, waitStart_ - countOrigin_);
    const int64_t at = curSample >= countOrigin_ ? std::clamp<int64_t>(curSample - countOrigin_, 0, span - 1) : 0;
    prog = std::clamp(static_cast<float>(at) / static_cast<float>(span), 0.0f, 1.0f);
    const int beatIdx = std::clamp(static_cast<int>(at * 4 / span), 0, 3);
    countNum = 4 - beatIdx;  // 4, 3, 2, 1
    curBeat = beatIdx + 1;
  } else if (state_ == LooperState::Rec) {
    secs = static_cast<double>(writePos_) / sampleRate_;
    prog = recTargetLen_ > 0 ? std::clamp(static_cast<float>(writePos_) / static_cast<float>(recTargetLen_), 0.0f, 1.0f) : 0.0f;
    const double beatFrames = 60.0 / std::max(20.0, recTempo_) * sampleRate_;
    const int totalBeats = static_cast<int>(static_cast<double>(writePos_) / std::max(1.0, beatFrames));
    curBar = recBars_ > 0 ? std::clamp(totalBeats / 4 + 1, 1, recBars_) : (totalBeats / 4 + 1);
    curBeat = (totalBeats % 4) + 1;
  } else if (len_ > 0) {
    secs = static_cast<double>(len_) / sampleRate_;
    prog = std::clamp(static_cast<float>(playPos_) / static_cast<float>(len_), 0.0f, 1.0f);
    if (recBars_ > 0) {
      const int totalBeats = std::clamp(static_cast<int>(prog * static_cast<float>(recBars_ * 4)), 0, recBars_ * 4 - 1);
      curBar = totalBeats / 4 + 1;
      curBeat = (totalBeats % 4) + 1;
    } else {
      const double beatFrames = 60.0 / std::max(20.0, recTempo_) * sampleRate_;
      const int totalBeats = static_cast<int>(static_cast<double>(playPos_) / std::max(1.0, beatFrames));
      curBar = totalBeats / 4 + 1;
      curBeat = (totalBeats % 4) + 1;
    }
  }
  pub_.progress.store(prog, std::memory_order_relaxed);
  pub_.loopSeconds.store(secs, std::memory_order_relaxed);
  pub_.currentBar.store(curBar, std::memory_order_relaxed);
  pub_.currentBeat.store(curBeat, std::memory_order_relaxed);
  pub_.countIn.store(countNum, std::memory_order_relaxed);
  pub_.waitFor.store(static_cast<int>(waitingFor()), std::memory_order_relaxed);

  if (state_ == LooperState::Overdub && len_ > 0) {
    const int64_t odW = lay_.odWritten;
    const float s = static_cast<float>(lay_.odStart) / static_cast<float>(len_);
    const float e = odW >= len_ ? 1.0f : static_cast<float>((lay_.odStart + odW) % len_) / static_cast<float>(len_);
    pub_.odStart.store(odW >= len_ ? 0.0f : s, std::memory_order_relaxed);
    pub_.odEnd.store(e, std::memory_order_relaxed);
  } else {
    pub_.odStart.store(0.0f, std::memory_order_relaxed);
    pub_.odEnd.store(0.0f, std::memory_order_relaxed);
  }

  pub_.exportLen.store(state_ == LooperState::Play || state_ == LooperState::Stop || state_ == LooperState::Overdub ? len_ : 0,
                       std::memory_order_release);
}

LooperView Looper::view() const {
  LooperView v;
  v.state = static_cast<LooperState>(pub_.state.load(std::memory_order_relaxed));
  v.progress = pub_.progress.load(std::memory_order_relaxed);
  v.odStart = pub_.odStart.load(std::memory_order_relaxed);
  v.odEnd = pub_.odEnd.load(std::memory_order_relaxed);
  v.loopSeconds = pub_.loopSeconds.load(std::memory_order_relaxed);
  v.recTempo = pub_.recTempo.load(std::memory_order_relaxed);
  v.bars = pub_.bars.load(std::memory_order_relaxed);
  v.currentBar = pub_.currentBar.load(std::memory_order_relaxed);
  v.currentBeat = pub_.currentBeat.load(std::memory_order_relaxed);
  v.countIn = pub_.countIn.load(std::memory_order_relaxed);
  v.waitFor = static_cast<uint8_t>(pub_.waitFor.load(std::memory_order_relaxed));
  v.clickBeat = pub_.clickBeat.load(std::memory_order_relaxed);
  v.layers = pub_.layers.load(std::memory_order_relaxed);
  v.undoAvailable = pub_.undoAvail.load(std::memory_order_relaxed);
  v.redoAvailable = pub_.redoAvail.load(std::memory_order_relaxed);
  v.recIntoOverdub = pub_.recIntoOd.load(std::memory_order_relaxed);
  v.muted = pub_.muted.load(std::memory_order_relaxed);
  v.outPeak = pub_.outPeak.load(std::memory_order_relaxed);
  v.inPeak = pub_.inPeak.load(std::memory_order_relaxed);
  v.serial = pub_.serial.load(std::memory_order_relaxed);
  return v;
}

void Looper::readWave(std::array<uint8_t, kLooperWaveCols>& out) const {
  for (int i = 0; i < kLooperWaveCols; ++i)
    out[static_cast<size_t>(i)] = pub_.wave[static_cast<size_t>(i)].load(std::memory_order_relaxed);
}

bool Looper::copyForExport(std::vector<float>& left, std::vector<float>& right, double& sampleRate, uint32_t* serial) {
  const LooperStorage* st = pub_.storage.load(std::memory_order_acquire);
  const int64_t n0 = pub_.exportLen.load(std::memory_order_acquire);
  if (!st || n0 <= 0 || n0 > st->maxFrames) return false;
  left.resize(static_cast<size_t>(n0));
  right.resize(static_cast<size_t>(n0));

  exportHold_.store(true, std::memory_order_seq_cst);
  bool quiet = false;
  for (int i = 0; i < 4000; ++i) {
    if (!audioBusy_.load(std::memory_order_seq_cst)) {
      quiet = true;
      break;
    }
    std::this_thread::sleep_for(std::chrono::microseconds(100));
  }
  bool ok = false;
  if (quiet) {
    const LooperState s = static_cast<LooperState>(pub_.state.load(std::memory_order_relaxed));
    if (s == LooperState::Play || s == LooperState::Stop) {
      const LooperLayers m = lay_;
      const int64_t n = m.len;
      if (n > 0 && n <= st->maxFrames) {
        if (static_cast<int64_t>(left.size()) != n) {
          left.resize(static_cast<size_t>(n));
          right.resize(static_cast<size_t>(n));
        }
        for (int64_t p = 0; p < n; ++p) {
          const int16_t* sp = st->plane[m.planeAt(p, m.undone)].data() + 2 * p;
          left[static_cast<size_t>(p)] = looperQ14ToFloat(sp[0]);
          right[static_cast<size_t>(p)] = looperQ14ToFloat(sp[1]);
        }
        if (serial) *serial = pub_.serial.load(std::memory_order_relaxed);
        sampleRate = sampleRate_;
        ok = true;
      }
    }
  }
  exportHold_.store(false, std::memory_order_release);
  return ok;
}

}  // namespace og
