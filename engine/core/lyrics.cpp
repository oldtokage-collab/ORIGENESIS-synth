#include "core/lyrics.h"

#include <cctype>
#include <algorithm>
#include <cstring>

namespace og {
namespace {

// Validates one UTF-8 codepoint starting at `s[p]`. Returns its byte length
// (1..4) if valid, or 0 for an invalid/truncated byte sequence.
size_t utf8SeqLen(const char* s, size_t n, size_t p) {
  if (p >= n) return 0;
  const unsigned char b0 = static_cast<unsigned char>(s[p]);
  if (b0 < 0x80u) return 1;
  if ((b0 & 0xE0u) == 0xC0u) {
    if (p + 1 >= n || b0 < 0xC2u) return 0;
    const unsigned char b1 = static_cast<unsigned char>(s[p + 1]);
    return (b1 & 0xC0u) == 0x80u ? 2 : 0;
  }
  if ((b0 & 0xF0u) == 0xE0u) {
    if (p + 2 >= n) return 0;
    const unsigned char b1 = static_cast<unsigned char>(s[p + 1]);
    const unsigned char b2 = static_cast<unsigned char>(s[p + 2]);
    if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u) return 0;
    if (b0 == 0xE0u && b1 < 0xA0u) return 0;  // overlong
    if (b0 == 0xEDu && b1 >= 0xA0u) return 0;  // UTF-16 surrogate
    return 3;
  }
  if ((b0 & 0xF8u) == 0xF0u) {
    if (p + 3 >= n || b0 > 0xF4u) return 0;
    const unsigned char b1 = static_cast<unsigned char>(s[p + 1]);
    const unsigned char b2 = static_cast<unsigned char>(s[p + 2]);
    const unsigned char b3 = static_cast<unsigned char>(s[p + 3]);
    if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u) return 0;
    if (b0 == 0xF0u && b1 < 0x90u) return 0;  // overlong
    if (b0 == 0xF4u && b1 > 0x8Fu) return 0;  // > U+10FFFF
    return 4;
  }
  return 0;
}

// Copies at most `maxBytes` bytes of valid UTF-8 into `dst`, never splitting a
// multi-byte UTF-8 sequence and dropping any malformed bytes so JSON dump can
// never fail on broken UTF-8.
void copyUtf8Safe(char* dst, size_t maxBytes, const char* s) {
  if (!s || maxBytes == 0) return;
  const size_t n = std::strlen(s);
  size_t out = 0;
  size_t p = 0;
  while (p < n) {
    const size_t len = utf8SeqLen(s, n, p);
    if (len == 0) {
      ++p;  // drop malformed byte
      continue;
    }
    if (out + len > maxBytes) break;
    std::memcpy(dst + out, s + p, len);
    out += len;
    p += len;
  }
  dst[out] = '\0';
}

int vowelIndex(char c) {
  switch (c) {
    case 'a': return 0;
    case 'i': return 1;
    case 'u': return 2;
    case 'e': return 3;
    case 'o': return 4;
    default: return -1;
  }
}

bool isVowel(char c) { return vowelIndex(c) >= 0; }

