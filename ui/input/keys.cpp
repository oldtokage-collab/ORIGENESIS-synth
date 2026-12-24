#include "input/keys.h"

namespace og::ui {

const char* keyName(Key k) {
  static const char* const kNames[] = {
      "none",
      "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "del",
      "sym", "q", "w", "e", "r", "t", "y", "u", "i", "o", "p",
      "shift", "a", "s", "d", "f", "g", "h", "j", "k", "l", "enter",
      "fn", "ctrl", "alt", "z", "x", "c", "v", "b", "n", "m", "space",
      "esc", "tab", "talk"};
  const int i = static_cast<int>(k);
  return i >= 0 && i < static_cast<int>(Key::kCount) ? kNames[i] : "?";
}

int digitOf(Key k) {
  if (k >= Key::K1 && k <= Key::K9) return static_cast<int>(k) - static_cast<int>(Key::K1) + 1;
  if (k == Key::K0) return 0;
  return -1;
}

Arrow arrowOf(Key k) {
  switch (k) {
    case Key::F: return Arrow::Up;
    case Key::Z: return Arrow::Left;
    case Key::X: return Arrow::Down;
    case Key::C: return Arrow::Right;
    default: return Arrow::None;
  }
}

}  // namespace og::ui
