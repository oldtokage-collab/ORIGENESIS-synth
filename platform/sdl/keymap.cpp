#include "keymap.h"

namespace og::sim {

using ui::Key;

Key keyFor(SDL_Scancode sc) {
  switch (sc) {
    case SDL_SCANCODE_1: return Key::K1;
    case SDL_SCANCODE_2: return Key::K2;
    case SDL_SCANCODE_3: return Key::K3;
    case SDL_SCANCODE_4: return Key::K4;
    case SDL_SCANCODE_5: return Key::K5;
    case SDL_SCANCODE_6: return Key::K6;
    case SDL_SCANCODE_7: return Key::K7;
    case SDL_SCANCODE_8: return Key::K8;
    case SDL_SCANCODE_9: return Key::K9;
    case SDL_SCANCODE_0: return Key::K0;
    case SDL_SCANCODE_BACKSPACE:
    case SDL_SCANCODE_DELETE: return Key::Del;
    case SDL_SCANCODE_Q: return Key::Q;
    case SDL_SCANCODE_W: return Key::W;
    case SDL_SCANCODE_E: return Key::E;
    case SDL_SCANCODE_R: return Key::R;
    case SDL_SCANCODE_T: return Key::T;
    case SDL_SCANCODE_Y: return Key::Y;
    case SDL_SCANCODE_U: return Key::U;
    case SDL_SCANCODE_I: return Key::I;
    case SDL_SCANCODE_O: return Key::O;
    case SDL_SCANCODE_P: return Key::P;
    case SDL_SCANCODE_A: return Key::A;
    case SDL_SCANCODE_S: return Key::S;
    case SDL_SCANCODE_D: return Key::D;
    case SDL_SCANCODE_F: return Key::F;
    case SDL_SCANCODE_G: return Key::G;
    case SDL_SCANCODE_H: return Key::H;
    case SDL_SCANCODE_J: return Key::J;
    case SDL_SCANCODE_K: return Key::K;
    case SDL_SCANCODE_L: return Key::L;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER: return Key::Enter;
    case SDL_SCANCODE_Z: return Key::Z;
    case SDL_SCANCODE_X: return Key::X;
    case SDL_SCANCODE_C: return Key::C;
    case SDL_SCANCODE_V: return Key::V;
    case SDL_SCANCODE_B: return Key::B;
    case SDL_SCANCODE_N: return Key::N;
    case SDL_SCANCODE_M: return Key::M;
    case SDL_SCANCODE_SPACE: return Key::Space;
    case SDL_SCANCODE_LSHIFT:
    case SDL_SCANCODE_RSHIFT: return Key::Shift;
    case SDL_SCANCODE_LCTRL: return Key::Ctrl;
    case SDL_SCANCODE_LALT: return Key::Alt;
    // fn and sym have no PC key of their own.
    case SDL_SCANCODE_CAPSLOCK:
    case SDL_SCANCODE_RALT: return Key::Fn;
    case SDL_SCANCODE_RCTRL:
    case SDL_SCANCODE_SEMICOLON: return Key::Sym;
    case SDL_SCANCODE_ESCAPE: return Key::Esc;
    case SDL_SCANCODE_TAB: return Key::Tab;
    case SDL_SCANCODE_INSERT: return Key::Talk;
    default: return Key::None;
  }
}

Key arrowKeyFor(SDL_Scancode sc) {
  switch (sc) {
    case SDL_SCANCODE_UP: return Key::F;
    case SDL_SCANCODE_LEFT: return Key::Z;
    case SDL_SCANCODE_DOWN: return Key::X;
    case SDL_SCANCODE_RIGHT: return Key::C;
    default: return Key::None;
  }
}

}  // namespace og::sim
