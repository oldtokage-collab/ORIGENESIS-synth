#include "core/engine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

#include "core/amp_params.h"
#include "core/dsp_util.h"
#include "core/mod_edit.h"
#include "mod/lfo.h"

namespace og {

Engine::Engine() {
  for (auto& e : external_) e.store(0.0f, std::memory_order_relaxed);
}

Engine::~Engine() {
  PreparedPatch* p = nullptr;
  while (incoming_.pop(p)) freePatch(p);
  while (garbage_.pop(p)) freePatch(p);
  for (PreparedPatch*& r : retained_) {
    freePatch(r);
    r = nullptr;
  }
  freePatch(current_);
  current_ = nullptr;
  freePatch(waiting_);
  waiting_ = nullptr;
  heldSwap_ = nullptr;  // still among uiPatches_: freed below
  Lyrics* l = nullptr;
  while (lyricsIn_.pop(l)) delete l;
  while (lyricsGarbage_.pop(l)) delete l;
  delete lyricsLive_;
  WaveSwap* ws = nullptr;
  while (waveIn_.pop(ws)) freeWave(ws);
  while (waveGarbage_.pop(ws)) freeWave(ws);
  for (WaveSwap*& cur : liveWaves_) {
    freeWave(cur);
    cur = nullptr;
  }
  ImageSwap* is = nullptr;
  while (imageIn_.pop(is)) freeImage(is);
  while (imageGarbage_.pop(is)) freeImage(is);
  for (ImageSwap*& cur : liveImages_) {
    freeImage(cur);
    cur = nullptr;
  }
  // v0.99.5: anything handed over that none of the above held (a patch kept
  // for a morph's fade): freed too, unpinned first.
  while (!uiPatches_.empty()) freePatch(uiPatches_.back());
  while (!uiWaves_.empty()) freeWave(uiWaves_.back());
  while (!uiImages_.empty()) freeImage(uiImages_.back());
  unpinEngineMemory();
}

const char* pinClassName(PinClass c) {
  switch (c) {
    case PinClass::Code: return "code";
    case PinClass::Program: return "program";
    case PinClass::Core: return "engine";
    case PinClass::Voices: return "voices";
    case PinClass::Material: return "material";
    case PinClass::Heap: return "heap";
    case PinClass::Delay: return "delay lines";
    case PinClass::Rings: return "recordings";
    case PinClass::Looper: return "looper";
    case PinClass::Spare: return "unused lines";
    case PinClass::OtherHeap: return "other heap";
  }
  return "?";
}

void Engine::patchObjectRanges(MemRanges& out) const {
  for (const PreparedPatch* p : uiPatches_) {
    out.emplace_back(p, sizeof(PreparedPatch));
    resourceHeaders(p->res, out);
  }
}

// v0.99.5: handed over / freed (app thread). Each set is pinned when it is
// handed over and unpinned before its memory goes.
void Engine::pinPatch(PreparedPatch* p) {
  // The patch itself (made where it was prepared, that thread's arena), the
  // objects holding its material, then the material.
  MemRanges r;
  r.emplace_back(p, sizeof(PreparedPatch));
  resourceHeaders(p->res, r);
  resourceRanges(p->res, r);
  pinner_->pin(p, r, PinClass::Material);
  pinPatchWork();  // v0.99.10: its FX lines and work area
}

void Engine::pinWave(WaveSwap* w) {
  MemRanges r;
  r.emplace_back(w, sizeof(WaveSwap));
  if (w->owned && w->slot >= 0 && w->slot < config::kNumUserWaves) {
    PatchResources tmp{};
    tmp.waves[static_cast<size_t>(w->slot)] = w->owned.get();
    resourceHeaders(tmp, r);
    resourceRanges(tmp, r);
  }
  pinner_->pin(w, r, PinClass::Material);
}

void Engine::pinImage(ImageSwap* s) {
  MemRanges r;
  r.emplace_back(s, sizeof(ImageSwap));
  if (s->owned && s->slot >= 0 && s->slot < kNumImageSlots) {
    PatchResources tmp{};
    tmp.images[static_cast<size_t>(s->slot)] = s->owned.get();
    resourceHeaders(tmp, r);
    resourceRanges(tmp, r);
  }
  pinner_->pin(s, r, PinClass::Material);
}

void Engine::adoptPatch(PreparedPatch* p) {
  if (!p) return;
  uiPatches_.push_back(p);
  if (pinner_) pinPatch(p);
}

void Engine::freePatch(PreparedPatch* p) {
  if (!p) return;
  const auto it = std::find(uiPatches_.begin(), uiPatches_.end(), p);
  if (it != uiPatches_.end()) {
    uiPatches_.erase(it);
    if (pinner_) {
      pinner_->unpin(p);
      pinPatchWork();
    }
  }
  delete p;
}

void Engine::adoptWave(WaveSwap* w) {
  if (!w) return;
  uiWaves_.push_back(w);
  if (pinner_) pinWave(w);
}

void Engine::freeWave(WaveSwap* w) {
  if (!w) return;
  const auto it = std::find(uiWaves_.begin(), uiWaves_.end(), w);
  if (it != uiWaves_.end()) {
    uiWaves_.erase(it);
    if (pinner_) pinner_->unpin(w);
  }
  delete w;
}

void Engine::adoptImage(ImageSwap* s) {
  if (!s) return;
  uiImages_.push_back(s);
  if (pinner_) pinImage(s);
}

void Engine::freeImage(ImageSwap* s) {
  if (!s) return;
  const auto it = std::find(uiImages_.begin(), uiImages_.end(), s);
  if (it != uiImages_.end()) {
    uiImages_.erase(it);
    if (pinner_) pinner_->unpin(s);
  }
  delete s;
}

void Engine::pinEngineMemory() {
  if (!pinner_ || enginePinned_) return;
  enginePinned_ = true;
  // Owners: members that live as long as the engine. v0.99.10: the FX lines
  // and the work area as the patches use them (pinPatchWork()).
  const std::pair<const void*, PinClass> sets[] = {{&busL_, PinClass::Core}, {&glitch_, PinClass::Rings}};
  for (const auto& s : sets) {
    MemRanges r;
    memoryRanges(r, s.second);
    pinner_->pin(s.first, r, s.second);
  }
  pinPatchWork();
  pinLooper();
}

namespace {

// v0.99.10 (pinPatchWork): address ranges, merged at 4 KiB (a page of the
// device: a page is in one set only).
using Spans = std::vector<std::pair<uintptr_t, uintptr_t>>;
constexpr uintptr_t kPinPage = 4096;

Spans spansOf(const MemRanges& r) {
  Spans v;
  for (const auto& x : r) {
    const auto a = reinterpret_cast<uintptr_t>(x.first);
    if (!a || !x.second) continue;
    v.emplace_back(a & ~(kPinPage - 1), (a + x.second + kPinPage - 1) & ~(kPinPage - 1));
  }
  std::sort(v.begin(), v.end());
  Spans out;
  for (const auto& x : v) {
    if (!out.empty() && x.first <= out.back().second)
      out.back().second = std::max(out.back().second, x.second);
    else
      out.push_back(x);
  }
  return out;
}

Spans spansMinus(const Spans& a, const Spans& cut) {
  Spans out;
  for (auto x : a) {
    for (const auto& c : cut) {
      if (c.second <= x.first || c.first >= x.second) continue;
      if (c.first > x.first) out.emplace_back(x.first, c.first);
      x.first = std::max(x.first, c.second);
      if (x.first >= x.second) break;
    }
    if (x.first < x.second) out.push_back(x);
  }
  return out;
}

MemRanges rangesOf(const Spans& s) {
  MemRanges r;
  for (const auto& x : s) r.emplace_back(reinterpret_cast<const void*>(x.first), x.second - x.first);
  return r;
}

}  // namespace

// v0.99.10 (audio thread, each block): the units the playing patch can hear
// now (live edits applied) and the ones still running (fading out).
void Engine::reportFxUnits() {
  uint32_t m = current_ ? fxUnitsOf(current_->patch, current_->fxModUnits) : 0;
  m |= fx_.runningMask();
  if (m != lastFxUnits_) {
    lastFxUnits_ = m;
    audioFxUnits_.store(m, std::memory_order_release);
  }
  // After the units: an edit counted as taken is in them.
  if (fxTaken_ != fxTakenSaid_) {
    fxTakenSaid_ = fxTaken_;
    fxApplied_.store(fxTaken_, std::memory_order_release);
  }
}

// v0.99.10 (app thread, each collectGarbage()): the FX lines follow what the
// audio thread reports; a live edit's own pin ends once it has been applied.
void Engine::serviceFxPins() {
  if (!pinner_ || !enginePinned_) return;
  if (fxEditMask_ && static_cast<int32_t>(fxApplied_.load(std::memory_order_acquire) - fxEditUntil_) >= 0) fxEditMask_ = 0;
  uint32_t want = fxEditMask_ | audioFxUnits_.load(std::memory_order_acquire);
  for (const PreparedPatch* p : uiPatches_) want |= p->fxUnits;
  if (want != pinnedFxUnits_) pinPatchWork();
}

void Engine::patchWork(const PreparedPatch& p, MemRanges& work) const {
  if (workPool_.empty()) return;
  const float* base = workPool_.data();
  const size_t perChannel = modeWork_ + config::kNumProcSlots * slotWork_;
  const size_t perVoice = config::kNumChannels * perChannel;
  const float* chanBase = base + perVoice * config::kMaxVoices;
  for (int c = 0; c < config::kNumChannels; ++c) {
    if (!p.channelOn[c]) continue;
    const ChannelPatch& ch = p.patch.channels[c];
    const size_t wm = std::min(modeWork_, modeOps(ch.mode).workFloats(sampleRate_));
    for (int v = 0; v < config::kMaxVoices; ++v)
      if (wm) work.emplace_back(base + perVoice * v + perChannel * c, wm * sizeof(float));
    for (int s = 0; s < config::kNumProcSlots; ++s) {
      const size_t ws = std::min(slotWork_, procOps(ch.slots[static_cast<size_t>(s)].type).workFloats(sampleRate_));
      if (!ws) continue;
      // Per voice and per channel (Image Filter runs on the channel's bus).
      for (int v = 0; v < config::kMaxVoices; ++v)
        work.emplace_back(base + perVoice * v + perChannel * c + modeWork_ + slotWork_ * s, ws * sizeof(float));
      work.emplace_back(chanBase + slotWork_ * (config::kNumProcSlots * c + s), ws * sizeof(float));
    }
  }
}

void Engine::pinPatchWork() {
  if (!pinner_ || !enginePinned_) return;
  // The units: each patch's as it was prepared, a live edit's on its way, and
  // what the audio thread reports of the playing patch (live edits applied,
  // a unit still fading out).
  uint32_t units = fxEditMask_ | audioFxUnits_.load(std::memory_order_acquire);
  MemRanges work;
  for (const PreparedPatch* p : uiPatches_) {
    units |= p->fxUnits;
    patchWork(*p, work);
  }
  pinnedFxUnits_ = units;
  MemRanges fxUsed;
  for (int u = 0; u < kFxCount; ++u)
    if (units & (1u << u)) fx_.eachUnitBuffer(static_cast<FxType>(u), [&fxUsed](const void* q, size_t b) { fxUsed.emplace_back(q, b); });
  // v0.99.10.1: the lines and the work area no patch uses are not pinned (nor
  // locked): a patch that needs them has them pinned here, on the app thread,
  // before the audio thread gets it; a PANIC clears only the units in use.
  const Spans fxS = spansOf(fxUsed);
  const Spans workS = spansMinus(spansOf(work), fxS);
  const MemRanges fxR = rangesOf(fxS), workR = rangesOf(workS);
  // Only the sets that changed (pinning a set again lets its pages go for a
  // moment); an empty set is not pinned (a set is pinned while its copy here
  // is not empty).
  auto put = [this](const void* owner, MemRanges& had, const MemRanges& want, PinClass cls) {
    if (want == had) return;
    if (want.empty())
      pinner_->unpin(owner);
    else
      pinner_->pin(owner, want, cls);
    had = want;
  };
  put(&fx_, pinnedFx_, fxR, PinClass::Delay);
  put(&workPool_, pinnedWork_, workR, PinClass::Voices);
}

void Engine::pinLooper() {
  if (!pinner_ || looperPinned_ || !looperReady_.load(std::memory_order_acquire)) return;
  looperPinned_ = true;
  MemRanges r;
  memoryRanges(r, PinClass::Looper);
  pinner_->pin(&looperStorage_, r, PinClass::Looper);
}

void Engine::unpinEngineMemory() {
  if (!pinner_) return;
  if (enginePinned_) {
    pinner_->unpin(&busL_);
    if (!pinnedWork_.empty()) pinner_->unpin(&workPool_);
    if (!pinnedFx_.empty()) pinner_->unpin(&fx_);
    pinner_->unpin(&glitch_);
    pinnedFx_.clear();
    pinnedWork_.clear();
    enginePinned_ = false;
  }
  if (looperPinned_) {
    pinner_->unpin(&looperStorage_);
    looperPinned_ = false;
  }
}

void Engine::setMemoryPinner(MemoryPinner* pinner) {
  if (pinner_) {
    unpinEngineMemory();
    for (PreparedPatch* p : uiPatches_) pinner_->unpin(p);
    for (WaveSwap* w : uiWaves_) pinner_->unpin(w);
    for (ImageSwap* s : uiImages_) pinner_->unpin(s);
  }
  pinner_ = pinner;
  if (!pinner_) return;
  pinEngineMemory();
  for (PreparedPatch* p : uiPatches_) pinPatch(p);
  for (WaveSwap* w : uiWaves_) pinWave(w);
  for (ImageSwap* s : uiImages_) pinImage(s);
}

bool Engine::setLyrics(const Lyrics& lyrics) {
  collectGarbage();
  auto* l = new Lyrics(lyrics);
  if (!lyricsIn_.push(l)) {
    delete l;
    return false;
  }
  return true;
}

bool Engine::setWave(int slot, std::shared_ptr<MipWave> wave) {
  collectGarbage();
  if (slot < 0 || slot >= config::kNumUserWaves) return false;
  if (wave && !wave->empty()) {
    // Touch the wave's pages on the UI thread before handing to the audio thread.
    PatchResources tmp{};
    tmp.waves[static_cast<size_t>(slot)] = wave.get();
    touchResources(tmp);
  }
  auto* ws = new WaveSwap{slot, std::move(wave)};
  adoptWave(ws);  // v0.99.5: pinned before the audio thread has it
  if (!waveIn_.push(ws)) {
    freeWave(ws);
    return false;
  }
  return true;
}

bool Engine::setImage(int slot, std::shared_ptr<const ImageGrid> grid) {
  collectGarbage();
  if (slot < 0 || slot >= kNumImageSlots) return false;
  if (grid && !grid->empty()) {
    // Touch the grid's pages on the UI thread before handing it to the audio thread.
    PatchResources tmp{};
    tmp.images[static_cast<size_t>(slot)] = grid.get();
    touchResources(tmp);
  }
  auto* is = new ImageSwap{slot, std::move(grid)};
  adoptImage(is);  // v0.99.5: pinned before the audio thread has it
  if (!imageIn_.push(is)) {
    freeImage(is);
    return false;
  }
  return true;
}

void Engine::prepare(double sampleRate, int maxBlockSize) {
  // Build every static table off the audio thread.
  initDspTables();
  waveLibrary();
  for (int m = 0; m < kSynthModeCount; ++m) modeOps(static_cast<SynthMode>(m));

  unpinEngineMemory();  // v0.99.5: its buffers are made again below (pinned again at the end)
  sampleRate_ = sampleRate > 1000.0 ? sampleRate : config::kDefaultSampleRate;
  maxBlock_ = std::clamp(maxBlockSize, 1, 8192);
  for (int c = 0; c < config::kNumChannels; ++c) {
    busL_[c].assign(static_cast<size_t>(maxBlock_), 0.0f);
    modTap_[c].assign(static_cast<size_t>(maxBlock_), 0.0f);
    modTapW_[c].assign(static_cast<size_t>(maxBlock_), 0.0f);
    vocReady_[c] = false;
    grandFade_[c] = 0;
    grandJoin_[c] = GrandJoin{};
    busR_[c].assign(static_cast<size_t>(maxBlock_), 0.0f);
  }
  limiter_.prepare(sampleRate_, static_cast<float>(config::kLimiterCeilingDb),
                   config::kLimiterLookaheadMs, config::kLimiterHoldMs, config::kLimiterReleaseMs);
  clickLimiter_.prepare(sampleRate_, static_cast<float>(config::kLimiterCeilingDb),
                        config::kLimiterLookaheadMs, config::kLimiterHoldMs, config::kLimiterReleaseMs);
  cleanL_.assign(static_cast<size_t>(maxBlock_), 0.0f);
  cleanR_.assign(static_cast<size_t>(maxBlock_), 0.0f);
  clickBuf_.assign(static_cast<size_t>(maxBlock_), 0.0f);
  clickSynth_.reset();
  clickLimActive_ = false;
  clickLimMix_ = 0.0f;
  headroom_ = dbToGain(static_cast<float>(config::kMasterHeadroomDb));
  previewGain_ = dbToGain(static_cast<float>(config::kPreviewGainDb));
  // v0.98.3.1: the speaker path (RBJ cookbook biquads).
  spkLimiter_.prepare(sampleRate_, static_cast<float>(config::kLimiterCeilingDb), config::kLimiterLookaheadMs,
                      config::kLimiterHoldMs, config::kLimiterReleaseMs);
  {
    constexpr double kPi = 3.14159265358979323846;
    auto set = [](Biquad& q, double b0, double b1, double b2, double a0, double a1, double a2) {
      q = Biquad{};
      q.b0 = static_cast<float>(b0 / a0);
      q.b1 = static_cast<float>(b1 / a0);
      q.b2 = static_cast<float>(b2 / a0);
      q.a1 = static_cast<float>(a1 / a0);
      q.a2 = static_cast<float>(a2 / a0);
    };
    const double wh = 2.0 * kPi * config::kSpeakerHighPassHz / sampleRate_;
    const double ah = std::sin(wh) / (2.0 * std::sqrt(0.5));  // Q = 1/sqrt(2): Butterworth
    const double ch = std::cos(wh);
    set(spkHp1_, (1.0 + ch) / 2.0, -(1.0 + ch), (1.0 + ch) / 2.0, 1.0 + ah, -2.0 * ch, 1.0 - ah);
    spkHp2_ = spkHp1_;
    const double wp = 2.0 * kPi * config::kSpeakerPeakHz / sampleRate_;
    const double ap = std::sin(wp) / (2.0 * config::kSpeakerPeakQ);
    const double A = std::pow(10.0, config::kSpeakerPeakDb / 40.0);
    const double cp = std::cos(wp);
    set(spkPeak_, 1.0 + ap * A, -2.0 * cp, 1.0 - ap * A, 1.0 + ap / A, -2.0 * cp, 1.0 - ap / A);
  }
  spkCoef_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.010 * sampleRate_)));
  spkActive_ = false;
  fadeLen_ = std::max(1, static_cast<int>(config::kPatchFadeMs * sampleRate_ / 1000.0));
  tap_.prepare();
  monoTmp_.assign(static_cast<size_t>(config::kNumChannels * maxBlock_), 0.0f);
  muteCoef_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.005 * sampleRate_)));  // 5 ms mute ramp

  // Scratch memory for modes and slots: the largest need of any type, for
  // every voice / channel / slot.
  size_t modeWork = 0, slotWork = 0;
  for (int m = 0; m < kSynthModeCount; ++m) {
    modeWork = std::max(modeWork, modeOps(static_cast<SynthMode>(m)).workFloats(sampleRate_));
  }
  for (int t = 0; t < kProcTypeCount; ++t) {
    slotWork = std::max(slotWork, procOps(static_cast<ProcType>(t)).workFloats(sampleRate_));
  }
  modeWork_ = modeWork;
  slotWork_ = slotWork;
  const size_t perVoice = config::kNumChannels * (modeWork + config::kNumProcSlots * slotWork);
  const size_t chanLevel = config::kNumChannels * config::kNumProcSlots * slotWork;
  workPool_.assign(perVoice * config::kMaxVoices + chanLevel, 0.0f);
  {
    float* base = workPool_.empty() ? nullptr : workPool_.data() + perVoice * config::kMaxVoices;
    for (int c = 0; c < config::kNumChannels; ++c) {
      for (int sl = 0; sl < config::kNumProcSlots; ++sl) {
        chanProc_[c][sl].work = slotWork ? base : nullptr;
        chanProc_[c][sl].workSize = slotWork;
        if (base) base += slotWork;
        chanProcReady_[c][sl] = false;
      }
    }
  }
  for (int v = 0; v < config::kMaxVoices; ++v) {
    VoiceWork w;
    w.modeSize = modeWork;
    w.slotSize = slotWork;
    float* base = workPool_.empty() ? nullptr : workPool_.data() + perVoice * v;
    for (int c = 0; c < config::kNumChannels; ++c) {
      w.mode[c] = modeWork ? base : nullptr;
      if (base) base += modeWork;
      for (int s = 0; s < config::kNumProcSlots; ++s) {
        w.slot[c][s] = slotWork ? base : nullptr;
        if (base) base += slotWork;
      }
    }
    voices_[v].prepare(sampleRate_, w, v);
  }

  // Drop anything queued and start from the init patch.
  freePatch(waiting_);
  waiting_ = nullptr;
  PreparedPatch* p = nullptr;
  while (incoming_.pop(p)) freePatch(p);
  while (garbage_.pop(p)) freePatch(p);
  for (PreparedPatch*& r : retained_) {  // v0.97.1.4
    freePatch(r);
    r = nullptr;
  }
  retainedCount_.store(0, std::memory_order_relaxed);
  morphing_ = false;
  morphProgress_.store(-1.0f, std::memory_order_relaxed);
  morphItems_.clear();
  morphItems_.reserve(8192);  // every value of a patch, so a morph never allocates
  Event e;
  while (events_.pop(e)) {
  }
  while (keyEvents_.pop(e)) {
  }
  while (midiEvents_.pop(e)) {
  }
  stepSent_ = pattern_;  // v0.99.30: STEP edits dropped with the queue are sent again
  freePatch(current_);
  current_ = new PreparedPatch();
  preparePatch(makeInitPatch(), *current_, nullptr, sampleRate_);
  adoptPatch(current_);
  {
    WaveSwap* ws = nullptr;
    while (waveIn_.pop(ws)) freeWave(ws);
    while (waveGarbage_.pop(ws)) freeWave(ws);
    for (WaveSwap*& cur : liveWaves_) {
      freeWave(cur);
      cur = nullptr;
    }
    ImageSwap* is = nullptr;
    while (imageIn_.pop(is)) freeImage(is);
    while (imageGarbage_.pop(is)) freeImage(is);
    for (ImageSwap*& cur : liveImages_) {
      freeImage(cur);
      cur = nullptr;
    }
    activeRes_ = current_->res;
  }

  int liveSize = 1;
  while (liveSize < static_cast<int>(config::kLiveInputSeconds * sampleRate_)) liveSize <<= 1;
  // v0.99.10: not touched until the input is switched on (setLiveInput).
  liveRing_.allocate(1, liveSize, ring16_, 1.0f, liveSize, false);
  liveWanted_ = liveOffPending_ = false;
  liveWriting_.store(false, std::memory_order_relaxed);
  micEnv_ = 0.0f;  // v0.99.17
  modeShared_ = ModeShared{};
  // v0.98.11.7: the Tape motor load, one value per sample of a segment.
  tapeLoad_.assign(static_cast<size_t>(maxBlock_), 0.0f);
  modeShared_.tapeLoadBuf = tapeLoad_.data();
  modeShared_.tapeLoadCoef = static_cast<float>(std::exp(-1.0 / (kTapeMotorTimeSec * sampleRate_)));

  shared_ = EngineShared{};
  shared_.sampleRate = sampleRate_;
  shared_.activeRes = &activeRes_;
  // v0.98.8: the recording ring, allocated once (the app's writer thread may
  // be reading it): 64 K floats = 256 KB, 0.68 s of stereo at 48 kHz.
  if (ring_.capacity() == 0) ring_.allocate(1u << 16);
  ringFrom_ = ringTo_ = arpRunStart_ = midiClockStart_ = -1;
  gridOrigin_ = gridBaseSample_ = extClocks_ = lastExtBeatSample_ = lastExtBarSample_ = -1;
  gridBaseBeats_ = 0.0;
  gridTempo_ = shared_.tempo;
  freeBaseSample_ = 0;
  freeBaseBeats_ = 0.0;
  freeTempo_ = shared_.tempo;
  loopPanelOpen_ = false;
  lastClickSample_ = -1000;
  curClickBeat_ = 0;
  subBlockInput_ = nullptr;
  ringWaiting_ = ringWaitBar_ = ringWaitClock_ = false;
  ringWaitSample_ = -1;
  ringEnded_.store(ringArmed_.load(std::memory_order_relaxed), std::memory_order_release);
  preview_ = PreviewClip{};
  previewId_.store(0, std::memory_order_relaxed);
  shared_.live.ring = &liveRing_;
  shared_.live.size = liveSize;
  shared_.live.written = 0;
  shared_.live.validFrom = 0;
  shared_.live.silentFrom = 0;
  shared_.modeShared = &modeShared_;
  shared_.bendRange = perform_.bendRange;
  shared_.chaos = &chaos_;
  time_ = 0;
  callStart_ = 0;
  // Performance tools: settings are kept, the running state starts afresh.
  pedalDown_ = noteHold_ = false;
  shared_.sustain = 0.0f;  // v0.99.18
  keyShift_.fill(kKeyUp);
  internalTempo_ = shared_.tempo;
  clockBpm_ = 120.0;
  lastClock_ = beatStart_ = -1;
  clockIndex_ = 0;
  clockSyncActive_ = false;
  chaos_.clear();
  arp_.prepare(sampleRate_);
  arp_.setSink(this);
  arp_.setSettings(arpSet_, 0);
  arp_.setPattern(pattern_);
  arp_.setTempo(shared_.tempo);
  arp_.setOutputTranspose(arpSet_.octTrn == OctTrn::Output ? keyTranspose_ : 0);
  glitch_.setSettings(glitchSet_, 0);  // v0.99.10: the ring is sized to them
  glitch_.setTempo(shared_.tempo, 0);
  glitch_.prepare(sampleRate_, ring16_);
  uiGlitchSet_ = glitchSet_;
  if (looperStorage_) {
    const int want = std::max(1024, static_cast<int>(std::llround(kLooperMaxSeconds * sampleRate_)));
    if (looperStorage_->maxFrames != want) looperStorage_->allocate(sampleRate_);
    looper_.setStorage(looperStorage_.get());
  }
  looper_.prepare(sampleRate_);  // v0.98.9
  tape_.prepare(sampleRate_, ring16_);  // v0.98.5 (v0.99.10: the window its settings need)
  uiTapeSet_ = tape_.settings();
  uiTilt_ = tape_.tilt() > 0.0f;
  fx_.prepare(sampleRate_);
  glitchPos_ = glitchSet_.position;
  glitch_.setSettings(glitchSet_, 0);
  glitch_.setTempo(shared_.tempo, 0);
  firstNoteTime_ = -1;
  for (auto& envs : chanEnv_)
    for (EnvelopeRunner& e : envs) e.reset();
  chanEnvSeen_.fill(0);
  chanEnvGate_.fill(false);
  chanEnvTime_.fill(-1);
  chanEnvStarts_ = 0;
  fading_ = false;
  deferredCount_ = 0;
  sustainDown_ = false;
  stackSize_ = 0;
  lastPitch_ = -1.0;
  ageCounter_ = 0;
  noteCounter_ = 0;
  resetLfoClocks();
  stats_.active = 0;
  stats_.peak = 0;
  stats_.steals = 0;
  stats_.fades = 0;
  stats_.dropped = 0;
  stats_.nonFinite = 0;
  stats_.fxResets = 0;
  stats_.swaps = 0;
  stats_.grains = 0;
  stats_.minGain = 1.0f;
  stats_.arpNotes = 0;
  stats_.glitchEvents = 0;
  pinEngineMemory();  // v0.99.5
}

