// English words -> the romaji the VOICE mode sings.
//
// Everything here is written by hand for ORIGENESIS: reading rules and a small
// table of words the rules cannot read. No external dictionary or library.
//
// Runs only when the player asks for it, on the caller's (UI or web) thread:
// it allocates memory, so never call it from the audio thread. The engine and
// the patch format know nothing about English; a patch keeps the romaji only.
#pragma once

#include <string>
#include <vector>

namespace og {

enum class EnglishSource {
  Rule,        // read by the rules
  Table,       // the word (or its stem) is in the table of exceptions
  Spelled,     // no vowel letter: read letter by letter ("DJ")
  Number,      // digits
  Unreadable,  // nothing in it can be read (other scripts, symbols)
};

struct EnglishWord {
  int start = 0;  // byte offset in the input
  int len = 0;    // byte length in the input
  std::string romaji;  // "he ddo"; empty when unreadable
  EnglishSource source = EnglishSource::Rule;
};

struct EnglishLyrics {
  std::vector<EnglishWord> words;
  std::string romaji;   // every word, separated by spaces
  int syllables = 0;    // of `romaji`, also past the limit
  // What a patch can hold: whole words only, at most kMaxSyllables syllables
  // and kLyricsTextMax - 1 bytes.
  std::string fitting;
  int fittingWords = 0;       // number of entries of `words` in `fitting`
  bool overSyllables = false;
  bool overBytes = false;
};

EnglishLyrics englishToRomaji(const std::string& text);

// One word (letters and apostrophes, any case) -> romaji syllables.
std::string englishWordToRomaji(const std::string& word, EnglishSource* source = nullptr);

// The words of the exception table, for the size check and the tools.
std::vector<std::string> englishTableWords();

}  // namespace og
