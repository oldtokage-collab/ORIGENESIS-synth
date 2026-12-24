// Lyrics for the VOICE mode (SPEC 6.10, v0.80): Japanese syllables written in
// romaji (Hepburn or Kunrei), sung one syllable per key press.
//
// The patch stores the text as written; the syllables are derived from it
// (parseLyrics(), called by sanitize()), so the internal codes below are not
// stored anywhere and may change.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace og {

inline constexpr int kMaxSyllables = 64;
inline constexpr int kLyricsTextMax = 384;  // bytes of romaji text (with the terminating 0)

// Consonant of a syllable (internal; see voice_phonemes.cpp for the sounds).
enum class Consonant : uint8_t {
  None, K, G, S, Sh, Z, J, T, Ts, Ch, D, N, H, F, B, P, M, Y, R, W,
};
inline constexpr int kConsonantCount = 20;

// Vowels 0..4 = a i u e o (the VOICE vowel order); kVowelN = the syllabic ん.
inline constexpr uint8_t kVowelN = 5;

enum SyllableFlags : uint8_t {
  kGeminate = 1,  // っ before the consonant (a short silence)
  kCodaN = 2,     // ends with ん: sung when the key is released ("kon")
  kLong = 4,      // ー: the previous vowel, no consonant
  kPalatal = 8,   // ky, gy, ny, hy, by, py, my, ry: from the "i" mouth into the vowel
};

struct Syllable {
  Consonant consonant = Consonant::None;
  uint8_t vowel = 0;  // 0..4, or kVowelN
  uint8_t flags = 0;
  bool operator==(const Syllable& o) const {
    return consonant == o.consonant && vowel == o.vowel && flags == o.flags;
  }
};

// What happens after the last syllable (stored in patches: append only).
enum class LyricsEnd : uint8_t { Loop = 0, Stop = 1 };
inline constexpr int kLyricsEndCount = 2;
constexpr bool isValidLyricsEnd(int v) { return v >= 0 && v < kLyricsEndCount; }

// Part of the patch (trivially copyable). One per patch: every VOICE
// channel sings the same syllable (SPEC 19 decision 53).
struct Lyrics {
  std::array<char, kLyricsTextMax> text{};  // romaji as written
  LyricsEnd end = LyricsEnd::Loop;
  // Derived from `text` by parseLyrics() (not stored).
  int count = 0;
  std::array<Syllable, kMaxSyllables> syllables{};
  void setText(const char* s);
  bool empty() const { return count == 0; }
  bool sameSyllables(const Lyrics& o) const {
    if (count != o.count || end != o.end) return false;
    for (int i = 0; i < count; ++i) {
      if (!(syllables[static_cast<size_t>(i)] == o.syllables[static_cast<size_t>(i)])) return false;
    }
    return true;
  }
};

// Romaji -> syllables. Words are separated by spaces; a word without spaces
// is split into syllables ("konnichiwa" = ko n ni chi wa). A word that is one
// syllable plus ん ("kon") keeps the ん as its ending. "n" / "nn" / "n'" = ん,
// a doubled consonant = っ ("kitte", "matcha"), "-" = ー. Unknown letters are
// skipped and reported in `errors`. At most kMaxSyllables.
int parseLyrics(const char* text, std::array<Syllable, kMaxSyllables>& out, std::vector<std::string>* errors = nullptr);

// v0.99.24: detailed parse result with byte spans of skipped characters (used by
// Web live syllable preview so the parsing rules live only in C++).
struct LyricsErrorSpan {
  int start = 0;  // UTF-8 byte offset in the input string
  int len = 0;    // UTF-8 byte length
  std::string message;
};
struct LyricsPreview {
  int count = 0;
  bool truncated = false;  // true when input had more than kMaxSyllables
  std::array<Syllable, kMaxSyllables> syllables{};
  std::vector<LyricsErrorSpan> skipped;
};
LyricsPreview parseLyricsDetailed(const char* text);
// Re-derives the syllables of `l` from its text.
void updateLyrics(Lyrics& l);

// Hiragana (UTF-8) of a syllable, for display ("こ", "ん", "っ", "きゃ", "ー").
std::string syllableKana(const Syllable& s);
std::string lyricsKana(const Lyrics& l);  // all syllables, separated by spaces
// Romaji (Hepburn) of a syllable, for the screen in other languages (v0.95).
std::string syllableRomaji(const Syllable& s);

}  // namespace og