bool Engine::setPatch(const Patch& patch, ResourceLoader* loader, std::vector<std::string>* warnings,
                      const PreparedPatch** prepared) {
  collectGarbage();
  auto* p = new PreparedPatch();
  preparePatch(patch, *p, loader, sampleRate_);
  if (warnings) *warnings = p->warnings;
  return setPrepared(p, prepared);
}

bool Engine::setPrepared(PreparedPatch* p, const PreparedPatch** prepared) {
  collectGarbage();
  if (p) touchResources(p->res);  // v0.98.2.1: its pages in memory before the audio thread needs them
  adoptPatch(p);  // v0.99.5: pinned before the audio thread has it
  PreparedPatch* const superseded = waiting_;
  waiting_ = incoming_.push(p) ? nullptr : p;
  if (prepared) *prepared = p;
  freePatch(superseded);
  return true;
}

bool Engine::postEvent(const Event& e) {
  // v0.99.10: a setting that makes a recording longer: its pages first (made
  // present and pinned here), then the audio thread is given the length.
  switch (e.type) {
    case EventType::GlitchParam:
      if (e.data <= static_cast<int>(GlitchParamId::Position)) {
        applyGlitchParam(uiGlitchSet_, static_cast<GlitchParamId>(e.data), e.value);
        serviceRings();
      }
      break;
    case EventType::TapeSet:
      if (e.data <= static_cast<int>(TapeField::Curve)) {
        applyTapeField(uiTapeSet_, static_cast<TapeField>(e.data), e.value);
        serviceRings();
      }
      break;
    case EventType::ArpStep:
    case EventType::ArpParam: {  // v0.99.30: sent around setStepPattern() (tools, tests)
      if (!events_.push(e)) {
        stats_.dropped.fetch_add(1, std::memory_order_relaxed);
        return false;
      }
      ArpSettings unused;
      for (StepPattern* p : {&stepWanted_, &stepSent_}) {
        if (e.type == EventType::ArpStep) {
          if (isValidArpStepField(e.data)) applyArpStep(*p, e.note, static_cast<ArpStepField>(e.data), e.value);
        } else if (e.data == static_cast<int>(ArpParamId::StepLength) || e.data == static_cast<int>(ArpParamId::StepWrap)) {
          applyArpParam(unused, *p, static_cast<ArpParamId>(e.data), e.value);
        }
      }
      return true;
    }
    case EventType::TapeTilt:
      if ((e.value > 0.0f) != uiTilt_) {
        uiTilt_ = e.value > 0.0f;
        serviceRings();
      }
      break;
    case EventType::FxSet:
      // v0.99.10: a unit opened by a live edit (the audio thread writes it
      // into the playing patch): its lines pinned before the audio thread
      // has the event, and kept until the audio thread has applied it (then
      // its own report, audioFxUnits_, says the unit is in use).
      if (isValidFxType(e.data) && e.note == fxMixIndex(static_cast<FxType>(e.data)) && e.value > 0.0f &&
          !(pinnedFxUnits_ & (1u << e.data))) {
        fxEditMask_ |= 1u << e.data;
        pinPatchWork();
      }
      if (events_.push(e)) {
        fxEditUntil_ = ++fxPosted_;
        return true;
      }
      stats_.dropped.fetch_add(1, std::memory_order_relaxed);
      return false;
    default: break;
  }
  if (events_.push(e)) return true;
  stats_.dropped.fetch_add(1, std::memory_order_relaxed);
  return false;
}

// v0.99.5: every range of the engine's own memory with its class, in the
// order memoryRanges() has always given them (EngineLock locks in this order).
template <class F>
void Engine::eachMemoryRange(F&& f) const {
  f(static_cast<const void*>(this), sizeof(*this), PinClass::Core);
  auto add = [&f](const std::vector<float>& v, PinClass c) {
    if (v.capacity()) f(static_cast<const void*>(v.data()), v.capacity() * sizeof(float), c);
  };
  for (const auto& v : busL_) add(v, PinClass::Core);
  for (const auto& v : busR_) add(v, PinClass::Core);
  for (const auto& v : modTap_) add(v, PinClass::Core);
  for (const auto& v : modTapW_) add(v, PinClass::Core);
  add(workPool_, PinClass::Voices);
  liveRing_.eachRange(liveRing_.cover(), [&f](const void* p, size_t b) { f(p, b, PinClass::Rings); });  // v0.99.10
  add(ring_.storage(), PinClass::Core);  // v0.98.8
  add(monoTmp_, PinClass::Core);
  add(cleanL_, PinClass::Core);
  add(cleanR_, PinClass::Core);
  add(clickBuf_, PinClass::Core);
  add(tapeLoad_, PinClass::Core);  // v0.99.5
  if (morphItems_.capacity())
    f(static_cast<const void*>(morphItems_.data()), morphItems_.capacity() * sizeof(MorphItem), PinClass::Core);
  // v0.98.8.6: the buffers of the master FX, GLITCH, Tape Stop, the limiters
  // and the screen's tap too (all of the engine's data but the patch's material).
  auto delay = [&f](const void* p, size_t bytes) { f(p, bytes, PinClass::Delay); };
  auto rings = [&f](const void* p, size_t bytes) { f(p, bytes, PinClass::Rings); };  // v0.99.10
  auto core = [&f](const void* p, size_t bytes) { f(p, bytes, PinClass::Core); };
  fx_.eachBuffer(delay);
  glitch_.eachBuffer(rings);
  tape_.eachBuffer(rings);
  if (looperReady_.load(std::memory_order_acquire) && looperStorage_) {  // v0.98.9 .. v0.98.9.2
    for (const auto& pl : looperStorage_->plane)
      if (pl.capacity()) f(static_cast<const void*>(pl.data()), pl.capacity() * sizeof(int16_t), PinClass::Looper);
    if (looperStorage_->preRoll.capacity())
      f(static_cast<const void*>(looperStorage_->preRoll.data()), looperStorage_->preRoll.capacity() * sizeof(int16_t), PinClass::Looper);
    if (looperStorage_->pickup.capacity())
      f(static_cast<const void*>(looperStorage_->pickup.data()), looperStorage_->pickup.capacity() * sizeof(int16_t), PinClass::Looper);
  }
  limiter_.eachBuffer(core);
  clickLimiter_.eachBuffer(core);
  spkLimiter_.eachBuffer(core);
  tap_.eachBuffer(core);
}

void Engine::memoryRanges(std::vector<std::pair<const void*, size_t>>& out) const {
  eachMemoryRange([&out](const void* p, size_t bytes, PinClass) { out.emplace_back(p, bytes); });
}

void Engine::memoryRanges(MemRanges& out, PinClass cls) const {
  eachMemoryRange([&out, cls](const void* p, size_t bytes, PinClass c) {
    if (c == cls) out.emplace_back(p, bytes);
  });
}

bool Engine::postKeyEvent(const Event& e) {
  if (keyEvents_.push(e)) return true;
  stats_.dropped.fetch_add(1, std::memory_order_relaxed);
  return false;
}

uint32_t Engine::midiStampNow() {
  const auto us = std::chrono::duration_cast<std::chrono::microseconds>(
                      std::chrono::steady_clock::now().time_since_epoch())
                      .count();
  const uint32_t v = static_cast<uint32_t>(us);
  return v ? v : 1u;  // 0 = unknown
}

// v0.98.9.3 (G3): the MIDI events whose sample has come (at or before `upTo`).
void Engine::handleTimedMidi(int64_t upTo) {
  int k = 0;
  while (k < timedMidiN_ && timedMidi_[static_cast<size_t>(k)].at <= upTo) {
    shared_.now = upTo;
    handleEvent(timedMidi_[static_cast<size_t>(k)].e);
    ++k;
  }
  if (k == 0) return;
  for (int i = k; i < timedMidiN_; ++i) timedMidi_[static_cast<size_t>(i - k)] = timedMidi_[static_cast<size_t>(i)];
  timedMidiN_ -= k;
}

bool Engine::postMidiEvent(const Event& e) {
  if (midiEvents_.push(e)) return true;
  stats_.dropped.fetch_add(1, std::memory_order_relaxed);
  return false;
}

void Engine::setPerformSettings(const PerformSettings& s) {
  postEvent(Event::make(EventType::BendRange, s.bendRange));
  postEvent(Event::make(EventType::Portamento, s.portaTimeMs, 0, static_cast<int>(s.portaMode)));
  postEvent(Event::make(EventType::ChordWindow, s.chordWindowMs));
  postEvent(Event::make(EventType::KeyMidiIn, s.keyMidiIn ? 1.0f : 0.0f));
}

void Engine::setArpSettings(const ArpSettings& s) {
  auto post = [this](ArpParamId id, float v) {
    postEvent(Event::make(EventType::ArpParam, v, 0, static_cast<int>(id)));
  };
  post(ArpParamId::Pattern, static_cast<float>(s.pattern));
  post(ArpParamId::LatchMode, static_cast<float>(s.latchMode));
  post(ArpParamId::Rate, static_cast<float>(s.rate));
  post(ArpParamId::Swing, static_cast<float>(s.swing));
  post(ArpParamId::Gate, static_cast<float>(s.gate));
  post(ArpParamId::Octave, static_cast<float>(s.octave));
  post(ArpParamId::ClockSync, s.clockSync ? 1.0f : 0.0f);
  post(ArpParamId::OctTrnP, static_cast<float>(s.octTrn));
  post(ArpParamId::MidiOut, s.midiOut ? 1.0f : 0.0f);
  post(ArpParamId::On, s.on ? 1.0f : 0.0f);
  post(ArpParamId::Latch, s.latch ? 1.0f : 0.0f);
}

void Engine::setStepPattern(const StepPattern& p) {
  stepWanted_ = p;
  sanitize(stepWanted_);
  serviceStepPattern();
}

void Engine::serviceStepPattern() {
  if (samePattern(stepWanted_, stepSent_)) return;
  auto send = [this](const Event& e) { return events_.sizeApprox() < events_.capacity() / 2 && events_.push(e); };
  if (stepWanted_.length != stepSent_.length) {
    if (!send(Event::make(EventType::ArpParam, static_cast<float>(stepWanted_.length), 0, static_cast<int>(ArpParamId::StepLength)))) return;
    stepSent_.length = stepWanted_.length;
  }
  if (stepWanted_.wrap != stepSent_.wrap) {
    if (!send(Event::make(EventType::ArpParam, static_cast<float>(stepWanted_.wrap), 0, static_cast<int>(ArpParamId::StepWrap)))) return;
    stepSent_.wrap = stepWanted_.wrap;
  }
  for (int i = 0; i < kStepCount; ++i) {
    const ArpStep& want = stepWanted_.steps[static_cast<size_t>(i)];
    if (sameStep(want, stepSent_.steps[static_cast<size_t>(i)])) continue;
    for (int f = 0; f < kArpStepFieldCount; ++f) {
      const ArpStepField field = static_cast<ArpStepField>(f);
      const float v = arpStepValue(want, field);
      if (v == arpStepValue(stepSent_.steps[static_cast<size_t>(i)], field)) continue;
      Event e = Event::make(EventType::ArpStep, v, 0, f);
      e.note = static_cast<uint8_t>(i);
      if (!send(e)) return;
      applyArpStep(stepSent_, i, field, v);
    }
  }
}

void Engine::setGlitchSettings(const GlitchSettings& s) {
  uiGlitchSet_ = s;  // v0.99.10: the ring for all of them at once
  sanitize(uiGlitchSet_);
  serviceRings();
  auto post = [this](GlitchParamId id, float v) {
    postEvent(Event::make(EventType::GlitchParam, v, 0, static_cast<int>(id)));
  };
  post(GlitchParamId::On, s.on ? 1.0f : 0.0f);
  post(GlitchParamId::Rate, static_cast<float>(s.rate));
  post(GlitchParamId::Prob, static_cast<float>(s.prob));
  post(GlitchParamId::HoldProb, static_cast<float>(s.holdProb));
  post(GlitchParamId::Buffer, static_cast<float>(s.buffer));
  post(GlitchParamId::Chaos, static_cast<float>(s.chaos));
  post(GlitchParamId::Length, static_cast<float>(s.length));
  post(GlitchParamId::Amount, static_cast<float>(s.amount));
  post(GlitchParamId::Arp, static_cast<float>(s.arp));
  post(GlitchParamId::Position, static_cast<float>(s.position));
}

void Engine::setTapeStopSettings(const TapeStopSettings& s) {
  uiTapeSet_ = s;  // v0.99.10
  serviceRings();
  auto post = [this](TapeField f, float v) { postEvent(Event::make(EventType::TapeSet, v, 0, static_cast<int>(f))); };
  post(TapeField::Mode, static_cast<float>(s.mode));
  post(TapeField::StopMs, static_cast<float>(s.stopMs));
  post(TapeField::StartMs, static_cast<float>(s.startMs));
  post(TapeField::Curve, static_cast<float>(s.curve));
}

void Engine::ensureLooper() {
  if (looperReady_.load(std::memory_order_acquire)) return;
  looperStorage_ = std::make_unique<LooperStorage>();
  looperStorage_->allocate(sampleRate_);  // touches every page on the app thread
  looper_.setStorage(looperStorage_.get());
  looperReady_.store(true, std::memory_order_release);
  pinLooper();  // v0.99.5
}

void Engine::setLooperSettings(const LooperSettings& s) {
  auto post = [this](LooperField f, float v) { postEvent(Event::make(EventType::LooperSet, v, 0, static_cast<int>(f))); };
  post(LooperField::Source, static_cast<float>(s.source));
  post(LooperField::Length, static_cast<float>(s.length));
  post(LooperField::Quantize, static_cast<float>(s.quantize));
  post(LooperField::Feedback, static_cast<float>(s.feedback));
  post(LooperField::Level, static_cast<float>(s.level));
  post(LooperField::Mute, s.mute ? 1.0f : 0.0f);
  post(LooperField::Click, static_cast<float>(s.click));
  post(LooperField::ClickLevel, static_cast<float>(s.clickLevel));
  post(LooperField::CountIn, static_cast<float>(s.countIn));
}

void Engine::setLoopPanelOpen(bool open) {
  postEvent(Event::make(EventType::LoopPanel, open ? 1.0f : 0.0f));
}

void Engine::looperCommand(LooperCommand cmd) {
  if (cmd == LooperCommand::Trigger) ensureLooper();
  postEvent(Event::make(EventType::LooperCmd, 0.0f, 0, static_cast<int>(cmd)));
}

bool Engine::copyLoopForExport(std::vector<float>& left, std::vector<float>& right, double& sampleRate, uint32_t* serial) {
  if (!looperReady_.load(std::memory_order_acquire)) return false;
  return looper_.copyForExport(left, right, sampleRate, serial);  // v0.98.9.1: holds and waits itself
}

namespace {
inline int64_t dueGridSample(double t) { return static_cast<int64_t>(std::ceil(t - 1e-9)); }

void computeGridBounds(int64_t baseSample, double baseBeats, double tempo, double sr, int64_t now,
                       int64_t& prevBeat, int64_t& nextBeat, int64_t& prevBar, int64_t& nextBarGrid) {
  const double beatFrames = 60.0 * sr / std::max(20.0, tempo);
  const double beatsNow = baseBeats + static_cast<double>(now - baseSample) / beatFrames;
  auto sampleAt = [&](int64_t k) {
    return dueGridSample(static_cast<double>(baseSample) + (static_cast<double>(k) - baseBeats) * beatFrames);
  };
  int64_t kb = std::max<int64_t>(0, static_cast<int64_t>(std::floor(beatsNow)));
  while (sampleAt(kb + 1) <= now) ++kb;
  while (kb > 0 && sampleAt(kb) > now) --kb;
  prevBeat = sampleAt(kb);
  nextBeat = std::max(now + 1, sampleAt(kb + 1));

  int64_t mb = std::max<int64_t>(0, kb / 4);
  while (sampleAt((mb + 1) * 4) <= now) ++mb;
  while (mb > 0 && sampleAt(mb * 4) > now) --mb;
  prevBar = sampleAt(mb * 4);
  nextBarGrid = std::max(now + 1, sampleAt((mb + 1) * 4));
}
}  // namespace

void Engine::ClickSynth::trigger(bool accent, float level01, double sampleRate) {
  const float lvl = clampf(level01, 0.0f, 1.0f);
  if (lvl <= 0.0f) return;
  if (std::fabs(lastOut) > 1e-6f) {
    retrigLeft = 32;
    retrigVal = lastOut;
  }
  const double sr = std::max(8000.0, sampleRate);
  const double f0 = accent ? 1568.0 : 1046.5;  // G6 bar downbeat, C6 beat
  const double durSec = accent ? 0.028 : 0.022;
  const double tauSec = accent ? 0.0060 : 0.0045;
  pos = 0;
  len = std::max(96, static_cast<int>(std::lround(durSec * sr)));
  phase = 0.0;
  baseInc = f0 / sr;
  dropInc = baseInc * (accent ? 0.25 : 0.18);
  dropEnv = 1.0f;
  dropMul = static_cast<float>(std::exp(-1.0 / (0.0008 * sr)));
  env = (accent ? 0.50f : 0.36f) * lvl;
  envMul = static_cast<float>(std::exp(-1.0 / (tauSec * sr)));
  harm2 = accent ? 0.18f : 0.10f;
  norm = 1.0f / (1.0f + harm2);
}

void Engine::ClickSynth::renderAdd(float* dst, int n) {
  if (!active() || n <= 0) return;
  constexpr int kAtk = 32;
  constexpr int kTail = 64;
  for (int i = 0; i < n; ++i) {
    float s = 0.0f;
    if (pos < len) {
      const double p2 = phase * 2.0;
      const float w = (sineLookup(phase - std::floor(phase)) + harm2 * sineLookup(p2 - std::floor(p2))) * norm;
      float gain = env;
      if (pos < kAtk) {
        const float u = (static_cast<float>(pos) + 0.5f) / static_cast<float>(kAtk);
        gain *= 0.5f - 0.5f * std::cos(static_cast<float>(kPi) * u);
      }
      const int rem = len - pos;
      if (rem <= kTail) {
        const float u = static_cast<float>(rem - 1) / static_cast<float>(kTail);
        gain *= 0.5f - 0.5f * std::cos(static_cast<float>(kPi) * u);
      }
      s = w * gain;
      phase += baseInc + dropInc * static_cast<double>(dropEnv);
      if (phase >= 16.0) phase -= 16.0;
      dropEnv *= dropMul;
      env *= envMul;
      ++pos;
    }
    if (retrigLeft > 0) {
      const float a = static_cast<float>(retrigLeft) / 32.0f;
      s += retrigVal * a;
      --retrigLeft;
    }
    lastOut = s;
    dst[i] += s;
  }
  if (!active()) lastOut = 0.0f;
}

// v0.98.9.1 .. v0.98.9.2: the ARP's bar grid followed piecewise-exactly across tempo changes.
void Engine::advanceBarGrid(int64_t now) {
  if (arpRunStart_ != gridOrigin_) {
    gridOrigin_ = arpRunStart_;
    gridBaseBeats_ = 0.0;
    gridBaseSample_ = arpRunStart_;
    gridTempo_ = shared_.tempo;
  }
  if (arpRunStart_ < 0) return;
  if (shared_.tempo != gridTempo_) {
    if (now > gridBaseSample_) {
      gridBaseBeats_ += static_cast<double>(now - gridBaseSample_) * std::max(20.0, gridTempo_) / (60.0 * sampleRate_);
      gridBaseSample_ = now;
    }
    gridTempo_ = shared_.tempo;
  }
}

void Engine::advanceFreeGrid(int64_t now) {
  if (shared_.tempo != freeTempo_) {
    if (now > freeBaseSample_) {
      freeBaseBeats_ += static_cast<double>(now - freeBaseSample_) * std::max(20.0, freeTempo_) / (60.0 * sampleRate_);
      freeBaseSample_ = now;
    }
    freeTempo_ = shared_.tempo;
  }
}

void Engine::rebaseFreeGrid(int64_t now) {
  freeBaseSample_ = now;
  freeBaseBeats_ = 0.0;
  freeTempo_ = shared_.tempo;
  lastClickSample_ = -1000;
}

LooperGrid Engine::looperGrid(int64_t now) {
  LooperGrid g;
  g.clockOut = outClock_ && !outRunning_;  // v0.98.9.3 (P1)
  advanceBarGrid(now);
  advanceFreeGrid(now);
  if (arpRunStart_ >= 0) {
    g.arpRunning = true;
    g.audible = true;
    computeGridBounds(gridBaseSample_, gridBaseBeats_, gridTempo_, sampleRate_, now,
                      g.prevBeat, g.nextBeat, g.prevBar, g.nextBarGrid);
    g.nextBar = (g.prevBar == now) ? now : g.nextBarGrid;
  } else if (extClockDrives()) {  // v0.98.9.3 (G1)
    g.onClock = true;
    g.audible = true;
    const double beatFrames = 60.0 * sampleRate_ / std::max(20.0, shared_.tempo);
    if (lastExtBeatSample_ >= 0) {
      g.prevBeat = lastExtBeatSample_;
      g.nextBeat = std::max(now + 1, lastExtBeatSample_ + dueGridSample(beatFrames));
    }
    if (lastExtBarSample_ >= 0) {
      g.prevBar = lastExtBarSample_;
      g.nextBarGrid = std::max(now + 1, lastExtBarSample_ + dueGridSample(4.0 * beatFrames));
    }
  } else {
    const LooperState st = looper_.state();
    g.audible = looper_.settings().click == LooperClick::On &&
                (loopPanelOpen_ || (st != LooperState::Empty && st != LooperState::Stop));
    computeGridBounds(freeBaseSample_, freeBaseBeats_, freeTempo_, sampleRate_, now,
                      g.prevBeat, g.nextBeat, g.prevBar, g.nextBarGrid);
  }
  return g;
}

void Engine::applyLooperStep(const Looper::StepResult& sr, int64_t t) {
  if (sr.rebaseFreeGrid) rebaseFreeGrid(t);
  if (sr.startedTransport) looperTransportStarted(t);
}

bool Engine::shouldSoundClick() const {
  const LooperState st = looper_.state();
  if (st == LooperState::CountIn) return true;
  const LooperClick mode = looper_.settings().click;
  if (mode == LooperClick::Off) return false;
  if (mode == LooperClick::Rec) return st == LooperState::Rec || st == LooperState::Overdub;
  return arpRunStart_ >= 0 || st == LooperState::Waiting || st == LooperState::Rec ||
         st == LooperState::Play || st == LooperState::Overdub || loopPanelOpen_;
}

void Engine::triggerClick(bool accent, int64_t now) {
  lastClickSample_ = now;
  if (!clickOutput_.load(std::memory_order_relaxed)) return;
  const float lvl = static_cast<float>(looper_.settings().clickLevel) * 0.01f;
  clickSynth_.trigger(accent, lvl, sampleRate_);
}

