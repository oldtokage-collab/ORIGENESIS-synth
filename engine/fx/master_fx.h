// Master FX chain (SPEC 9): Drive -> Crush -> Chorus -> Tape -> MultiComb ->
// Delay -> Reverb, in place on the stereo mix (the limiter follows in the
// engine, GLITCH sits before Delay or after Reverb, SPEC 19 decision 21).
//
// - Mix 0 = exact pass-through (the unit is skipped). Only Drive (and the
//   saturation of Tape) distort.
// - FX shortcut (setBypass, not stored in the patch): Drive..MultiComb fade
//   their mix out / in, Delay and Reverb only close / open their input so the
//   tail dies away naturally. The fade lasts 128 samples (one reference
//   buffer) whatever the block size.
// - Everything runs per sample (mix smoothing, delay-time smoothing), so the
//   result does not depend on how a block is split.
// - prepare() allocates; process() never allocates, locks or does I/O.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "fx/fx_params.h"
#include "fx/tape_color.h"

namespace og {

class MasterFx {
 public:
  static constexpr int kBypassFade = 128;

  void prepare(double sampleRate);
  void reset();
  // Real-time-safe progressive reset (PANIC / AllSoundOff): resets scalar
  // states immediately and zeroes large ring buffers in small per-block chunks
  // while holding each clearing unit's wet output at 0.
  // v0.99.10.1: only the units whose lines may hold sound (they ran since
  // their lines were last cleared, and are not waiting to be cleared when
  // they resume): the lines of a unit no patch uses are not pinned, and the
  // audio thread does not touch them.
  void requestReset();
  bool clearingAny() const;
  uint32_t takeNonFinite();
  uint32_t takeResets();
  void setBypass(FxType t, bool on);
  bool bypassed(FxType t) const { return bypass_[static_cast<size_t>(t)]; }
  // Units [from, to) of the chain (FxType order).
  void process(const FxPatch& fx, double tempo, float* l, float* r, int n, int from, int to);

  // Estimated cost in ns per sample on the CardputerZero (v0.98.2, core/cpu_cost.h) of
  // the units that are not at mix 0 (paid once, not per voice).
  static float cpuCost(const FxPatch& fx);
  // v0.98.8.6: its buffers, f(pointer, bytes) (Engine::memoryRanges(): what locking the engine's data takes).
  template <typename F>
  void eachBuffer(F&& f) const {
    auto line = [&f](const Line& l) {
      if (l.buf.capacity()) f(static_cast<const void*>(l.buf.data()), l.buf.capacity() * sizeof(float));
    };
    for (const Line* l : {&chL_, &chR_, &tpL_, &tpR_, &dlL_, &dlR_, &rvPre_}) line(*l);
    for (const Line& l : comb_) line(l);
    for (const Line& l : rvComb_) line(l);
    for (const Line& l : rvAp_) line(l);
  }
  // v0.99.10: bit t = unit t runs (its mix not yet 0, or its lines being cleared).
  uint32_t runningMask() const {
    uint32_t m = 0;
    for (size_t t = 0; t < units_.size(); ++t)
      if (units_[t].mix > 0.0f || units_[t].clearing) m |= 1u << t;
    return m;
  }
  // v0.99.10: the buffers of one unit (none for Drive and Crush).
  template <typename F>
  void eachUnitBuffer(FxType t, F&& f) const {
    auto line = [&f](const Line& l) {
      if (l.buf.capacity()) f(static_cast<const void*>(l.buf.data()), l.buf.capacity() * sizeof(float));
    };
    switch (t) {
      case FxType::Chorus: line(chL_), line(chR_); break;
      case FxType::Tape: line(tpL_), line(tpR_); break;
      case FxType::MultiComb:
        for (const Line& l : comb_) line(l);
        break;
      case FxType::Delay: line(dlL_), line(dlR_); break;
      case FxType::Reverb:
        for (const Line& l : rvComb_) line(l);
        for (const Line& l : rvAp_) line(l);
        line(rvPre_);
        break;
      default: break;
    }
  }

