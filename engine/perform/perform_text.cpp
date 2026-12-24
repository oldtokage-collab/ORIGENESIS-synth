#include "perform/perform_text.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

namespace og {
namespace {

const char* const kArpPatternNames[kArpPatternCount] = {"up", "down", "updown", "random", "order", "step"};
const char* const kArpRateNames[kArpRateCount] = {"1/4", "1/8", "1/8t", "1/16", "1/16t", "1/32"};
const char* const kLatchModeNames[kLatchModeCount] = {"add", "chord"};
const char* const kChordWrapNames[kChordWrapCount] = {"rest", "wrap", "octave"};
const char* const kOctTrnNames[kOctTrnCount] = {"input", "output"};
const char* const kArpGlitchNames[kArpGlitchCount] = {"off", "ratchet", "octave", "reverse", "rest", "random"};
const char* const kGlitchRateNames[kGlitchRateCount] = {"1/8", "1/8t", "1/16", "1/16t", "1/32", "1/32t"};
const char* const kGlitchBufferNames[kGlitchBufferCount] = {"off", "stutter", "reverse", "gate", "random", "tapestop"};
const char* const kGlitchChaosNames[kGlitchChaosCount] = {"off", "ratio", "timbre", "wild"};
const char* const kGlitchLengthNames[kGlitchLengthCount] = {"1/32", "1/16", "1/8"};
const char* const kGlitchPositionNames[kGlitchPositionCount] = {"post", "pre"};

#define A(id) static_cast<int>(ArpParamId::id)
const PerformKey kArpKeys[] = {
    {"on", A(On), nullptr, 0, true},
    {"pattern", A(Pattern), kArpPatternNames, kArpPatternCount, false},
    {"latch", A(Latch), nullptr, 0, true},
    {"latch_mode", A(LatchMode), kLatchModeNames, kLatchModeCount, false},
    {"rate", A(Rate), kArpRateNames, kArpRateCount, false},
    {"swing", A(Swing), nullptr, 0, false},
    {"gate", A(Gate), nullptr, 0, false},
    {"octave", A(Octave), nullptr, 0, false},
    {"clock_sync", A(ClockSync), nullptr, 0, true},
    {"oct_trn", A(OctTrnP), kOctTrnNames, kOctTrnCount, false},
    {"midi_out", A(MidiOut), nullptr, 0, true},
    {"length", A(StepLength), nullptr, 0, false},
    {"wrap", A(StepWrap), kChordWrapNames, kChordWrapCount, false},
};
#undef A
#define G(id) static_cast<int>(GlitchParamId::id)
const PerformKey kGlitchKeys[] = {
    {"on", G(On), nullptr, 0, true},
    {"rate", G(Rate), kGlitchRateNames, kGlitchRateCount, false},
    {"prob", G(Prob), nullptr, 0, false},
    {"hold_prob", G(HoldProb), nullptr, 0, false},
    {"buffer", G(Buffer), kGlitchBufferNames, kGlitchBufferCount, false},
    {"chaos", G(Chaos), kGlitchChaosNames, kGlitchChaosCount, false},
    {"length", G(Length), kGlitchLengthNames, kGlitchLengthCount, false},
    {"amount", G(Amount), nullptr, 0, false},
    {"arp", G(Arp), kArpGlitchNames, kArpGlitchCount, false},
    {"position", G(Position), kGlitchPositionNames, kGlitchPositionCount, false},
};
#undef G

template <size_t N>
const PerformKey* findKey(const PerformKey (&keys)[N], const std::string& k) {
  for (const PerformKey& p : keys) {
    if (k == p.key) return &p;
  }
  return nullptr;
}

std::string text(const PerformKey& k, float v) {
  if (k.boolean) return v >= 0.5f ? "on" : "off";
  const int i = static_cast<int>(std::lround(v));
  if (k.names && i >= 0 && i < k.nameCount) return k.names[i];
  return std::to_string(i);
}

}  // namespace

int arpKeys(const PerformKey** out) {
  *out = kArpKeys;
  return static_cast<int>(sizeof(kArpKeys) / sizeof(kArpKeys[0]));
}
int glitchKeys(const PerformKey** out) {
  *out = kGlitchKeys;
  return static_cast<int>(sizeof(kGlitchKeys) / sizeof(kGlitchKeys[0]));
}
const PerformKey* findArpKey(const std::string& key) { return findKey(kArpKeys, key); }
const PerformKey* findGlitchKey(const std::string& key) { return findKey(kGlitchKeys, key); }

bool parsePerformValue(const PerformKey& k, const std::string& t, float& out) {
  if (k.boolean) {
    if (t == "on" || t == "true" || t == "1") { out = 1.0f; return true; }
    if (t == "off" || t == "false" || t == "0") { out = 0.0f; return true; }
    return false;
  }
  for (int i = 0; k.names && i < k.nameCount; ++i) {
    if (t == k.names[i]) {
      out = static_cast<float>(i);
      return true;
    }
  }
  char* end = nullptr;
  const double v = std::strtod(t.c_str(), &end);
  if (t.empty() || !end || *end != '\0' || !std::isfinite(v)) return false;
  if (k.names && (v < 0.0 || v >= k.nameCount)) return false;
  out = static_cast<float>(v);
  return true;
}

float arpValue(const ArpSettings& s, const StepPattern& p, ArpParamId id) {
  switch (id) {
    case ArpParamId::On: return s.on ? 1.0f : 0.0f;
    case ArpParamId::Pattern: return static_cast<float>(s.pattern);
    case ArpParamId::Latch: return s.latch ? 1.0f : 0.0f;
    case ArpParamId::LatchMode: return static_cast<float>(s.latchMode);
    case ArpParamId::Rate: return static_cast<float>(s.rate);
    case ArpParamId::Swing: return static_cast<float>(s.swing);
    case ArpParamId::Gate: return static_cast<float>(s.gate);
    case ArpParamId::Octave: return static_cast<float>(s.octave);
    case ArpParamId::ClockSync: return s.clockSync ? 1.0f : 0.0f;
    case ArpParamId::OctTrnP: return static_cast<float>(s.octTrn);
    case ArpParamId::MidiOut: return s.midiOut ? 1.0f : 0.0f;
    case ArpParamId::StepLength: return static_cast<float>(p.length);
    case ArpParamId::StepWrap: return static_cast<float>(p.wrap);
  }
  return 0.0f;
}

float glitchValue(const GlitchSettings& s, GlitchParamId id) {
  switch (id) {
    case GlitchParamId::On: return s.on ? 1.0f : 0.0f;
    case GlitchParamId::Rate: return static_cast<float>(s.rate);
    case GlitchParamId::Prob: return static_cast<float>(s.prob);
    case GlitchParamId::HoldProb: return static_cast<float>(s.holdProb);
    case GlitchParamId::Buffer: return static_cast<float>(s.buffer);
    case GlitchParamId::Chaos: return static_cast<float>(s.chaos);
    case GlitchParamId::Length: return static_cast<float>(s.length);
    case GlitchParamId::Amount: return static_cast<float>(s.amount);
    case GlitchParamId::Arp: return static_cast<float>(s.arp);
    case GlitchParamId::Position: return static_cast<float>(s.position);
  }
  return 0.0f;
}

std::string arpValueText(const ArpSettings& s, const StepPattern& p, const PerformKey& k) {
  return text(k, arpValue(s, p, static_cast<ArpParamId>(k.id)));
}
std::string glitchValueText(const GlitchSettings& s, const PerformKey& k) {
  return text(k, glitchValue(s, static_cast<GlitchParamId>(k.id)));
}

}  // namespace og