void Engine::updateClickAt(int64_t now) {
  if (!shouldSoundClick()) {
    curClickBeat_ = 0;
    return;
  }
  const LooperState st = looper_.state();
  if (st == LooperState::CountIn) {
    const int64_t orig = looper_.countOrigin();
    const int64_t end = looper_.nextWakeTime();
    const double beatF = 60.0 * sampleRate_ / std::max(20.0, looper_.countTempo());
    if (orig >= 0 && now >= orig && now < end) {
      int beatIdx = 0;
      for (int b = 0; b < 4; ++b) {
        const int64_t bs = orig + dueGridSample(static_cast<double>(b) * beatF);
        if (bs <= now) beatIdx = b;
        if (bs == now && lastClickSample_ != now) triggerClick(b == 0, now);
      }
      curClickBeat_ = beatIdx + 1;
    }
    return;
  }
  // v0.98.9.3 (G4): while a loop records or plays, the click follows its own beats.
  if (st == LooperState::Rec) {
    const int64_t wp = looper_.writePos();
    const double beatF = 60.0 * sampleRate_ / std::max(20.0, looper_.recTempo());
    int64_t b = std::max<int64_t>(0, static_cast<int64_t>(std::floor(static_cast<double>(wp) / beatF)));
    while (dueGridSample(static_cast<double>(b + 1) * beatF) <= wp) ++b;
    while (b > 0 && dueGridSample(static_cast<double>(b) * beatF) > wp) --b;
    curClickBeat_ = static_cast<int>(b % 4) + 1;
    if (dueGridSample(static_cast<double>(b) * beatF) == wp && lastClickSample_ != now) {
      triggerClick((b % 4) == 0, now);
    }
    return;
  }
  if ((st == LooperState::Play || st == LooperState::Overdub) && looper_.loopLen() > 0) {
    const int64_t len = looper_.loopLen();
    const int64_t pp = looper_.playPos();
    const int bars = looper_.recBars();
    if (bars > 0) {
      const int totalBeats = bars * 4;
      int b = std::clamp(static_cast<int>(pp * totalBeats / len), 0, totalBeats - 1);
      while (b + 1 < totalBeats && (static_cast<int64_t>(b + 1) * len) / totalBeats <= pp) ++b;
      curClickBeat_ = (b % 4) + 1;
      const int64_t bs = (static_cast<int64_t>(b) * len) / totalBeats;
      if (bs == pp && lastClickSample_ != now) triggerClick((b % 4) == 0, now);
    } else {
      const double beatF = 60.0 * sampleRate_ / std::max(20.0, looper_.recTempo());
      const int64_t minTail = static_cast<int64_t>(0.25 * beatF);
      int64_t b = std::max<int64_t>(0, static_cast<int64_t>(std::floor(static_cast<double>(pp) / beatF)));
      while (dueGridSample(static_cast<double>(b + 1) * beatF) <= pp) ++b;
      while (b > 0 && dueGridSample(static_cast<double>(b) * beatF) > pp) --b;
      curClickBeat_ = static_cast<int>(b % 4) + 1;
      const int64_t bs = dueGridSample(static_cast<double>(b) * beatF);
      if (bs == pp && (b == 0 || bs <= len - minTail) && lastClickSample_ != now) {
        triggerClick((b % 4) == 0, now);
      }
    }
    return;
  }
  if (arpRunStart_ >= 0) {
    const double beatF = 60.0 * sampleRate_ / std::max(20.0, gridTempo_);
    const double beatsNow = gridBaseBeats_ + static_cast<double>(now - gridBaseSample_) / beatF;
    auto sampleAt = [&](int64_t k) {
      return dueGridSample(static_cast<double>(gridBaseSample_) + (static_cast<double>(k) - gridBaseBeats_) * beatF);
    };
    int64_t kb = std::max<int64_t>(0, static_cast<int64_t>(std::floor(beatsNow)));
    while (sampleAt(kb + 1) <= now) ++kb;
    while (kb > 0 && sampleAt(kb) > now) --kb;
    curClickBeat_ = static_cast<int>(kb % 4) + 1;
    if (sampleAt(kb) == now && lastClickSample_ != now) triggerClick((kb % 4) == 0, now);
    return;
  }
  if (extClockDrives()) {
    // External MIDI clock triggers beats directly inside MidiClock handling.
    if (curClickBeat_ <= 0) curClickBeat_ = 1;
    return;
  }
  // Waiting or Empty with PERF > LOOP open: continuous internal beat grid.
  const double beatF = 60.0 * sampleRate_ / std::max(20.0, freeTempo_);
  const double beatsNow = freeBaseBeats_ + static_cast<double>(now - freeBaseSample_) / beatF;
  auto sampleAt = [&](int64_t k) {
    return dueGridSample(static_cast<double>(freeBaseSample_) + (static_cast<double>(k) - freeBaseBeats_) * beatF);
  };
  int64_t kb = std::max<int64_t>(0, static_cast<int64_t>(std::floor(beatsNow)));
  while (sampleAt(kb + 1) <= now) ++kb;
  while (kb > 0 && sampleAt(kb) > now) --kb;
  curClickBeat_ = static_cast<int>(kb % 4) + 1;
  if (sampleAt(kb) == now && lastClickSample_ != now) triggerClick((kb % 4) == 0, now);
}

int64_t Engine::nextClickWake(int64_t now) const {
  if (!shouldSoundClick()) return INT64_MAX;
  const LooperState st = looper_.state();
  if (st == LooperState::CountIn) {
    const int64_t orig = looper_.countOrigin();
    const int64_t end = looper_.nextWakeTime();
    const double beatF = 60.0 * sampleRate_ / std::max(20.0, looper_.countTempo());
    if (orig >= 0) {
      for (int b = 0; b < 4; ++b) {
        const int64_t bs = orig + dueGridSample(static_cast<double>(b) * beatF);
        if (bs > now && bs < end) return bs;
      }
    }
    return end;
  }
  if (st == LooperState::Rec) {
    const int64_t wp = looper_.writePos();
    const double beatF = 60.0 * sampleRate_ / std::max(20.0, looper_.recTempo());
    int64_t b = std::max<int64_t>(0, static_cast<int64_t>(std::floor(static_cast<double>(wp) / beatF)));
    while (dueGridSample(static_cast<double>(b + 1) * beatF) <= wp) ++b;
    return now + (dueGridSample(static_cast<double>(b + 1) * beatF) - wp);
  }
  if ((st == LooperState::Play || st == LooperState::Overdub) && looper_.loopLen() > 0) {
    const int64_t len = looper_.loopLen();
    const int64_t pp = looper_.playPos();
    const int bars = looper_.recBars();
    if (bars > 0) {
      const int totalBeats = bars * 4;
      for (int b = 1; b < totalBeats; ++b) {
        const int64_t bs = (static_cast<int64_t>(b) * len) / totalBeats;
        if (bs > pp) return now + (bs - pp);
      }
      return now + std::max<int64_t>(1, len - pp);
    }
    const double beatF = 60.0 * sampleRate_ / std::max(20.0, looper_.recTempo());
    const int64_t minTail = static_cast<int64_t>(0.25 * beatF);
    int64_t b = std::max<int64_t>(0, static_cast<int64_t>(std::floor(static_cast<double>(pp) / beatF)));
    while (dueGridSample(static_cast<double>(b + 1) * beatF) <= pp) ++b;
    const int64_t nextBs = dueGridSample(static_cast<double>(b + 1) * beatF);
    if (nextBs < len && nextBs <= len - minTail) return now + (nextBs - pp);
    return now + std::max<int64_t>(1, len - pp);
  }
  if (arpRunStart_ >= 0) {
    const double beatF = 60.0 * sampleRate_ / std::max(20.0, gridTempo_);
    const double beatsNow = gridBaseBeats_ + static_cast<double>(now - gridBaseSample_) / beatF;
    auto sampleAt = [&](int64_t k) {
      return dueGridSample(static_cast<double>(gridBaseSample_) + (static_cast<double>(k) - gridBaseBeats_) * beatF);
    };
    int64_t kb = std::max<int64_t>(0, static_cast<int64_t>(std::floor(beatsNow)));
    while (sampleAt(kb + 1) <= now) ++kb;
    return sampleAt(kb + 1);
  }
  if (extClockDrives()) return INT64_MAX;
  const double beatF = 60.0 * sampleRate_ / std::max(20.0, freeTempo_);
  const double beatsNow = freeBaseBeats_ + static_cast<double>(now - freeBaseSample_) / beatF;
  auto sampleAt = [&](int64_t k) {
    return dueGridSample(static_cast<double>(freeBaseSample_) + (static_cast<double>(k) - freeBaseBeats_) * beatF);
  };
  int64_t kb = std::max<int64_t>(0, static_cast<int64_t>(std::floor(beatsNow)));
  while (sampleAt(kb + 1) <= now) ++kb;
  return sampleAt(kb + 1);
}

bool Engine::loopBeatsLead() const {
  const LooperState st = looper_.state();
  return st == LooperState::Rec || ((st == LooperState::Play || st == LooperState::Overdub) && looper_.loopLen() > 0);
}

void Engine::checkArpStopped(int64_t now) {
  if (arpRunStart_ < 0 || (arpSet_.on && arp_.running())) return;
  arpRunStart_ = -1;
  if (!extClockDrives()) {
    applyLooperStep(looper_.onBarGridStopped(now, shared_.tempo, looperGrid(now)), now);
  }
  if (ringWaitBar_) {
    ringWaitBar_ = false;
    ringWaitSample_ = -1;
    ringWaiting_ = true;
  }
}

// A looper command or step just started the transport: MIDI Start and, at
// the same sample, the first clock (review G7).
void Engine::looperTransportStarted(int64_t t) {
  if (!outClock_ || outRunning_) return;
  pushOut(EventType::MidiStart, 0, 0.0f, t);
  outRunning_ = true;
  pushOut(EventType::MidiClock, 0, 0.0f, t);
  nextClockOut_ = static_cast<double>(t) + sampleRate_ * 60.0 / (std::max(20.0, shared_.tempo) * 24.0);
}

void Engine::setExternal(ExternalSource src, float value) {
  const int i = static_cast<int>(src);
  if (!isValidExternalSource(i)) return;
  external_[static_cast<size_t>(i)].store(value, std::memory_order_relaxed);
}

// v0.99.10: the rings' windows follow what the settings (app thread) and the
// audio thread (a slower tempo, a stop running) need. A larger window is made
// present and pinned before it is published; a smaller one is published and
// unpinned once the audio thread has taken it. One change at a time.
void Engine::serviceRings() {
  if (sampleRate_ <= 0.0) return;
  bool repin = false;
  auto one = [this, &repin](AudioRing& r, int64_t need) {
    if (r.empty()) return;
    const int64_t pub = r.window();
    const bool taken = r.windowInUse() == pub;
    if (taken && r.cover() > pub) {  // a smaller window taken: the rest unpinned
      r.setCover(pub);
      repin = true;
    }
    const int64_t want = ringWindowFor(std::max<int64_t>(need, 1024), r.room());
    if (want > pub) {  // also while the last change is not taken yet
      r.growTo(want);
      if (r.cover() < want) {
        r.setCover(want);
        pinRings();  // before the audio thread may use it
        repin = false;
      }
      r.publishWindow(want);
    } else if (want < pub && taken) {
      r.publishWindow(want);  // unpinned at a later call, once taken
    }
  };
  const double tempo = glitch_.tempoInUse();
  one(glitch_.ring(), std::max(Glitch::ringNeed(uiGlitchSet_, tempo, sampleRate_), glitch_.audioNeed()));
  one(tape_.ring(), std::max(TapeStop::ringNeed(uiTapeSet_, uiTilt_, Glitch::tapeEventFrames(uiGlitchSet_, tempo, sampleRate_),
                                                sampleRate_),
                             tape_.audioNeed()));
  if (liveOffPending_ && !liveWriting_.load(std::memory_order_acquire)) {
    liveOffPending_ = false;
    liveRing_.setCover(0);
    repin = true;
  }
  if (repin) pinRings();
}

void Engine::pinRings() {
  if (!pinner_ || !enginePinned_) return;
  MemRanges r;
  memoryRanges(r, PinClass::Rings);
  pinner_->pin(&glitch_, r, PinClass::Rings);
}

// v0.99.17: the MIC LEVEL source (SPEC 7.3). The sub-block's RMS, smoothed
// (kMicLevelAttackMs rising, kMicLevelReleaseMs falling; no input falls to 0
// the same way), read in dBFS between kMicLevelFloorDb (0) and kMicLevelTopDb (1).
// Audio thread: no allocation, one exp and one log a sub-block.
void Engine::updateMicLevel(const float* in, int n) {
  if (n <= 0) return;
  float rms = 0.0f;
  if (in) {
    double s = 0.0;
    for (int i = 0; i < n; ++i) {
      const float x = in[i];
      if (std::isfinite(x)) s += static_cast<double>(x) * x;
    }
    rms = static_cast<float>(std::sqrt(s / n));
  }
  const float ms = rms > micEnv_ ? config::kMicLevelAttackMs : config::kMicLevelReleaseMs;
  const float a = static_cast<float>(std::exp(-static_cast<double>(n) * 1000.0 / (ms * sampleRate_)));
  micEnv_ = rms + (micEnv_ - rms) * a;
  if (micEnv_ < 1e-9f) micEnv_ = 0.0f;
  const float db = micEnv_ > 0.0f ? 20.0f * std::log10(micEnv_) : -200.0f;
  shared_.external[static_cast<size_t>(ExternalSource::MicLevel)] =
      clampf((db - config::kMicLevelFloorDb) / (config::kMicLevelTopDb - config::kMicLevelFloorDb), 0.0f, 1.0f);
}

void Engine::setLiveInput(bool on) {
  if (on == liveWanted_ || liveRing_.empty()) return;
  liveWanted_ = on;
  if (on) {
    liveOffPending_ = false;
    liveRing_.growTo(liveRing_.room());
    if (liveRing_.cover() < liveRing_.room()) {
      liveRing_.setCover(liveRing_.room());
      pinRings();
    }
  } else {
    liveOffPending_ = true;  // serviceRings(), once the input has stopped
  }
}

uint32_t Engine::ringClips() const {
  return glitch_.ring().clipped() + tape_.ring().clipped() + liveRing_.clipped();
}

void Engine::collectGarbage() {
  serviceRings();  // v0.99.10
  serviceFxPins();  // v0.99.10
  PreparedPatch* p = nullptr;
  while (garbage_.pop(p)) freePatch(p);  // v0.99.5: unpinned, then freed
  if (waiting_ && incoming_.push(waiting_)) waiting_ = nullptr;  // v0.99.30
  serviceStepPattern();
  Lyrics* l = nullptr;
  while (lyricsGarbage_.pop(l)) delete l;
  WaveSwap* ws = nullptr;
  while (waveGarbage_.pop(ws)) freeWave(ws);
  ImageSwap* is = nullptr;
  while (imageGarbage_.pop(is)) freeImage(is);
}

void Engine::clearLiveWavesAudio() {
  for (WaveSwap*& cur : liveWaves_) {
    if (cur && waveGarbage_.push(cur)) cur = nullptr;
  }
  // v0.99.4: live images too (a new patch carries its own grids).
  for (ImageSwap*& cur : liveImages_) {
    if (cur && imageGarbage_.push(cur)) cur = nullptr;
  }
}

void Engine::syncActiveResourcesAudio() {
  if (!current_) return;
  activeRes_ = current_->res;
  for (size_t i = 0; i < liveWaves_.size(); ++i) {
    if (liveWaves_[i]) activeRes_.waves[i] = liveWaves_[i]->owned ? liveWaves_[i]->owned.get() : nullptr;
  }
  for (size_t i = 0; i < liveImages_.size(); ++i) {
    if (liveImages_[i]) activeRes_.images[i] = liveImages_[i]->owned ? liveImages_[i]->owned.get() : nullptr;
  }
  shared_.activeRes = &activeRes_;
}

EngineStats Engine::stats() const {
  EngineStats s;
  s.activeVoices = stats_.active.load(std::memory_order_relaxed);
  s.peakVoices = stats_.peak.load(std::memory_order_relaxed);
  s.steals = stats_.steals.load(std::memory_order_relaxed);
  s.fades = stats_.fades.load(std::memory_order_relaxed);
  s.fadeDb = stats_.fadeDb.load(std::memory_order_relaxed);
  s.droppedEvents = stats_.dropped.load(std::memory_order_relaxed);
  s.nonFiniteSamples = stats_.nonFinite.load(std::memory_order_relaxed);
  s.fxResets = stats_.fxResets.load(std::memory_order_relaxed);
  s.patchSwaps = stats_.swaps.load(std::memory_order_relaxed);
  s.peakGrains = stats_.grains.load(std::memory_order_relaxed);
  s.minLimiterGain = stats_.minGain.load(std::memory_order_relaxed);
  s.minSpeakerGain = stats_.minSpeakerGain.load(std::memory_order_relaxed);
  s.limiterReducedSamples = stats_.limiterReduced.load(std::memory_order_relaxed);
  s.speakerReducedSamples = stats_.speakerReduced.load(std::memory_order_relaxed);
  s.arpNotes = stats_.arpNotes.load(std::memory_order_relaxed);
  s.glitchEvents = stats_.glitchEvents.load(std::memory_order_relaxed);
  s.lyricSyllable = stats_.lyricSyllable.load(std::memory_order_relaxed);
  s.lyricAdvances = stats_.lyricAdvances.load(std::memory_order_relaxed);
  s.noteOns = stats_.noteOns.load(std::memory_order_relaxed);
  s.morphs = stats_.morphs.load(std::memory_order_relaxed);
  return s;
}

void Engine::resetStats() { stats_.resetRequest.store(true, std::memory_order_release); }

// --- Audio thread -------------------------------------------------------------

void Engine::resetLfoClocks() {
  for (int i = 0; i < config::kNumLfos; ++i) {
    const LfoPatch& l = current_ ? current_->patch.lfos[i] : LfoPatch{};
    LfoClock& c = shared_.lfo[i];
    c.phaseAtBase = l.phase;
    c.baseTime = time_;
    c.ratePerSample = lfoRate(l, shared_.tempo) / sampleRate_;
  }
}

void Engine::rebaseLfoClocks() {
  for (int i = 0; i < config::kNumLfos; ++i) {
    LfoClock& c = shared_.lfo[i];
    c.phaseAtBase = c.phaseAt(shared_.now);
    c.baseTime = shared_.now;
    c.ratePerSample = lfoRate(current_->patch.lfos[i], shared_.tempo) / sampleRate_;
  }
}

void Engine::startPatchChange() {
  if (fading_ || (incoming_.empty() && !heldSwap_)) return;
  // v0.97.1.4: a patch handed over as a morph (the newest of the queue).
  {
    PreparedPatch* const* front = incoming_.peek();
    if (!heldSwap_ && front && *front && (*front)->morphMs > 0.0f && current_ && garbage_.sizeApprox() + 2 <= garbage_.capacity()) {
      PreparedPatch* p = nullptr;
      incoming_.pop(p);
      PreparedPatch* next = nullptr;
      while (garbage_.sizeApprox() + 2 <= garbage_.capacity() && incoming_.pop(next)) {
        garbage_.push(p);  // superseded before it was ever used
        p = next;
      }
      if (p->morphMs > 0.0f) {
        startMorph(p);
        return;
      }
      // The newest one is a plain change after all: the usual fade, with it.
      heldSwap_ = p;
    }
  }
  bool sounding = false;
  for (const Voice& v : voices_) sounding = sounding || !v.idle();
  if (!sounding) {
    swapPatch();
  } else {
    fading_ = true;
    fadeLeft_ = fadeLen_;
  }
}

void Engine::swapPatch() {
  // Two retire slots are needed in the worst case; otherwise wait.
  if (garbage_.sizeApprox() + 2 > garbage_.capacity()) return;
  PreparedPatch* p = nullptr;
  if (heldSwap_) {  // v0.97.1.4
    p = heldSwap_;
    heldSwap_ = nullptr;
  } else if (!incoming_.pop(p)) {
    fading_ = false;
    return;
  }
  PreparedPatch* next = nullptr;
  while (garbage_.sizeApprox() + 2 <= garbage_.capacity() && incoming_.pop(next)) {
    garbage_.push(p);  // superseded before it was ever used
    p = next;
  }
  // A patch with other lyrics starts from its first syllable. Lyrics handed
  // over while playing (v0.90) give way to the new patch's.
  if (!current_ || !lyrics().sameSyllables(p->patch.lyrics)) lyricsReset();
  if (lyricsLive_ && lyricsGarbage_.push(lyricsLive_)) lyricsLive_ = nullptr;
  if (current_) garbage_.push(current_);
  current_ = p;
  clearLiveWavesAudio();
  syncActiveResourcesAudio();
  fading_ = false;
  allSoundOff();
  resetLfoClocks();
  chaos_.clear();  // parameter indices belong to the old patch
  for (auto& ch : modeShared_.tapeKeys) ch.fill(ModeShared::TapeKey{});  // v0.96.7: every tape at its head
  fxLiveGrid_ = -1;
  for (auto& ch : chanProcReady_) ch.fill(false);
  vocReady_.fill(false);
  grandFade_.fill(0);
  grandJoin_.fill(GrandJoin{});
  stats_.swaps.fetch_add(1, std::memory_order_relaxed);
  // Note events that arrived during the fade.
  const int count = deferredCount_;
  deferredCount_ = 0;
  for (int i = 0; i < count; ++i) handleEvent(deferred_[static_cast<size_t>(i)]);
}

// --- Patch morph (v0.97.1.4, SPEC 19 #101) ------------------------------------------

namespace {

constexpr int kMorphFadePeriods = 22;  // a channel of another mode fades over about 15 ms

bool sameSample(const SampleSlot& a, const SampleSlot& b) {
  return std::strcmp(a.source.data(), b.source.data()) == 0 && a.root == b.root && a.lowKey == b.lowKey && a.highKey == b.highKey &&
         a.lowVel == b.lowVel && a.highVel == b.highVel && a.group == b.group && a.fine == b.fine && a.gainDb == b.gainDb;
}

// The resources two patches prepare are the same (files, zones, develop).
bool sameResources(const Patch& a, const Patch& b) {
  for (int i = 0; i < kNumSampleSlots; ++i)
    if (!sameSample(a.samples[i], b.samples[i])) return false;
  for (int i = 0; i < kNumTableSlots; ++i) {
    const TableSlot &x = a.tables[i], &y = b.tables[i];
    if (std::strcmp(x.source.data(), y.source.data()) != 0 || x.rows != y.rows || x.dcRemove != y.dcRemove || x.normalize != y.normalize)
      return false;
  }
  for (int i = 0; i < kNumImageSlots; ++i)
    if (std::strcmp(a.images[i].source.data(), b.images[i].source.data()) != 0 || a.images[i].develop != b.images[i].develop) return false;
  for (int i = 0; i < config::kNumUserWaves; ++i)
    if (std::strcmp(a.waves[i].source.data(), b.waves[i].source.data()) != 0) return false;
  return true;
}

bool layoutUsesRefs(const ParamLayout& lay, const float* p) {
  for (int i = 0; i < lay.count; ++i)
    if (lay.params[i].kind == ParamKind::WaveRef && p[i] > 0.5f) return true;
  return false;
}

// The channel's sound depends on the patch's resources (its voices may hold
// pointers into them).
bool usesResources(const ChannelPatch& cp) {
  switch (cp.mode) {
    case SynthMode::Wavetable:
    case SynthMode::Granular:
    case SynthMode::Sampler:
    case SynthMode::Tape:
    case SynthMode::ImageSynth:
    case SynthMode::Vocoder: return true;
    default: break;
  }
  if (layoutUsesRefs(*modeOps(cp.mode).layout, cp.params.data())) return true;
  for (const ProcSlotPatch& s : cp.slots) {
    if (s.type == ProcType::ImageFilter) return true;
    if (layoutUsesRefs(*procOps(s.type).layout, s.params.data())) return true;
  }
  return false;
}

bool sameEnvShape(const EnvelopeDef& a, const EnvelopeDef& b) {
  if (a.numPoints != b.numPoints || a.sustainPoint != b.sustainPoint || a.loopMode != b.loopMode || a.loopStart != b.loopStart ||
      a.loopEnd != b.loopEnd || a.unit != b.unit || a.bipolar != b.bipolar)
    return false;
  for (int i = 0; i < a.numPoints; ++i)
    if (a.points[static_cast<size_t>(i)].curve != b.points[static_cast<size_t>(i)].curve ||
        a.points[static_cast<size_t>(i)].group != b.points[static_cast<size_t>(i)].group)
      return false;
  return true;
}

}  // namespace

void Engine::addMorph(float* v, float from, float to, bool log, int kind, int channel, int slot, int index) {
  if (from == to || morphItems_.size() >= morphItems_.capacity()) {
    if (morphItems_.size() >= morphItems_.capacity()) *v = to;  // no room: the target at once
    return;
  }
  MorphItem m;
  m.v = v;
  m.from = from;
  m.to = to;
  m.log = log && from > 0.0f && to > 0.0f;
  m.kind = static_cast<int8_t>(kind);
  m.channel = static_cast<int8_t>(channel);
  m.slot = static_cast<int8_t>(slot);
  m.index = static_cast<int16_t>(index);
  morphItems_.push_back(m);  // within the capacity reserved in prepare(): no allocation
  *v = from;                 // the sound goes on from where it was
}

