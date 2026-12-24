// Performance tools (SPEC 10.2, 10.3): arpeggiator, STEP patterns and
// GLITCH. These are device settings (settings.json), never part of a patch
// (SPEC 16). Behaviour follows MORPHASE (devdocs/reference/MORPHASE_REF_ARP.md,
// MORPHASE_REF_GLITCH.md; SPEC 19 decision 14).
//
// RULE: the enums below are stored by number in settings / pattern files:
// append-only, range checks through the isValid*() helpers.
#pragma once

#include <array>
#include <cstdint>

namespace og {

enum class ArpPattern : uint8_t { Up = 0, Down = 1, UpDown = 2, Random = 3, Order = 4, Step = 5 };
inline constexpr int kArpPatternCount = 6;
constexpr bool isValidArpPattern(int v) { return v >= 0 && v < kArpPatternCount; }

// Step length relative to a quarter note: 1, 1/2, 1/3, 1/4, 1/6, 1/8.
enum class ArpRate : uint8_t { Q4 = 0, Q8 = 1, Q8T = 2, Q16 = 3, Q16T = 4, Q32 = 5 };
inline constexpr int kArpRateCount = 6;
constexpr bool isValidArpRate(int v) { return v >= 0 && v < kArpRateCount; }
double arpRateBeats(ArpRate r);

enum class LatchMode : uint8_t { Add = 0, Chord = 1 };
inline constexpr int kLatchModeCount = 2;
constexpr bool isValidLatchMode(int v) { return v >= 0 && v < kLatchModeCount; }

enum class ChordWrap : uint8_t { Rest = 0, Wrap = 1, Octave = 2 };
inline constexpr int kChordWrapCount = 3;
constexpr bool isValidChordWrap(int v) { return v >= 0 && v < kChordWrapCount; }

// Where the keyboard octave / transpose applies while the ARP is on.
enum class OctTrn : uint8_t { Input = 0, Output = 1 };
inline constexpr int kOctTrnCount = 2;
constexpr bool isValidOctTrn(int v) { return v >= 0 && v < kOctTrnCount; }

enum class ArpGlitch : uint8_t { Off = 0, Ratchet = 1, Octave = 2, Reverse = 3, Rest = 4, Random = 5 };
inline constexpr int kArpGlitchCount = 6;
constexpr bool isValidArpGlitch(int v) { return v >= 0 && v < kArpGlitchCount; }

// GLITCH decision grid relative to a quarter note: 1/2, 1/3, 1/4, 1/6, 1/8, 1/12.
enum class GlitchRate : uint8_t { Q8 = 0, Q8T = 1, Q16 = 2, Q16T = 3, Q32 = 4, Q32T = 5 };
inline constexpr int kGlitchRateCount = 6;
constexpr bool isValidGlitchRate(int v) { return v >= 0 && v < kGlitchRateCount; }
double glitchRateBeats(GlitchRate r);

// v0.98.5: TapeStop works the Tape Stop (perform/tape_stop.h) over the event;
// RANDOM keeps choosing among Stutter / Reverse / Gate only (SPEC 19 #114).
enum class GlitchBuffer : uint8_t { Off = 0, Stutter = 1, Reverse = 2, Gate = 3, Random = 4, TapeStop = 5 };
inline constexpr int kGlitchBufferCount = 6;
constexpr bool isValidGlitchBuffer(int v) { return v >= 0 && v < kGlitchBufferCount; }

// Chaos strength: which tiers of the per-mode pool take part (SPEC 10.3).
// Ratio = tier 1 only, Timbre = tiers 1-2, Wild = all (MORPHASE names).
enum class GlitchChaos : uint8_t { Off = 0, Ratio = 1, Timbre = 2, Wild = 3 };
inline constexpr int kGlitchChaosCount = 4;
constexpr bool isValidGlitchChaos(int v) { return v >= 0 && v < kGlitchChaosCount; }

// Event length relative to a quarter note: 1/8, 1/4, 1/2.
enum class GlitchLength : uint8_t { Q32 = 0, Q16 = 1, Q8 = 2 };
inline constexpr int kGlitchLengthCount = 3;
constexpr bool isValidGlitchLength(int v) { return v >= 0 && v < kGlitchLengthCount; }
double glitchLengthBeats(GlitchLength l);

// Where GLITCH sits in the master chain (SPEC 19 decision 21).
enum class GlitchPosition : uint8_t { Post = 0, Pre = 1 };  // after Reverb / before Delay
inline constexpr int kGlitchPositionCount = 2;
constexpr bool isValidGlitchPosition(int v) { return v >= 0 && v < kGlitchPositionCount; }

inline constexpr int kStepCount = 16;
inline constexpr int kPatternSlots = 8;
inline constexpr int kArpMaxChord = 12;

struct ArpStep {
  int note = 1;    // 0 = rest, 1..8 = n-th note of the chord (low to high)
  int oct = 0;     // -2..2
  int vel = 100;   // 1..127
  int gate = 80;   // 10..200 %
  bool tie = false;  // v0.99.28: connect to the next step (sustain / legato)
  int prob = 100;    // v0.99.28: 0..100 % trigger probability
};

// What a pattern slot file holds (MORPHASE: length, wrap and the steps).
struct StepPattern {
  int length = 16;  // 1..16
  ChordWrap wrap = ChordWrap::Octave;
  std::array<ArpStep, kStepCount> steps{};
};

struct ArpSettings {
  bool on = false;
  ArpPattern pattern = ArpPattern::Up;
  bool latch = false;
  LatchMode latchMode = LatchMode::Add;
  ArpRate rate = ArpRate::Q16;
  int swing = 50;    // 0..100 (screen -50..+50), 50 = straight
  int gate = 80;     // 10..200 %
  int octave = 1;    // 1..4
  bool clockSync = false;
  OctTrn octTrn = OctTrn::Input;
  bool midiOut = false;
};

struct GlitchSettings {
  bool on = false;   // always-on mode (otherwise only while held / GlitchProb)
  GlitchRate rate = GlitchRate::Q16;
  int prob = 25;     // 0..100 %
  int holdProb = 100;// 0..100 % while the GLITCH key is held
  GlitchBuffer buffer = GlitchBuffer::Random;
  GlitchChaos chaos = GlitchChaos::Ratio;
  GlitchLength length = GlitchLength::Q16;
  int amount = 50;   // 0..100 %
  ArpGlitch arp = ArpGlitch::Off;
  GlitchPosition position = GlitchPosition::Post;  // v0.6
};

// Event parameter ids (EventType::ArpParam / ArpStep / GlitchParam). Not
// stored anywhere (settings files use names).
enum class ArpParamId : uint8_t {
  On, Pattern, Latch, LatchMode, Rate, Swing, Gate, Octave, ClockSync, OctTrnP, MidiOut,
  StepLength, StepWrap,
};
enum class ArpStepField : uint8_t { Note, Oct, Vel, Gate, Tie, Prob };
inline constexpr int kArpStepFieldCount = 6;
constexpr bool isValidArpStepField(int v) { return v >= 0 && v < kArpStepFieldCount; }
enum class GlitchParamId : uint8_t { On, Rate, Prob, HoldProb, Buffer, Chaos, Length, Amount, Arp, Position };

void applyArpParam(ArpSettings& s, StepPattern& p, ArpParamId id, float value);
void applyArpStep(StepPattern& p, int step, ArpStepField field, float value);
// v0.99.30: one field as the number applyArpStep() takes.
float arpStepValue(const ArpStep& s, ArpStepField field);
bool sameStep(const ArpStep& a, const ArpStep& b);
// Every step (also those after the length), the length and the wrap.
bool samePattern(const StepPattern& a, const StepPattern& b);
void applyGlitchParam(GlitchSettings& s, GlitchParamId id, float value);

// Clamp every field to its range (non-valid enum values -> default).
void sanitize(ArpSettings& s);
void sanitize(GlitchSettings& s);
void sanitize(StepPattern& p);

// Random STEP pattern (MORPHASE REF_ARP 3.4). `wrap` is kept.
void randomizeStepPattern(StepPattern& p, uint32_t& rng);

// Small deterministic generator shared by ARP and GLITCH.
inline uint32_t xorshift32(uint32_t& s) {
  s ^= s << 13;
  s ^= s >> 17;
  s ^= s << 5;
  return s;
}
inline float rand01(uint32_t& s) { return static_cast<float>(xorshift32(s) >> 8) * (1.0f / 16777216.0f); }

}  // namespace og
