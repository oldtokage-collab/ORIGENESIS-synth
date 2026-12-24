// The physical keys of the Cardputer Zero (UI_SPEC 5.1): read as key codes,
// never as characters, so the OS's sticky sym / shift / fn state does not
// leak in. Layout from the key sticker (devdocs/reference/latest_key_sticker.png):
//
//   [ESC]                                            [TALK] [TAB]
//   1 2 3 4 5 6 7 8 9 0 DEL
//   sym Q W E R T Y U I O P
//   shift A S D F G H J K L ENTER
//   fn ctrl alt Z X C V B N M SPACE
#pragma once

#include <cstdint>

namespace og::ui {

enum class Key : uint8_t {
  None,
  K1, K2, K3, K4, K5, K6, K7, K8, K9, K0, Del,
  Sym, Q, W, E, R, T, Y, U, I, O, P,
  Shift, A, S, D, F, G, H, J, K, L, Enter,
  Fn, Ctrl, Alt, Z, X, C, V, B, N, M, Space,
  Esc, Tab, Talk,
  kCount
};

inline constexpr bool isModifier(Key k) {
  // ctrl is a key of its own since v0.89.1 (the edit screens' keyboard mode, UI_SPEC 5.3).
  return k == Key::Shift || k == Key::Fn || k == Key::Sym || k == Key::Alt;
}

// Modifier bits (held state kept by the app, UI_SPEC 5.1).
enum Mod : uint8_t { ModShift = 1, ModFn = 2, ModSym = 4, ModCtrl = 8, ModAlt = 16 };

const char* keyName(Key k);
// 0..9 for the digit keys (K1 = 1 .. K0 = 0), -1 otherwise.
int digitOf(Key k);

enum class Arrow : uint8_t { None, Up, Left, Down, Right };
// The arrow printed on F / Z / X / C (F = up, Z = left, X = down, C = right).
Arrow arrowOf(Key k);

}  // namespace og::ui