void Engine::startMorph(PreparedPatch* p) {
  // `old` is the patch playing now; mid-morph its values are the morph's
  // current ones, so a new morph starts from the sound as it is.
  PreparedPatch* old = current_;
  Patch& to = p->patch;
  const Patch& from = old->patch;
  morphItems_.clear();
  std::array<bool, config::kNumChannels> same{};
  const bool resSame = sameResources(from, to);
  for (int c = 0; c < config::kNumChannels; ++c) {
    const ChannelPatch& a = from.channels[c];
    ChannelPatch& b = to.channels[c];
    bool s = a.enabled && b.enabled && a.mode == b.mode;
    for (int k = 0; s && k < config::kNumProcSlots; ++k) s = a.slots[k].type == b.slots[k].type;
    if (s && (usesResources(a) || usesResources(b))) s = resSame;
    same[static_cast<size_t>(c)] = s;
    if (!s) continue;
    // Continuous values move; stepped ones (enums, switches, references,
    // whole numbers) are the target's at once (C.P.S.).
    const ParamLayout& lay = *modeOps(b.mode).layout;
    for (int i = 0; i < lay.count; ++i) {
      const ParamDesc& d = lay.params[i];
      if (d.kind != ParamKind::Float || d.transient) continue;
      addMorph(&b.params[static_cast<size_t>(i)], a.params[static_cast<size_t>(i)], b.params[static_cast<size_t>(i)],
               d.scale == ParamScale::Log, 1, c, -1, i);
    }
    for (int k = 0; k < config::kNumProcSlots; ++k) {
      const ParamLayout& sl = *procOps(b.slots[k].type).layout;
      for (int i = 0; i < sl.count; ++i) {
        const ParamDesc& d = sl.params[i];
        if (d.kind != ParamKind::Float) continue;
        addMorph(&b.slots[k].params[static_cast<size_t>(i)], a.slots[k].params[static_cast<size_t>(i)],
                 b.slots[k].params[static_cast<size_t>(i)], d.scale == ParamScale::Log, 2, c, k, i);
      }
      // v0.99.7: the CURVE's points move when both lines have as many
      // points; otherwise the target's line at once.
      SlotCurve& bc = b.slots[k].curve;
      const SlotCurve& ac = a.slots[k].curve;
      if (ac.numPoints == bc.numPoints) {
        for (int i = 1; i < bc.numPoints - 1; ++i)
          addMorph(&bc.points[static_cast<size_t>(i)].x, ac.points[static_cast<size_t>(i)].x,
                   bc.points[static_cast<size_t>(i)].x, false);
        for (int i = 0; i < bc.numPoints; ++i)
          addMorph(&bc.points[static_cast<size_t>(i)].db, ac.points[static_cast<size_t>(i)].db,
                   bc.points[static_cast<size_t>(i)].db, false);
      }
    }
    addMorph(&b.level, a.level, b.level, false);
    addMorph(&b.pan, a.pan, b.pan, false);
    addMorph(&b.fine, a.fine, b.fine, false);
    addMorph(&b.amp.velSens, a.amp.velSens, b.amp.velSens, false);
    addMorph(&b.amp.pan, a.amp.pan, b.amp.pan, false);
    if (sameEnvShape(a.amp.env, b.amp.env)) {
      for (int i = 0; i < b.amp.env.numPoints; ++i) {
        EnvPoint& q = b.amp.env.points[static_cast<size_t>(i)];
        const EnvPoint& o = a.amp.env.points[static_cast<size_t>(i)];
        addMorph(&q.time, o.time, q.time, false);
        addMorph(&q.level, o.level, q.level, false);
        addMorph(&q.slope, o.slope, q.slope, false);
      }
    }
  }
  for (int e = 0; e < config::kNumFreeEnvelopes; ++e) {
    if (!sameEnvShape(from.envelopes[e], to.envelopes[e])) continue;
    for (int i = 0; i < to.envelopes[e].numPoints; ++i) {
      EnvPoint& q = to.envelopes[e].points[static_cast<size_t>(i)];
      const EnvPoint& o = from.envelopes[e].points[static_cast<size_t>(i)];
      addMorph(&q.time, o.time, q.time, false);
      addMorph(&q.level, o.level, q.level, false);
      addMorph(&q.slope, o.slope, q.slope, false);
    }
  }
  for (int l = 0; l < config::kNumLfos; ++l) {
    const LfoPatch& a = from.lfos[l];
    LfoPatch& b = to.lfos[l];
    if (a.sync != b.sync || a.poly != b.poly) continue;
    addMorph(&b.rateHz, a.rateHz, b.rateHz, true, 4);
    addMorph(&b.syncBeats, a.syncBeats, b.syncBeats, true, 4);
    addMorph(&b.fadeMs, a.fadeMs, b.fadeMs, false, 4);
  }
  for (int m = 0; m < config::kNumModSlots; ++m) {
    const ModSlot& a = from.matrix[m];
    ModSlot& b = to.matrix[m];
    if (a.source == b.source && a.dest == b.dest && a.via == b.via && a.sourceCc == b.sourceCc && a.viaCc == b.viaCc) addMorph(&b.amount, a.amount, b.amount, false);
  }
  for (int u = 0; u < kFxCount; ++u) {
    const ParamLayout& fl = fxLayout(static_cast<FxType>(u));
    for (int i = 0; i < fl.count; ++i) {
      const ParamDesc& d = fl.params[i];
      if (d.kind != ParamKind::Float) continue;
      addMorph(&to.fx.units[u].params[static_cast<size_t>(i)], from.fx.units[u].params[static_cast<size_t>(i)],
               to.fx.units[u].params[static_cast<size_t>(i)], d.scale == ParamScale::Log, 3);
    }
  }
  addMorph(&to.masterAdsr.attack, from.masterAdsr.attack, to.masterAdsr.attack, false);
  addMorph(&to.masterAdsr.decay, from.masterAdsr.decay, to.masterAdsr.decay, false);
  addMorph(&to.masterAdsr.sustain, from.masterAdsr.sustain, to.masterAdsr.sustain, false);
  addMorph(&to.masterAdsr.release, from.masterAdsr.release, to.masterAdsr.release, false);
  addMorph(&p->gain, old->gain, p->gain, true);

  // GRAND to GRAND with other slots: the soundboard goes on, the slots begin again. GRAND to
  // another mode: its notes go on with the LEVEL and PAN the channel had, the board too, and fade.
  std::array<bool, config::kNumChannels> boardGoesOn{}, boardFades{};
  for (size_t c = 0; c < boardFades.size(); ++c) {
    if (same[c] || !old->channelOn[c] || !vocReady_[c] || from.channels[c].mode != SynthMode::Grand) continue;
    boardGoesOn[c] = p->channelOn[c] && to.channels[c].mode == SynthMode::Grand;
    boardFades[c] = !boardGoesOn[c];
    grandJoin_[c].changed = true;
    if (boardFades[c]) grandFade_[c] = kMorphFadePeriods * config::kControlInterval, grandFadeL_[c] = vocGL_[c], grandFadeR_[c] = vocGR_[c];
  }

  // Sounding voices: channels of the same mode go on (their copies of the
  // mode / slot values now from the morph's start, the stepped values the
  // target's); the others fade out with the old patch.
  for (Voice& v : voices_) {
    if (v.idle()) continue;
    for (int c = 0; c < config::kNumChannels; ++c) {
      if (!same[static_cast<size_t>(c)]) {
        if (v.fadeChannel(c, old, kMorphFadePeriods) && boardFades[static_cast<size_t>(c)])
          v.scaleChannel(c, vocGL_[static_cast<size_t>(c)], vocGR_[static_cast<size_t>(c)]);
        continue;
      }
      const ChannelPatch& b = to.channels[c];
      const ParamLayout& lay = *modeOps(b.mode).layout;
      for (int i = 0; i < lay.count; ++i) v.setLiveParam(c, -1, i, b.params[static_cast<size_t>(i)]);
      for (int k = 0; k < config::kNumProcSlots; ++k) {
        const ParamLayout& sl = *procOps(b.slots[k].type).layout;
        for (int i = 0; i < sl.count; ++i) v.setLiveParam(c, k, i, b.slots[k].params[static_cast<size_t>(i)]);
      }
    }
  }
  // The old patch is kept while any voice still uses it.
  int free = -1;
  for (int i = 0; i < kRetainMax; ++i)
    if (!retained_[static_cast<size_t>(i)]) {
      free = i;
      break;
    }
  if (free < 0) {
    releaseRetained(true);  // full: the oldest one's voices stop now
    for (int i = 0; i < kRetainMax; ++i)
      if (!retained_[static_cast<size_t>(i)]) {
        free = i;
        break;
      }
  }
  if (free >= 0)
    retained_[static_cast<size_t>(free)] = old;
  else
    garbage_.push(old);  // cannot happen (releaseRetained(true) frees one)
  retainedCount_.store(static_cast<int>(std::count_if(retained_.begin(), retained_.end(), [](PreparedPatch* r) { return r != nullptr; })),
                       std::memory_order_relaxed);

  if (!current_ || !lyrics().sameSyllables(to.lyrics)) lyricsReset();
  current_ = p;
  clearLiveWavesAudio();
  syncActiveResourcesAudio();
  chaos_.clear();  // parameter indices belong to the old patch
  for (int c = 0; c < config::kNumChannels; ++c) {
    if (same[static_cast<size_t>(c)]) continue;
    modeShared_.tapeKeys[static_cast<size_t>(c)].fill(ModeShared::TapeKey{});
    chanProcReady_[static_cast<size_t>(c)].fill(false);
    if (!boardGoesOn[static_cast<size_t>(c)]) vocReady_[static_cast<size_t>(c)] = false;
  }
  fxLiveGrid_ = -1;
  rebaseLfoClocks();
  morphStart_ = time_;
  morphLen_ = std::max<int64_t>(1, static_cast<int64_t>(std::llround(static_cast<double>(p->morphMs) * sampleRate_ / 1000.0)));
  morphing_ = !morphItems_.empty();
  if (morphing_) stats_.morphs.fetch_add(1, std::memory_order_relaxed);
  morphProgress_.store(morphing_ ? 0.0f : -1.0f, std::memory_order_relaxed);
  stats_.swaps.fetch_add(1, std::memory_order_relaxed);
}

void Engine::morphStep() {
  const double t = std::clamp(static_cast<double>(time_ - morphStart_) / static_cast<double>(morphLen_), 0.0, 1.0);
  const float ft = static_cast<float>(t);
  bool fx = false, lfo = false;
  for (const MorphItem& m : morphItems_) {
    if (!m.v) continue;
    float v;
    if (t >= 1.0)
      v = m.to;
    else if (m.log)
      v = m.from * std::pow(m.to / m.from, ft);
    else
      v = m.from + (m.to - m.from) * ft;
    *m.v = v;
    if (m.kind == 1 || m.kind == 2) {
      for (Voice& vo : voices_)
        if (!vo.idle()) vo.setLiveParam(m.channel, m.kind == 1 ? -1 : m.slot, m.index, v);
    } else if (m.kind == 3) {
      fx = true;
    } else if (m.kind == 4) {
      lfo = true;
    }
  }
  if (fx) fxLiveGrid_ = -1;  // taken again at the next grid point
  if (lfo) rebaseLfoClocks();  // the Mono LFOs keep their phase
  if (t >= 1.0) {
    morphing_ = false;
    morphItems_.clear();
    morphProgress_.store(-1.0f, std::memory_order_relaxed);
  } else {
    morphProgress_.store(ft, std::memory_order_relaxed);
  }
}

void Engine::morphCancel(const void* begin, size_t bytes) {
  const char* a = static_cast<const char*>(begin);
  const char* b = a + bytes;
  for (MorphItem& m : morphItems_) {
    const char* p = reinterpret_cast<const char*>(m.v);
    if (p && p >= a && p < b) m.v = nullptr;
  }
}

void Engine::releaseRetained(bool force) {
  // A kept patch goes to the garbage once no voice uses it; `force`: the
  // oldest goes now, its voices stopped.
  for (int i = 0; i < kRetainMax; ++i) {
    PreparedPatch* r = retained_[static_cast<size_t>(i)];
    if (!r) continue;
    bool used = false;
    for (const Voice& v : voices_) used = used || v.uses(r);
    if (used && force && i == 0) {
      for (Voice& v : voices_)
        if (v.uses(r)) v.kill();
      used = false;
    }
    if (used || garbage_.sizeApprox() + 1 > garbage_.capacity()) continue;
    garbage_.push(r);
    retained_[static_cast<size_t>(i)] = nullptr;
  }
  // Keep them packed at the front, oldest first (by hand: std::stable_partition
  // may allocate a buffer).
  int w = 0;
  for (int i = 0; i < kRetainMax; ++i) {
    PreparedPatch* r = retained_[static_cast<size_t>(i)];
    retained_[static_cast<size_t>(i)] = nullptr;
    if (r) retained_[static_cast<size_t>(w++)] = r;
  }
  retainedCount_.store(static_cast<int>(std::count_if(retained_.begin(), retained_.end(), [](PreparedPatch* r) { return r != nullptr; })),
                       std::memory_order_relaxed);
}

void Engine::process(float* outL, float* outR, int frames, const float* input) {
  const DenormalGuard denormals;
  liveWriting_.store(input != nullptr, std::memory_order_release);  // v0.99.10 (setLiveInput)
  bool clickLimUsed = false;  // v0.98.9.3 (L1): the monitor went through clickLimiter_ in this call
  if (stats_.resetRequest.exchange(false, std::memory_order_acq_rel)) {
    stats_.peak.store(0, std::memory_order_relaxed);
    stats_.grains.store(0, std::memory_order_relaxed);
    stats_.steals.store(0, std::memory_order_relaxed);
    stats_.fades.store(0, std::memory_order_relaxed);
    stats_.nonFinite.store(0, std::memory_order_relaxed);
    stats_.fxResets.store(0, std::memory_order_relaxed);
    stats_.minGain.store(1.0f, std::memory_order_relaxed);
    limiter_.takeMinGain();
    stats_.minSpeakerGain.store(1.0f, std::memory_order_relaxed);  // v0.98.3.1
    stats_.limiterReduced.store(0, std::memory_order_relaxed);
    stats_.speakerReduced.store(0, std::memory_order_relaxed);
    spkLimiter_.takeMinGain();
    limiter_.takeReduced();
    spkLimiter_.takeReduced();
    clickLimiter_.takeMinGain();
    clickLimiter_.takeReduced();
  }
  for (int i = 0; i < kExternalSourceCount; ++i) {
    if (i == static_cast<int>(ExternalSource::MicLevel)) continue;  // v0.99.17: measured here (updateMicLevel)
    shared_.external[static_cast<size_t>(i)] =
        external_[static_cast<size_t>(i)].load(std::memory_order_relaxed);
  }

  callStart_ = time_;
  // v0.98.9.3 (G3): the audio clock against the steady clock: the callbacks' start,
  // filtered (a callback started late does not move the MIDI events it places).
  const bool midiStamps = midiStamps_.load(std::memory_order_relaxed);
  if (midiStamps) {
    const double meas = static_cast<double>(std::chrono::duration_cast<std::chrono::microseconds>(
                                                std::chrono::steady_clock::now().time_since_epoch())
                                                .count());
    if (cbAnchorValid_) {
      const double pred = cbAnchorUs_ + static_cast<double>(cbLastFrames_) * 1e6 / sampleRate_;
      const double err = meas - pred;
      cbAnchorUs_ = std::fabs(err) > 20000.0 ? meas : pred + err * (1.0 / 64.0);
    } else {
      cbAnchorUs_ = meas;
      cbAnchorValid_ = true;
    }
    cbLastFrames_ = frames;
  }
  const uint32_t cbAnchor32 = static_cast<uint32_t>(static_cast<int64_t>(cbAnchorUs_));
  // v0.90: new lyrics by pointer (the old ones go back to the UI thread).
  {
    Lyrics* l = nullptr;
    while (lyricsGarbage_.sizeApprox() + 1 < lyricsGarbage_.capacity() && lyricsIn_.pop(l)) {
      if (lyricsLive_) lyricsGarbage_.push(lyricsLive_);
      lyricsLive_ = l;
      lyricsReset();  // the next note sings the first new syllable (UI_SPEC 7.3)
    }
  }
  // v0.99.2: live user-wave swaps by pointer (retired waves return via waveGarbage_).
  {
    WaveSwap* ws = nullptr;
    while (waveGarbage_.sizeApprox() + 1 < waveGarbage_.capacity() && waveIn_.pop(ws)) {
      if (ws && ws->slot >= 0 && ws->slot < config::kNumUserWaves) {
        WaveSwap*& cur = liveWaves_[static_cast<size_t>(ws->slot)];
        if (cur) waveGarbage_.push(cur);
        cur = ws;
        activeRes_.waves[static_cast<size_t>(ws->slot)] = ws->owned ? ws->owned.get() : nullptr;
      } else if (ws) {
        waveGarbage_.push(ws);
      }
    }
    // v0.99.4: live image swaps (Web PAINT), retired grids return via imageGarbage_.
    ImageSwap* is = nullptr;
    while (imageGarbage_.sizeApprox() + 1 < imageGarbage_.capacity() && imageIn_.pop(is)) {
      if (is && is->slot >= 0 && is->slot < kNumImageSlots) {
        ImageSwap*& cur = liveImages_[static_cast<size_t>(is->slot)];
        if (cur) imageGarbage_.push(cur);
        cur = is;
        activeRes_.images[static_cast<size_t>(is->slot)] = is->owned ? is->owned.get() : nullptr;
      } else if (is) {
        imageGarbage_.push(is);
      }
    }
    if (current_) shared_.activeRes = &activeRes_;
  }
  {
    RecordTarget t;
    while (recTargets_.pop(t)) {
      rec_ = t;
      recFrom_ = -1;
      recPos_ = 0;
      recFrames_.store(0, std::memory_order_release);
      recActive_.store(false, std::memory_order_relaxed);
    }
  }
  int done = 0;
  while (done < frames) {
    const int n = std::min(frames - done, maxBlock_);
    shared_.blockStart = time_;
    shared_.now = time_;
    if (fading_ && fadeLeft_ <= 0) swapPatch();
    if (!fading_) startPatchChange();
    if (morphing_) morphStep();  // v0.97.1.4
    if (retained_[0]) releaseRetained(false);

    for (int c = 0; c < config::kNumChannels; ++c) {
      std::memset(busL_[c].data(), 0, sizeof(float) * static_cast<size_t>(n));
      std::memset(busR_[c].data(), 0, sizeof(float) * static_cast<size_t>(n));
      std::memset(modTap_[c].data(), 0, sizeof(float) * static_cast<size_t>(n));
      std::memset(modTapW_[c].data(), 0, sizeof(float) * static_cast<size_t>(n));
    }
    tap_.beginBlock(n);
    subBlockInput_ = input ? input + done : nullptr;
    // Live input: the whole sub-block is written before the voices run, so
    // every past sample is available whatever the block size.
    // v0.99.10: written only while the input comes; without it the ring is
    // left alone and reads as silence from where the input stopped.
    {
      LiveInput& li = shared_.live;
      liveBlockStart_ = li.written;
      if (input) {
        if (li.silentFrom != INT64_MAX) {  // the input (again): readable from here
          li.validFrom = li.written;
          li.silentFrom = INT64_MAX;
        }
        for (int i = 0; i < n; ++i) {
          const float x = input[done + i];
          liveRing_.write(li.written + i, std::isfinite(x) ? x : 0.0f);
        }
      } else if (li.silentFrom == INT64_MAX) {
        li.silentFrom = li.written;
      }
      li.written += n;
    }
    updateMicLevel(input ? input + done : nullptr, n);  // v0.99.17: before the voices and the matrix
    {  // v0.98.2: the key thread's notes, at the start of the chunk
      Event ke;
      while (keyEvents_.pop(ke)) {
        shared_.now = time_;
        handleEvent(ke);
      }
      while (midiEvents_.pop(ke)) {  // v0.98.6: the MIDI thread's
        if (midiStamps && ke.arriveUs != 0 && timedMidiN_ < kTimedMidiMax) {
          // v0.98.9.3 (G3): one period after it arrived, at its own sample.
          const int32_t ageUs = static_cast<int32_t>(cbAnchor32 - ke.arriveUs);
          int64_t at = callStart_ + frames - static_cast<int64_t>(std::llround(static_cast<double>(ageUs) * sampleRate_ / 1e6));
          at = std::clamp<int64_t>(at, time_, callStart_ + frames - 1);
          int i = timedMidiN_++;
          while (i > 0 && timedMidi_[static_cast<size_t>(i - 1)].at > at) {
            timedMidi_[static_cast<size_t>(i)] = timedMidi_[static_cast<size_t>(i - 1)];
            --i;
          }
          timedMidi_[static_cast<size_t>(i)] = TimedMidi{at, ke};
        } else {
          shared_.now = time_;
          handleEvent(ke);
        }
      }
    }
    const bool clickOut = clickOutput_.load(std::memory_order_relaxed);
    if (clickOut || clickLimActive_ || clickSynth_.active()) {
      std::memset(clickBuf_.data(), 0, sizeof(float) * static_cast<size_t>(n));
    }
    int pos = 0;
    while (pos < n) {
      const Event* ev = events_.peek();
      while (ev && static_cast<int64_t>(ev->frame) <= done + pos) {
        Event e;
        events_.pop(e);
        shared_.now = time_ + pos;
        handleEvent(e);
        ev = events_.peek();
      }
      if (timedMidiN_ > 0) handleTimedMidi(time_ + pos);  // v0.98.9.3 (G3)
      // Arpeggiator steps / gate ends, GLITCH grid points and the MIDI clock
      // timeout due now (they split the rendering at their exact sample).
      runPerform(time_ + pos);
      int next = n;
      if (ev && static_cast<int64_t>(ev->frame) < done + n) {
        next = static_cast<int>(ev->frame) - done;
      }
      const int64_t tp = nextPerformTime();
      if (tp < time_ + next) next = std::max(pos + 1, static_cast<int>(tp - time_));
      if (timedMidiN_ > 0 && timedMidi_[0].at < time_ + next) {
        next = std::max(pos + 1, static_cast<int>(timedMidi_[0].at - time_));
      }
      renderVoices(pos, next - pos);
      // Channel-level processing (Image Filter) on the summed voices of this
      // segment, so tempo / note events apply at their exact sample.
      processChannelLevel(pos, next - pos);
      mixSegment(outL + done, outR + done, pos, next - pos);
      if (clickSynth_.active()) clickSynth_.renderAdd(clickBuf_.data() + pos, next - pos);
      pos = next;
    }
    mixPreview(outL + done, outR + done, n);  // v0.98.8: the file preview, before the limiter
    // v0.98.9.2: when CLICK != OFF (or during CountIn) on a monitor output, run clickLimiter_
    // continuously so its lookahead stays warm; keep DisplayTap / rec_ / ringCopy on clean limiter_.
    const bool wantClickLim =
        clickOut && (looper_.settings().click != LooperClick::Off || looper_.state() == LooperState::CountIn);
    if (!wantClickLim && !clickLimActive_) {
      limiter_.process(outL + done, outR + done, n);
      stats_.tapePhase.store(static_cast<uint8_t>(tape_.phase()), std::memory_order_relaxed);  // v0.98.5
      stats_.tapeSpeed.store(tape_.speed(), std::memory_order_relaxed);
      stats_.tapeProgress.store(tape_.progress(), std::memory_order_relaxed);
      tap_.writeOutput(outL + done, outR + done, n);
      if (recFrom_ >= 0 && rec_.left && rec_.right) {
        const int64_t a = std::max(recFrom_, time_), b = std::min(recTo_, time_ + n);
        for (int64_t t = a; t < b && recPos_ < rec_.capacity; ++t) {
          rec_.left[recPos_] = outL[done + (t - time_)];
          rec_.right[recPos_] = outR[done + (t - time_)];
          ++recPos_;
        }
        recFrames_.store(recPos_, std::memory_order_release);
        if (recPos_ >= rec_.capacity || recTo_ <= time_ + n) {
          recFrom_ = -1;
          recActive_.store(false, std::memory_order_relaxed);
        }
      }
      ringCopy(outL + done, outR + done, input ? input + done : nullptr, n);  // v0.98.8: the take and the meters
    } else {
      clickLimUsed = true;  // v0.98.9.3 (L1)
      if (!clickLimActive_) {
        clickLimiter_.copyStateFrom(limiter_);
        clickLimActive_ = true;
        clickLimMix_ = 1.0f;
      }
      float* monL = outL + done;
      float* monR = outR + done;
      std::memcpy(cleanL_.data(), monL, sizeof(float) * static_cast<size_t>(n));
      std::memcpy(cleanR_.data(), monR, sizeof(float) * static_cast<size_t>(n));
      limiter_.process(cleanL_.data(), cleanR_.data(), n);
      for (int i = 0; i < n; ++i) {
        monL[i] += clickBuf_[static_cast<size_t>(i)];
        monR[i] += clickBuf_[static_cast<size_t>(i)];
      }
      clickLimiter_.process(monL, monR, n);
      const float step = 1.0f / static_cast<float>(kLooperFadeFrames);
      for (int i = 0; i < n; ++i) {
        if (wantClickLim) {
          if (clickLimMix_ < 1.0f) clickLimMix_ = std::min(1.0f, clickLimMix_ + step);
        } else {
          if (clickLimMix_ > 0.0f) clickLimMix_ = std::max(0.0f, clickLimMix_ - step);
        }
        if (clickLimMix_ < 1.0f) {
          const float cl = cleanL_[static_cast<size_t>(i)];
          const float cr = cleanR_[static_cast<size_t>(i)];
          monL[i] = cl + (monL[i] - cl) * clickLimMix_;
          monR[i] = cr + (monR[i] - cr) * clickLimMix_;
        }
      }
      if (!wantClickLim && clickLimMix_ <= 0.0f) {
        clickLimActive_ = false;
        clickSynth_.reset();
      }
      stats_.tapePhase.store(static_cast<uint8_t>(tape_.phase()), std::memory_order_relaxed);
      stats_.tapeSpeed.store(tape_.speed(), std::memory_order_relaxed);
      stats_.tapeProgress.store(tape_.progress(), std::memory_order_relaxed);
      tap_.writeOutput(cleanL_.data(), cleanR_.data(), n);
      if (recFrom_ >= 0 && rec_.left && rec_.right) {
        const int64_t a = std::max(recFrom_, time_), b = std::min(recTo_, time_ + n);
        for (int64_t t = a; t < b && recPos_ < rec_.capacity; ++t) {
          rec_.left[recPos_] = cleanL_[static_cast<size_t>(t - time_)];
          rec_.right[recPos_] = cleanR_[static_cast<size_t>(t - time_)];
          ++recPos_;
        }
        recFrames_.store(recPos_, std::memory_order_release);
        if (recPos_ >= rec_.capacity || recTo_ <= time_ + n) {
          recFrom_ = -1;
          recActive_.store(false, std::memory_order_relaxed);
        }
      }
      ringCopy(cleanL_.data(), cleanR_.data(), input ? input + done : nullptr, n);
    }
    subBlockInput_ = nullptr;
    speakerStage(outL + done, outR + done, n);  // v0.98.3.1: after the screen and resampling
    done += n;
    time_ += n;
  }
  // Events stamped at or beyond the block end are applied now.
  Event e;
  shared_.now = time_;
  while (events_.pop(e)) handleEvent(e);

  stats_.performBusy.store((arpSet_.on && arp_.running()) || glitch_.bufferActive() || tape_.active() || looper_.activeOrFading(),
                           std::memory_order_relaxed);
  checkArpStopped(time_);
  looper_.setPublishedClickBeat(shouldSoundClick() ? std::clamp(curClickBeat_, 1, 4) : 0);
  // v0.98.9.3 (L1): with the click on the monitor, what clickLimiter_ did there.
  const float cmg = clickLimiter_.takeMinGain();
  const uint32_t cred = clickLimiter_.takeReduced();
  const float mg = clickLimUsed ? std::min(limiter_.takeMinGain(), cmg) : limiter_.takeMinGain();
  if (tap_.metering()) tap_.limiterGain(mg);  // v0.94: the Limiter page
  if (mg < stats_.minGain.load(std::memory_order_relaxed)) {
    stats_.minGain.store(mg, std::memory_order_relaxed);
  }
  {  // v0.98.3.1
    const float sg = spkLimiter_.takeMinGain();
    if (sg < stats_.minSpeakerGain.load(std::memory_order_relaxed)) stats_.minSpeakerGain.store(sg, std::memory_order_relaxed);
    const uint32_t lred = limiter_.takeReduced();
    stats_.limiterReduced.fetch_add(clickLimUsed ? cred : lred, std::memory_order_relaxed);
    stats_.speakerReduced.fetch_add(spkLimiter_.takeReduced(), std::memory_order_relaxed);
  }
  const uint32_t nf = limiter_.takeNonFinite() + fx_.takeNonFinite();
  if (nf) stats_.nonFinite.fetch_add(nf, std::memory_order_relaxed);
  const uint32_t fxr = fx_.takeResets();
  if (fxr) stats_.fxResets.fetch_add(fxr, std::memory_order_relaxed);
  reportFxUnits();  // v0.99.10
  publishState();
}