struct Prefix {
  const char* text;
  Consonant c;
  bool palatal;
};
// Longest first. Kunrei spellings map to the Hepburn sounds (sy = sh,
// ty = ch, zy / jy = j); l = r, v = b, c = k.
const Prefix kPrefixes[] = {
    {"sh", Consonant::Sh, false}, {"ch", Consonant::Ch, false}, {"ts", Consonant::Ts, false},
    {"dz", Consonant::Z, false},  {"ky", Consonant::K, true},   {"gy", Consonant::G, true},
    {"ny", Consonant::N, true},   {"hy", Consonant::H, true},   {"by", Consonant::B, true},
    {"py", Consonant::P, true},   {"my", Consonant::M, true},   {"ry", Consonant::R, true},
    {"sy", Consonant::Sh, false}, {"ty", Consonant::Ch, false}, {"cy", Consonant::Ch, false},
    {"fy", Consonant::F, true},   {"zy", Consonant::J, false},  {"jy", Consonant::J, false},  {"dy", Consonant::J, false},
    {"j", Consonant::J, false},   {"k", Consonant::K, false},   {"g", Consonant::G, false},
    {"s", Consonant::S, false},   {"z", Consonant::Z, false},   {"t", Consonant::T, false},
    {"d", Consonant::D, false},   {"n", Consonant::N, false},   {"h", Consonant::H, false},
    {"f", Consonant::F, false},   {"b", Consonant::B, false},   {"p", Consonant::P, false},
    {"m", Consonant::M, false},   {"y", Consonant::Y, false},   {"r", Consonant::R, false},
    {"w", Consonant::W, false},   {"l", Consonant::R, false},   {"v", Consonant::B, false},
    {"c", Consonant::K, false},
};

// Kunrei / Hepburn differences that depend on the vowel: si = shi,
// ti = chi, tu = tsu, hu = fu, zi / di = ji, du = zu. Not hyu: that is ひゅ,
// and ふゅ is written fyu (both were ふゅ, and fyu unreadable, before).
Consonant adjust(Consonant c, int vowel, bool palatal) {
  if (vowel == 1 && c == Consonant::S) return Consonant::Sh;
  if (vowel == 1 && c == Consonant::T) return Consonant::Ch;
  if (vowel == 2 && c == Consonant::T) return Consonant::Ts;
  if (vowel == 2 && c == Consonant::H && !palatal) return Consonant::F;
  if (vowel == 1 && (c == Consonant::Z || c == Consonant::D)) return Consonant::J;
  if (vowel == 2 && c == Consonant::D) return Consonant::Z;
  return c;
}

// v0.95.1 (SPEC 6.10, 19 #82): the spellings of the Japanese IMEs for the
// sounds the two systems cannot write: thi = てぃ, dhi = でぃ, twu = とぅ,
// dwu = どぅ, swi = すぃ, zwi = ずぃ, thu = てゅ, dhu = でゅ. Read as written
// (no Kunrei / Hepburn change); ti = ち and the others stay as they were.
struct Special {
  const char* text;
  Consonant c;
  uint8_t vowel;
  bool palatal;
};
const Special kSpecial[] = {
    {"thi", Consonant::T, 1, false}, {"dhi", Consonant::D, 1, false}, {"twu", Consonant::T, 2, false},
    {"dwu", Consonant::D, 2, false}, {"swi", Consonant::S, 1, false}, {"zwi", Consonant::Z, 1, false},
    {"thu", Consonant::T, 2, true},  {"dhu", Consonant::D, 2, true},
};

