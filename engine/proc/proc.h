// Processing slot interface (SPEC 5.3). Same shape as the mode interface:
// a parameter table plus reset / control / process functions, registered in
// proc/registry.cpp. Two slots per channel, per voice.
#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "core/params.h"
#include "core/types.h"
#include "modes/mode.h"
#include "proc/curve_shape.h"

namespace og {

inline constexpr size_t kProcStateBytes = 512;

struct ProcState {
  alignas(16) unsigned char bytes[kProcStateBytes];
  float* work = nullptr;  // scratch memory (workFloats()), e.g. delay lines
  size_t workSize = 0;

  template <typename T>
  T& as() {
    static_assert(sizeof(T) <= kProcStateBytes, "slot state too large");
    static_assert(std::is_trivially_copyable<T>::value, "slot state must be trivially copyable");
    return *reinterpret_cast<T*>(bytes);
  }
  template <typename T>
  const T& as() const {
    static_assert(sizeof(T) <= kProcStateBytes, "slot state too large");
    return *reinterpret_cast<const T*>(bytes);
  }
};

struct ProcContext {
  double sampleRate = 48000.0;
  int note = 60;
  float velocity = 1.0f;
  double pitch = 60.0;            // channel pitch (end of the control period)
  int period = 32;
  const float* params = nullptr;  // live parameters (modulated)
  const PatchResources* res = nullptr;
  // v0.4 (channel-level processing, e.g. Image Filter)
  double tempo = 120.0;
  int64_t time = 0;        // absolute sample index of the period start
  int64_t resetTime = -1;  // absolute time of the last "first note-on" (no voice was sounding), -1 = none
  // v0.99.7: the slot's drawn curve (Image Filter SOURCE CURVE), in the
  // patch the engine plays; nullptr = the flat line.
  const SlotCurve* curve = nullptr;
};

struct ProcOps {
  const char* name;
  const ParamLayout* layout;
  size_t (*workFloats)(double sampleRate);
  void (*reset)(ProcState& st, const ProcContext& ctx);    // note start (not legato)
  void (*control)(ProcState& st, const ProcContext& ctx);  // once per control period
  // In-place. r == nullptr: the signal is mono (in l).
  void (*process)(ProcState& st, const PatchResources& res, float* l, float* r, int n);
  // Estimated cost in ns per sample on the CardputerZero (v0.98.2, core/cpu_cost.h):
  // per voice for voice-level slots, per channel for channel-level ones.
  float (*cpuCost)(const float* params);

  // v0.91, for the screen (UI_SPEC 7.5); never called on the audio thread.
  // Optional (nullptr when the type has none).
  // The level of a steady sine at `hz` after the slot, in dB (Filter, Comb,
  // Formant), with `pitch` the channel pitch (keytrack).
  float (*responseDb)(const float* params, double hz, double sampleRate, double pitch) = nullptr;
  // The slot's curve: Shaper: the output for an input x (-1..1, before the
  // DC blocker); Ring: the gain at phase x (0..1) of the modulator.
  float (*shape)(const float* params, const PatchResources& res, float x) = nullptr;
  // How far the slot has read through its picture, 0..1 (Image Filter;
  // -1: not running). `st` is the channel-level state.
  float (*position)(const ProcState& st, const float* params) = nullptr;
};

const ProcOps& procOps(ProcType t);

}  // namespace og