void Engine::publishState() {
  // STEP position (while the ARP runs a STEP pattern) and the notes held
  // now: the ARP chord, or the voices whose key / sustain / HOLD / LATCH is
  // still on.
  std::array<uint32_t, 4> notes{};
  if (arpSet_.on) {
    for (int i = 0; i < arp_.chordSize(); ++i) {
      const int n = arp_.chordNote(i) & 127;
      notes[static_cast<size_t>(n >> 5)] |= 1u << (n & 31);
    }
  } else {
    for (const Voice& v : voices_) {
      if (v.idle() || v.releasing()) continue;
      const int n = v.note() & 127;
      notes[static_cast<size_t>(n >> 5)] |= 1u << (n & 31);
    }
  }
  const bool step = arpSet_.on && arpSet_.pattern == ArpPattern::Step && arp_.running();
  tap_.setState(step ? arp_.position() : -1, notes);
  tap_.setClockTempo(clockSyncActive_ ? clockBpm_ : 0.0);  // v0.98.8.5
  // v0.90: what each channel's newest sounding voice shows (only while the
  // UI reads, ModeOps::display).
  if (!tap_.metering()) return;
  for (int c = 0; c < config::kNumChannels; ++c) {
    const ChannelPatch& cp = current_->patch.channels[static_cast<size_t>(c)];
    const ModeOps& ops = modeOps(cp.mode);
    const Voice* newest = nullptr;
    if (current_->channelOn[static_cast<size_t>(c)]) {
      for (const Voice& v : voices_)
        if (!v.idle() && v.channelSounding(c) && (!newest || v.age() > newest->age())) newest = &v;
    }
    // v0.96.4 VOCODER: the bands of the channel's stage, with or without a voice.
    const bool vocoderOn = cp.mode == SynthMode::Vocoder && current_->channelOn[static_cast<size_t>(c)] &&
                           vocReady_[static_cast<size_t>(c)];
    if (vocoderOn) {
      const vocoder::Stage& st = voc_[static_cast<size_t>(c)];
      ModeDisplay d;
      d.bands = st.bands;
      d.gateOpen = st.gateOpen && st.gateLevel > 1e-4f;
      d.frozen = st.freeze;
      d.value = st.formant;
      for (int k = 0; k < st.bands; ++k) {
        d.bandIn[static_cast<size_t>(k)] = st.env[static_cast<size_t>(k)];
        d.bandOut[static_cast<size_t>(k)] = st.outPeak[static_cast<size_t>(k)];
      }
      tap_.setModeDisplay(c, &d);
    }
    if (!newest) {
      if (!vocoderOn) tap_.setModeDisplay(c, nullptr);
      tap_.setChannelView(c, nullptr);
      continue;
    }
    if (vocoderOn) {
    } else if (ops.display) {
      ModeDisplay d;
      ops.display(newest->modeState(c), newest->liveParams(c), activeRes_, d);
      // v0.93: every sounding voice's position (the tape heads per key).
      for (const Voice& v : voices_) {
        if (v.idle() || !v.channelSounding(c) || d.heads >= ModeDisplay::kMaxHeads) continue;
        if (cp.mode == SynthMode::Grand && v.dying()) continue;  // a note given up: its 45 ms are not shown
        ModeDisplay one;
        ops.display(v.modeState(c), v.liveParams(c), activeRes_, one);
        d.headPos[static_cast<size_t>(d.heads)] = one.pos;
        d.headNote[static_cast<size_t>(d.heads)] = static_cast<uint8_t>(v.note());
        d.headLevel[static_cast<size_t>(d.heads)] = one.level;
        d.headAge[static_cast<size_t>(d.heads)] = one.age;
        d.headVel[static_cast<size_t>(d.heads)] = v.noteVelocity();
        d.headHeld[static_cast<size_t>(d.heads)] = !v.releasing();
        ++d.heads;
      }
      tap_.setModeDisplay(c, &d);
    } else {
      tap_.setModeDisplay(c, nullptr);
    }
    // v0.91: the AMP / SLOT pages.
    ChannelView v;
    v.note = static_cast<float>(newest->currentPitch()) + static_cast<float>(cp.transpose) + cp.fine / 100.0f;
    const EnvelopeRunner& amp = newest->ampRunner(c);
    v.envSegment = amp.done() ? -1 : amp.segment();
    v.envFraction = amp.fraction();
    v.envLevel = amp.value();
    v.envSustain = amp.sustaining();
    for (int s = 0; s < config::kNumProcSlots; ++s) {
      // v0.99.7: a channel-level slot's values are the channel's (with the
      // global modulation and the channel envelopes), not the voice's.
      const float* live = isChannelLevelProc(cp.slots[static_cast<size_t>(s)].type) && chanProcReady_[c][s]
                              ? chanLive_[c][s].data()
                              : newest->slotLive(c, s);
      std::copy(live, live + kMaxProcParams, v.slot[static_cast<size_t>(s)].begin());
      const ProcOps& po = procOps(cp.slots[static_cast<size_t>(s)].type);
      v.slotPos[static_cast<size_t>(s)] =
          po.position && chanProcReady_[c][s] ? po.position(chanProc_[c][s], cp.slots[static_cast<size_t>(s)].params.data())
                                              : -1.0f;
    }
    tap_.setChannelView(c, &v);
  }
  // v0.94: the GLITCH page: the event running and the parameters Chaos moves.
  {
    int kind = 0;
    float progress = 0.0f;
    if (glitch_.bufferActive()) {
      kind = static_cast<int>(glitch_.bufferType());  // 1 stutter, 2 reverse, 3 gate
      progress = glitch_.bufferProgress();
    } else if (chaos_.activeAt(shared_.now)) {
      kind = 4;
      progress = static_cast<float>(shared_.now - chaos_.start) / static_cast<float>(std::max<int64_t>(1, chaos_.end - chaos_.start));
    }
    int8_t ch[4] = {}, sl[4] = {};
    int16_t pr[4] = {};
    const int n = kind == 4 ? std::min(4, chaos_.count) : 0;
    for (int i = 0; i < n; ++i) {
      ch[i] = chaos_.items[static_cast<size_t>(i)].channel;
      sl[i] = chaos_.items[static_cast<size_t>(i)].slot;
      pr[i] = chaos_.items[static_cast<size_t>(i)].param;
    }
    tap_.setGlitchState(glitch_.eventCount(), kind, progress, n, ch, sl, pr);
  }
  // v0.92: the MOD pages (the newest voice of any channel).
  const Voice* newest = nullptr;
  for (const Voice& v : voices_)
    if (!v.idle() && (!newest || v.age() > newest->age())) newest = &v;
  ModView mv;
  mv.voice = newest != nullptr;
  for (int i = 0; i < config::kNumFreeEnvelopes; ++i) {
    const bool run = newest && (current_->usedEnvMask & (1u << i)) && !newest->freeEnv(i).done();
    mv.envSegment[static_cast<size_t>(i)] = static_cast<int8_t>(run ? newest->freeEnv(i).segment() : -1);
    mv.envFraction[static_cast<size_t>(i)] = run ? newest->freeEnv(i).fraction() : 0.0f;
    mv.envValue[static_cast<size_t>(i)] = run ? newest->freeEnv(i).value() : 0.0f;
    mv.envSustain[static_cast<size_t>(i)] = run && newest->freeEnv(i).sustaining();
  }
  for (int i = 0; i < config::kNumLfos; ++i) {
    const LfoPatch& l = current_->patch.lfos[static_cast<size_t>(i)];
    const bool used = (current_->usedLfoMask & (1u << i)) != 0;
    double ph = -1.0;
    if (!l.poly)
      ph = shared_.lfo[static_cast<size_t>(i)].phaseAt(shared_.now);
    else if (used && newest)
      ph = newest->polyLfoPhase(i);
    mv.lfoPhase[static_cast<size_t>(i)] = ph < 0.0 ? -1.0f : static_cast<float>(ph - std::floor(ph));
    mv.lfoValue[static_cast<size_t>(i)] =
        used && newest ? newest->modSources().v[static_cast<size_t>(ModSource::Lfo1) + static_cast<size_t>(i)] : 0.0f;
  }
  for (int s = 0; s < config::kNumModSlots; ++s) {
    const ModSlot& m = current_->patch.matrix[static_cast<size_t>(s)];
    mv.slotSource[static_cast<size_t>(s)] = newest ? newest->modSources().get(m.source, m.sourceCc) : 0.0f;
  }
  tap_.setModView(mv);
}

void Engine::speakerStage(float* l, float* r, int n) {
  // v0.98.3.1 (SPEC 19 #112): the speaker hangs on the left output alone, so
  // both outputs carry (L + R) / 2 (before v0.98.3.1 the device's driver did
  // this after the engine). Then the SPEAKER EQ (crossfaded in / out over
  // 10 ms), the speaker gain, and a limiter like the output's: the samples
  // never pass its ceiling, the waveform is never bent. Off (headphones,
  // tools): nothing.
  if (!spkOn_.load(std::memory_order_relaxed)) {
    spkActive_ = false;
    return;
  }
  const float eqTarget = spkEqOn_.load(std::memory_order_relaxed) ? 1.0f : 0.0f;
  const float gainTarget = dbToGain(spkGainDb_.load(std::memory_order_relaxed));
  if (!spkActive_) {  // switched on (headphones out): from a clean state
    spkActive_ = true;
    spkLimiter_.reset();
    for (Biquad* q : {&spkHp1_, &spkHp2_, &spkPeak_}) q->z1 = q->z2 = 0.0f;
    spkEqMix_ = eqTarget;
    spkGain_ = gainTarget;
  }
  float mix = spkEqMix_, gain = spkGain_;
  for (int i = 0; i < n; ++i) {
    const float m = 0.5f * (l[i] + r[i]);
    const float e = spkPeak_.run(spkHp2_.run(spkHp1_.run(m)));  // always run: no state jump when switched
    mix += (eqTarget - mix) * spkCoef_;
    gain += (gainTarget - gain) * spkCoef_;
    l[i] = (m + (e - m) * mix) * gain;
  }
  spkEqMix_ = std::fabs(mix - eqTarget) < 1e-5f ? eqTarget : mix;
  spkGain_ = std::fabs(gain - gainTarget) < 1e-6f ? gainTarget : gain;
  spkLimiter_.process(l, l, n);  // mono: both "channels" are the same samples
  std::copy(l, l + n, r);
}

void Engine::mixSegment(float* outL, float* outR, int offset, int n) {
  // Mix the channel buses, apply the patch gain, the fixed headroom and the
  // patch-change fade; then the GLITCH buffer (records the mix, replaces it
  // during Stutter / Reverse / Gate events).
  if (n <= 0) return;
  float* l = outL + offset;
  float* r = outR + offset;
  const float g = current_->gain * headroom_;
  const float invFade = 1.0f / static_cast<float>(fadeLen_);
  // Channel mutes (v0.88): a 5 ms ramp per channel; without a mute the mix
  // is the plain sum, as before.
  bool muting = false;
  for (int c = 0; c < config::kNumChannels; ++c)
    muting = muting || muteGain_[static_cast<size_t>(c)] != 1.0f || muteTarget_[static_cast<size_t>(c)] != 1.0f;
  for (int i = 0; i < n; ++i) {
    const size_t k = static_cast<size_t>(offset + i);
    float sl = 0.0f, sr = 0.0f;
    if (!muting) {
      for (int c = 0; c < config::kNumChannels; ++c) {
        sl += busL_[c][k];
        sr += busR_[c][k];
      }
    } else {
      for (int c = 0; c < config::kNumChannels; ++c) {
        float& mg = muteGain_[static_cast<size_t>(c)];
        const float target = muteTarget_[static_cast<size_t>(c)];
        if (mg != target) mg = std::fabs(target - mg) < 1e-4f ? target : mg + (target - mg) * muteCoef_;
        sl += busL_[c][k] * mg;
        sr += busR_[c][k] * mg;
      }
    }
    float gi = g;
    if (fading_) {
      gi *= static_cast<float>(fadeLeft_) * invFade;
      if (fadeLeft_ > 0) --fadeLeft_;
    }
    l[i] = sl * gi;
    r[i] = sr * gi;
    if (!std::isfinite(l[i]) || !std::isfinite(r[i])) {
      l[i] = r[i] = 0.0f;
      stats_.nonFinite.fetch_add(1, std::memory_order_relaxed);
    }
  }
  // The screen (only while it looks): the peak and the mono mix of each
  // enabled channel, before the master FX, at the output's scale.
  const bool cap = tap_.capturing();
  if (cap || tap_.metering()) {
    for (int c = 0; c < config::kNumChannels; ++c) {
      if (!current_->channelOn[static_cast<size_t>(c)]) {
        if (cap) std::fill_n(monoTmp_.data() + c * maxBlock_, n, 0.0f);
      } else {
        const float mg = muteGain_[static_cast<size_t>(c)];
        const float* bl = busL_[c].data() + offset;
        const float* br = busR_[c].data() + offset;
        float* mono = monoTmp_.data() + c * maxBlock_;
        float pk = 0.0f;
        for (int i = 0; i < n; ++i) {
          pk = std::max(pk, std::max(std::fabs(bl[i]), std::fabs(br[i])));
          if (cap) mono[i] = 0.5f * (bl[i] + br[i]) * mg * g;
        }
        tap_.channelPeak(c, pk * mg * g);
      }
      if (cap) tap_.writeChannel(c, monoTmp_.data() + c * maxBlock_, offset, n);
    }
  }
  // GLITCH position change (SPEC 19 decision 21): only between buffer
  // events, so the switch never cuts a running event (no click).
  if (glitchPos_ != glitchSet_.position && !glitch_.bufferActive()) glitchPos_ = glitchSet_.position;
  // Master FX in chunks of the global 32-sample grid: their modulated
  // parameters (global sources only, SPEC 19 decision 24) are computed per
  // grid point, so the result does not depend on the block size.
  constexpr int kCtrl = config::kControlInterval;
  int pos = 0;
  while (pos < n) {
    const int64_t t = time_ + offset + pos;
    const int64_t grid = t - t % kCtrl;
    const int m = std::min(n - pos, static_cast<int>(grid + kCtrl - t));
    const FxPatch* fx = &current_->patch.fx;
    if (current_->modFx) {
      if (grid != fxLiveGrid_) updateFxLive(grid);
      fx = &fxLive_;
    }
    float* cl = l + pos;
    float* cr = r + pos;
    fx_.process(*fx, shared_.tempo, cl, cr, m, 0, static_cast<int>(FxType::Delay));
    if (glitchPos_ == GlitchPosition::Pre) glitch_.process(cl, cr, m);
    fx_.process(*fx, shared_.tempo, cl, cr, m, static_cast<int>(FxType::Delay), kFxCount);
    if (glitchPos_ == GlitchPosition::Post) glitch_.process(cl, cr, m);
    {  // v0.98.9: after master FX and GLITCH, before Tape Stop and the limiter
      const float* micChunk = subBlockInput_ ? subBlockInput_ + offset + pos : nullptr;
      if (looper_.process(cl, cr, micChunk, m, t, shared_.tempo)) looperTransportStarted(t);
    }
    tape_.process(cl, cr, m);  // v0.98.5: the last before the limiter
    pos += m;
  }
}

void Engine::updateFxLive(int64_t grid) {
  fxLiveGrid_ = grid;
  fxLive_ = current_->patch.fx;
  evaluateGlobalMods(grid);
  for (int u = 0; u < kFxCount; ++u) {
    const ParamLayout& lay = fxLayout(static_cast<FxType>(u));
    for (int k = 0; k < kProcTargets; ++k) {
      const int i = lay.targets[static_cast<size_t>(k)];
      if (i < 0) continue;
      const float amt = globalMod_.v[static_cast<size_t>(ModDest::FxDriveP1) + static_cast<size_t>(u * 4 + k)];
      float& v = fxLive_.units[static_cast<size_t>(u)].params[static_cast<size_t>(i)];
      v = lay.modulate(i, v, amt);
    }
  }
}

void Engine::updateMonoLfoRates(int64_t t) {
  // Mono LFO rates follow the global modulation at the 32-sample grid; the
  // phase stays continuous (the clock is rebased).
  evaluateGlobalMods(t);
  for (int i = 0; i < config::kNumLfos; ++i) {
    const LfoPatch& l = current_->patch.lfos[i];
    if (l.poly || !(current_->lfoRateMask & (1u << i))) continue;
    LfoClock& c = shared_.lfo[i];
    const float amt = globalMod_.v[static_cast<size_t>(ModDest::Lfo1Rate) + static_cast<size_t>(i)];
    c.phaseAtBase = c.phaseAt(t);
    c.baseTime = t;
    c.ratePerSample = lfoRate(l, shared_.tempo) / sampleRate_ * std::exp2(kLfoRateModOctaves * amt);
  }
  globalModTime_ = -1;  // LFO values changed slope
}

void Engine::processChannelLevel(int offset, int n) {
  if (n <= 0) return;
  constexpr int kCtrl = config::kControlInterval;
  for (int c = 0; c < config::kNumChannels; ++c) {  // first: a VOCODER may listen to a GRAND
    const ChannelPatch& cp = current_->patch.channels[c];
    if (cp.mode == SynthMode::Grand && cp.enabled) processGrand(c, offset, n);
  }
  for (int c = 0; c < config::kNumChannels; ++c) {
    const ChannelPatch& cp = current_->patch.channels[c];
    if (!cp.enabled || cp.mode == SynthMode::Grand) continue;
    if (cp.mode == SynthMode::Vocoder) {  // v0.96.4: the stage, then both slots, then LEVEL / PAN
      processVocoder(c, offset, n);
      continue;
    }
    for (int sl = 0; sl < config::kNumProcSlots; ++sl) {
      const ProcSlotPatch& sp = cp.slots[sl];
      if (!isChannelLevelProc(sp.type)) continue;
      const ProcOps& ops = procOps(sp.type);
      ProcState& st = chanProc_[c][sl];
      ProcContext pc;
      pc.sampleRate = sampleRate_;
      float* live = chanLive_[c][sl].data();
      std::copy(sp.params.begin(), sp.params.end(), live);
      pc.params = live;
      pc.res = &activeRes_;
      pc.tempo = shared_.tempo;
      pc.resetTime = firstNoteTime_;
      pc.curve = &sp.curve;
      if (!chanProcReady_[c][sl]) {
        pc.time = time_ + offset;
        ops.reset(st, pc);
      }
      // Control updates on the global 32-sample grid (block-size invariant).
      int pos = offset;
      const int end = offset + n;
      while (pos < end) {
        const int64_t t = time_ + pos;
        const int phase = static_cast<int>(t % kCtrl);
        if (phase == 0 || !chanProcReady_[c][sl]) {
          pc.time = t;
          pc.period = kCtrl - phase;
          // Global modulation (SPEC 19 decision 17), value at the period end.
          if (current_->plan.numActive > 0) {
            evaluateGlobalMods(t + pc.period);
            const ParamLayout& lay = *ops.layout;
            for (int k = 0; k < kProcTargets; ++k) {
              const int i = lay.targets[static_cast<size_t>(k)];
              if (i < 0) continue;
              live[i] = lay.modulate(i, sp.params[static_cast<size_t>(i)],
                                     globalChanMod_[static_cast<size_t>(c)].slot[static_cast<size_t>(sl)][static_cast<size_t>(k)]);
            }
            if (isCurveSource(sp)) {  // v0.99.7: SHIFT / DEPTH also follow the channel envelopes
              advanceChanEnv(c, t, pc.period);
              for (int k = 2; k < kProcTargets; ++k) {
                const int i = lay.targets[static_cast<size_t>(k)];
                const float amt = chanEnvAmount(c, sl, k);
                if (i >= 0 && amt != 0.0f)
                  live[i] = lay.modulate(i, sp.params[static_cast<size_t>(i)],
                                         globalChanMod_[static_cast<size_t>(c)].slot[static_cast<size_t>(sl)][static_cast<size_t>(k)] + amt);
              }
            }
          }
          ops.control(st, pc);
          chanProcReady_[c][sl] = true;
        }
        const int m = std::min(end - pos, kCtrl - phase);
        ops.process(st, activeRes_, busL_[c].data() + pos, busR_[c].data() + pos, m);
        pos += m;
      }
    }
  }
  for (int c = 0; c < config::kNumChannels; ++c) {
    if (grandFade_[static_cast<size_t>(c)] > 0) fadeBoard(c, offset, n);
    joinGrand(c, offset, n);
  }
}

// VOCODER and GRAND: the parts their channels share. The live parameters of the mode (global
// modulation, GLITCH Chaos) for the period from t ...
void Engine::controlLive(int c, const ParamLayout& ml, int64_t t, int period) {
  const ChannelPatch& cp = current_->patch.channels[c];
  evaluateGlobalMods(t + period);
  const ChannelMod& gm = globalChanMod_[static_cast<size_t>(c)];
  float* live = vocLive_[static_cast<size_t>(c)].data();
  std::copy(cp.params.begin(), cp.params.end(), live);
  chaosOverrides(c, -1, t, live);
  for (int k = 0; k < kModeTargets; ++k) {
    const int i = ml.target(k, cp.params.data());
    if (i >= 0) live[i] = ml.modulate(i, live[i], gm.mode[static_cast<size_t>(k)]);
  }
}

void Engine::chaosOverrides(int c, int slot, int64_t t, float* out) const {  // Chaos replaces the base value
  if (!chaos_.activeAt(t)) return;
  for (int k = 0; k < chaos_.count; ++k) {
    const ChaosOverride& o = chaos_.items[static_cast<size_t>(k)];
    if (o.channel == c && o.slot == slot) out[o.param] = o.value;
  }
}