 private:
  struct Line {  // power-of-two ring buffer
    std::vector<float> buf;
    int mask = 0;
    int pos = 0;
    void init(int minSize);
    void clear();
    inline void push(float x) {
      pos = (pos + 1) & mask;
      buf[static_cast<size_t>(pos)] = x;
    }
    inline float tap(int d) const { return buf[static_cast<size_t>((pos - d) & mask)]; }
    inline float tapFrac(float d) const {
      const int i = static_cast<int>(d);
      const float f = d - static_cast<float>(i);
      const float a = tap(i), b = tap(i + 1);
      return a + f * (b - a);
    }
  };

  struct Unit {
    std::array<float, kMaxFxParams> cache{};
    bool valid = false;
    float mix = 0.0f;     // smoothed mix
    float gate = 1.0f;    // shortcut fade (1 = on)
    bool dirty = false;   // state left stale while skipped (cleared on resume)
    bool clearing = false;  // progressive buffer zeroing in progress (wet = 0)
    bool used = false;      // v0.99.10.1: ran since its lines were last cleared
    int clearLine = 0;
    size_t clearOff = 0;
  };

  void runDrive(Unit& u, const float* p, float* l, float* r, int n);
  void runCrush(Unit& u, const float* p, float* l, float* r, int n);
  void runChorus(Unit& u, const float* p, float* l, float* r, int n);
  void runTape(Unit& u, const float* p, float* l, float* r, int n);
  void runComb(Unit& u, const float* p, float* l, float* r, int n);
  void runDelay(Unit& u, const float* p, double tempo, float* l, float* r, int n);
  void runReverb(Unit& u, const float* p, float* l, float* r, int n);
  bool changed(Unit& u, const float* p);
  void clearUnit(FxType t);
  void resetUnitScalars(FxType t);
  Line* unitLine(FxType t, int idx);
  void startClearUnit(FxType t);
  void stepClearUnit(FxType t, size_t budget);

  double sr_ = 48000.0;
  float smooth_ = 0.002f;  // one-pole coefficient (~10 ms)
  std::array<Unit, kFxCount> units_{};
  std::array<bool, kFxCount> bypass_{};
  uint32_t nonFinite_ = 0;
  uint32_t resets_ = 0;

  // Drive
  float drvG_ = 1.0f, drvComp_ = 1.0f, drvLp_ = 0.5f, drvZ_[2] = {0.0f, 0.0f};
  // Crush
  float crStep_ = 0.0f, crDs_ = 1.0f, crPhase_ = 0.0f, crHold_[2] = {0.0f, 0.0f};
  // Chorus
  Line chL_, chR_;
  double chPhase_ = 0.0;
  // Tape
  TapeColor tape_;
  Line tpL_, tpR_;
  // MultiComb
  std::array<Line, 6> comb_;
  std::array<float, 6> combLp_{}, combDelay_{};
  float combFb_ = 0.0f, combDamp_ = 0.0f, combNorm_ = 1.0f;
  int combN_ = 0;
  // Delay
  Line dlL_, dlR_;
  float dlTime_ = 0.0f, dlLp_[2] = {0.0f, 0.0f}, dlTone_ = 0.5f;
  // Reverb (Freeverb-style: 8 combs + 4 all-passes per side)
  std::array<Line, 16> rvComb_;
  std::array<int, 16> rvCombLen_{};
  std::array<float, 16> rvCombLp_{};
  std::array<Line, 8> rvAp_;
  std::array<int, 8> rvApLen_{};
  Line rvPre_;
  float rvFb_ = 0.84f, rvDamp_ = 0.2f, rvWet1_ = 1.0f, rvWet2_ = 0.0f;
  int rvPreLen_ = 0;
};

}  // namespace og
