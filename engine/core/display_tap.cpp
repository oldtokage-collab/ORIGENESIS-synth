#include "core/display_tap.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace og {

namespace {
constexpr int kMaxSubBlock = 8192;  // Engine::prepare clamps the block size to this
}

void DisplayTap::prepare() {
  left_.assign(kMaxCapture, 0.0f);
  right_.assign(kMaxCapture, 0.0f);
  hist_.assign(kHistory, 0.0f);
  histEnd_.store(0, std::memory_order_relaxed);
  for (int c = 0; c < kChannels; ++c) {
    chan_[static_cast<size_t>(c)].assign(kMaxCapture, 0.0f);
    chanTmp_[static_cast<size_t>(c)].assign(kMaxSubBlock, 0.0f);
  }
  active_ = armed_ = false;
  full_.store(false, std::memory_order_relaxed);
  want_.store(0, std::memory_order_relaxed);
}

void DisplayTap::request(int frames, bool trigger) {
  if (full_.load(std::memory_order_acquire)) return;
  wantTrigger_.store(trigger, std::memory_order_relaxed);
  want_.store(std::clamp(frames, 16, kMaxCapture), std::memory_order_release);
}

void DisplayTap::maxInto(std::atomic<float>& a, float v) {
  float cur = a.load(std::memory_order_relaxed);
  while (v > cur && !a.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {
  }
}

void DisplayTap::channelPeak(int c, float peak) { maxInto(chanPeak_[static_cast<size_t>(c)], peak); }

void DisplayTap::beginBlock(int frames) {
  chanTmpN_ = 0;
  // Peaks only while the UI reads them (half a second at 48 kHz after the
  // last read): a screen without meters costs nothing.
  const uint32_t reads = uiReads_.load(std::memory_order_relaxed);
  if (reads != seenReads_) {
    seenReads_ = reads;
    idleFrames_ = 0;
  } else if (idleFrames_ < (1 << 30)) {
    idleFrames_ += frames;
  }
  metering_ = idleFrames_ < 24000;
  if (active_ || left_.empty() || full_.load(std::memory_order_acquire)) return;
  const int w = want_.load(std::memory_order_acquire);
  if (w <= 0) return;
  active_ = true;
  armed_ = wantTrigger_.load(std::memory_order_relaxed);
  waited_ = 0;
  pos_ = 0;
  capFrames_ = w;
}

void DisplayTap::writeChannel(int c, const float* mono, int offset, int n) {
  if (!active_ || offset < 0 || offset + n > kMaxSubBlock) return;
  std::memcpy(chanTmp_[static_cast<size_t>(c)].data() + offset, mono, sizeof(float) * static_cast<size_t>(n));
}

void DisplayTap::writeOutput(const float* l, const float* r, int n) {
  if (metering_) {
    float pl = 0.0f, pr = 0.0f;
    for (int i = 0; i < n; ++i) {
      pl = std::max(pl, std::fabs(l[i]));
      pr = std::max(pr, std::fabs(r[i]));
    }
    maxInto(outPeak_, std::max(pl, pr));
    maxInto(perf_.peakL, pl);  // v0.94: the Limiter page's meters
    maxInto(perf_.peakR, pr);
    // v0.98.3.1: the history ring (the UI reads frames behind the end only).
    if (!hist_.empty()) {
      uint64_t end = histEnd_.load(std::memory_order_relaxed);
      for (int i = 0; i < n; ++i, ++end) hist_[static_cast<size_t>(end % kHistory)] = 0.5f * (l[i] + r[i]);
      histEnd_.store(end, std::memory_order_release);
    }
  }
  if (!active_) return;
  for (int i = 0; i < n && i < kMaxSubBlock; ++i) {
    const float mix = 0.5f * (l[i] + r[i]);
    if (armed_) {
      if (prev_ <= 0.0f && mix > 0.0f) {
        armed_ = false;
      } else if (++waited_ >= capFrames_) {
        armed_ = false;  // no trigger: take it as it is
      }
      prev_ = mix;
      if (armed_) continue;
    }
    prev_ = mix;
    left_[static_cast<size_t>(pos_)] = l[i];
    right_[static_cast<size_t>(pos_)] = r[i];
    for (int c = 0; c < kChannels; ++c)
      chan_[static_cast<size_t>(c)][static_cast<size_t>(pos_)] = chanTmp_[static_cast<size_t>(c)][static_cast<size_t>(i)];
    if (++pos_ >= capFrames_) {
      active_ = false;
      want_.store(0, std::memory_order_relaxed);
      full_.store(true, std::memory_order_release);
      return;
    }
  }
}

bool DisplayTap::history(float* out, int n, uint64_t end) const {
  if (hist_.empty() || n <= 0 || n > kHistoryMax || end < static_cast<uint64_t>(n)) return false;
  const uint64_t start = end - static_cast<uint64_t>(n);
  if (histEnd_.load(std::memory_order_acquire) - start > static_cast<uint64_t>(kHistory)) return false;
  for (int i = 0; i < n; ++i) out[i] = hist_[static_cast<size_t>((start + static_cast<uint64_t>(i)) % kHistory)];
  // Overwritten while copying (the audio thread ran a long way ahead)?
  return histEnd_.load(std::memory_order_acquire) - start <= static_cast<uint64_t>(kHistory);
}

void DisplayTap::setState(int step, const std::array<uint32_t, 4>& notes) {
  step_.store(step, std::memory_order_relaxed);
  for (size_t i = 0; i < 4; ++i) notes_[i].store(notes[i], std::memory_order_relaxed);
}


bool DisplayTap::modeDisplay(int c, ModeDisplay& out) const {
  const ChannelShown& s = shown_[static_cast<size_t>(c)];
  if (!s.valid.load(std::memory_order_acquire)) return false;
  out.pos = s.pos.load(std::memory_order_relaxed);
  out.value = s.value.load(std::memory_order_relaxed);
  out.value2 = s.value2.load(std::memory_order_relaxed);
  out.grains = std::min(s.grains.load(std::memory_order_relaxed), ModeDisplay::kMaxGrains);
  out.heads = std::min(s.heads.load(std::memory_order_relaxed), ModeDisplay::kMaxHeads);
  for (int i = 0; i < out.heads; ++i) {
    out.headPos[static_cast<size_t>(i)] = s.headPos[static_cast<size_t>(i)].load(std::memory_order_relaxed);
    out.headNote[static_cast<size_t>(i)] = static_cast<uint8_t>(s.headNote[static_cast<size_t>(i)].load(std::memory_order_relaxed));
    out.headLevel[static_cast<size_t>(i)] = s.headLevel[static_cast<size_t>(i)].load(std::memory_order_relaxed);
    out.headAge[static_cast<size_t>(i)] = s.headAge[static_cast<size_t>(i)].load(std::memory_order_relaxed);
    out.headVel[static_cast<size_t>(i)] = s.headVel[static_cast<size_t>(i)].load(std::memory_order_relaxed);
    out.headHeld[static_cast<size_t>(i)] = s.headHeld[static_cast<size_t>(i)].load(std::memory_order_relaxed);
  }
  for (int i = 0; i < out.grains; ++i) {
    out.grainPos[static_cast<size_t>(i)] = s.grainPos[static_cast<size_t>(i)].load(std::memory_order_relaxed);
    out.grainLen[static_cast<size_t>(i)] = s.grainLen[static_cast<size_t>(i)].load(std::memory_order_relaxed);
  }
  out.bands = std::min(s.bands.load(std::memory_order_relaxed), ModeDisplay::kMaxBands);  // v0.96.4
  for (int i = 0; i < out.bands; ++i) {
    out.bandIn[static_cast<size_t>(i)] = s.bandIn[static_cast<size_t>(i)].load(std::memory_order_relaxed);
    out.bandOut[static_cast<size_t>(i)] = s.bandOut[static_cast<size_t>(i)].load(std::memory_order_relaxed);
  }
  out.gateOpen = s.gateOpen.load(std::memory_order_relaxed);
  out.frozen = s.frozen.load(std::memory_order_relaxed);
  return true;
}

void DisplayTap::setModeDisplay(int c, const ModeDisplay* d) {
  ChannelShown& s = shown_[static_cast<size_t>(c)];
  if (!d) {
    s.valid.store(false, std::memory_order_release);
    return;
  }
  s.pos.store(d->pos, std::memory_order_relaxed);
  s.value.store(d->value, std::memory_order_relaxed);
  s.value2.store(d->value2, std::memory_order_relaxed);
  for (int i = 0; i < d->grains; ++i) {
    s.grainPos[static_cast<size_t>(i)].store(d->grainPos[static_cast<size_t>(i)], std::memory_order_relaxed);
    s.grainLen[static_cast<size_t>(i)].store(d->grainLen[static_cast<size_t>(i)], std::memory_order_relaxed);
  }
  for (int i = 0; i < d->heads; ++i) {
    s.headPos[static_cast<size_t>(i)].store(d->headPos[static_cast<size_t>(i)], std::memory_order_relaxed);
    s.headNote[static_cast<size_t>(i)].store(d->headNote[static_cast<size_t>(i)], std::memory_order_relaxed);
    s.headLevel[static_cast<size_t>(i)].store(d->headLevel[static_cast<size_t>(i)], std::memory_order_relaxed);
    s.headAge[static_cast<size_t>(i)].store(d->headAge[static_cast<size_t>(i)], std::memory_order_relaxed);
    s.headVel[static_cast<size_t>(i)].store(d->headVel[static_cast<size_t>(i)], std::memory_order_relaxed);
    s.headHeld[static_cast<size_t>(i)].store(d->headHeld[static_cast<size_t>(i)], std::memory_order_relaxed);
  }
  for (int i = 0; i < d->bands; ++i) {  // v0.96.4
    s.bandIn[static_cast<size_t>(i)].store(d->bandIn[static_cast<size_t>(i)], std::memory_order_relaxed);
    s.bandOut[static_cast<size_t>(i)].store(d->bandOut[static_cast<size_t>(i)], std::memory_order_relaxed);
  }
  s.bands.store(d->bands, std::memory_order_relaxed);
  s.gateOpen.store(d->gateOpen, std::memory_order_relaxed);
  s.frozen.store(d->frozen, std::memory_order_relaxed);
  s.heads.store(d->heads, std::memory_order_relaxed);
  s.grains.store(d->grains, std::memory_order_relaxed);
  s.valid.store(true, std::memory_order_release);
}

bool DisplayTap::channelView(int c, ChannelView& out) const {
  const ChannelShown& s = shown_[static_cast<size_t>(c)];
  if (!s.viewValid.load(std::memory_order_acquire)) return false;
  out.note = s.note.load(std::memory_order_relaxed);
  out.envSegment = s.envSegment.load(std::memory_order_relaxed);
  out.envFraction = s.envFraction.load(std::memory_order_relaxed);
  out.envLevel = s.envLevel.load(std::memory_order_relaxed);
  out.envSustain = s.envSustain.load(std::memory_order_relaxed);
  for (size_t k = 0; k < out.slot.size(); ++k) {
    for (size_t i = 0; i < out.slot[k].size(); ++i) out.slot[k][i] = s.slot[k][i].load(std::memory_order_relaxed);
    out.slotPos[k] = s.slotPos[k].load(std::memory_order_relaxed);
  }
  return true;
}

void DisplayTap::setChannelView(int c, const ChannelView* v) {
  ChannelShown& s = shown_[static_cast<size_t>(c)];
  if (!v) {
    s.viewValid.store(false, std::memory_order_release);
    return;
  }
  s.note.store(v->note, std::memory_order_relaxed);
  s.envSegment.store(v->envSegment, std::memory_order_relaxed);
  s.envFraction.store(v->envFraction, std::memory_order_relaxed);
  s.envLevel.store(v->envLevel, std::memory_order_relaxed);
  s.envSustain.store(v->envSustain, std::memory_order_relaxed);
  for (size_t k = 0; k < v->slot.size(); ++k) {
    for (size_t i = 0; i < v->slot[k].size(); ++i) s.slot[k][i].store(v->slot[k][i], std::memory_order_relaxed);
    s.slotPos[k].store(v->slotPos[k], std::memory_order_relaxed);
  }
  s.viewValid.store(true, std::memory_order_release);
}


bool DisplayTap::modView(ModView& out) const {
  if (!mod_.valid.load(std::memory_order_acquire)) return false;
  out.voice = mod_.voice.load(std::memory_order_relaxed);
  for (size_t i = 0; i < out.envSegment.size(); ++i) {
    out.envSegment[i] = static_cast<int8_t>(mod_.envSegment[i].load(std::memory_order_relaxed));
    out.envFraction[i] = mod_.envFraction[i].load(std::memory_order_relaxed);
    out.envValue[i] = mod_.envValue[i].load(std::memory_order_relaxed);
    out.envSustain[i] = mod_.envSustain[i].load(std::memory_order_relaxed);
  }
  for (size_t i = 0; i < out.lfoPhase.size(); ++i) {
    out.lfoPhase[i] = mod_.lfoPhase[i].load(std::memory_order_relaxed);
    out.lfoValue[i] = mod_.lfoValue[i].load(std::memory_order_relaxed);
  }
  for (size_t i = 0; i < out.slotSource.size(); ++i) out.slotSource[i] = mod_.slotSource[i].load(std::memory_order_relaxed);
  return true;
}

void DisplayTap::setModView(const ModView& v) {
  mod_.voice.store(v.voice, std::memory_order_relaxed);
  for (size_t i = 0; i < v.envSegment.size(); ++i) {
    mod_.envSegment[i].store(v.envSegment[i], std::memory_order_relaxed);
    mod_.envFraction[i].store(v.envFraction[i], std::memory_order_relaxed);
    mod_.envValue[i].store(v.envValue[i], std::memory_order_relaxed);
    mod_.envSustain[i].store(v.envSustain[i], std::memory_order_relaxed);
  }
  for (size_t i = 0; i < v.lfoPhase.size(); ++i) {
    mod_.lfoPhase[i].store(v.lfoPhase[i], std::memory_order_relaxed);
    mod_.lfoValue[i].store(v.lfoValue[i], std::memory_order_relaxed);
  }
  for (size_t i = 0; i < v.slotSource.size(); ++i) mod_.slotSource[i].store(v.slotSource[i], std::memory_order_relaxed);
  mod_.valid.store(true, std::memory_order_release);
}


void DisplayTap::perfView(PerfView& out) {
  out.arpCount = perf_.arpCount.load(std::memory_order_acquire);
  for (size_t i = 0; i < out.arpNote.size(); ++i) out.arpNote[i] = static_cast<uint8_t>(perf_.arpNote[i].load(std::memory_order_relaxed));
  out.glitchCount = perf_.glitchCount.load(std::memory_order_relaxed);
  out.glitchKind = perf_.glitchKind.load(std::memory_order_relaxed);
  out.glitchProgress = perf_.glitchProgress.load(std::memory_order_relaxed);
  out.chaosCount = std::min(4, perf_.chaosCount.load(std::memory_order_relaxed));
  for (size_t i = 0; i < 4; ++i) {
    out.chaosChannel[i] = static_cast<int8_t>(perf_.chaosChannel[i].load(std::memory_order_relaxed));
    out.chaosSlot[i] = static_cast<int8_t>(perf_.chaosSlot[i].load(std::memory_order_relaxed));
    out.chaosParam[i] = static_cast<int16_t>(perf_.chaosParam[i].load(std::memory_order_relaxed));
  }
  out.limiterGain = perf_.limiterGain.exchange(1.0f, std::memory_order_relaxed);
  out.peakL = perf_.peakL.exchange(0.0f, std::memory_order_relaxed);
  out.peakR = perf_.peakR.exchange(0.0f, std::memory_order_relaxed);
  uiReads_.fetch_add(1, std::memory_order_relaxed);  // keeps the measuring on
}

void DisplayTap::pushArpNote(int note) {
  const uint32_t n = perf_.arpCount.load(std::memory_order_relaxed);
  perf_.arpNote[n % PerfView::kArpNotes].store(note & 127, std::memory_order_relaxed);
  perf_.arpCount.store(n + 1, std::memory_order_release);
}

void DisplayTap::setGlitchState(uint32_t count, int kind, float progress, int chaosCount, const int8_t* ch, const int8_t* slot,
                                const int16_t* param) {
  perf_.glitchCount.store(count, std::memory_order_relaxed);
  perf_.glitchKind.store(kind, std::memory_order_relaxed);
  perf_.glitchProgress.store(progress, std::memory_order_relaxed);
  const int n = std::min(4, chaosCount);
  for (int i = 0; i < n; ++i) {
    perf_.chaosChannel[static_cast<size_t>(i)].store(ch[i], std::memory_order_relaxed);
    perf_.chaosSlot[static_cast<size_t>(i)].store(slot[i], std::memory_order_relaxed);
    perf_.chaosParam[static_cast<size_t>(i)].store(param[i], std::memory_order_relaxed);
  }
  perf_.chaosCount.store(n, std::memory_order_relaxed);
}

void DisplayTap::limiterGain(float g) {
  float cur = perf_.limiterGain.load(std::memory_order_relaxed);
  while (g < cur && !perf_.limiterGain.compare_exchange_weak(cur, g, std::memory_order_relaxed)) {
  }
}

}  // namespace og