// ... then both slots, and the gains of LEVEL / PAN / the patch's MUTE at the period's end.
void Engine::controlFinish(int c, int64_t t, int period, bool first) {
  const ChannelPatch& cp = current_->patch.channels[c];
  const ChannelMod& gm = globalChanMod_[static_cast<size_t>(c)];
  for (int sl = 0; sl < config::kNumProcSlots; ++sl) {
    const ProcSlotPatch& sp = cp.slots[sl];
    if (sp.type == ProcType::Off) continue;
    const ProcOps& ops = procOps(sp.type);
    const ParamLayout& lay = *ops.layout;
    float* slive = chanLive_[c][sl].data();
    std::copy(sp.params.begin(), sp.params.end(), slive);
    chaosOverrides(c, sl, t, slive);
    const bool curve = isCurveSource(sp);  // v0.99.7
    if (curve) advanceChanEnv(c, t, period);
    for (int k = 0; k < kProcTargets; ++k) {
      const int i = lay.targets[static_cast<size_t>(k)];
      const float extra = curve && k >= 2 ? chanEnvAmount(c, sl, k) : 0.0f;
      if (i >= 0) slive[i] = lay.modulate(i, slive[i], gm.slot[static_cast<size_t>(sl)][static_cast<size_t>(k)] + extra);
    }
    ProcContext pc;
    pc.sampleRate = sampleRate_;
    pc.period = period;
    pc.params = slive;
    pc.res = &activeRes_;
    pc.tempo = shared_.tempo;
    pc.time = t;
    pc.resetTime = firstNoteTime_;
    pc.curve = &sp.curve;
    if (!chanProcReady_[c][sl]) ops.reset(chanProc_[c][sl], pc);
    ops.control(chanProc_[c][sl], pc);
    chanProcReady_[c][sl] = true;
  }
  // v0.98.11.8: the mode's fixed trim (kModeTrimDb) with LEVEL.
  const float level = cp.mute ? 0.0f : clampf(cp.level + gm.level, 0.0f, 1.0f) * modeTrimGain(static_cast<int>(cp.mode));
  float pl, pr;
  panGains(cp.pan + cp.amp.pan + gm.pan, pl, pr);
  float& gl = vocGL_[static_cast<size_t>(c)];
  float& gr = vocGR_[static_cast<size_t>(c)];
  if (first) {
    gl = level * pl;
    gr = level * pr;
    vocDGL_[static_cast<size_t>(c)] = vocDGR_[static_cast<size_t>(c)] = 0.0f;
  } else {
    vocDGL_[static_cast<size_t>(c)] = (level * pl - gl) / static_cast<float>(period);
    vocDGR_[static_cast<size_t>(c)] = (level * pr - gr) / static_cast<float>(period);
  }
}

// GRAND: the bus of channel c holds the stereo sum of what its voices give past the
// soundboard, modTap_ what they send into it (neither with LEVEL and PAN). The board, SLOT 1
// and SLOT 2 (in stereo), WIDTH, then LEVEL / PAN / the patch's MUTE, once per channel on the
// global 32-sample grid. A VOCODER that listens to the channel hears it before LEVEL.
void Engine::processGrand(int c, int offset, int n) {
  constexpr int kCtrl = config::kControlInterval;
  const size_t cc = static_cast<size_t>(c);
  const ChannelPatch& cp = current_->patch.channels[c];
  grand::Stage& st = grand_[cc];
  float* const bl = busL_[c].data();
  float* const br = busR_[c].data();
  float* const send = modTap_[cc].data();
  for (int pos = offset; pos < offset + n;) {
    const int64_t t = time_ + pos;
    const int phase = static_cast<int>(t % kCtrl);
    const int m = std::min(offset + n - pos, kCtrl - phase);
    const bool first = !vocReady_[cc];
    if (phase == 0 || first) {
      const int period = kCtrl - phase;
      if (first) grand::reset(st, sampleRate_), grandFade_[cc] = 0;
      controlLive(c, *modeOps(SynthMode::Grand).layout, t, period);
      grand::control(st, vocLive_[cc].data(), period);
      controlFinish(c, t, period, first);
      vocReady_[cc] = true;
    }
    float* l = bl + pos;
    float* r = br + pos;
    grand::board(st, send + pos, l, r, m);
    for (int sl = 0; sl < config::kNumProcSlots; ++sl) {
      const ProcType type = cp.slots[sl].type;
      if (type != ProcType::Off) procOps(type).process(chanProc_[c][sl], activeRes_, l, r, m);
    }
    grand::width(st, l, r, m);
    float gl = vocGL_[cc], gr = vocGR_[cc];
    for (int i = 0; i < m; ++i) {
      send[pos + i] = 0.5f * (l[i] + r[i]);
      l[i] *= gl;
      r[i] *= gr;
      gl += vocDGL_[cc];
      gr += vocDGR_[cc];
    }
    vocGL_[cc] = gl;
    vocGR_[cc] = gr;
    pos += m;
  }
}

// A morph gave the channel to another mode: the board of the notes that fade rings on under
// them, with the LEVEL and PAN it had, down to nothing.
void Engine::fadeBoard(int c, int offset, int n) {
  const size_t cc = static_cast<size_t>(c);
  constexpr float kStep = 1.0f / static_cast<float>(kMorphFadePeriods * config::kControlInterval);
  for (int pos = offset; pos < offset + n && grandFade_[cc] > 0;) {
    const int m = std::min({offset + n - pos, config::kControlInterval, grandFade_[cc]});
    float l[config::kControlInterval] = {}, r[config::kControlInterval] = {};
    grand::board(grand_[cc], modTap_[cc].data() + pos, l, r, m);
    for (int i = 0; i < m; ++i) {
      const float k = static_cast<float>(grandFade_[cc] - i) * kStep;
      busL_[cc][static_cast<size_t>(pos + i)] += l[i] * grandFadeL_[cc] * k;
      busR_[cc][static_cast<size_t>(pos + i)] += r[i] * grandFadeR_[cc] * k;
    }
    grandFade_[cc] -= m;
    pos += m;
  }
}

// A morph that changes the slots or the mode of a GRAND channel leaves out what the slots did to
// the notes that go on: from one sample to the next the sound is another one. The step (and the
// step of the slope) at that sample is added and fades over some ms.
void Engine::joinGrand(int c, int offset, int n) {
  GrandJoin& j = grandJoin_[static_cast<size_t>(c)];
  const ChannelPatch& cp = current_->patch.channels[c];
  const bool plays = cp.enabled && cp.mode == SynthMode::Grand;
  if (!plays && !j.changed && j.age < 0) return;
  constexpr int kLen = 480;
  float* const bus[2] = {busL_[c].data() + offset, busR_[c].data() + offset};
  if (j.changed) {
    j.changed = false;
    j.age = 0;
    for (int s = 0; s < 2; ++s) {
      const float was = j.last[s] - j.before[s];
      j.step[s] = j.last[s] + was - bus[s][0];
      j.slope[s] = n > 1 ? was - (bus[s][1] - bus[s][0]) : 0.0f;
    }
  }
  for (int i = 0; i < n && j.age >= 0; ++i) {
    const float t = static_cast<float>(j.age);
    const float w = 0.5f + 0.5f * std::cos(static_cast<float>(kPi) * t / static_cast<float>(kLen)), q = t * std::exp(-0.15f * t);
    for (int s = 0; s < 2; ++s) bus[s][i] += j.step[s] * w + j.slope[s] * q;
    if (++j.age >= kLen) j.age = -1;
  }
  for (int s = 0; s < 2; ++s) {
    j.before[s] = n > 1 ? bus[s][n - 2] : j.last[s];
    j.last[s] = bus[s][n - 1];
  }
}

// v0.96.4 VOCODER (SPEC 6.14): the bus of channel c holds the mono sum of its
// carriers (the voices add them without LEVEL and PAN). The modulator is
// analysed and its band levels are imposed on that sum; then SLOT 1 and
// SLOT 2 run once on the result, then LEVEL / PAN / the patch's MUTE.
// Everything is controlled on the global 32-sample grid by the global
// modulation sources (SPEC 19 #17) and GLITCH Chaos.
void Engine::processVocoder(int c, int offset, int n) {
  constexpr int kCtrl = config::kControlInterval;
  const ChannelPatch& cp = current_->patch.channels[c];
  const ParamLayout& ml = *modeOps(SynthMode::Vocoder).layout;
  vocoder::Stage& st = voc_[static_cast<size_t>(c)];
  float* live = vocLive_[static_cast<size_t>(c)].data();
  float* bl = busL_[c].data();
  float* br = busR_[c].data();
  float& gl = vocGL_[static_cast<size_t>(c)];
  float& gr = vocGR_[static_cast<size_t>(c)];
  float& dgl = vocDGL_[static_cast<size_t>(c)];
  float& dgr = vocDGR_[static_cast<size_t>(c)];
  int pos = offset;
  const int end = offset + n;
  while (pos < end) {
    const int64_t t = time_ + pos;
    const int phase = static_cast<int>(t % kCtrl);
    const int m = std::min(end - pos, kCtrl - phase);
    const bool first = !vocReady_[static_cast<size_t>(c)];
    if (phase == 0 || first) {
      const int period = kCtrl - phase;
      if (first) vocoder::reset(st, sampleRate_);
      controlLive(c, ml, t, period);
      st.metering = tap_.metering();
      vocoder::control(st, live, sampleRate_, period);
      controlFinish(c, t, period, first);
      vocReady_[static_cast<size_t>(c)] = true;
    }
    // The modulator of these m samples.
    float mod[vocoder::kMaxChunk];
    const int src = static_cast<int>(cp.params[static_cast<size_t>(vocoder::sourceParam())]);
    std::fill_n(mod, m, 0.0f);
    if (src == vocoder::kMic) {
      for (int i = 0; i < m; ++i) mod[i] = shared_.live.at(liveBlockStart_ + pos + i);
    } else if (src == vocoder::kSample) {
      // The whole sample, looped at its own speed from the first note after silence.
      const SampleZone* z = activeRes_.sample(static_cast<int>(cp.params[static_cast<size_t>(vocoder::sampleParam())]));
      if (z && firstNoteTime_ >= 0 && z->data->frames() > 0) {
        const SampleData& d = *z->data;
        const int64_t frames = d.frames();
        int64_t at = (t - firstNoteTime_) % frames;
        if (at < 0) at += frames;
        const int16_t* d0 = d.data(0, 0);
        const int16_t* d1 = d.channels() > 1 ? d.data(0, 1) : d0;
        const float sc = d.scale(0);
        for (int i = 0; i < m; ++i) {
          mod[i] = 0.5f * (static_cast<float>(d0[at]) + static_cast<float>(d1[at])) * sc * z->gain;
          if (++at >= frames) at = 0;
        }
      }
    } else {
      const int s = src - vocoder::kChA;
      if (s >= 0 && s < config::kNumChannels && s != c && current_->channelOn[static_cast<size_t>(s)]) {
        // v0.99.14: apply the source mode's fixed trim (e.g. VOICE +8.5 dB) and
        // normalize by active tap voice weights so single notes and chords stay
        // consistent (1/sqrt(N) for tracked pitch, 1/N for fixed-pitch stacks).
        const ChannelPatch& scp = current_->patch.channels[s];
        const float scale = 0.25f * modeTrimGain(static_cast<int>(scp.mode));
        const float* tap = modTap_[static_cast<size_t>(s)].data() + pos;
        const float* tapW = modTapW_[static_cast<size_t>(s)].data() + pos;
        if (scp.keyTrack) {
          for (int i = 0; i < m; ++i) mod[i] = scale * tap[i] / std::sqrt(std::max(1.0f, tapW[i]));
        } else {
          for (int i = 0; i < m; ++i) mod[i] = scale * tap[i] / std::max(1.0f, tapW[i]);
        }
      }
    }
    vocoder::process(st, bl + pos, mod, m);
    for (int sl = 0; sl < config::kNumProcSlots; ++sl) {
      const ProcType type = cp.slots[sl].type;
      if (type != ProcType::Off) procOps(type).process(chanProc_[c][sl], activeRes_, bl + pos, nullptr, m);
    }
    for (int i = 0; i < m; ++i) {
      const float x = bl[pos + i];
      bl[pos + i] = x * gl;
      br[pos + i] = x * gr;
      gl += dgl;
      gr += dgr;
    }
    pos += m;
  }
}

void Engine::evaluateGlobalMods(int64_t t) {
  if (t == globalModTime_) return;
  globalModTime_ = t;
  const PreparedPatch& pp = *current_;
  if (pp.plan.numActive == 0) {
    globalMod_.clear();
    for (ChannelMod& m : globalChanMod_) m = ChannelMod{};
    return;
  }
  ModSourceValues src;  // per-voice sources stay 0
  for (int i = 0; i < config::kNumLfos; ++i) {
    const LfoPatch& l = pp.patch.lfos[i];
    if (l.poly) continue;
    const uint32_t salt = pp.patch.seed ^ (0x51ED27u * static_cast<uint32_t>(i + 1));
    src.v[static_cast<size_t>(ModSource::Lfo1) + i] =
        lfoValue(l, shared_.lfo[i].phaseAt(t), salt, activeRes_.wave(l.userWave));
  }
  src.v[static_cast<size_t>(ModSource::Aftertouch)] = shared_.aftertouch;
  src.v[static_cast<size_t>(ModSource::ModWheel)] = shared_.modWheel;
  src.v[static_cast<size_t>(ModSource::PitchBend)] = shared_.pitchBend;
  src.v[static_cast<size_t>(ModSource::Sustain)] = shared_.sustain;  // v0.99.18
  for (int i = 0; i < kExternalSourceCount; ++i) {
    const int s = static_cast<int>(ModSource::ImuTiltX) + i;  // same order as ExternalSource
    src.v[static_cast<size_t>(s)] = shared_.external[static_cast<size_t>(i)];
  }
  src.cc = shared_.cc.data();
  globalSrc_ = src;  // v0.99.7: chanEnvAmount() reads the global sources of the rows it adds
  evaluateModMatrix(pp.patch.matrix, pp.plan, src, globalMod_);
  gatherChannelMods(globalMod_, globalChanMod_);
}

void Engine::renderVoices(int offset, int n) {
  if (n <= 0) return;
  ChannelBuses buses;
  for (int c = 0; c < config::kNumChannels; ++c) {
    buses.l[c] = busL_[c].data();
    buses.r[c] = busR_[c].data();
  }
  // v0.96.4: the channels a VOCODER listens to add their voices to their tap.
  for (int c = 0; c < config::kNumChannels; ++c) {
    const ChannelPatch& cp = current_->patch.channels[c];
    if (!current_->channelOn[static_cast<size_t>(c)] || cp.mode != SynthMode::Vocoder) continue;
    const int s = static_cast<int>(cp.params[static_cast<size_t>(vocoder::sourceParam())]) - vocoder::kChA;
    if (s >= 0 && s < config::kNumChannels && s != c && current_->channelOn[static_cast<size_t>(s)]) {
      buses.tap[static_cast<size_t>(s)] = modTap_[static_cast<size_t>(s)].data();
      buses.tapW[static_cast<size_t>(s)] = modTapW_[static_cast<size_t>(s)].data();
    }
  }
  // GRAND: the way into the soundboard. A board that fades after a morph gives way to a VOCODER
  // that listens to the channel's new sound.
  for (size_t c = 0; c < config::kNumChannels; ++c) {
    const bool plays = current_->patch.channels[c].enabled && current_->patch.channels[c].mode == SynthMode::Grand;
    if (!plays && buses.tap[c]) grandFade_[c] = 0;
    if (plays || grandFade_[c] > 0) buses.board[c] = modTap_[c].data();
  }
  int active = 0;
  int held = 0;
  for (const Voice& v : voices_) {
    if (!v.idle() && (v.keyHeld() || v.sustained())) ++held;
  }
  shared_.heldKeys = held;
  {  // v0.98.11.7: the Tape motor load for this segment, sample by sample
    const float extra = static_cast<float>(std::max(0, held - 1));
    const float coef = modeShared_.tapeLoadCoef;
    float s = modeShared_.tapeLoad;
    for (int i = 0; i < n; ++i) {
      s = extra + (s - extra) * coef;
      tapeLoad_[static_cast<size_t>(i)] = s;
    }
    modeShared_.tapeLoad = s;
    modeShared_.tapeLoadStart = shared_.blockStart + offset;
    modeShared_.tapeLoadN = n;
  }
  for (const Voice& v : voices_) {
    if (!v.idle()) continue;
    for (int c = 0; c < config::kNumChannels; ++c) {
      modeShared_.grains[static_cast<size_t>(v.index() * config::kNumChannels + c)] = 0;
    }
  }
  for (Voice& v : voices_) {
    if (v.idle()) continue;
    v.render(*current_, shared_, buses, offset, n);
    if (!v.idle()) ++active;
  }
  const int grains = modeShared_.totalGrains();
  if (grains > stats_.grains.load(std::memory_order_relaxed)) {
    stats_.grains.store(grains, std::memory_order_relaxed);
  }
  stats_.active.store(active, std::memory_order_relaxed);
  if (active > stats_.peak.load(std::memory_order_relaxed)) {
    stats_.peak.store(active, std::memory_order_relaxed);
  }
}

