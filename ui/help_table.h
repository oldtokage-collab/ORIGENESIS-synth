// The one table of the keys (v0.99.34, UI_SPEC 15): the scenes of the screens,
// the keys that work there and what they do. The help screen (help.cpp) shows
// it, og_help writes it as lists for the manual (docs/keys/), and
// tests/test_help.cpp checks it against the running screens. The sentences are
// in the language files as "help.<text>"; here are only their ids.
//
// The soft keys are found by their labels: which ones are shown, and in what
// order, the screens say (App::softKeys()), so the help cannot name one that
// is not there. When a key changes what it does, its sentence is changed in
// the four language files.
#pragma once

#include <string>

namespace og::ui {

// An entry that holds only with one setting of SET > KEYBOARD.
enum class HelpWhen : unsigned char { Always, GlitchHold, GlitchToggle, TapeHold, TapeToggle };

struct HelpKey {
  const char* keys;  // the key caps, "|" between two: "N|M"
  const char* text;  // "k.octave" -> the sentence "help.k.octave"
  HelpWhen when = HelpWhen::Always;
};
struct HelpSoft {
  const char* label;  // as the screen shows it: "CUTOFF"
  const char* text;   // "s.filter.cutoff"
  HelpWhen when = HelpWhen::Always;
};
struct HelpList {
  const char* id;
  const HelpKey* keys;
  int count;
};
struct HelpGroup {
  const char* id;
  const HelpSoft* softs;
  int count;
};
struct HelpScene {
  const char* id;
  const char* title;      // "{0} › SOURCE › VA": {0} the channel, {1} the slot
  const char* keys;       // a HelpList
  const char* pagesKeys;  // ... while the column / row of the pages has the keys
  const char* softs;      // HelpGroups, a space between two; "": none works here
  const char* note;       // "help.<note>" on a page of its own; "": none
};

const HelpScene* helpScenes(int* count);
int helpScene(const char* id);  // the index, -1: none
const HelpList* helpList(const char* id);
const HelpGroup* helpGroups(int* count);
const HelpGroup* helpGroup(const std::string& id);
HelpList helpAny();  // on every screen
HelpList helpFn();   // with fn held
constexpr bool helpHolds(HelpWhen w, bool glitchToggle, bool tapeToggle) {
  return w == HelpWhen::Always || (w == HelpWhen::GlitchHold && !glitchToggle) || (w == HelpWhen::GlitchToggle && glitchToggle) ||
         (w == HelpWhen::TapeHold && !tapeToggle) || (w == HelpWhen::TapeToggle && tapeToggle);
}
// The text id of the soft key `label` in scene `s`; nullptr: not in the table.
const char* helpSoftText(const HelpScene& s, const std::string& label, bool glitchToggle, bool tapeToggle);

}  // namespace og::ui