// Splits one word into syllables (morae). `wordStart` is the byte offset of
// `w` in the original input string; `spans` (optional) records byte spans of
// unreadable characters and trailing stray geminates.
void parseWord(const std::string& w, size_t wordStart, std::vector<Syllable>& out, std::vector<std::string>* errors,
               std::vector<LyricsErrorSpan>* spans) {
  size_t p = 0;
  uint8_t pendingFlags = 0;  // っ waiting for its syllable
  while (p < w.size()) {
    const char c = w[p];
    if (c == '-') {
      Syllable s;
      s.flags = kLong;
      out.push_back(s);
      ++p;
      continue;
    }
    if (c == '\'') {
      ++p;
      continue;
    }
    // ん: n before a consonant (other than y), an apostrophe or the end.
    if (c == 'n') {
      const char n1 = p + 1 < w.size() ? w[p + 1] : '\0';
      if (n1 == '\0' || (!isVowel(n1) && n1 != 'y')) {
        Syllable s;
        s.consonant = Consonant::None;
        s.vowel = kVowelN;
        out.push_back(s);
        ++p;
        if (n1 == '\'') ++p;
        // "nn" = one ん, unless the second n starts a syllable (konnichiwa).
        if (n1 == 'n') {
          const char n2 = p + 1 < w.size() ? w[p + 1] : '\0';
          if (!isVowel(n2) && n2 != 'y') ++p;
        }
        continue;
      }
    }
    // っ: a doubled consonant (kk, tt, ss, pp, ...) or "tch".
    if (!isVowel(c) && c != 'n' && p + 1 < w.size() && (w[p + 1] == c || (c == 't' && w[p + 1] == 'c'))) {
      pendingFlags |= kGeminate;
      ++p;
      continue;
    }
    // v0.95.1: the IME spellings first.
    bool special = false;
    for (const Special& sp : kSpecial) {
      if (w.compare(p, 3, sp.text) != 0) continue;
      Syllable s;
      s.consonant = sp.c;
      s.vowel = sp.vowel;
      s.flags = static_cast<uint8_t>(pendingFlags | (sp.palatal ? kPalatal : 0));
      pendingFlags = 0;
      out.push_back(s);
      p += 3;
      special = true;
      break;
    }
    if (special) continue;
    // Consonant prefix, then a vowel.
    Consonant cons = Consonant::None;
    bool palatal = false;
    size_t len = 0;
    if (!isVowel(c)) {
      for (const Prefix& pr : kPrefixes) {
        const size_t n = std::strlen(pr.text);
        if (w.compare(p, n, pr.text) == 0 && p + n < w.size() && isVowel(w[p + n])) {
          cons = pr.c;
          palatal = pr.palatal;
          len = n;
          break;
        }
      }
      if (len == 0) {
        const size_t clen = utf8SeqLen(w.data(), w.size(), p);
        if (clen > 0) {
          const unsigned char b0 = static_cast<unsigned char>(w[p]);
          const std::string tok = (clen == 1 && (b0 < 0x20u || b0 == 0x7Fu)) ? std::string("?") : w.substr(p, clen);
          const std::string msg = "cannot read '" + tok + "' in '" + w + "'";
          if (errors) errors->push_back(msg);
          if (spans) spans->push_back({static_cast<int>(wordStart + p), static_cast<int>(clen), msg});
          p += clen;
        } else {
          const std::string msg = "cannot read '?'";
          if (errors) errors->push_back(msg);
          if (spans) spans->push_back({static_cast<int>(wordStart + p), 1, msg});
          ++p;
        }
        continue;
      }
    }
    const int v = vowelIndex(w[p + len]);
    Syllable s;
    s.consonant = adjust(cons, v, palatal);
    s.vowel = static_cast<uint8_t>(v);
    s.flags = static_cast<uint8_t>(pendingFlags | (palatal ? kPalatal : 0));
    // sha / cha / ja are palatal by nature; ji / chi / shi too.
    pendingFlags = 0;
    out.push_back(s);
    p += len + 1;
  }
  if (pendingFlags) {
    const std::string msg = "'" + w + "' ends with a doubled consonant";
    if (errors) errors->push_back(msg);
    if (spans && !w.empty()) spans->push_back({static_cast<int>(wordStart + w.size() - 1), 1, msg});
  }
}

