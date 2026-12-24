// Text entry mode (UI_SPEC 5.4): patch names, tags, lyrics, file names.
// Only while it runs do keys mean characters. Shift gives capitals and the
// symbols above the digits; sym gives the second legends of the key sticker.
// The cursor moves with fn + Z / C (fn + F / X are free), DEL deletes the
// character before the cursor, ENTER confirms, ESC cancels.
#pragma once

#include <cstddef>
#include <string>

#include "input/input.h"

namespace og::ui {

class TextInput {
 public:
  enum class State { Editing, Done, Cancelled };

  void begin(const std::string& text, size_t maxBytes = 64);
  // Applies one key action (Press / Repeat; Release is ignored).
  State handle(const KeyAction& a);
  const std::string& text() const { return text_; }
  size_t cursor() const { return cursor_; }  // byte offset, on a character boundary
  // v0.98.0.1: the text with `caret` put in at the cursor (fields that show
  // the caret as a character). The caret is drawn where the cursor is, never
  // just at the end.
  std::string withCaret(const char* caret = "|") const {
    std::string t = text_;
    t.insert(cursor_ <= t.size() ? cursor_ : t.size(), caret);
    return t;
  }
  bool active() const { return active_; }

  // The character a key types with these modifiers (0 = none).
  static char charFor(Key k, uint8_t mods);

 private:
  std::string text_;
  std::string original_;
  size_t cursor_ = 0;
  size_t max_ = 64;
  bool active_ = false;
};

}  // namespace og::ui
