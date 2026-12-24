#include "perform/perform_types.h"

#include <algorithm>
#include <cmath>

namespace og {

double arpRateBeats(ArpRate r) {
  static const double k[kArpRateCount] = {1.0, 1.0 / 2.0, 1.0 / 3.0, 1.0 / 4.0, 1.0 / 6.0, 1.0 / 8.0};
  const int i = static_cast<int>(r);
  return isValidArpRate(i) ? k[i] : 0.25;
}

double glitchRateBeats(GlitchRate r) {
  static const double k[kGlitchRateCount] = {1.0 / 2.0, 1.0 / 3.0, 1.0 / 4.0, 1.0 / 6.0, 1.0 / 8.0, 1.0 / 12.0};
  const int i = static_cast<int>(r);
  return isValidGlitchRate(i) ? k[i] : 0.25;
}

double glitchLengthBeats(GlitchLength l) {
  static const double k[kGlitchLengthCount] = {1.0 / 8.0, 1.0 / 4.0, 1.0 / 2.0};
  const int i = static_cast<int>(l);
  return isValidGlitchLength(i) ? k[i] : 0.25;
}

namespace {
int iv(float v) { return static_cast<int>(std::lround(v)); }
}  // namespace

void applyArpParam(ArpSettings& s, StepPattern& p, ArpParamId id, float v) {
  switch (id) {
    case ArpParamId::On: s.on = v >= 0.5f; break;
    case ArpParamId::Pattern: if (isValidArpPattern(iv(v))) s.pattern = static_cast<ArpPattern>(iv(v)); break;
    case ArpParamId::Latch: s.latch = v >= 0.5f; break;
    case ArpParamId::LatchMode: if (isValidLatchMode(iv(v))) s.latchMode = static_cast<LatchMode>(iv(v)); break;
    case ArpParamId::Rate: if (isValidArpRate(iv(v))) s.rate = static_cast<ArpRate>(iv(v)); break;
    case ArpParamId::Swing: s.swing = iv(v); break;
    case ArpParamId::Gate: s.gate = iv(v); break;
    case ArpParamId::Octave: s.octave = iv(v); break;
    case ArpParamId::ClockSync: s.clockSync = v >= 0.5f; break;
    case ArpParamId::OctTrnP: if (isValidOctTrn(iv(v))) s.octTrn = static_cast<OctTrn>(iv(v)); break;
    case ArpParamId::MidiOut: s.midiOut = v >= 0.5f; break;
    case ArpParamId::StepLength: p.length = iv(v); break;
    case ArpParamId::StepWrap: if (isValidChordWrap(iv(v))) p.wrap = static_cast<ChordWrap>(iv(v)); break;
  }
  sanitize(s);
  sanitize(p);
}

void applyArpStep(StepPattern& p, int step, ArpStepField field, float v) {
  if (step < 0 || step >= kStepCount) return;
  ArpStep& st = p.steps[static_cast<size_t>(step)];
  switch (field) {
    case ArpStepField::Note: st.note = iv(v); break;
    case ArpStepField::Oct: st.oct = iv(v); break;
    case ArpStepField::Vel: st.vel = iv(v); break;
    case ArpStepField::Gate: st.gate = iv(v); break;
    case ArpStepField::Tie: st.tie = v >= 0.5f; break;
    case ArpStepField::Prob: st.prob = iv(v); break;
  }
  sanitize(p);
}

float arpStepValue(const ArpStep& s, ArpStepField field) {
  switch (field) {
    case ArpStepField::Note: return static_cast<float>(s.note);
    case ArpStepField::Oct: return static_cast<float>(s.oct);
    case ArpStepField::Vel: return static_cast<float>(s.vel);
    case ArpStepField::Gate: return static_cast<float>(s.gate);
    case ArpStepField::Tie: return s.tie ? 1.0f : 0.0f;
    case ArpStepField::Prob: return static_cast<float>(s.prob);
  }
  return 0.0f;
}

bool sameStep(const ArpStep& a, const ArpStep& b) {
  return a.note == b.note && a.oct == b.oct && a.vel == b.vel && a.gate == b.gate && a.tie == b.tie && a.prob == b.prob;
}

bool samePattern(const StepPattern& a, const StepPattern& b) {
  return a.length == b.length && a.wrap == b.wrap && std::equal(a.steps.begin(), a.steps.end(), b.steps.begin(), sameStep);
}

void applyGlitchParam(GlitchSettings& s, GlitchParamId id, float v) {
  switch (id) {
    case GlitchParamId::On: s.on = v >= 0.5f; break;
    case GlitchParamId::Rate: if (isValidGlitchRate(iv(v))) s.rate = static_cast<GlitchRate>(iv(v)); break;
    case GlitchParamId::Prob: s.prob = iv(v); break;
    case GlitchParamId::HoldProb: s.holdProb = iv(v); break;
    case GlitchParamId::Buffer: if (isValidGlitchBuffer(iv(v))) s.buffer = static_cast<GlitchBuffer>(iv(v)); break;
    case GlitchParamId::Chaos: if (isValidGlitchChaos(iv(v))) s.chaos = static_cast<GlitchChaos>(iv(v)); break;
    case GlitchParamId::Length: if (isValidGlitchLength(iv(v))) s.length = static_cast<GlitchLength>(iv(v)); break;
    case GlitchParamId::Amount: s.amount = iv(v); break;
    case GlitchParamId::Arp: if (isValidArpGlitch(iv(v))) s.arp = static_cast<ArpGlitch>(iv(v)); break;
    case GlitchParamId::Position:
      if (isValidGlitchPosition(iv(v))) s.position = static_cast<GlitchPosition>(iv(v));
      break;
  }
  sanitize(s);
}

void sanitize(ArpSettings& s) {
  const ArpSettings d;
  if (!isValidArpPattern(static_cast<int>(s.pattern))) s.pattern = d.pattern;
  if (!isValidLatchMode(static_cast<int>(s.latchMode))) s.latchMode = d.latchMode;
  if (!isValidArpRate(static_cast<int>(s.rate))) s.rate = d.rate;
  if (!isValidOctTrn(static_cast<int>(s.octTrn))) s.octTrn = d.octTrn;
  s.swing = std::clamp(s.swing, 0, 100);
  s.gate = std::clamp(s.gate, 10, 200);
  s.octave = std::clamp(s.octave, 1, 4);
}

void sanitize(GlitchSettings& s) {
  const GlitchSettings d;
  if (!isValidGlitchRate(static_cast<int>(s.rate))) s.rate = d.rate;
  if (!isValidGlitchBuffer(static_cast<int>(s.buffer))) s.buffer = d.buffer;
  if (!isValidGlitchChaos(static_cast<int>(s.chaos))) s.chaos = d.chaos;
  if (!isValidGlitchLength(static_cast<int>(s.length))) s.length = d.length;
  if (!isValidArpGlitch(static_cast<int>(s.arp))) s.arp = d.arp;
  if (!isValidGlitchPosition(static_cast<int>(s.position))) s.position = d.position;
  s.prob = std::clamp(s.prob, 0, 100);
  s.holdProb = std::clamp(s.holdProb, 0, 100);
  s.amount = std::clamp(s.amount, 0, 100);
}

void sanitize(StepPattern& p) {
  p.length = std::clamp(p.length, 1, kStepCount);
  if (!isValidChordWrap(static_cast<int>(p.wrap))) p.wrap = ChordWrap::Octave;
  for (ArpStep& s : p.steps) {
    s.note = std::clamp(s.note, 0, 8);
    s.oct = std::clamp(s.oct, -2, 2);
    s.vel = std::clamp(s.vel, 1, 127);
    s.gate = std::clamp(s.gate, 10, 200);
    s.prob = std::clamp(s.prob, 0, 100);
  }
}

void randomizeStepPattern(StepPattern& p, uint32_t& rng) {
  if (rng == 0) rng = 0x2545F491u;
  // Mix seed so consecutive timestamps or small integers do not correlate.
  rng += 0x9E3779B9u;
  rng = (rng ^ (rng >> 16)) * 0x85EBCA6Bu;
  rng = (rng ^ (rng >> 13)) * 0xC2B2AE35u;
  rng ^= rng >> 16;
  if (rng == 0) rng = 0x2545F491u;
  auto range = [&rng](int lo, int hi) {
    return lo + static_cast<int>(xorshift32(rng) % static_cast<uint32_t>(hi - lo + 1));
  };

  // Musical length distribution: 16 (55%), 8 (25%), 12 (10%), 5 or 7 polyrhythm (10%).
  const float lr = rand01(rng);
  if (lr < 0.55f) p.length = 16;
  else if (lr < 0.80f) p.length = 8;
  else if (lr < 0.90f) p.length = 12;
  else p.length = (rand01(rng) < 0.5f) ? 5 : 7;

  const int baseGate = range(55, 95);
  const float offbeatOnProb = 0.55f + 0.15f * rand01(rng);  // 55..70 %
  const float tieProb = 0.10f + 0.10f * rand01(rng);        // 10..20 %
  int prevNote = 1;
  int consecTies = 0;

  for (int i = 0; i < kStepCount; ++i) {
    ArpStep& s = p.steps[static_cast<size_t>(i)];
    const bool downbeat = (i % 4 == 0);
    bool active = false;
    if (i == 0) {
      active = true;  // beat 1 anchor
    } else if (downbeat) {
      active = rand01(rng) < 0.85f;
    } else {
      active = rand01(rng) < offbeatOnProb;
    }

    if (!active) {
      s.note = 0;
      s.oct = 0;
      s.vel = range(70, 100);
      s.gate = baseGate;
      s.tie = false;
      s.prob = 100;
      consecTies = 0;
      continue;
    }

    if (i == 0) {
      s.note = 1;
      s.oct = 0;
    } else {
      // Smooth contour (60% stepwise +-1, 40% jump), 90% in chord degrees 1..4, 10% in 5..6.
      if (rand01(rng) < 0.60f) {
        const int delta = rand01(rng) < 0.5f ? 1 : -1;
        s.note = std::clamp(prevNote + delta, 1, 4);
      } else {
        s.note = rand01(rng) < 0.90f ? range(1, 4) : range(5, 6);
      }
      const float o = rand01(rng);
      s.oct = o < 0.72f ? 0 : (o < 0.90f ? 1 : -1);
    }
    prevNote = std::clamp(s.note, 1, 4);

    s.vel = downbeat ? range(100, 125) : range(65, 105);
    s.gate = (rand01(rng) < 0.18f) ? range(35, 50) : std::clamp(baseGate + range(-10, 10), 40, 100);

    // TIE: 10..20 % of active notes, never more than 2 consecutive steps.
    if (consecTies < 2 && rand01(rng) < tieProb) {
      s.tie = true;
      ++consecTies;
    } else {
      s.tie = false;
      consecTies = 0;
    }

    // PROB: downbeats stay 100%, 25% of offbeats get 50..85% (in 5% steps).
    if (downbeat || rand01(rng) >= 0.25f) {
      s.prob = 100;
    } else {
      s.prob = 50 + range(0, 7) * 5;
    }
  }
}

}  // namespace og