// Kana of consonant + vowel (a i u e o), in Consonant order.
const char* const kKana[kConsonantCount][5] = {
    {"あ", "い", "う", "え", "お"},            // None
    {"か", "き", "く", "け", "こ"},            // K
    {"が", "ぎ", "ぐ", "げ", "ご"},            // G
    {"さ", "すぃ", "す", "せ", "そ"},          // S
    {"しゃ", "し", "しゅ", "しぇ", "しょ"},    // Sh
    {"ざ", "ずぃ", "ず", "ぜ", "ぞ"},          // Z
    {"じゃ", "じ", "じゅ", "じぇ", "じょ"},    // J
    {"た", "てぃ", "とぅ", "て", "と"},        // T
    {"つぁ", "つぃ", "つ", "つぇ", "つぉ"},    // Ts
    {"ちゃ", "ち", "ちゅ", "ちぇ", "ちょ"},    // Ch
    {"だ", "でぃ", "どぅ", "で", "ど"},        // D
    {"な", "に", "ぬ", "ね", "の"},            // N
    {"は", "ひ", "ふ", "へ", "ほ"},            // H
    {"ふぁ", "ふぃ", "ふ", "ふぇ", "ふぉ"},    // F
    {"ば", "び", "ぶ", "べ", "ぼ"},            // B
    {"ぱ", "ぴ", "ぷ", "ぺ", "ぽ"},            // P
    {"ま", "み", "む", "め", "も"},            // M
    {"や", "い", "ゆ", "いぇ", "よ"},          // Y
    {"ら", "り", "る", "れ", "ろ"},            // R
    {"わ", "うぃ", "う", "うぇ", "を"},        // W
};
const char* const kSmallYa[5] = {"ゃ", "ぃ", "ゅ", "ぇ", "ょ"};

}  // namespace

void Lyrics::setText(const char* s) {
  text.fill('\0');
  if (s) copyUtf8Safe(text.data(), static_cast<size_t>(kLyricsTextMax - 1), s);
  updateLyrics(*this);
}

namespace {

int parseLyricsImpl(const char* text, std::array<Syllable, kMaxSyllables>& out, std::vector<std::string>* errors,
                    std::vector<LyricsErrorSpan>* spans, bool* truncated) {
  std::vector<Syllable> all;
  std::string word;
  size_t wordStart = 0;
  auto flush = [&] {
    if (word.empty()) return;
    std::vector<Syllable> syl;
    parseWord(word, wordStart, syl, errors, spans);
    // One syllable + ん in one word: the ん is its ending ("kon").
    if (syl.size() == 2 && syl[1].vowel == kVowelN && syl[1].consonant == Consonant::None && syl[0].vowel != kVowelN &&
        !(syl[0].flags & kLong)) {
      syl[0].flags |= kCodaN;
      syl.pop_back();
    }
    all.insert(all.end(), syl.begin(), syl.end());
    word.clear();
  };
  const char* base = text ? text : "";
  for (size_t idx = 0; base[idx]; ++idx) {
    const unsigned char raw = static_cast<unsigned char>(base[idx]);
    const char c = raw < 0x80u ? static_cast<char>(std::tolower(raw)) : base[idx];
    if (raw < 0x80u && (std::isspace(raw) || c == ',' || c == '.' || c == '/')) {
      flush();
    } else {
      if (word.empty()) wordStart = idx;
      word += c;
    }
  }
  flush();
  const bool over = static_cast<int>(all.size()) > kMaxSyllables;
  if (truncated) *truncated = over;
  if (over && errors) {
    errors->push_back("more than " + std::to_string(kMaxSyllables) + " syllables, rest ignored");
  }
  int n = 0;
  uint8_t prevVowel = 0;
  for (const Syllable& s0 : all) {
    if (n >= kMaxSyllables) break;
    Syllable s = s0;
    if (s.flags & kLong) s.vowel = prevVowel;  // ー: the previous vowel (a at the start)
    prevVowel = s.vowel;
    out[static_cast<size_t>(n++)] = s;
  }
  for (int i = n; i < kMaxSyllables; ++i) out[static_cast<size_t>(i)] = Syllable{};
  return n;
}

}  // namespace

int parseLyrics(const char* text, std::array<Syllable, kMaxSyllables>& out, std::vector<std::string>* errors) {
  return parseLyricsImpl(text, out, errors, nullptr, nullptr);
}

LyricsPreview parseLyricsDetailed(const char* text) {
  LyricsPreview pv;
  pv.count = parseLyricsImpl(text, pv.syllables, nullptr, &pv.skipped, &pv.truncated);
  return pv;
}

