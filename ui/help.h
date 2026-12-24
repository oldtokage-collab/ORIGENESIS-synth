// The help screen's pictures (fn + H, v0.99.34, UI_SPEC 15): over the screen
// as it was, page 1 the keys of this screen with what each soft key changes
// right over it, then how to read the screen (where there is a note), the keys
// that work on every screen and the keys with fn. What they say is in
// help_table.cpp and the language files; app_help.cpp opens, turns and closes it.
#pragma once

#include <array>
#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "gfx/font.h"

namespace og::ui {

// Where the help was opened: all a page depends on.
struct HelpState {
  int scene = -1;         // help_table.h
  char channel = 'A';
  int slot = 1;           // SLOT 1 / 2
  bool pages = false;     // the page column / row has the keys
  bool keys = false;      // an edit screen's keyboard mode (KEYS)
  std::array<std::string, 5> softs{};  // the labels shown over 4 .. 8
  bool glitchToggle = false, tapeToggle = false;  // SET > KEYBOARD
  Color color = 0;
  bool operator==(const HelpState& o) const {
    return scene == o.scene && channel == o.channel && slot == o.slot && pages == o.pages && keys == o.keys &&
           softs == o.softs && glitchToggle == o.glitchToggle && tapeToggle == o.tapeToggle && color == o.color;
  }
  bool operator!=(const HelpState& o) const { return !(*this == o); }
};

int helpPages(const HelpState& s);  // 3, or 4 with a note
// Draws page `page` (0 ..) over the body of `c`. `misfits` (tests): a line for
// every sentence that is cut or missing.
void drawHelp(Canvas& c, Fonts& f, const HelpState& s, int page, std::vector<std::string>* misfits = nullptr);

}  // namespace og::ui
