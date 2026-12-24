#include "input/input.h"

namespace og::ui {

namespace {
uint8_t modBit(Key k) {
  switch (k) {
    case Key::Shift: return ModShift;
    case Key::Fn: return ModFn;
    case Key::Sym: return ModSym;
    case Key::Ctrl: return ModCtrl;
    case Key::Alt: return ModAlt;
    default: return 0;
  }
}
}  // namespace

void Input::keyDown(Key k, double ms, std::vector<KeyAction>& out, bool routed, int note) {
  if (k == Key::None || k >= Key::kCount) return;
  const size_t i = static_cast<size_t>(k);
  if (held_[i]) return;  // the platform's own repeat is ignored
  held_[i] = true;
  if (isModifier(k)) {
    mods_ |= modBit(k);
    return;
  }
  if (k == Key::Ctrl) {
    // v0.99.23: Ctrl is dual-role (Mod-Tap): a modifier while held with another
    // key, and a key of its own when tapped (edit screens' keyboard mode).
    mods_ |= ModCtrl;
    out.push_back({KeyAction::Press, k, mods_, ms, routed, note});
    return;  // never auto-repeat Ctrl itself
  }
  out.push_back({KeyAction::Press, k, mods_, ms, routed, note});
  repeatKey_ = k;
  nextRepeat_ = ms + kRepeatDelayMs;
}

void Input::keyUp(Key k, double, std::vector<KeyAction>& out, bool routed) {
  if (k == Key::None || k >= Key::kCount) return;
  const size_t i = static_cast<size_t>(k);
  if (!held_[i]) return;
  held_[i] = false;
  if (isModifier(k)) {
    mods_ &= static_cast<uint8_t>(~modBit(k));
    return;
  }
  if (k == Key::Ctrl) {
    mods_ &= static_cast<uint8_t>(~ModCtrl);
    out.push_back({KeyAction::Release, k, mods_, -1.0, routed});
    return;
  }
  out.push_back({KeyAction::Release, k, mods_, -1.0, routed});
  if (repeatKey_ == k) repeatKey_ = Key::None;
}

void Input::tick(double ms, std::vector<KeyAction>& out) {
  if (repeatKey_ == Key::None) return;
  while (ms >= nextRepeat_) {
    out.push_back({KeyAction::Repeat, repeatKey_, mods_});
    nextRepeat_ += kRepeatEveryMs;
  }
}

void Input::releaseAll(double ms, std::vector<KeyAction>& out) {
  for (int i = 1; i < static_cast<int>(Key::kCount); ++i)
    if (held_[static_cast<size_t>(i)]) keyUp(static_cast<Key>(i), ms, out);
  mods_ = 0;
  repeatKey_ = Key::None;
}

}  // namespace og::ui