void Engine::handleEvent(const Event& e) {
  globalModTime_ = -1;  // controller values may change
  if (fading_) {
    // During a patch-change fade, note events wait for the new patch.
    const bool note = e.type == EventType::NoteOn || e.type == EventType::NoteOff ||
                      e.type == EventType::Sustain || e.type == EventType::AllNotesOff ||
                      e.type == EventType::NoteHold || e.type == EventType::ParamSet ||
                      e.type == EventType::VoiceLimit || e.type == EventType::AmpSet ||
                      e.type == EventType::EnvSet || e.type == EventType::LfoSet || e.type == EventType::MatrixSet ||
                      e.type == EventType::FxSet || e.type == EventType::KeySet ||
                      e.type == EventType::PatchGain || e.type == EventType::MonoModeSet ||
                      e.type == EventType::CurveSet ||
                      (e.type == EventType::ControlChange && (e.data == 64 || e.data == 123));
    if (note) {
      if (deferredCount_ < config::kDeferredEventMax) {
        deferred_[static_cast<size_t>(deferredCount_++)] = e;
      } else {
        stats_.dropped.fetch_add(1, std::memory_order_relaxed);
      }
      return;
    }
  }
  switch (e.type) {
    case EventType::NoteOn:
      if (e.value > 0.0f) {
        noteKeyTime_ = e.keyTime;
        stats_.noteOns.fetch_add(1, std::memory_order_relaxed);
        keyOn(e.note, e.value, e.data, e.transpose);
        noteKeyTime_ = 0;
      } else {
        keyOff(e.note);
      }
      break;
    case EventType::NoteOff: keyOff(e.note); break;
    case EventType::ControlChange: {
      const float v = clampf(e.value, 0.0f, 1.0f);
      shared_.cc[e.data & 127] = v;
      if (e.data == 1) shared_.modWheel = v;
      if (e.data == 64) {
        pedalDown_ = v >= 0.5f;
        updateHold();
      }
      if (e.data == 120 || e.data == 123) {
        // Panic: gate notes stop, held / latched keys and the pedal are cleared
        // (the ARP on / latch settings stay).
        arp_.panic(shared_.now);
        checkArpStopped(shared_.now);
        keyShift_.fill(kKeyUp);
        pedalDown_ = noteHold_ = false;
        updateHold();
        if (e.data == 120) {
          allSoundOff();
        } else {
          allNotesOff();
        }
      }
      break;
    }
    case EventType::PitchBend: shared_.pitchBend = clampf(e.value, -1.0f, 1.0f); break;
    case EventType::Aftertouch: shared_.aftertouch = clampf(e.value, 0.0f, 1.0f); break;
    case EventType::Sustain:
      pedalDown_ = e.value >= 0.5f;
      updateHold();
      break;
    case EventType::AllNotesOff:
      arp_.panic(shared_.now);
      checkArpStopped(shared_.now);
      keyShift_.fill(kKeyUp);
      latched_.fill(0);
      plainKeysDown_ = 0;
      resetKeyNotes();
      pedalDown_ = noteHold_ = false;
      updateHold();
      allNotesOff();
      break;
    case EventType::AllSoundOff:
      deferredCount_ = 0;
      tape_.cancel();   // v0.98.5: PANIC brings the output back
      looper_.panic();  // v0.98.9: stops playback (content kept; cancels an unfinished first take)
      fx_.requestReset();  // v0.99.1.1: progressive FX clear (no RT spike, wet=0 while clearing)
      if (outClock_ && outRunning_) {
        pushOut(EventType::MidiStop, 0, 0.0f, shared_.now);
        outRunning_ = false;
      }
      arp_.panic(shared_.now);
      checkArpStopped(shared_.now);
      keyShift_.fill(kKeyUp);
      latched_.fill(0);
      plainKeysDown_ = 0;
      resetKeyNotes();
      pedalDown_ = noteHold_ = false;
      updateHold();
      allSoundOff();
      break;
    case EventType::Tempo:
      if (e.value > 0.0f) {
        internalTempo_ = std::clamp(static_cast<double>(e.value), 20.0, 400.0);
        if (!clockSyncActive_) applyTempo(internalTempo_);
      }
      break;
    case EventType::BendRange:
      perform_.bendRange = clampf(e.value, 0.0f, 48.0f);
      shared_.bendRange = perform_.bendRange;
      break;
    case EventType::Portamento:
      if (isValidPortaMode(e.data)) perform_.portaMode = static_cast<PortaMode>(e.data);
      perform_.portaTimeMs = clampf(e.value, 0.0f, 10000.0f);
      break;
    case EventType::ChordWindow: perform_.chordWindowMs = clampf(e.value, 0.0f, 150.0f); break;
    case EventType::KeySet:  // v0.98.4: the keys down keep what they play
      if (e.data <= static_cast<int>(KeyField::Memory))
        applyKeyField(current_->patch.key, static_cast<KeyField>(e.data), e.note, e.value);
      break;
    case EventType::KeyMidiIn: perform_.keyMidiIn = e.value >= 0.5f; break;
    case EventType::ArpParam:
      if (e.data <= static_cast<int>(ArpParamId::StepWrap)) {
        ArpSettings a = arpSet_;
        StepPattern p = pattern_;
        applyArpParam(a, p, static_cast<ArpParamId>(e.data), e.value);
        pattern_ = p;
        arp_.setPattern(pattern_);
        applyArpSettings(a);
      }
      break;
    case EventType::ArpStep:
      if (isValidArpStepField(e.data)) {  // v0.99.30: TIE and PROB too
        applyArpStep(pattern_, e.note, static_cast<ArpStepField>(e.data), e.value);
        arp_.setPattern(pattern_);
      }
      break;
    case EventType::GlitchParam:
      if (e.data <= static_cast<int>(GlitchParamId::Position)) {
        applyGlitchParam(glitchSet_, static_cast<GlitchParamId>(e.data), e.value);
        glitch_.setSettings(glitchSet_, shared_.now);
      }
      break;
    case EventType::NoteHold:
      noteHold_ = e.value >= 0.5f;
      updateHold();
      break;
    case EventType::GlitchHold: glitch_.setHeld(e.value >= 0.5f); break;
    case EventType::TapeStop:  // v0.98.5
      if (e.value >= 0.5f) tape_.engage();
      else tape_.release();
      break;
    case EventType::TapeTilt: tape_.setTilt(e.value); break;  // v0.98.7
    case EventType::MidiOutSet: {  // v0.98.6.1
      const bool keys = (e.data & 1) != 0, clock = (e.data & 2) != 0;
      if (!keys && outKeys_) outKeysOff();
      outKeys_ = keys;
      if (!clock && outClock_ && outRunning_) {
        pushOut(EventType::MidiStop, 0, 0.0f, shared_.now);
        outRunning_ = false;
      }
      outClock_ = clock;
      nextClockOut_ = clock ? static_cast<double>(shared_.now) : -1.0;
      break;
    }
    case EventType::TapeSet:
      if (e.data <= static_cast<int>(TapeField::Curve)) {
        TapeStopSettings s = tape_.settings();
        applyTapeField(s, static_cast<TapeField>(e.data), e.value);
        tape_.setSettings(s);
      }
      break;
    case EventType::MidiClock: {
      // Tempo from the clock (24 per quarter note), MORPHASE REF_ARP 5.2:
      // smoothed, 20..400 BPM; the phase is not followed.
      const int64_t now = shared_.now;
      lastClock_ = now;
      if (beatStart_ < 0) {
        beatStart_ = now;
        clockIndex_ = 0;
      } else if (++clockIndex_ >= 24) {
        const double dt = static_cast<double>(now - beatStart_);
        if (dt > 0.0) {
          const double bpm = 60.0 * sampleRate_ / dt;
          if (bpm >= 20.0 && bpm <= 400.0) clockBpm_ += (bpm - clockBpm_) * 0.6;
        }
        beatStart_ = now;
        clockIndex_ = 0;
      }
      if (arpSet_.clockSync) {
        clockSyncActive_ = true;
        if (shared_.tempo != clockBpm_) applyTempo(clockBpm_);
      }
      // v0.98.9.1 .. v0.98.9.2: external clock downbeat (every 96) and beat (every 24).
      if (extClocks_ >= 0) {
        const int64_t idx = extClocks_++;
        if (idx % 96 == 0) {
          lastExtBarSample_ = now;
          lastExtBeatSample_ = now;
          if (ringWaitClock_) ringStartAt(now);
          if (looper_.onDownbeat(now, shared_.tempo)) looperTransportStarted(now);
        } else if (idx % 24 == 0) {
          lastExtBeatSample_ = now;
          if (looper_.onClockBeat(now, shared_.tempo)) looperTransportStarted(now);
        }
        if (idx % 24 == 0 && arpRunStart_ < 0 && extClockDrives() && !loopBeatsLead() && shouldSoundClick() &&
            lastClickSample_ != now) {  // v0.98.9.3 (G1 / G4)
          curClickBeat_ = static_cast<int>((idx / 24) % 4) + 1;
          triggerClick(curClickBeat_ == 1, now);
        }
      }
      break;
    }
    case EventType::MidiStart:
      beatStart_ = -1;
      clockIndex_ = 0;
      arp_.restart(shared_.now);
      if (arp_.running()) arpRunStart_ = shared_.now;  // v0.98.8.5.1: the bar grid of BARS follows the ARP
      midiClockStart_ = shared_.now;  // v0.98.9: external MIDI Start's bar grid
      extClocks_ = 0;                 // v0.98.9.1: the next clock is the downbeat
      lastExtBeatSample_ = lastExtBarSample_ = -1;
      glitch_.restartGrid(shared_.now);
      break;
    case EventType::MidiContinue:  // ARP restarts too (MORPHASE)
      arp_.restart(shared_.now);
      if (arp_.running()) arpRunStart_ = shared_.now;  // v0.98.8.5.1
      midiClockStart_ = shared_.now;
      extClocks_ = 0;
      lastExtBeatSample_ = lastExtBarSample_ = -1;
      break;
    case EventType::MidiStop:
      midiClockStart_ = -1;
      extClocks_ = -1;
      lastExtBeatSample_ = lastExtBarSample_ = -1;
      if (clockSyncActive_) {
        clockSyncActive_ = false;
        applyTempo(internalTempo_);
      }
      if (arpRunStart_ < 0) {
        if (ringWaitClock_) {
          ringWaitClock_ = false;
          ringWaiting_ = true;
        }
        applyLooperStep(looper_.onBarGridStopped(shared_.now, shared_.tempo, looperGrid(shared_.now)), shared_.now);
      }
      break;
    case EventType::RecordStart:
      recFrom_ = shared_.now;
      recTo_ = INT64_MAX;
      recPos_ = 0;
      recFrames_.store(0, std::memory_order_release);
      recActive_.store(rec_.left != nullptr, std::memory_order_relaxed);
      break;
    case EventType::RecordStop:
      if (recFrom_ >= 0) recTo_ = shared_.now;
      break;
    case EventType::RingRecord: {  // v0.98.8 .. v0.98.9.2
      if (ringFrom_ >= 0 || ringWaiting_ || ringWaitBar_ || ringWaitClock_) ringEnd();
      ringSrc_ = (e.data & 3) == 1 ? RecSource::Input : RecSource::Output;
      const int st = (e.data >> 2) & 3;
      ringStart_ = st == 1 ? RecStart::Note : st == 2 ? RecStart::Bar : RecStart::Now;
      ringBars_ = std::clamp(static_cast<int>(std::lround(e.value)), 0, 64);
      ringCount_ = 0;
      ringFrames_.store(0, std::memory_order_release);
      ringStarted_.store(false, std::memory_order_release);
      ringArmed_.fetch_add(1, std::memory_order_acq_rel);
      if (ringStart_ == RecStart::Now) {
        ringStartAt(shared_.now);
      } else if (ringStart_ == RecStart::Bar) {
        const LooperGrid g = looperGrid(shared_.now);
        if (g.arpRunning && g.nextBar >= 0) {
          if (g.nextBar <= shared_.now) {
            ringStartAt(shared_.now);
          } else {
            ringWaitBar_ = true;
            ringWaitSample_ = g.nextBar;
          }
        } else if (g.onClock) {
          ringWaitClock_ = true;
        } else {
          ringWaiting_ = true;  // the first note starts it
        }
      } else {
        ringWaiting_ = true;
      }
      break;
    }
    case EventType::RingRecordStop:
      if (ringWaiting_ || ringWaitBar_ || ringWaitClock_) {
        ringEnd();
      } else if (ringFrom_ >= 0) {
        ringTo_ = std::min(ringTo_, std::max(ringFrom_, shared_.now));
        if (ringTo_ <= std::max(ringFrom_, time_)) ringEnd();
      }
      break;
    case EventType::LooperCmd: {  // v0.98.9 .. v0.98.9.2
      if (e.data <= static_cast<int>(LooperCommand::Clear)) {
        applyLooperStep(
            looper_.commandEx(static_cast<LooperCommand>(e.data), shared_.now, shared_.tempo, looperGrid(shared_.now)),
            shared_.now);
        if (outClock_ && outRunning_ && !((arpSet_.on && arp_.running()) || looper_.transportRunning())) {
          pushOut(EventType::MidiStop, 0, 0.0f, shared_.now);
          outRunning_ = false;
        }
      }
      break;
    }
    case EventType::LooperSet:  // v0.98.9 .. v0.98.9.2
      if (e.data <= static_cast<int>(LooperField::CountIn)) {
        const LooperClick prevClick = looper_.settings().click;
        LooperSettings s = looper_.settings();
        applyLooperField(s, static_cast<LooperField>(e.data), e.value);
        looper_.setSettings(s);
        if (prevClick == LooperClick::Off && s.click == LooperClick::On && arpRunStart_ < 0 &&
            !(clockSyncActive_ && midiClockStart_ >= 0) && looper_.empty()) {
          rebaseFreeGrid(shared_.now);
        }
      }
      break;
    case EventType::LoopPanel: {  // v0.98.9.2
      const bool open = e.value >= 0.5f;
      if (open && !loopPanelOpen_ && arpRunStart_ < 0 && !(clockSyncActive_ && midiClockStart_ >= 0) && looper_.empty()) {
        rebaseFreeGrid(shared_.now);
      }
      loopPanelOpen_ = open;
      break;
    }
    case EventType::LyricsReset: lyricsReset(); break;
    case EventType::VocoderFreeze:
      // v0.96.4: FREEZE is a parameter of the mode that patches do not store.
      for (int c = 0; c < config::kNumChannels; ++c) {
        ChannelPatch& cp = current_->patch.channels[c];
        if (cp.mode == SynthMode::Vocoder && (e.data >= config::kNumChannels || e.data == c))
          cp.params[static_cast<size_t>(vocoder::freezeParam())] = e.value >= 0.5f ? 1.0f : 0.0f;
      }
      break;
    case EventType::ChannelMute:
      if (e.data < config::kNumChannels) muteTarget_[e.data] = e.value >= 0.5f ? 0.0f : 1.0f;
      break;
    case EventType::ParamSet: {
      // v0.89: the patch the audio thread plays and the copies of the
      // sounding voices; clamped to the parameter's range.
      const int c = e.data & 3, slot = (e.data >> 2) - 1, i = e.note;
      if (c >= config::kNumChannels || slot >= config::kNumProcSlots) break;
      ChannelPatch& cp = current_->patch.channels[c];
      const ParamLayout& lay = slot < 0 ? *modeOps(cp.mode).layout : *procOps(cp.slots[slot].type).layout;
      if (i >= lay.count) break;
      const float v = clampf(e.value, lay.params[i].min, lay.params[i].max);
      float* at = slot < 0 ? &cp.params[static_cast<size_t>(i)] : &cp.slots[slot].params[static_cast<size_t>(i)];
      if (morphing_) morphCancel(at, sizeof(float));  // v0.97.1.4: the edit wins
      *at = v;
      for (Voice& vo : voices_)
        if (!vo.idle()) vo.setLiveParam(c, slot, i, v);
      break;
    }
    case EventType::CurveSet: {
      // v0.99.7: the Image Filter reads its curve from the playing patch at
      // every control point (it compares it with the one it used last).
      const int c = e.data & 3, slot = (e.data >> 2) - 1;
      if (c >= config::kNumChannels || slot < 0 || slot >= config::kNumProcSlots) break;
      SlotCurve& cv = current_->patch.channels[c].slots[slot].curve;
      if (morphing_) morphCancel(&cv, sizeof(SlotCurve));
      const int pt = e.note & 15, field = e.note >> 4;
      if (!std::isfinite(e.value)) break;
      if (field == static_cast<int>(CurveField::Count))
        cv.numPoints = std::clamp(static_cast<int>(std::lround(e.value)), 2, kCurveMaxPoints);
      else if (field == static_cast<int>(CurveField::X))
        cv.points[static_cast<size_t>(pt)].x = std::clamp(e.value, 0.0f, 1.0f);
      else if (field == static_cast<int>(CurveField::Db))
        cv.points[static_cast<size_t>(pt)].db = std::clamp(e.value, kCurveMinDb, kCurveMaxDb);
      break;
    }
    case EventType::VoiceLimit:
      current_->voiceCount = std::clamp(static_cast<int>(std::lround(e.value)), 1, config::kMaxVoices);
      break;
    case EventType::PatchGain:
      if (morphing_) morphCancel(&current_->patch.gainDb, sizeof(float));
      current_->patch.gainDb = std::clamp(e.value, -60.0f, 12.0f);
      current_->gain = dbToGain(current_->patch.gainDb);
      break;
    case EventType::MonoModeSet:
      current_->patch.voice.monoMode = e.value >= 0.5f ? MonoMode::Retrigger : MonoMode::Legato;
      break;
    case EventType::AmpSet:
      // v0.91: the voices read these from the playing patch every control
      // period, so the sounding notes follow without a fade.
      if (morphing_ && e.data < config::kNumChannels) {  // v0.97.1.4: the edit wins
        ChannelPatch& cp = current_->patch.channels[e.data];
        morphCancel(&cp.level, sizeof(float));
        morphCancel(&cp.pan, sizeof(float));
        morphCancel(&cp.fine, sizeof(float));
        morphCancel(&cp.amp.velSens, sizeof(float));
        morphCancel(&cp.amp.pan, sizeof(float));
        morphCancel(&current_->patch.masterAdsr, sizeof(MasterAdsr));
      }
      setAmpParam(current_->patch, e.data, e.note, e.value);
      break;
    case EventType::ChanSplitSet:
      // v0.99.13: live per-channel key / velocity split and fixed pitch.
      setSplitParam(current_->patch, e.data, e.note, e.value);
      break;
    case EventType::EnvSet: {
      // v0.92: the runners read the points from the playing patch at every
      // segment, so a sounding note follows from its next segment.
      EnvelopeDef* env = envelopeById(current_->patch, e.data & 31);
      const int field = e.data >> 5;
      if (env && morphing_) morphCancel(env, sizeof(EnvelopeDef));  // v0.97.1.4
      if (env && field < kEnvFieldCount) setEnvField(*env, e.note, static_cast<EnvField>(field), e.value);
      break;
    }
    case EventType::LfoSet:
      if (e.data < config::kNumLfos && e.note < kLfoFieldCount) {
        if (morphing_) morphCancel(&current_->patch.lfos[e.data], sizeof(LfoPatch));  // v0.97.1.4
        setLfoField(current_->patch.lfos[e.data], static_cast<LfoField>(e.note), e.value);
        rebaseLfoClocks();  // the Mono LFOs keep their phase at the new rate
      }
      break;
    case EventType::MatrixSet:
      if (morphing_ && e.data < config::kNumModSlots) morphCancel(&current_->patch.matrix[e.data], sizeof(ModSlot));  // v0.97.1.4
      setMatrixAmount(current_->patch, e.data, e.value);
      break;
    case EventType::FxSet:
      ++fxTaken_;  // v0.99.10: said with this block's units (reportFxUnits())
      if (isValidFxType(e.data)) {
        const ParamLayout& lay = fxLayout(static_cast<FxType>(e.data));
        if (e.note < lay.count) {
          if (morphing_) morphCancel(&current_->patch.fx.units[e.data].params[e.note], sizeof(float));  // v0.97.1.4
          current_->patch.fx.units[e.data].params[e.note] = lay.clampValue(e.note, e.value);
          fxLiveGrid_ = -1;  // the FX parameters are taken again at the next grid point
        }
      }
      break;
    case EventType::FxBypass:
      if (isValidFxType(e.data)) fx_.setBypass(static_cast<FxType>(e.data), e.value >= 0.5f);
      break;
    case EventType::KeyTranspose:
      keyTranspose_ = std::clamp(static_cast<int>(std::lround(e.value)), -48, 48);
      arp_.setOutputTranspose(arpSet_.octTrn == OctTrn::Output ? keyTranspose_ : 0);
      break;
  }
}

// --- Performance tools ------------------------------------------------------

void Engine::keyOn(int note, float velocity, uint8_t source, int keyTranspose) {
  noteSource_ = source;  // v0.98.6.1: the keys' notes go out, MIDI in's do not
  note &= 127;
  if (keyShift_[static_cast<size_t>(note)] != kKeyUp) keyOff(note);  // same key twice: release first
  // Keyboard octave / transpose: on the keys, except with the ARP on and
  // OctTrn = Output (then on the ARP output). The shift is remembered per
  // key so the key-up finds the same note.
  const int shift = (arpSet_.on && arpSet_.octTrn == OctTrn::Output) ? 0 : keyTranspose_;
  // v0.98.4 (SPEC 10.4): scale lock, then chord mode, before the ARP. What
  // the key plays is kept for its release (a change of scale or chord while
  // it is down changes the next keys only).
  int out[kChordMaxNotes];
  int count = keyChain(current_->patch.key, note, source, perform_.keyMidiIn, keyTranspose, current_->voiceCount, out,
                       prevChord_.data(), &prevChordCount_);
  int k = 0;
  for (int i = 0; i < count; ++i) {
    const int n = out[i] + shift;
    if (n >= 0 && n <= 127) out[k++] = n;
  }
  count = k;
  if (count == 0) return;  // MAP: a black key of a MIDI keyboard
  const size_t key = static_cast<size_t>(note);
  keyShift_[key] = static_cast<int8_t>(shift);
  keyOutCount_[key] = static_cast<uint8_t>(count);
  for (int i = 0; i < count; ++i) keyOut_[key][static_cast<size_t>(i)] = static_cast<int8_t>(out[i]);
  keyStarted_[key] = 0;
  for (int i = strumCount_ - 1; i >= 0; --i)  // a key pressed again: what it still had to strum goes
    if (strum_[static_cast<size_t>(i)].key == note) strum_[static_cast<size_t>(i)] = strum_[static_cast<size_t>(--strumCount_)];
  if (!arpSet_.on) {
    // LATCH (UI_SPEC 6.3, SPEC 19 #69): the first key after every key was
    // released starts a new chord; the latched one is released.
    if (arpSet_.latch && plainKeysDown_ == 0) releaseLatched();
    ++plainKeysDown_;
  }
  // STRUM (ARP off): the notes one after another over STRUM ms, low to high
  // (UP) or high to low (DOWN); the first at once.
  const KeySettings& ks = current_->patch.key;
  const bool strum = !arpSet_.on && count > 1 && ks.chord != ChordMode::Off && ks.strumMs > 0;
  const bool down = ks.strumDir == StrumDir::Down;
  for (int j = 0; j < count; ++j) {
    const int i = down ? count - 1 - j : j;
    if (strum && j > 0) {
      if (strumCount_ < static_cast<int>(strum_.size())) {
        Strummed& st = strum_[static_cast<size_t>(strumCount_++)];
        st.at = shared_.now + static_cast<int64_t>(static_cast<double>(ks.strumMs) * 0.001 * sampleRate_ * j / (count - 1));
        st.key = static_cast<uint8_t>(note);
        st.index = static_cast<uint8_t>(i);
        st.source = source;
        st.velocity = velocity;
        continue;
      }
    }
    chordSibling_ = j > 0;  // VOICE: the chord sings one syllable, without the chord window
    keyStarted_[key] |= static_cast<uint8_t>(1u << i);
    keyNoteOn(out[i], velocity);
  }
  chordSibling_ = false;
}

void Engine::keyNoteOn(int note, float velocity) {
  uint8_t& r = noteRef_[static_cast<size_t>(note)];
  if (arpSet_.on) {
    const bool wasRunning = arp_.running();
    if (r == 0) arp_.keyOn(note, velocity, shared_.now);
    if (!wasRunning && arp_.running() && arpRunStart_ < 0) arpRunStart_ = shared_.now;
  } else {
    noteOn(note, velocity);  // a note another key holds too starts again
    if (outKeys_ && noteSource_ != kNoteFromMidi) {  // v0.98.6.1: MIDI out (not what MIDI in played)
      const size_t w = static_cast<size_t>(note >> 6);
      const uint64_t b = uint64_t{1} << (note & 63);
      if (outHeld_[w] & b) pushOut(EventType::NoteOff, note, 0.0f, shared_.now);
      pushOut(EventType::NoteOn, note, velocity, shared_.now);
      outHeld_[w] |= b;
    }
  }
  if (r < 255) ++r;
}

void Engine::keyNoteOff(int note) {
  uint8_t& r = noteRef_[static_cast<size_t>(note)];
  if (r > 0) --r;
  if (r > 0) return;  // another key still holds it
  if (arpSet_.on) {
    arp_.keyOff(note, shared_.now);
    checkArpStopped(shared_.now);
  } else {
    noteOff(note);
  }
}

void Engine::startStrummed(int key, int index, float velocity) {
  const size_t k = static_cast<size_t>(key);
  if (index >= keyOutCount_[k] || (keyStarted_[k] & (1u << index))) return;
  keyStarted_[k] |= static_cast<uint8_t>(1u << index);
  chordSibling_ = true;
  keyNoteOn(keyOut_[k][static_cast<size_t>(index)], velocity);
  chordSibling_ = false;
}

void Engine::resetKeyNotes() {
  keyOutCount_.fill(0);
  keyStarted_.fill(0);
  noteRef_.fill(0);
  latchCount_.fill(0);
  strumCount_ = 0;
  prevChordCount_ = 0;
}

void Engine::releaseLatched() {
  for (int n = 0; n < 128; ++n) {
    uint8_t& c = latchCount_[static_cast<size_t>(n)];
    for (; c > 0; --c) keyNoteOff(n);
  }
  latched_.fill(0);
}

void Engine::keyOff(int note) {
  note &= 127;
  const int8_t shift = keyShift_[static_cast<size_t>(note)];
  if (shift == kKeyUp) return;
  keyShift_[static_cast<size_t>(note)] = kKeyUp;
  const size_t key = static_cast<size_t>(note);
  for (int i = strumCount_ - 1; i >= 0; --i)  // notes not strummed yet never start
    if (strum_[static_cast<size_t>(i)].key == note) strum_[static_cast<size_t>(i)] = strum_[static_cast<size_t>(--strumCount_)];
  const int count = keyOutCount_[key];
  const uint8_t started = keyStarted_[key];
  keyOutCount_[key] = 0;
  keyStarted_[key] = 0;
  if (!arpSet_.on) {
    if (plainKeysDown_ > 0) --plainKeysDown_;
    if (arpSet_.latch) {  // LATCH: the notes keep sounding
      for (int i = 0; i < count; ++i) {
        if (!(started & (1u << i))) continue;
        const int n = keyOut_[key][static_cast<size_t>(i)];
        if (latchCount_[static_cast<size_t>(n)] < 255) ++latchCount_[static_cast<size_t>(n)];
        latched_[static_cast<size_t>(n >> 5)] |= 1u << (n & 31);
      }
      return;
    }
  }
  for (int i = 0; i < count; ++i)
    if (started & (1u << i)) keyNoteOff(keyOut_[key][static_cast<size_t>(i)]);
}

void Engine::updateHold() {
  // Sustain pedal OR note hold. With the ARP on they keep released keys in
  // the chord; the notes the ARP plays ignore them (MORPHASE REF_ARP 6.2).
  const bool hold = pedalDown_ || noteHold_;
  shared_.sustain = hold ? 1.0f : 0.0f;  // v0.99.18: the SUSTAIN source (also with the ARP on)
  if (arpSet_.on) {
    sustain(false);
    arp_.setHold(hold, shared_.now);
    checkArpStopped(shared_.now);
  } else {
    arp_.setHold(false, shared_.now);
    sustain(hold);
  }
}

void Engine::applyArpSettings(const ArpSettings& in) {
  ArpSettings s = in;
  sanitize(s);
  const ArpSettings old = arpSet_;
  arpSet_ = s;
  arp_.setSettings(arpSet_, shared_.now);
  checkArpStopped(shared_.now);
  if (s.on != old.on) {
    // Switching the ARP stops everything: gate notes, held keys, latched
    // chord, pedal / hold state and every voice.
    pedalDown_ = noteHold_ = false;
    shared_.sustain = 0.0f;  // v0.99.18
    sustainDown_ = false;
    latched_.fill(0);
    plainKeysDown_ = 0;
    resetKeyNotes();
    allSoundOff();
  } else if (old.latch && !s.latch && !s.on) {
    releaseLatched();  // LATCH off: the latched notes are released (SPEC 19 #69)
  }
  arp_.setOutputTranspose(arpSet_.octTrn == OctTrn::Output ? keyTranspose_ : 0);
  if (!s.clockSync && clockSyncActive_) {
    clockSyncActive_ = false;
    applyTempo(internalTempo_);
  }
}

void Engine::applyTempo(double bpm) {
  const double nextBpm = std::clamp(bpm, 20.0, 400.0);
  if (arpRunStart_ >= 0 && shared_.now > gridBaseSample_) {
    gridBaseBeats_ += static_cast<double>(shared_.now - gridBaseSample_) * std::max(20.0, gridTempo_) / (60.0 * sampleRate_);
    gridBaseSample_ = shared_.now;
  }
  if (shared_.now > freeBaseSample_) {
    freeBaseBeats_ += static_cast<double>(shared_.now - freeBaseSample_) * std::max(20.0, freeTempo_) / (60.0 * sampleRate_);
    freeBaseSample_ = shared_.now;
  }
  shared_.tempo = nextBpm;
  gridTempo_ = nextBpm;
  freeTempo_ = nextBpm;
  rebaseLfoClocks();
  arp_.setTempo(shared_.tempo);
  glitch_.setTempo(shared_.tempo, shared_.now);
}

float Engine::glitchProbability(int64_t t) {
  float p = glitch_.baseProbability();
  if (current_->plan.numActive > 0) {
    evaluateGlobalMods(t);
    // GlitchProb modulation only adds (MORPHASE REF_GLITCH 2.1: an LFO raises
    // the probability on its positive half only).
    p += std::max(0.0f, globalMod_.v[static_cast<size_t>(ModDest::GlitchProb)]);
  }
  return clampf(p, 0.0f, 1.0f);
}

bool Engine::anyVoiceSounding() const {
  for (const Voice& v : voices_) {
    if (!v.idle()) return true;
  }
  return false;
}

void Engine::runPerform(int64_t now) {
  shared_.now = now;
  advanceBarGrid(now);
  advanceFreeGrid(now);
  if (looper_.waitingOnArpBar() && arpRunStart_ >= 0) looper_.retimeWait(looperGrid(now).nextBar);
  {  // v0.98.9.3 (G2): a wait on the free grid follows its tempo changes (the same beat / bar)
    bool byBar = false;
    if (looper_.waitingOnFreeGrid(byBar)) {
      int64_t pb = -1, nb = -1, pB = -1, nB = -1;
      computeGridBounds(freeBaseSample_, freeBaseBeats_, freeTempo_, sampleRate_, now, pb, nb, pB, nB);
      looper_.retimeFreeWait(byBar ? (pB == now ? now : nB) : (pb == now ? now : nb));
    }
  }
  applyLooperStep(looper_.advanceTime(now, shared_.tempo), now);
  if (ringWaitBar_ && arpRunStart_ >= 0) {
    ringWaitSample_ = looperGrid(now).nextBar;
    if (now >= ringWaitSample_) ringStartAt(now);
  }
  const int64_t timeout = static_cast<int64_t>(0.5 * sampleRate_);
  if (clockSyncActive_ && now - lastClock_ > timeout) {
    clockSyncActive_ = false;  // no clock for 500 ms: back to the internal tempo
    midiClockStart_ = -1;
    extClocks_ = -1;
    lastExtBeatSample_ = lastExtBarSample_ = -1;
    applyTempo(internalTempo_);
    if (arpRunStart_ < 0) {
      if (ringWaitClock_) {
        ringWaitClock_ = false;
        ringWaiting_ = true;
      }
      applyLooperStep(looper_.onBarGridStopped(now, shared_.tempo, looperGrid(now)), now);
    }
  }
  if (current_->lfoRateMask && now % config::kControlInterval == 0) updateMonoLfoRates(now);
  if (outClock_) {  // v0.98.6.1: MIDI clock out, 24 per quarter note at the tempo now
    if (outRunning_ && !((arpSet_.on && arp_.running()) || looper_.transportRunning())) {
      pushOut(EventType::MidiStop, 0, 0.0f, now);
      outRunning_ = false;
    }
    if (nextClockOut_ < 0.0) nextClockOut_ = static_cast<double>(now);
    const double step = sampleRate_ * 60.0 / (std::max(20.0, shared_.tempo) * 24.0);
    while (nextClockOut_ <= static_cast<double>(now)) {
      pushOut(EventType::MidiClock, 0, 0.0f, static_cast<int64_t>(nextClockOut_));
      nextClockOut_ += step;
    }
  }
  for (int i = 0; i < strumCount_;) {  // v0.98.4: STRUM
    const Strummed st = strum_[static_cast<size_t>(i)];
    if (st.at > now) {
      ++i;
      continue;
    }
    strum_[static_cast<size_t>(i)] = strum_[static_cast<size_t>(--strumCount_)];
    noteSource_ = st.source;
    startStrummed(st.key, st.index, st.velocity);
  }
  if (arpSet_.on && arp_.nextEventTime() <= now) {
    const float p = glitchSet_.arp != ArpGlitch::Off ? glitchProbability(now) : 0.0f;
    arp_.setGlitch(glitchSet_.arp, glitchSet_.amount, p);
    arp_.advanceTo(now);
    advanceBarGrid(now);
  }
  // v0.98.9.3 (C1): ARP / STEP started during the count-in: the take starts on its next bar.
  if (arpRunStart_ >= 0 && looper_.state() == LooperState::CountIn) {
    applyLooperStep(looper_.countInToArpBar(now, shared_.tempo, looperGrid(now)), now);
  }
  updateClickAt(now);
  while (glitch_.nextTickTime() <= now) {
    if (glitch_.tick(now, anyVoiceSounding(), glitchProbability(now), current_->patch, chaos_)) {
      stats_.glitchEvents.fetch_add(1, std::memory_order_relaxed);
      int64_t len = 0;  // v0.98.5: a TAPE STOP event works the Tape Stop (unless it is already working)
      if (glitch_.takeTapeEvent(len) && !tape_.active()) tape_.glitchEvent(len);
    }
  }
}