void updateLyrics(Lyrics& l) {
  l.text[kLyricsTextMax - 1] = '\0';
  if (!isValidLyricsEnd(static_cast<int>(l.end))) l.end = LyricsEnd::Loop;
  l.count = parseLyrics(l.text.data(), l.syllables);
}

std::string syllableKana(const Syllable& s) {
  std::string k;
  if (s.flags & kGeminate) k += "っ";
  if (s.flags & kLong) {
    k += "ー";
  } else if (s.vowel == kVowelN) {
    k += "ん";
  } else if ((s.flags & kPalatal) && (s.consonant == Consonant::T || s.consonant == Consonant::D)) {
    k += s.consonant == Consonant::T ? "て" : "で";  // v0.95.1: てゅ / でゅ (not てぃゅ)
    k += kSmallYa[s.vowel];
  } else if ((s.flags & kPalatal) && s.consonant == Consonant::F) {
    k += "ふ";  // ふゅ (not ふぃゅ)
    k += kSmallYa[s.vowel];
  } else if (s.flags & kPalatal) {
    k += kKana[static_cast<int>(s.consonant)][1];  // the i-column kana, then a small ya / yu / yo
    k += kSmallYa[s.vowel];
  } else {
    k += kKana[static_cast<int>(s.consonant)][s.vowel];
  }
  if (s.flags & kCodaN) k += "ん";
  return k;
}


std::string syllableRomaji(const Syllable& s) {
  // Hepburn, as the screen shows it outside Japanese (v0.95): "ko", "n",
  // "kka" (geminate), "-" (long), "kya", "kon".
  static const char* const kCons[kConsonantCount] = {"",  "k", "g", "s", "sh", "z", "j", "t", "ts", "ch",
                                                      "d", "n", "h", "f", "b",  "p", "m", "y", "r",  "w"};
  static const char kVowels[5] = {'a', 'i', 'u', 'e', 'o'};
  if (s.flags & kLong) return "-";
  if (s.vowel == kVowelN) return "n";
  std::string c = kCons[static_cast<int>(s.consonant)];
  if (s.consonant == Consonant::H && s.vowel == 2 && !(s.flags & kPalatal)) c = "f";  // ふ = fu
  // v0.95.1: the sounds written with the IME spellings, so the text reads back
  // to the same syllable (ti would be ち).
  std::string ime;
  const bool pal = (s.flags & kPalatal) != 0;
  if (s.consonant == Consonant::T && s.vowel == 1 && !pal) ime = "thi";
  else if (s.consonant == Consonant::D && s.vowel == 1 && !pal) ime = "dhi";
  else if (s.consonant == Consonant::T && s.vowel == 2 && !pal) ime = "twu";
  else if (s.consonant == Consonant::D && s.vowel == 2 && !pal) ime = "dwu";
  else if (s.consonant == Consonant::S && s.vowel == 1 && !pal) ime = "swi";
  else if (s.consonant == Consonant::Z && s.vowel == 1 && !pal) ime = "zwi";
  else if (s.consonant == Consonant::T && s.vowel == 2 && pal) ime = "thu";
  else if (s.consonant == Consonant::D && s.vowel == 2 && pal) ime = "dhu";
  if (!ime.empty()) {
    std::string r;
    if (s.flags & kGeminate) r += ime[0];
    r += ime;
    if (s.flags & kCodaN) r += 'n';
    return r;
  }
  std::string r;
  if ((s.flags & kGeminate) && !c.empty()) r += (c == "ch" ? 't' : c[0]);
  r += c;
  if (s.flags & kPalatal) r += 'y';
  r += kVowels[std::min<int>(s.vowel, 4)];
  if (s.flags & kCodaN) r += 'n';
  return r;
}
std::string lyricsKana(const Lyrics& l) {
  std::string out;
  for (int i = 0; i < l.count; ++i) {
    if (i) out += ' ';
    out += syllableKana(l.syllables[static_cast<size_t>(i)]);
  }
  return out;
}

}  // namespace og
