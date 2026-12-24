#include "perform/arp.h"

#include <algorithm>
#include <cmath>

namespace og {
namespace {

// First integer sample at or after a fractional time.
inline int64_t due(double t) { return static_cast<int64_t>(std::ceil(t - 1e-9)); }

}  // namespace

void Arp::prepare(double sampleRate) {
  sampleRate_ = sampleRate > 1000.0 ? sampleRate : 48000.0;
  heldN_ = latchedN_ = chordN_ = gateN_ = 0;
  hold_ = false;
  allReleased_ = true;
  running_ = false;
  pos_ = 0;
  stepCount_ = 0;
  reverseLeft_ = 0;
  ratchetNext_ = ratchetCount_ = 0;
  tiedNote_ = -1;
}

void Arp::setGlitch(ArpGlitch type, int amount, float probability) {
  glitchType_ = type;
  glitchAmount_ = std::clamp(amount, 0, 100);
  glitchProb_ = std::clamp(probability, 0.0f, 1.0f);
}

void Arp::setSettings(const ArpSettings& in, int64_t now) {
  ArpSettings s = in;
  sanitize(s);
  const ArpSettings old = set_;
  set_ = s;
  if (s.on != old.on) {
    clearAll(now);
    return;
  }
  if (s.latch != old.latch) {
    latchedN_ = 0;
    if (s.latch) {
      // The keys held right now become the latched chord.
      for (int i = 0; i < heldN_; ++i) {
        if (!held_[static_cast<size_t>(i)].marked) latched_[static_cast<size_t>(latchedN_++)] = held_[static_cast<size_t>(i)];
      }
    }
    allReleased_ = heldN_ == 0;
  }
  rebuild(now);  // pattern change: re-sort only (the position is kept)
}

void Arp::setPattern(const StepPattern& p) {
  pat_ = p;
  sanitize(pat_);
}

void Arp::clearAll(int64_t now) {
  (void)now;
  while (gateN_ > 0) stopNote(gateN_ - 1);
  heldN_ = latchedN_ = chordN_ = 0;
  hold_ = false;
  allReleased_ = true;
  running_ = false;
  reverseLeft_ = 0;
  ratchetNext_ = ratchetCount_ = 0;
  tiedNote_ = -1;
}

void Arp::panic(int64_t now) { clearAll(now); }

void Arp::restart(int64_t now) {
  pos_ = 0;
  stepCount_ = 0;
  reverseLeft_ = 0;
  ratchetNext_ = ratchetCount_ = 0;
  tiedNote_ = -1;
  if (running_) nextStep_ = static_cast<double>(now);
}

void Arp::keyOn(int note, float velocity, int64_t now) {
  if (note < 0 || note > 127) return;
  const float vel = std::clamp(velocity, 0.0f, 1.0f);
  bool found = false;
  for (int i = 0; i < heldN_; ++i) {
    Key& k = held_[static_cast<size_t>(i)];
    if (k.note != note) continue;
    k.vel = vel;
    k.marked = false;
    found = true;
  }
  if (!found) {
    if (heldN_ >= kArpMaxChord) return;  // the 13th key is ignored
    held_[static_cast<size_t>(heldN_++)] = Key{static_cast<uint8_t>(note), vel, false};
  }
  if (set_.latch) {
    int at = -1;
    for (int i = 0; i < latchedN_; ++i) {
      if (latched_[static_cast<size_t>(i)].note == note) at = i;
    }
    if (set_.latchMode == LatchMode::Add) {
      if (at >= 0) {  // pressing a latched key removes it
        for (int i = at + 1; i < latchedN_; ++i) latched_[static_cast<size_t>(i - 1)] = latched_[static_cast<size_t>(i)];
        --latchedN_;
      } else if (latchedN_ < kArpMaxChord) {
        latched_[static_cast<size_t>(latchedN_++)] = Key{static_cast<uint8_t>(note), vel, false};
      }
    } else {
      if (allReleased_) {
        latchedN_ = 0;
        at = -1;
      }
      if (at >= 0) {
        latched_[static_cast<size_t>(at)].vel = vel;
      } else if (latchedN_ < kArpMaxChord) {
        latched_[static_cast<size_t>(latchedN_++)] = Key{static_cast<uint8_t>(note), vel, false};
      }
    }
  }
  allReleased_ = false;
  rebuild(now);
}

void Arp::keyOff(int note, int64_t now) {
  int at = -1;
  for (int i = 0; i < heldN_; ++i) {
    if (held_[static_cast<size_t>(i)].note == note && !held_[static_cast<size_t>(i)].marked) at = i;
  }
  if (at < 0) return;
  if (hold_) {
    held_[static_cast<size_t>(at)].marked = true;
  } else {
    for (int i = at + 1; i < heldN_; ++i) held_[static_cast<size_t>(i - 1)] = held_[static_cast<size_t>(i)];
    --heldN_;
  }
  if (heldN_ == 0) allReleased_ = true;
  rebuild(now);
}

void Arp::setHold(bool on, int64_t now) {
  if (on == hold_) return;
  hold_ = on;
  if (on) return;
  int w = 0;
  for (int i = 0; i < heldN_; ++i) {
    if (!held_[static_cast<size_t>(i)].marked) held_[static_cast<size_t>(w++)] = held_[static_cast<size_t>(i)];
  }
  heldN_ = w;
  if (heldN_ == 0) allReleased_ = true;
  rebuild(now);
}

void Arp::rebuild(int64_t now) {
  const std::array<Key, kArpMaxChord>& src = set_.latch ? latched_ : held_;
  const int n = set_.latch ? latchedN_ : heldN_;
  chordN_ = n;
  for (int i = 0; i < n; ++i) {
    chord_[static_cast<size_t>(i)] = src[static_cast<size_t>(i)].note;
    chordVel_[static_cast<size_t>(i)] = src[static_cast<size_t>(i)].vel;
  }
  if (set_.pattern != ArpPattern::Order) {
    // Low to high (insertion sort keeps equal keys stable; at most 12).
    for (int i = 1; i < n; ++i) {
      const int nt = chord_[static_cast<size_t>(i)];
      const float vl = chordVel_[static_cast<size_t>(i)];
      int j = i - 1;
      while (j >= 0 && chord_[static_cast<size_t>(j)] > nt) {
        chord_[static_cast<size_t>(j + 1)] = chord_[static_cast<size_t>(j)];
        chordVel_[static_cast<size_t>(j + 1)] = chordVel_[static_cast<size_t>(j)];
        --j;
      }
      chord_[static_cast<size_t>(j + 1)] = nt;
      chordVel_[static_cast<size_t>(j + 1)] = vl;
    }
  }
  if (!set_.on) return;
  if (n > 0 && !running_) {
    // Start: first step at once, from the first position.
    running_ = true;
    pos_ = 0;
    stepCount_ = 0;
    reverseLeft_ = 0;
    nextStep_ = static_cast<double>(now);
  } else if (n == 0 && running_) {
    running_ = false;  // gate notes end as scheduled
    reverseLeft_ = 0;
    ratchetNext_ = ratchetCount_ = 0;
  }
}

int Arp::cycleLength() const {
  if (set_.pattern == ArpPattern::Step) return pat_.length;
  const int span = chordN_ * set_.octave;
  return (set_.pattern == ArpPattern::UpDown && span > 2) ? 2 * span - 2 : span;
}

int Arp::reverseLength() const {
  return 2 + static_cast<int>(std::lround(glitchAmount_ * 6.0 / 100.0));
}

int64_t Arp::nextEventTime() const {
  int64_t t = kNever;
  for (int i = 0; i < gateN_; ++i) t = std::min(t, due(gates_[static_cast<size_t>(i)].off));
  if (ratchetNext_ < ratchetCount_) t = std::min(t, due(ratchetStart_ + ratchetSub_ * ratchetNext_));
  if (running_) t = std::min(t, due(nextStep_));
  return t;
}

void Arp::advanceTo(int64_t t) {
  // Actions in time order; on ties: gate ends, then ratchet hits, then the
  // step (MORPHASE arpUpdate order).
  for (int guard = 0; guard < 4096; ++guard) {
    int64_t best = kNever;
    int kind = -1, index = -1;
    for (int i = 0; i < gateN_; ++i) {
      const int64_t d = due(gates_[static_cast<size_t>(i)].off);
      if (d < best) {
        best = d;
        kind = 0;
        index = i;
      }
    }
    if (ratchetNext_ < ratchetCount_) {
      const int64_t d = due(ratchetStart_ + ratchetSub_ * ratchetNext_);
      if (d < best) {
        best = d;
        kind = 1;
      }
    }
    if (running_) {
      const int64_t d = due(nextStep_);
      if (d < best) {
        best = d;
        kind = 2;
      }
    }
    if (kind < 0 || best > t) return;
    if (kind == 0) {
      stopNote(index);
    } else if (kind == 1) {
      const double start = ratchetStart_ + ratchetSub_ * ratchetNext_;
      ++ratchetNext_;
      play(ratchetNote_, ratchetVel_, start, ratchetGate_);
    } else {
      const double s = nextStep_;
      doStep(s);
    }
  }
}

void Arp::stopNote(int index) {
  const int note = gates_[static_cast<size_t>(index)].note;
  for (int i = index + 1; i < gateN_; ++i) gates_[static_cast<size_t>(i - 1)] = gates_[static_cast<size_t>(i)];
  --gateN_;
  if (note == tiedNote_) tiedNote_ = -1;
  if (sink_) sink_->arpNoteOff(note);
}

void Arp::play(int note, float vel, double start, double gateLen) {
  // Same pitch still sounding: cancel its note-off and retrigger (one
  // note-off at the end).
  for (int i = 0; i < gateN_; ++i) {
    if (gates_[static_cast<size_t>(i)].note != note) continue;
    for (int j = i + 1; j < gateN_; ++j) gates_[static_cast<size_t>(j - 1)] = gates_[static_cast<size_t>(j)];
    --gateN_;
    break;
  }
  if (gateN_ >= kMaxGateNotes) {
    int first = 0;
    for (int i = 1; i < gateN_; ++i) {
      if (gates_[static_cast<size_t>(i)].off < gates_[static_cast<size_t>(first)].off) first = i;
    }
    stopNote(first);
  }
  if (sink_) sink_->arpNoteOn(note, vel);
  gates_[static_cast<size_t>(gateN_++)] = GateNote{note, start + std::max(1.0, gateLen)};
}

void Arp::doStep(double t) {
  // Remaining ratchet hits of the previous step are dropped.
  ratchetNext_ = ratchetCount_ = 0;
  const double base = 60.0 / tempo_ * arpRateBeats(set_.rate) * sampleRate_;
  const double off = base * (set_.swing - 50) / 50.0 / 3.0;
  const double stepLen = std::max(1.0, (stepCount_ % 2u == 0u) ? base + off : base - off);

  // ARP glitch: one decision per step (rest steps included).
  ArpGlitch g = ArpGlitch::Off;
  if (glitchType_ != ArpGlitch::Off && glitchProb_ > 0.0f && rand01(rng_) < glitchProb_) {
    g = glitchType_;
    if (g == ArpGlitch::Random) g = static_cast<ArpGlitch>(1 + xorshift32(rng_) % 4u);
  }

  const int cycle = cycleLength();
  if (cycle <= 0 || chordN_ <= 0) {
    nextStep_ = t + stepLen;
    ++stepCount_;
    return;
  }
  if (pos_ >= cycle || pos_ < 0) pos_ = 0;

  int note = -1;
  float vel = 0.0f;
  int gatePct = set_.gate;
  bool stepTie = false;
  if (set_.pattern == ArpPattern::Step) {
    const ArpStep& st = pat_.steps[static_cast<size_t>(pos_)];
    gatePct = st.gate;
    vel = static_cast<float>(st.vel) / 127.0f;
    stepTie = st.tie;
    // v0.99.28: per-step trigger probability (100 % = always play, no RNG call).
    const bool probPass = (st.prob >= 100) || (st.prob > 0 && rand01(rng_) * 100.0f < static_cast<float>(st.prob));
    if (st.note > 0 && probPass) {
      const int idx = st.note - 1;
      if (idx < chordN_) {
        note = chord_[static_cast<size_t>(idx)];
      } else if (pat_.wrap == ChordWrap::Wrap) {
        note = chord_[static_cast<size_t>(idx % chordN_)];
      } else if (pat_.wrap == ChordWrap::Octave) {
        note = chord_[static_cast<size_t>(idx % chordN_)] + 12 * (idx / chordN_);
        if (note > 127) note = -1;
      }
      if (note >= 0) {
        note += 12 * st.oct;
        if (note < 0 || note > 127) note = -1;
      }
    }
  } else {
    tiedNote_ = -1;
    const int span = chordN_ * set_.octave;
    int idx = pos_;
    switch (set_.pattern) {
      case ArpPattern::Down: idx = span - 1 - pos_; break;
      case ArpPattern::UpDown: idx = pos_ < span ? pos_ : 2 * span - 2 - pos_; break;
      case ArpPattern::Random: idx = static_cast<int>(xorshift32(rng_) % static_cast<uint32_t>(span)); break;
      default: break;  // Up, Order
    }
    idx = std::clamp(idx, 0, span - 1);
    note = chord_[static_cast<size_t>(idx % chordN_)] + 12 * (idx / chordN_);
    vel = chordVel_[static_cast<size_t>(idx % chordN_)];
    if (note > 127) note = -1;
  }
  if (note >= 0) {
    note += outTranspose_;  // OctTrn = Output (0 otherwise)
    if (note < 0 || note > 127) note = -1;
  }

  if (g == ArpGlitch::Reverse) reverseLeft_ = reverseLength();  // extend, never turn back

  // v0.99.28: handle an active tied note carried from the previous STEP.
  int prevTiedIdx = -1;
  if (set_.pattern == ArpPattern::Step && tiedNote_ >= 0) {
    for (int i = 0; i < gateN_; ++i) {
      if (gates_[static_cast<size_t>(i)].note == tiedNote_) {
        prevTiedIdx = i;
        break;
      }
    }
    if (prevTiedIdx < 0) tiedNote_ = -1;
  }

  if (prevTiedIdx >= 0 && g != ArpGlitch::Rest) {
    if (note < 0 || note == tiedNote_) {
      // Rest or same pitch: sustain seamlessly without retriggering.
      if (stepTie) {
        gates_[static_cast<size_t>(prevTiedIdx)].off = t + stepLen + 2.0;
      } else {
        const double extGate = stepLen * std::clamp(gatePct, 10, 100) / 100.0;
        gates_[static_cast<size_t>(prevTiedIdx)].off = t + std::max(1.0, extGate);
        tiedNote_ = -1;
      }
      if (reverseLeft_ > 0) {
        pos_ = pos_ > 0 ? pos_ - 1 : cycle - 1;
        --reverseLeft_;
      } else {
        ++pos_;
      }
      ++stepCount_;
      nextStep_ = t + stepLen;
      return;
    }
    // Different pitch: trigger new note first for smooth mono legato/portamento, then release tied note.
    const int oldTiedNote = tiedNote_;
    tiedNote_ = -1;
    const double gateLen = stepTie ? (stepLen + 2.0) : (stepLen * gatePct / 100.0);
    play(note, vel, t, gateLen);
    if (stepTie) tiedNote_ = note;
    for (int i = 0; i < gateN_; ++i) {
      if (gates_[static_cast<size_t>(i)].note == oldTiedNote) {
        stopNote(i);
        break;
      }
    }
    if (reverseLeft_ > 0) {
      pos_ = pos_ > 0 ? pos_ - 1 : cycle - 1;
      --reverseLeft_;
    } else {
      ++pos_;
    }
    ++stepCount_;
    nextStep_ = t + stepLen;
    return;
  }

  if (prevTiedIdx >= 0 && g == ArpGlitch::Rest) {
    stopNote(prevTiedIdx);
  }

  if (note >= 0 && g != ArpGlitch::Rest) {
    if (g == ArpGlitch::Octave) {
      const int dir = rand01(rng_) < 0.5f ? 12 : -12;
      if (note + dir >= 0 && note + dir <= 127) {
        note += dir;
      } else if (note - dir >= 0 && note - dir <= 127) {
        note -= dir;
      }
    }
    const double gateLen = (set_.pattern == ArpPattern::Step && stepTie) ? (stepLen + 2.0) : (stepLen * gatePct / 100.0);
    int count = 0;
    if (g == ArpGlitch::Ratchet) {
      count = 2 + static_cast<int>(std::lround(glitchAmount_ / 50.0));
      while (count >= 2 && stepLen / count < 0.015 * sampleRate_) --count;
    }
    if (count >= 2) {
      const double sub = stepLen / count;
      const double subGate = std::max(0.001 * sampleRate_, sub * gatePct / 100.0);
      ratchetStart_ = t;
      ratchetSub_ = sub;
      ratchetGate_ = subGate;
      ratchetNote_ = note;
      ratchetVel_ = vel;
      ratchetCount_ = count;
      ratchetNext_ = 1;
      play(note, vel, t, subGate);
    } else {
      play(note, vel, t, gateLen);
      if (set_.pattern == ArpPattern::Step && stepTie) tiedNote_ = note;
    }
  }

  // Next position (backwards while a Reverse glitch lasts).
  if (reverseLeft_ > 0) {
    pos_ = pos_ > 0 ? pos_ - 1 : cycle - 1;
    --reverseLeft_;
  } else {
    ++pos_;
  }
  ++stepCount_;
  nextStep_ = t + stepLen;
}

}  // namespace og
