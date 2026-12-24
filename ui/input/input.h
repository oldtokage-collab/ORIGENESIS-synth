// Physical key transitions -> key actions for the screens (UI_SPEC 5.1).
//
// The platform reports every key going down or up (with a time in ms); this
// layer keeps the modifier state itself (shift, fn, sym, ctrl, alt), adds
// the auto-repeat of the last key held (400 ms, then every 30 ms) and stamps
// each action with the modifiers held at that moment.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "input/keys.h"

namespace og::ui {

struct KeyAction {
  enum Type : uint8_t { Press, Repeat, Release };
  Type type = Press;
  Key key = Key::None;
  uint8_t mods = 0;  // Mod bits
  double ms = -1.0;  // v0.96.8: when the key went down or up (the platform's clock; -1 = unknown)
  // v0.98.2: the key thread's KeyRouter already acted on this key (sent its
  // note, bend, sustain or moved the octave); the screens only follow.
  bool routed = false;
  int note = -1;  // the note it started (routed presses of keyboard keys)
  bool shift() const { return (mods & ModShift) != 0; }
  bool fn() const { return (mods & ModFn) != 0; }
  bool sym() const { return (mods & ModSym) != 0; }
  bool alt() const { return (mods & ModAlt) != 0; }
  bool ctrl() const { return (mods & ModCtrl) != 0; }
};

class Input {
 public:
  static constexpr double kRepeatDelayMs = 400.0;
  static constexpr double kRepeatEveryMs = 30.0;

  void keyDown(Key k, double ms, std::vector<KeyAction>& out, bool routed = false, int note = -1);
  void keyUp(Key k, double ms, std::vector<KeyAction>& out, bool routed = false);
  // Emits the repeats due up to `ms`.
  void tick(double ms, std::vector<KeyAction>& out);
  // Window lost focus: every held key goes up.
  void releaseAll(double ms, std::vector<KeyAction>& out);

  uint8_t mods() const { return mods_; }
  bool held(Key k) const { return held_[static_cast<size_t>(k)]; }

 private:
  std::array<bool, static_cast<size_t>(Key::kCount)> held_{};
  uint8_t mods_ = 0;
  Key repeatKey_ = Key::None;
  double nextRepeat_ = 0.0;
};

}  // namespace og::ui