int64_t Engine::nextPerformTime() const {
  int64_t t = glitch_.nextTickTime();
  if (current_->lfoRateMask) {
    const int64_t k = config::kControlInterval;
    t = std::min(t, (shared_.now / k + 1) * k);  // next grid point (Mono LFO rates)
  }
  if (arpSet_.on) t = std::min(t, arp_.nextEventTime());
  for (int i = 0; i < strumCount_; ++i) t = std::min(t, strum_[static_cast<size_t>(i)].at);  // v0.98.4
  if (clockSyncActive_) t = std::min(t, lastClock_ + static_cast<int64_t>(0.5 * sampleRate_) + 1);
  if (outClock_ && nextClockOut_ >= 0.0) t = std::min(t, static_cast<int64_t>(std::ceil(nextClockOut_)));  // v0.98.6.1
  t = std::min(t, looper_.nextWakeTime());  // v0.98.9
  if (looper_.state() == LooperState::Rec) {
    t = std::min(t, shared_.now + std::max<int64_t>(1, looper_.recTargetLen() - looper_.writePos()));
  }
  if (ringWaitBar_ && ringWaitSample_ >= 0) t = std::min(t, ringWaitSample_);
  t = std::min(t, nextClickWake(shared_.now));
  return t;
}

void Engine::arpNoteOn(int note, float velocity) {
  if (arpRunStart_ < 0) arpRunStart_ = shared_.now;  // v0.98.8: the bar grid of RecStart::Bar
  noteFromArp_ = true;  // v0.96.8: every ARP / STEP note sings a syllable of its own
  noteOn(note, velocity);
  noteFromArp_ = false;
  if (tap_.metering()) tap_.pushArpNote(note);  // v0.94: the ARP page's roll
  stats_.arpNotes.fetch_add(1, std::memory_order_relaxed);
  if (outClock_ && !outRunning_) {  // v0.98.6.1: the ARP starts: START, the clock from here
    pushOut(EventType::MidiStart, 0, 0.0f, shared_.now);
    outRunning_ = true;
    nextClockOut_ = static_cast<double>(shared_.now);
  }
  if (arpSet_.midiOut) {
    midiOut_.push(Event::noteOn(note, velocity, static_cast<uint32_t>(shared_.now - callStart_)));
  }
}

void Engine::arpNoteOff(int note) {
  noteOff(note);
  if (arpSet_.midiOut) midiOut_.push(Event::noteOff(note, static_cast<uint32_t>(shared_.now - callStart_)));
}

NoteStart Engine::makeStart(int note, float velocity, double glideFrom) {
  NoteStart ns;
  ns.note = note;
  ns.velocity = velocity;
  ns.glideFrom = glideFrom;
  ns.glideMs = perform_.portaTimeMs;
  ns.age = ++ageCounter_;
  // Deterministic per-note seed: patch seed, note count and note number.
  ++noteCounter_;
  ns.seed = (current_->patch.seed * 2654435761u) ^ (noteCounter_ * 40503u) ^
            (static_cast<uint32_t>(note) << 24);
  ns.syllable = lyricCur_;
  return ns;
}

VoiceSyllable Engine::advanceSyllable() {
  const Lyrics& ly = lyrics();
  if (ly.count <= 0) {
    lyricCur_ = VoiceSyllable{};
    return lyricCur_;
  }
  // v0.96.8: a chord sings one syllable: a key pressed within the chord
  // window (PerformSettings::chordWindowMs, default 60 ms) of the syllable's
  // start while an earlier key is still down. The time is the keys' own
  // (Event::keyTime, from the UI: the screen's frames no longer split a
  // chord) when both have one, else the engine's clock (MIDI, scores). A key
  // pressed after the others were released moves on however fast (a trill);
  // ARP / STEP notes always move on.
  if (chordSibling_ && lyricCur_.on && !lyricFresh_) return lyricCur_;  // v0.98.4: a chord of the chord mode
  if (!lyricFresh_ && lyricCur_.on && !noteFromArp_ && anyKeyHeld()) {
    const double windowMs = perform_.chordWindowMs;
    double apartMs = 0.0;
    if (noteKeyTime_ != 0 && lyricKeyTime_ != 0)
      apartMs = static_cast<double>(static_cast<uint32_t>(noteKeyTime_ - lyricKeyTime_));
    else
      apartMs = static_cast<double>(shared_.now - lyricTime_) * 1000.0 / sampleRate_;
    if (apartMs <= windowMs) return lyricCur_;
  }
  int i = lyricNext_;
  if (i >= ly.count) i = ly.end == LyricsEnd::Loop ? 0 : ly.count - 1;
  lyricCur_.on = true;
  lyricCur_.syllable = ly.syllables[static_cast<size_t>(i)];
  lyricCur_.serial = ++lyricSerial_;
  lyricCur_.legato = anyKeyHeld();
  lyricNext_ = i + 1;
  lyricTime_ = shared_.now;
  lyricKeyTime_ = noteKeyTime_;
  lyricFresh_ = false;
  stats_.lyricSyllable.store(i, std::memory_order_relaxed);
  stats_.lyricAdvances.fetch_add(1, std::memory_order_relaxed);
  return lyricCur_;
}

void Engine::lyricsReset() {
  lyricNext_ = 0;
  lyricFresh_ = true;
  stats_.lyricSyllable.store(-1, std::memory_order_relaxed);
}

bool Engine::anyKeyHeld() const {
  for (const Voice& v : voices_) {
    if (!v.idle() && v.keyHeld()) return true;
  }
  return false;
}

bool Engine::anyKeyHeldOrSustained() const {
  for (const Voice& v : voices_) {
    if (!v.idle() && (v.keyHeld() || v.sustained())) return true;
  }
  return false;
}

void Engine::advanceChanEnv(int c, int64_t t, int period) {
  const size_t ci = static_cast<size_t>(c);
  if (chanEnvTime_[ci] == t) return;
  chanEnvTime_[ci] = t;
  const PreparedPatch& pp = *current_;
  const uint32_t used = pp.plan.usedEnvMask;
  EnvelopeRunner::Context ctx;
  ctx.sampleRate = sampleRate_;
  ctx.tempo = shared_.tempo;
  ctx.velocity = chanEnvVelocity_;
  ctx.adsr = &pp.patch.masterAdsr;
  auto& envs = chanEnv_[ci];
  if (chanEnvSeen_[ci] != chanEnvStarts_) {
    chanEnvSeen_[ci] = chanEnvStarts_;
    for (int i = 0; i < config::kNumFreeEnvelopes; ++i) {
      EnvelopeRunner& e = envs[static_cast<size_t>(i)];
      e.start(pp.patch.envelopes[static_cast<size_t>(i)], ctx, !e.done());  // from where it is: no jump
    }
    chanEnvGate_[ci] = true;
  }
  if (chanEnvGate_[ci] && !anyKeyHeldOrSustained()) {
    chanEnvGate_[ci] = false;
    for (int i = 0; i < config::kNumFreeEnvelopes; ++i)
      envs[static_cast<size_t>(i)].release(pp.patch.envelopes[static_cast<size_t>(i)], ctx);
  }
  uint32_t mask = used;
  for (int i = 0; mask; ++i, mask >>= 1) {
    if (mask & 1u) envs[static_cast<size_t>(i)].advance(pp.patch.envelopes[static_cast<size_t>(i)], ctx, period);
  }
}

float Engine::chanEnvAmount(int c, int sl, int k) const {
  const PreparedPatch& pp = *current_;
  const auto& envs = chanEnv_[static_cast<size_t>(c)];
  auto value = [&](ModSource s, uint8_t cc) {
    const int e = modSourceEnvIndex(s);
    return e >= 0 ? envs[static_cast<size_t>(e)].value() : globalSrc_.get(s, cc);
  };
  const ChannelParam want = sl == 0 ? ChannelParam::Slot1Target : ChannelParam::Slot2Target;
  float x = 0.0f;
  for (int r = 0; r < pp.plan.numActive; ++r) {
    const ModSlot& m = pp.patch.matrix[pp.plan.active[static_cast<size_t>(r)]];
    if (modSourceEnvIndex(m.source) < 0 && modSourceEnvIndex(m.via) < 0) continue;
    const ModDestInfo& info = modDestInfo(m.dest);
    if (info.channel != c || info.param != want || info.target != k) continue;
    float v = value(m.source, m.sourceCc) * m.amount;
    if (m.via != ModSource::None) v *= value(m.via, m.viaCc);
    x += v;
  }
  return x;
}

double Engine::polyGlideFrom() const {
  const PortaMode pm = perform_.portaMode;
  if (lastPitch_ < 0.0 || pm == PortaMode::Off) return -1.0;
  if (pm == PortaMode::Always) return lastPitch_;
  return anyKeyHeld() ? lastPitch_ : -1.0;  // LegatoOnly
}

int Engine::pickVoice() {
  const int n = current_->voiceCount;
  for (int i = 0; i < n; ++i) {
    if (voices_[i].idle()) return i;
  }
  // Steal: oldest releasing voice first, then oldest sustained, then oldest
  // held. Voices already fading for a steal are taken last.
  int best = -1;
  int bestRank = 99;
  uint64_t bestAge = 0;
  for (int i = 0; i < n; ++i) {
    const Voice& v = voices_[i];
    int rank;
    if (v.state() == Voice::State::Stealing) {
      rank = 3;
    } else if (v.releasing()) {
      rank = 0;
    } else if (v.sustained()) {
      rank = 1;
    } else {
      rank = 2;
    }
    if (rank < bestRank || (rank == bestRank && v.age() < bestAge)) {
      best = i;
      bestRank = rank;
      bestAge = v.age();
    }
  }
  return best < 0 ? 0 : best;
}

bool Engine::grandPlays() const {
  for (size_t c = 0; c < config::kNumChannels; ++c)
    if (current_->channelOn[c] && modeOps(current_->patch.channels[c].mode).loudness) return true;
  return false;
}

// A piano's old notes may be its loudest (the bass under the pedal), so the note to give up is
// the quietest one: of the released notes, else of those the pedal holds, else of the held
// ones; the lowest note and one just struck only when nothing else is left. It is not cut: it
// fades over some tens of ms on one of two spare voices while the new note starts at once.
void Engine::startGrandNote(const NoteStart& ns) {
  const PreparedPatch& pp = *current_;
  const int limit = pp.voiceCount, pool = std::min(limit + grand::kSpareVoices, config::kMaxVoices);
  // The same string again: the note before ends as if its key had been let go.
  for (Voice& v : voices_)
    if (v.state() == Voice::State::Active && !v.releasing() && v.note() == ns.note) v.release(pp, shared_);
  int sounding = 0, lowest = 128;
  float all = 0.0f;
  std::array<float, config::kMaxVoices> loud{};
  for (int i = 0; i < config::kMaxVoices; ++i) {
    const Voice& v = voices_[static_cast<size_t>(i)];
    if (v.idle()) continue;
    loud[static_cast<size_t>(i)] = v.waiting() ? 0.0f : v.loudness(pp);  // waiting: its note has not begun
    all += loud[static_cast<size_t>(i)];
    if (v.dying()) continue;
    ++sounding;
    if (!v.releasing()) lowest = std::min(lowest, v.note());
  }
  const int64_t young = static_cast<int64_t>(config::kGrandYoungMs * sampleRate_ / 1000.0);
  for (; sounding >= limit; --sounding) {
    int best = -1, bestRank = 99;
    for (int i = 0; i < config::kMaxVoices; ++i) {
      const Voice& v = voices_[static_cast<size_t>(i)];
      if (v.idle() || v.dying()) continue;
      const int spared = v.note() == lowest ? 4 : v.waiting() || shared_.now - v.startTime() < young ? 2 : 0;
      const int rank = v.releasing() ? 0 : (v.sustained() ? 1 : 2) + spared;
      const auto before = [&](const Voice& w, float a, float b) { return a != b ? a < b : v.noteVelocity() < w.noteVelocity(); };  // equal: struck in this very moment
      if (rank < bestRank || (rank == bestRank && before(voices_[static_cast<size_t>(best)], loud[static_cast<size_t>(i)], loud[static_cast<size_t>(best)]))) best = i, bestRank = rank;
    }
    if (best < 0) break;
    if (voices_[static_cast<size_t>(best)].waiting()) {  // a chord of more notes than voices: this one takes the place of its weakest
      voices_[static_cast<size_t>(best)].steal(ns);
      stats_.steals.fetch_add(1, std::memory_order_relaxed);
      return;
    }
    voices_[static_cast<size_t>(best)].fadeOut(static_cast<int>(std::lround(config::kGrandFadeMs * sampleRate_ / 1000.0 / config::kControlInterval)));
    stats_.steals.fetch_add(1, std::memory_order_relaxed);
    stats_.fadeDb.store(10.0f * std::log10(std::max(1e-12f, loud[static_cast<size_t>(best)] / std::max(all, 1e-20f))), std::memory_order_relaxed);
    stats_.fades.fetch_add(1, std::memory_order_release);
  }
  int idle = -1, faintest = -1;
  for (int i = 0; i < pool; ++i) {
    const Voice& v = voices_[static_cast<size_t>(i)];
    if (v.idle()) {
      idle = i;
      break;
    }
    if (faintest < 0 || (v.dying() && !voices_[static_cast<size_t>(faintest)].dying()) ||
        (v.dying() == voices_[static_cast<size_t>(faintest)].dying() && loud[static_cast<size_t>(i)] < loud[static_cast<size_t>(faintest)]))
      faintest = i;
  }
  if (idle >= 0) voices_[static_cast<size_t>(idle)].start(pp, shared_, ns, false);
  else voices_[static_cast<size_t>(faintest)].steal(ns);  // both spares are still fading: the fainter one ends in 3 ms
}

void Engine::noteOn(int note, float velocity) {
  const PreparedPatch& pp = *current_;
  velocity = clampf(velocity, 0.0f, 1.0f);
  // v0.99.13: check channel key / velocity split ranges before touching any
  // voice, lyrics cursor, mono stack, LFO restart or looper trigger.
  bool anyChannel = false;
  bool anyVoiceMode = false;
  for (int c = 0; c < config::kNumChannels; ++c) {
    if (!pp.channelOn[static_cast<size_t>(c)]) continue;
    const ChannelPatch& cp = pp.patch.channels[static_cast<size_t>(c)];
    if (channelSplitGain(cp, note, velocity) > 0.0f) {
      anyChannel = true;
      if (cp.mode == SynthMode::Voice) anyVoiceMode = true;
    }
  }
  if (!anyChannel) return;

  if (ringWaiting_) ringStartAt(shared_.now);  // v0.98.8: a take waiting for the first note
  applyLooperStep(looper_.onNoteOn(shared_.now, shared_.tempo, looperGrid(shared_.now)), shared_.now);
  {
    bool sounding = false;
    for (const Voice& v : voices_) sounding = sounding || !v.idle();
    if (!sounding) firstNoteTime_ = shared_.now;  // Image Filter "reset" time axis
  }
  if (!anyKeyHeldOrSustained()) {  // v0.99.7: the channel envelopes start (legato)
    ++chanEnvStarts_;
    chanEnvVelocity_ = velocity;
  }
  // Mono LFOs with key restart restart when no key was held.
  if (!anyKeyHeld()) {
    for (int i = 0; i < config::kNumLfos; ++i) {
      const LfoPatch& l = pp.patch.lfos[i];
      if (l.poly || !l.keyRestart) continue;
      shared_.lfo[i].phaseAtBase = l.phase;
      shared_.lfo[i].baseTime = shared_.now;
    }
  }
  // v0.99.13: advance VOICE lyrics only when at least one VOICE channel sounds.
  const VoiceSyllable syl = anyVoiceMode ? advanceSyllable() : lyricCur_;
  if (pp.voiceCount == 1) {
    Voice& v = voices_[0];
    const bool wasHeld = stackSize_ > 0 && !v.idle();
    stackPush(note, velocity);
    const PortaMode pm = perform_.portaMode;
    double glideFrom = -1.0;
    if (v.idle()) {
      if (pm == PortaMode::Always && lastPitch_ >= 0.0) glideFrom = lastPitch_;
    } else if (pm == PortaMode::Always || (pm == PortaMode::LegatoOnly && wasHeld)) {
      glideFrom = v.currentPitch();
    }
    if (v.idle()) {
      v.start(pp, shared_, makeStart(note, velocity, glideFrom), false);
    } else if (wasHeld && pp.patch.voice.monoMode == MonoMode::Legato) {
      v.legatoTo(pp, shared_, note, glideFrom, perform_.portaTimeMs, anyVoiceMode ? &syl : nullptr);
    } else {
      v.start(pp, shared_, makeStart(note, velocity, glideFrom), true);
    }
    lastPitch_ = note;
    return;
  }

  const double glideFrom = polyGlideFrom();
  if (grandPlays()) {
    startGrandNote(makeStart(note, velocity, glideFrom));
    lastPitch_ = note;
    return;
  }
  const int idx = pickVoice();
  Voice& v = voices_[idx];
  const NoteStart ns = makeStart(note, velocity, glideFrom);
  if (v.idle()) {
    v.start(pp, shared_, ns, false);
  } else {
    v.steal(ns);
    stats_.steals.fetch_add(1, std::memory_order_relaxed);
  }
  lastPitch_ = note;
}

void Engine::noteOff(int note) {
  {  // v0.98.6.1: a key note sent out
    const size_t w = static_cast<size_t>((note & 127) >> 6);
    const uint64_t b = uint64_t{1} << (note & 63);
    if (outHeld_[w] & b) {
      outHeld_[w] &= ~b;
      pushOut(EventType::NoteOff, note, 0.0f, shared_.now);
    }
  }
  const PreparedPatch& pp = *current_;
  if (pp.voiceCount == 1) {
    const bool wasTop = stackSize_ > 0 && stackNote_[stackSize_ - 1] == note;
    stackRemove(note);
    if (!wasTop) return;
    Voice& v = voices_[0];
    if (v.idle()) return;
    if (stackSize_ > 0) {
      const int next = stackNote_[stackSize_ - 1];
      const double glideFrom = perform_.portaMode != PortaMode::Off ? v.currentPitch() : -1.0;
      if (pp.patch.voice.monoMode == MonoMode::Legato) {
        v.legatoTo(pp, shared_, next, glideFrom, perform_.portaTimeMs);
      } else {
        v.start(pp, shared_, makeStart(next, stackVel_[stackSize_ - 1], glideFrom), true);
      }
      lastPitch_ = next;
    } else if (sustainDown_) {
      v.setKeyHeld(false);
      v.setSustained(true);
    } else {
      v.release(pp, shared_);
    }
    return;
  }
  for (Voice& v : voices_) {
    if (v.idle() || v.note() != note || !v.keyHeld()) continue;
    if (sustainDown_) {
      v.setKeyHeld(false);
      v.setSustained(true);
    } else {
      v.release(pp, shared_);
    }
  }
}

void Engine::sustain(bool down) {
  if (down == sustainDown_) return;
  sustainDown_ = down;
  if (down) return;
  for (Voice& v : voices_) {
    if (!v.idle() && v.sustained()) v.release(*current_, shared_);
  }
}

void Engine::allNotesOff() {
  outKeysOff();  // v0.98.6.1
  stackSize_ = 0;
  for (Voice& v : voices_) {
    if (!v.idle()) v.release(*current_, shared_);
  }
}

void Engine::pushOut(EventType type, int note, float velocity, int64_t at) {
  Event e;
  e.type = type;
  e.note = static_cast<uint8_t>(note & 127);
  e.value = velocity;
  e.frame = static_cast<uint32_t>(std::max<int64_t>(0, at - callStart_));
  midiOut_.push(e);  // full: lost (the sending thread is far behind)
}

void Engine::outKeysOff() {
  for (int n = 0; n < 128; ++n) {
    const uint64_t b = uint64_t{1} << (n & 63);
    if (outHeld_[static_cast<size_t>(n >> 6)] & b) pushOut(EventType::NoteOff, n, 0.0f, shared_.now);
  }
  outHeld_.fill(0);
}

void Engine::allSoundOff() {
  outKeysOff();  // v0.98.6.1
  stackSize_ = 0;
  lastPitch_ = -1.0;
  for (Voice& v : voices_) v.kill();
  for (grand::Stage& g : grand_) grand::silence(g);
}

void Engine::stackPush(int note, float velocity) {
  stackRemove(note);
  if (stackSize_ == static_cast<int>(stackNote_.size())) {
    for (int i = 1; i < stackSize_; ++i) {
      stackNote_[i - 1] = stackNote_[i];
      stackVel_[i - 1] = stackVel_[i];
    }
    --stackSize_;
  }
  stackNote_[stackSize_] = static_cast<uint8_t>(note);
  stackVel_[stackSize_] = velocity;
  ++stackSize_;
}

void Engine::stackRemove(int note) {
  int w = 0;
  for (int i = 0; i < stackSize_; ++i) {
    if (stackNote_[i] == note) continue;
    stackNote_[w] = stackNote_[i];
    stackVel_[w] = stackVel_[i];
    ++w;
  }
  stackSize_ = w;
}

// --- v0.98.8: the recording ring, the meters, the preview -------------------

void Engine::recordArm(RecSource source, RecStart start, int bars) {
  const int data = static_cast<int>(source) | (static_cast<int>(start) << 2);
  postEvent(Event::make(EventType::RingRecord, static_cast<float>(bars), 0, data));
}

void Engine::recordStopTake() { postEvent(Event::make(EventType::RingRecordStop, 0.0f)); }

void Engine::takePeaks(float& left, float& right, float& input) {
  left = peakL_.exchange(0.0f, std::memory_order_relaxed);
  right = peakR_.exchange(0.0f, std::memory_order_relaxed);
  input = peakIn_.exchange(0.0f, std::memory_order_relaxed);
}

void Engine::ringStartAt(int64_t t) {
  ringWaiting_ = false;
  ringWaitBar_ = false;
  ringWaitClock_ = false;
  ringWaitSample_ = -1;
  ringFrom_ = t;
  ringTo_ = INT64_MAX;
  if (ringStart_ == RecStart::Bar && ringBars_ > 0) {
    const double bar = 4.0 * 60.0 / std::max(20.0, shared_.tempo) * sampleRate_;
    ringTo_ = t + dueGridSample(ringBars_ * bar);
  }
}

void Engine::ringEnd() {
  ringFrom_ = -1;
  ringWaiting_ = false;
  ringWaitBar_ = false;
  ringWaitClock_ = false;
  ringWaitSample_ = -1;
  ringEnded_.store(ringArmed_.load(std::memory_order_relaxed), std::memory_order_release);
}

void Engine::ringCopy(const float* outL, const float* outR, const float* input, int n) {
  if (metersOn_.load(std::memory_order_relaxed)) {
    float l = 0.0f, r = 0.0f, in = 0.0f;
    for (int i = 0; i < n; ++i) {
      l = std::max(l, std::fabs(outL[i]));
      r = std::max(r, std::fabs(outR[i]));
      if (input) in = std::max(in, std::fabs(input[i]));
    }
    // One writer: a plain "keep the higher" (the reader swaps in 0).
    if (l > peakL_.load(std::memory_order_relaxed)) peakL_.store(l, std::memory_order_relaxed);
    if (r > peakR_.load(std::memory_order_relaxed)) peakR_.store(r, std::memory_order_relaxed);
    if (in > peakIn_.load(std::memory_order_relaxed)) peakIn_.store(in, std::memory_order_relaxed);
  }
  if (ringFrom_ < 0) return;
  const int64_t a = std::max(ringFrom_, time_), b = std::min(ringTo_, time_ + n);
  if (a < b) {
    if (!ringStarted_.load(std::memory_order_relaxed)) ringStarted_.store(true, std::memory_order_release);
    float buf[512];
    const bool stereo = ringSrc_ == RecSource::Output;
    const int ch = stereo ? 2 : 1;
    const int per = 512 / ch;
    for (int64_t t0 = a; t0 < b; t0 += per) {
      const int m = static_cast<int>(std::min<int64_t>(per, b - t0));
      const int at = static_cast<int>(t0 - time_);
      for (int i = 0; i < m; ++i) {
        if (stereo) {
          buf[2 * i] = outL[at + i];
          buf[2 * i + 1] = outR[at + i];
        } else {
          const float x = input ? input[at + i] : 0.0f;
          buf[i] = std::isfinite(x) ? x : 0.0f;
        }
      }
      ring_.write(buf, static_cast<uint32_t>(m * ch), static_cast<uint32_t>(ch));
    }
    ringCount_ += b - a;
    ringFrames_.store(ringCount_, std::memory_order_release);
  }
  if (ringTo_ <= time_ + n) ringEnd();
}

void Engine::mixPreview(float* l, float* r, int n) {
  PreviewClip c;
  while (previewIn_.pop(c)) {
    if (preview_.id) previewDone_.store(preview_.id, std::memory_order_release);
    preview_ = c.frames > 0 && c.left ? c : PreviewClip{};
    previewPosF_ = 0.0;
    if (!preview_.left && c.id) previewDone_.store(c.id, std::memory_order_release);
    previewId_.store(preview_.id, std::memory_order_release);
  }
  if (!preview_.left) return;
  const int64_t last = preview_.frames - 1;
  for (int i = 0; i < n; ++i) {
    const int64_t k = static_cast<int64_t>(previewPosF_);
    if (k >= last) {
      previewDone_.store(preview_.id, std::memory_order_release);
      preview_ = PreviewClip{};
      previewId_.store(0, std::memory_order_release);
      return;
    }
    const float f = static_cast<float>(previewPosF_ - static_cast<double>(k));
    const float* pl = preview_.left;
    const float* pr = preview_.right ? preview_.right : pl;
    l[i] += (pl[k] + (pl[k + 1] - pl[k]) * f) * previewGain_;
    r[i] += (pr[k] + (pr[k + 1] - pr[k]) * f) * previewGain_;
    previewPosF_ += preview_.step;
  }
  previewPos_.store(static_cast<int64_t>(previewPosF_), std::memory_order_relaxed);
}

}  // namespace og
