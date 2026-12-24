// A key script (v0.98.0.1): the program presses keys by itself, for checks
// that have to be the same every time (on the device: without hands).
//
//   --script "tab tab sym+n 7 7 7 fn+z fn+z shot wait:500 quit"
//
// Words, separated by spaces:
//   KEY             a key pressed and released (names as ui::keyName: 1 .. 0,
//                   q .. m, del, enter, space, esc, tab, fn, sym, shift, ctrl, alt)
//   MOD+KEY         KEY with MOD held (several: fn+shift+z)
//   KEY*N           N times (tab*8, fn+z*3)
//   KEY~MS          held MS ms (esc~1200: ESC held, v0.98.3)
//   shot            a screenshot (to --shots)
//   wait:MS         wait
//   quit            end the program
#pragma once

#include <string>
#include <vector>

#include "input/keys.h"

namespace og::platform {

struct ScriptStep {
  enum class Kind { Tap, Shot, Wait, Quit };
  Kind kind = Kind::Tap;
  og::ui::Key key = og::ui::Key::None;
  std::vector<og::ui::Key> mods;  // held around the key
  double waitMs = 0.0;
  double holdMs = 0.0;  // v0.98.3: KEY~MS holds the key MS ms (0: a tap, 60 ms)
};

// False with `error` (the word that was not understood).
bool parseKeyScript(const std::string& text, std::vector<ScriptStep>& out, std::string* error = nullptr);

}  // namespace og::platform
