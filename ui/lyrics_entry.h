// The lyrics entry of the VOICE screen: ROMAJI, and ENGLISH read into romaji
// (app/lyrics_en.h). It holds what is typed; the patch changes only when
// handle() says Done, and then to text().
//
//   ROMAJI   ENTER confirms, ESC leaves the lyrics as they were (as before),
//            fn + DEL goes back to the lyrics before the last confirmation
//            (again: forward).
//   ENGLISH  ENTER puts the reading into ROMAJI, where it can be corrected and
//            confirmed; ESC there comes back to the English. Words that do not
//            fit are told first; ENTER again takes the ones that fit.
//   TAB      switches between the two. Nothing typed is lost.
//
// UI thread only (it allocates memory).
#pragma once

#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "gfx/font.h"
#include "gfx/theme.h"
#include "input/text_input.h"
#include "lyrics_en.h"

namespace og::ui {

class LyricsEntry {
 public:
  enum class Result { Editing, Done, Cancelled };

  void begin(const std::string& current);  // `current`: the patch's romaji
  Result handle(const KeyAction& a);
  bool active() const { return active_; }

  bool english() const { return english_; }
  const std::string& text() const { return english_ ? en_.text() : romaji_.text(); }
  const EnglishLyrics& reading() const { return reading_; }  // of the English text
  bool overAsked() const { return overAsk_; }                // ENTER was pressed over the limit
  bool fromEnglish() const { return fromEnglish_; }          // ROMAJI holds a converted text
  bool canUndo() const;                                      // fn + DEL has something to go back to

  // The keys that work now, for the row of the soft keys: "TAB", "切替", ...
  struct KeyHint {
    std::string key, what;
  };
  std::vector<KeyHint> hints() const;
  // The line at the bottom of the panel; `warn`: in the warning colour.
  std::string note(bool* warn = nullptr) const;

  void draw(Canvas& c, Fonts& f, const theme::Accent& ac) const;
  void drawKeys(Canvas& c, Fonts& f) const;

 private:
  void convert();   // ENTER in ENGLISH
  void backToEnglish();
  void undo();

  enum class Told { Nothing, Undone, Redone, NoUndo, NoWords };

  TextInput romaji_, en_;
  EnglishLyrics reading_;
  std::string current_;          // the patch's lyrics when the entry was opened
  std::string romajiBefore_;     // ROMAJI's text before the conversion
  std::string enConfirmed_, enConfirmedRomaji_;  // the last English that was confirmed, and as what
  std::string undoBefore_, undoAfter_;           // the last confirmation
  bool undoValid_ = false;
  bool active_ = false, english_ = false, fromEnglish_ = false, overAsk_ = false;
  Told told_ = Told::Nothing;
};

}  // namespace og::ui
