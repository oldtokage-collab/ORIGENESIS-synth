// English -> romaji for the VOICE lyrics. See lyrics_en.h.
//
// Two steps: spelling -> sounds (the exception table, compounds, endings, then
// the letter rules), and sounds -> Japanese syllables written in romaji.
//
// Sound codes (one character each):
//   consonants  p b t d k g f v s z m n l r w y h
//               T = th (thin), D = th (this), S = sh, Z = the s of vision,
//               C = ch, J = j / dg
//   short       a (cat), U (cup), e (bed), i (big), o (hot), u (good)
//   long        A (car), I (see), O (go, call), W (moon), Y (new), E (name)
//               @ = the weak a of "river", "again", "bird"
//   two parts   2 = e i (day), 3 = a i (my), 4 = a u (now), 5 = o i (boy),
//               6 = i a (here), 7 = e a (there), 8 = a i ya (fire),
//               9 = a wa (our), Q = o a (door)
//   marks       % = small tsu before the next consonant, + = an ending starts,
//               | = the next word of a compound starts
// A stop after a short vowel gets the small tsu (not -> no tto) when it ends
// the word, a part of a compound or the stem before an ending.
#include "lyrics_en.h"

#include <array>
#include <cctype>
#include <cstring>

#include "core/lyrics.h"

namespace og {
namespace {

struct Entry {
  const char* word;
  const char* sounds;  // "=..." is romaji as it is
};
const Entry kTable[] = {
#include "lyrics_en_table.inc"
};

// Words that build compounds with each other (sunlight, something, outside).
const char* const kParts[] = {
    "some", "any",  "every", "no",    "thing", "one",   "where", "body",  "time",  "times", "day",   "night",
    "sun",  "moon", "star",  "light", "fire",  "rain",  "snow",  "wind",  "water", "earth", "sky",   "life",
    "out",  "over", "up",    "down",  "back",  "with",  "side",  "land",  "line",  "way",   "ways",  "road",
    "my",   "your", "it",    "our",   "self",  "selves", "heart", "love", "dream", "sweet", "beat",  "home",
    "work", "made", "room",  "bed",   "ball",  "book",  "ground", "fall", "drop",  "bow",   "flower", "girl",
    "boy",  "man",  "men",   "woman", "black", "blue",  "bird",  "board", "hand",  "head",  "phone", "sound",
    "bye",   "mid",   "good",  "break", "broken", "child", "hood", "friend",
    "foot", "step",  "butter", "fly",  "run",  "away",   "far",   "hide", "flake", "how",
    "them", "him",   "her",   "week",  "end",   "what",  "when",  "who",   "which", "wonder", "under",
    "door", "honey", "hour",  "glass", "walk",  "suit",  "load",  "form", "bass",  "data",  "base",  "rocket",
    "wild", "wave",  "wall",  "flower", "fire", "bubble", "time",  "bomb", "gum",    "length",   "track", "net",   "web",  "after", "noon", "play", "ever",  "more",  "less",  "town",  "wave",  "space", "ship",  "stage",
};

const char* tableSounds(const std::string& w) {
  for (const Entry& e : kTable) {
    if (w == e.word) return e.sounds;
  }
  return nullptr;
}

bool isPart(const std::string& w) {
  for (const char* p : kParts) {
    if (w == p) return true;
  }
  return false;
}

bool in(char c, const char* set) { return c != '\0' && std::strchr(set, c) != nullptr; }
bool vowelLetter(char c) { return in(c, "aeiou"); }
bool vowelSound(char c) { return in(c, "aUeiouAIOWYE@23456789Q"); }
bool shortSound(char c) { return in(c, "aUeiou"); }
bool endsWith(const std::string& w, const char* s) {
  const size_t n = std::strlen(s);
  return w.size() >= n && w.compare(w.size() - n, n, s) == 0;
}
bool startsWith(const std::string& w, const char* s) { return w.compare(0, std::strlen(s), s) == 0; }

bool hasVowel(const std::string& w) { return w.find_first_of("aeiouy") != std::string::npos; }

// Groups of vowel letters, without a silent e at the end: about the number of
// English syllables.
int vowelGroups(const std::string& w) {
  int n = 0;
  bool prev = false;
  for (size_t i = 0; i < w.size(); ++i) {
    const bool v = vowelLetter(w[i]) || (w[i] == 'y' && i > 0);
    if (v && !prev) ++n;
    prev = v;
  }
  const size_t z = w.size();
  if (n > 1 && z >= 2 && w[z - 1] == 'e' && !vowelLetter(w[z - 2]) && !(z >= 3 && w[z - 2] == 'l' && !vowelLetter(w[z - 3]))) --n;
  return n;
}

// ---------------------------------------------------------------------------
// The letter rules: one word, from left to right.
class Speller {
 public:
  explicit Speller(const std::string& word) : w(word), n(word.size()), groups(vowelGroups(word)) {}

  std::string run() {
    while (i < n) {
      const size_t before = i;
      const char c = w[i];
      if (vowelLetter(c) || (c == 'y' && !(i == 0 || (vowelLetter(at(1)) && !consonant(prev()))) )) {
        vowel(c);
        seenVowel = true;
      } else {
        consonantRule(c);
      }
      if (i == before) ++i;  // never stand still
    }
    return out;
  }

 private:
  const std::string& w;
  const size_t n;
  const int groups;
  size_t i = 0;
  bool seenVowel = false;
  std::string out;

  char at(size_t k) const { return i + k < n ? w[i + k] : '\0'; }
  char prev() const { return i > 0 ? w[i - 1] : '\0'; }
  bool has(const char* s) const { return w.compare(i, std::strlen(s), s) == 0; }
  bool rest(const char* s) const { return w.size() - i == std::strlen(s) && has(s); }  // s ends the word
  static bool consonant(char c) { return c >= 'a' && c <= 'z' && !vowelLetter(c); }
  static bool vowelOrY(char c) { return vowelLetter(c) || c == 'y'; }
  void put(const char* s, size_t len) {
    out += s;
    i += len;
  }
  bool lastSound(const char* set) const { return !out.empty() && in(out.back(), set); }
  // The long u: "yu", but only "u" after r l j ch s.
  const char* longU() const {
    if (lastSound("l") && i >= 2 && vowelLetter(w[i - 2])) return "Y";  // value, volume
    return lastSound("rlJCSs") ? "W" : "Y";
  }

  // vowel + consonant + e at the end (name, close), also "the" (breathe).
  bool magicE() const {
    if (consonant(at(1)) && !in(at(1), "xwy") && at(2) == 'e' && i + 3 == n) return true;
    return at(1) == 't' && at(2) == 'h' && at(3) == 'e' && i + 4 == n;
  }
  bool consonantLe() const {  // table, title, noble
    return consonant(at(1)) && at(2) == 'l' && at(3) == 'e' && i + 4 == n;
  }
  bool openSyllable() const {  // vowel + one consonant + vowel
    return consonant(at(1)) && !in(at(1), "xw") && vowelOrY(at(2));
  }

  void vowel(char c) {
    switch (c) {
      case 'a': return ruleA();
      case 'e': return ruleE();
      case 'i': return ruleI();
      case 'o': return ruleO();
      case 'u': return ruleU();
      default: return ruleY();
    }
  }

  void ruleA() {
    if (has("augh")) return put("O", 4);
    if (i == 0 && has("aw") && vowelLetter(at(2))) return put("a", 1);  // awake
    if (has("au") || has("aw")) return put("O", 2);
    if (has("air")) return put(vowelOrY(at(3)) ? "7r" : "7", 3);  // fairy / hair
    if (has("ai") || has("ay")) return put("2", 2);
    if (rest("are")) return put("7", 3);
    if (has("arr")) return put(lastSound("w") ? "or" : "ar", 3);  // warrior / carry
    if (has("ar") && !vowelOrY(at(2))) return put(lastSound("w") && !has("ard") ? "O" : "A", 2);
    if (rest("ary")) return put("arI", 3);
    if (has("ar")) return put(rest("aring") ? "7r" : "ar", 2);
    if (rest("al") && seenVowel) return put("@l", 2);
    if (has("alk")) return put("Ok", 3);
    if (has("alf")) return put("af", 3);
    if (has("alm") && !has("almo")) return put("Am", 3);
    if (rest("all") || has("alt") || has("ald") || has("alw") || has("almo") || has("also") || has("alr")) return put("Ol", rest("all") ? 3 : 2);
    if (rest("alls")) return put("Ol", 3);
    if (has("ange") && i + 4 == n) return put("E", 1);  // strange
    if (rest("aste")) return put("E", 1);
    if ((rest("anger") || has("angero")) && in(prev(), "drm")) return put("E", 1);  // danger, stranger
    if (rest("age") && groups > 1) return put("EJ", 3);  // image, message
    if (magicE()) return put("E", 1);
    if ((rest("able") || rest("acle")) && seenVowel) return put("@", 1);  // adorable, miracle
    if (consonantLe()) return put("E", 1);
    if (i + 1 == n) return put("@", 1);
    if (lastSound("w") && i >= 2 && w[i - 2] == 's') return put("U", 1);     // swan
    if (lastSound("w") && !in(at(1), "gxckv")) return put("o", 1);  // want, wash, quality
    if (openSyllable() && i > 0) {
      const std::string tail = w.substr(i + 2);
      if (tail == "y" || tail == "er" || tail == "en" || tail == "or") return put("E", 1);  // baby, paper, taken, major
      if (tail[0] == 'i' && tail.size() > 1 && vowelLetter(tail[1])) return put("E", 1);  // station
      if (tail == "o" || tail == "sis" || tail == "sic") return put("E", 1);
      if (groups == 1) return put("E", 1);
    }
    return put(seenVowel ? "U" : "a", 1);
  }

  void ruleE() {
    if (has("eau")) return put("Y", 3);
    if (has("eigh")) return put("2", 4);
    if (has("eact")) return put("iakt", 4);  // react
    if (has("ear")) {
      if (consonant(at(3)) && !rest("ears")) return put("@", 3);  // earth, learn
      return put("6", 3);
    }
    if (has("eer")) return put("6", 3);
    if (has("ealth") || has("eaven") || has("eavy") || has("eath") || has("easure") || has("eant")) return put("e", 2);
    if (has("ead") && !rest("eader")) return put("e", 2);
    if (rest("east")) return put("I", 2);
    if (has("ea") || has("ee")) return put("I", 2);
    if (has("ei")) return put(prev() == 'c' ? "I" : "2", 2);
    if (rest("ey")) return put(groups == 1 ? "2" : "I", 2);
    if (has("ew") || has("eu")) return put(longU(), 2);
    if (rest("ere")) return put("6", 3);
    if (has("ery") || has("err") || (has("er") && vowelLetter(at(2)))) return put("er", at(2) == 'r' ? 3 : 2);
    if (has("er")) return put("@", 2);
    if (i + 1 == n) {
      if (!seenVowel) return put("I", 1);  // me, she
      if (prev() == 'e') return put("I", 1);
      return put("", 1);  // silent
    }
    if (magicE()) return put("I", 1);
    if (rest("en") && seenVowel) {  // open, seven / golden, kitchen
      return put(lastSound("pbkfvszT") ? "n" : "en", 2);
    }
    if (i == 1 && prev() == 'b' && openSyllable() && n >= 5) return put("i", 1);  // believe, before
    if (i == 1 && prev() == 'r' && openSyllable() && n >= 5) return put("i", 1);  // remember, return
    if (i == 1 && prev() == 'r' && has("esp")) return put("i", 1);  // respect
    if (i == 1 && prev() == 'r' && consonant(at(1)) && in(at(2), "rl") && vowelOrY(at(3))) return put("i", 1);  // regret, replay
    if (rest("el") && lastSound("bvd")) return put("el", 2);
    return put("e", 1);
  }

  void ruleI() {
    if (has("igh")) return put("3", 3);
    if (rest("ign")) return put("3n", 3);
    if (rest("ind") || rest("ild")) return put("3", 1);
    if (rest("imb")) return put("3", 1);
    if (i == 1 && ((prev() == 'm' && has("icro")) || (prev() == 'v' && has("ibra")))) return put("3", 1);
    if (rest("ique")) return put("Ik", 4);
    if (rest("ire")) return put("8", 3);
    if (has("irr") || (has("ir") && vowelOrY(at(2)))) return put("ir", at(2) == 'r' ? 3 : 2);
    if (has("ir")) return put("@", 2);
    if (rest("ier")) return put(seenVowel ? "I@" : "6", 3);  // easier / pier
    if (rest("iest")) return put("Iest", 4);
    if (has("ie")) {
      if (i + 2 == n) return put(groups == 1 ? "3" : "I", 2);
      if (at(2) == 'n' || at(2) == 't') return put(seenVowel ? "ie" : "3e", 2);  // client, quiet
      return put("I", 2);  // believe, field
    }
    if (i + 1 == n) return put(groups == 1 ? "3" : "I", 1);
    if (vowelLetter(at(1))) return put(seenVowel ? "i" : "3", 1);  // radio / lion
    if (magicE()) {
      if (groups > 1) {
        if (rest("ice")) return put(prev() == 'v' ? "3" : "i", 1);  // advice / notice
        if (rest("ive")) return put(in(prev(), "ts") ? "i" : "3", 1);  // active / survive
        if (rest("ine")) return put(prev() == 'z' || prev() == 'r' || (prev() == 'h' && w[i - 2] == 'c') ? "I" : "3", 1);  // magazine / online
      }
      return put(rest("ine") && prev() == 'h' && i >= 2 && w[i - 2] == 'c' ? "I" : "3", 1);
    }
    if (consonantLe()) return put(seenVowel ? "i" : "3", 1);  // possible / title
    if (openSyllable() && !seenVowel) {
      const std::string tail = w.substr(i + 2);
      if (has("ilen")) return put("3", 1);  // silent, silence
      if (tail == "er" && at(1) != 'v') return put("3", 1);  // rider, later
      if (tail == "y" && !in(at(1), "tl")) return put("3", 1);  // tiny
    }
    return put("i", 1);
  }

  void ruleO() {
    if (has("ough")) return put("O", 4);
    if (rest("ould")) return put("ud", 4);  // would, should
    if (has("ountain")) return put("4nten", 7);
    if (rest("other")) return put("UD@", 5);  // mother, brother
    if (has("olk")) return put("Ok", 3);     // folk
    if (rest("om") && prev() == 'd' && seenVowel) return put("Um", 2);  // freedom, kingdom
    if (rest("our")) return put("9", 3);
    if (has("our")) return put("O", 3);  // course, court
    if (rest("ous")) return put("Us", 3);
    if (has("oul")) return put("Ol", 3);
    if (has("oup")) return put("W", 2);
    if (has("ou")) return put("4", 2);
    if (rest("ower")) return put("9", 4);
    if (has("ow") && (at(2) == 'y' || (i == 0 && at(2) == 'n'))) return put("O", 2);  // snowy, own
    if (has("ow")) {
      const std::string tail = w.substr(i + 2);
      if (tail == "n" && prev() != '\0' && in(prev(), "nrhl") && !startsWith(w, "br") && !startsWith(w, "cr") && !startsWith(w, "dr") && !startsWith(w, "cl")) return put("O", 2);
      const bool sh = prev() == 'h' && i >= 2 && w[i - 2] == 's';
      if (tail.empty()) return put(seenVowel || sh || in(prev(), "lrnst") ? "O" : "4", 2);  // low, show / how
      return put("4", 2);
    }
    if (rest("oor") || rest("ore") || rest("oar")) return put("Q", 3);
    if (has("ook")) return put("u", 2);
    if (rest("ood") && endsWith(w, "stood")) return put("u", 2);
    if (rest("ood") && prev() == 'g') return put("u", 2);
    if (rest("ood") && prev() == 'l') return put("U", 2);  // blood
    if (has("oo")) return put("W", 2);
    if (has("oa")) return put("O", at(2) == 'r' ? 3 : 2);
    if (has("oi") || has("oy")) return put("5", 2);
    if (rest("oe") || rest("oes")) return put("O", 2);
    if (has("orr")) return put("or", 3);
    if (has("or") && vowelOrY(at(2))) return put("or", 2);
    if (rest("or") && seenVowel) return put("@", 2);  // mirror, color
    if (has("or")) return put(lastSound("w") ? "@" : "O", 2);  // world / morning
    if (i + 1 == n) return put("O", 1);
    if (magicE()) return put("O", 1);
    if (rest("on") && seenVowel && in(prev(), "s")) return put("n", 2);  // reason, lesson
    if (rest("ol")) return put("Ol", 2);
    if (rest("oll") || rest("old") || rest("omb") || rest("ost")) return put("O", 1);
    if (openSyllable()) return put("O", 1);
    return put("o", 1);
  }

  void ruleU() {
    if (has("uy")) return put("3", 2);
    if (has("ui")) return put("W", 2);  // fruit, juice
    if (rest("ue")) return put(longU(), 2);
    if (has("urr")) return put("Ur", 3);
    if (rest("ure")) return put(seenVowel ? "@" : longU()[0] == 'W' ? "W@" : "Y@", 3);
    if (has("ur") && !vowelOrY(at(2))) return put("@", 2);
    if (i + 1 == n) return put(longU(), 1);
    if (vowelLetter(at(1))) return put(longU(), 1);  // fuel, cruel
    if (i == 0 && at(1) == 'n' && at(2) != 'i') return put("U", 1);  // under
    if (i == 0 && openSyllable()) return put("yW", 1);  // unit, use
    if (magicE() || openSyllable() || consonantLe()) return put(consonantLe() && at(1) == 'b' && prev() == 'o' ? "U" : longU(), 1);
    return put("U", 1);
  }

  void ruleY() {
    if (rest("ye")) return put("3", 2);
    if (i + 1 == n) return put(!seenVowel || prev() == 'f' ? "3" : "I", 1);  // sky, satisfy / city
    if (magicE() || consonantLe()) return put("3", 1);  // type, cycle
    if (has("yr") && !vowelOrY(at(2))) return put("@", 2);
    if (!seenVowel && openSyllable() && i == 1 && in(prev(), "cht")) return put("3", 1);  // cyber, hyper
    return put("i", 1);
  }

  void consonantRule(char c) {
    // The start of the word.
    if (i == 0) {
      if (has("kn") || has("gn") || has("pn")) return put("n", 2);
      if (has("wr") || has("rh")) return put("r", 2);
      if (has("ps")) return put("s", 2);
      if (has("wh")) return put(at(2) == 'o' ? "h" : "w", 2);
      if (has("sch")) return put("sk", 3);
      if (has("x")) return put("z", 1);
      if (has("y")) return put("y", 1);
      if (has("gh")) return put("g", 2);
      // The small words with the th of "this".
      if (has("the") && (rest("them") || rest("then") || rest("these"))) return put("D", 2);
      if (rest("that") || rest("those") || rest("thus")) return put("D", 2);
    }
    // Pairs and longer groups.
    if (rest("mb") || rest("mn")) return put("m", 2);
    if (rest("bt")) return put("t", 2);
    if (rest("gn")) return put("n", 2);
    if (has("tch")) return put("C", 3);
    if (rest("ture")) return put("C@", 4);
    if (rest("ful") && seenVowel) return put("fl", 3);  // awful
    if (rest("shion")) return put("Son", 5);          // fashion
    if (rest("geous") || rest("gious")) return put("JUs", 5);
    if (rest("cover")) return put("kUv@", 5);
    if (rest("sure") && seenVowel) return put(vowelLetter(prev()) ? "Z@" : "S@", 4);
    if (has("stion")) return put("sCon", 5);
    if (has("ssion")) return put("Son", 5);
    if (has("tion")) return put("Son", 4);
    if (has("sion")) return put(vowelLetter(prev()) ? "Zon" : "Son", 4);
    if (has("cien") || has("tien")) return put("Sen", 4);  // patient, patience, ancient
    if (rest("cion")) return put("Son", 4);
    if (rest("gion")) return put("Jon", 4);
    if (has("mph")) return put("nf", 3);  // symphony
    if (has("cian")) return put("San", 4);
    if (has("cious") || has("tious")) return put("SUs", 5);
    if (rest("cial") || rest("tial")) return put("S@l", 4);
    if (rest("stle")) return put("sl", 4);
    if (rest("sten")) return put("sn", 4);
    if (rest("ften")) return put("fn", 4);
    if (has("scle")) return put("sl", 4);
    if (rest("thm")) return put("Dm", 3);
    if (has("ck")) {
      if (rest("cky") || rest("ckle")) return put("%k", 2);  // lucky, knuckle
      return put("k", 2);
    }
    if (has("ch")) {
      if (has("chr")) return put("k", 2);
      if (rest("chine")) return put("S", 2);
      return put("C", 2);
    }
    if (has("sh")) return put("S", 2);
    if (has("ph")) return put("f", 2);
    if (has("gh")) return put("", 2);
    if (has("th")) {
      const bool between = i > 0 && vowelLetter(prev()) && at(2) == 'e';
      return put(between ? "D" : "T", 2);
    }
    if (has("dge")) return put("J", i + 3 == n ? 3 : 2);
    if (has("qu")) return put(rest("que") ? "k" : "kw", rest("que") ? 3 : 2);
    if (rest("gue")) return put("g", 3);
    if (has("gu") && vowelLetter(at(2)) && i == 0) return put("g", 2);
    if (has("sc") && in(at(2), "eiy")) return put("s", 2);
    if (rest("cuit")) return put("kit", 4);  // circuit, biscuit
    if (has("cc")) return in(at(2), "eiy") ? put("ks", 2) : put("k", 2);
    if ((rest("ppy") || rest("pple") || rest("pper")) && seenVowel) return put("%p", 2);  // happy, not appear
    if (at(1) == c && c != 'y') {  // any other doubled letter
      if (c == 'g' || c == 's') return put(c == 'g' ? "g" : "s", 2);
      ++i;
      return consonantRule(c);
    }
    switch (c) {
      case 'c': return put(in(at(1), "eiy") ? "s" : "k", 1);
      case 'g': {
        const bool hard = !in(at(1), "eiy") || rest("get") || has("give") || (i == 0 && (has("gir") || has("gig") || has("gil") || has("giv") || has("get") || has("gee"))) ||
                          (prev() == 'n' && rest("ger") && i >= 2 && !in(w[i - 2], "ae")) || (rest("gest") && i >= 2 && w.compare(i - 2, 2, "on") == 0);  // finger, longest
        return put(hard ? "g" : "J", 1);
      }
      case 's': return ruleS();
      case 'x':
        if (at(1) == 'c' && in(at(2), "ei")) return put("ks", 2);  // except
        if (i == 1 && prev() == 'e' && vowelLetter(at(1))) return put("gz", 1);  // example
        return put("ks", 1);
      case 'j': return put("J", 1);
      case 'q': return put("k", 1);  // without u
      default: {
        const char one[2] = {c, '\0'};
        return put(one, 1);
      }
    }
  }

  void ruleS() {
    // Between vowels mostly z: music, visit, reason, close.
    if (i > 0 && i + 1 < n && vowelOrY(prev()) && vowelOrY(at(1))) {
      if (rest("sis")) return put("s", 1);                            // genesis
      if (rest("ser")) return put("z", 1);                            // laser
      if (prev() == 'a' && !lastSound("23456789IO")) return put("s", 1);   // case, basic, fantasy
      if (rest("se") && i >= 2 && (w.compare(i - 2, 2, "ou") == 0 || w.compare(i - 2, 2, "oo") == 0)) return put("s", 1);  // house
      if (rest("se") && w.compare(i - 1, 1, "e") == 0 && i >= 2 && w[i - 2] == 'r') return put("s", 1);
      return put("z", 1);
    }
    if (rest("sm")) return put("z", 1);
    return put("s", 1);
  }
};

// ---------------------------------------------------------------------------
// Words: table, compounds, endings, rules.
std::string soundsOf(const std::string& w, bool* fromTable);

bool known(const std::string& w) { return tableSounds(w) != nullptr; }

// The word an ending was added to: lov(ing) -> love, stopp(ed) -> stop.
std::string stemWord(const std::string& s) {
  const size_t n = s.size();
  if (known(s + "e")) return s + "e";
  if (known(s)) return s;
  if (n < 2) return s;
  const char c = s[n - 1], b = s[n - 2];
  if (c == b && !vowelLetter(c)) {
    const std::string one = s.substr(0, n - 1);
    if (known(one)) return one;
    return in(c, "lszf") ? s : one;
  }
  if (in(c, "cvuz")) return s + "e";
  if (c == 'g' && (b != 'n' || endsWith(s, "rang") || endsWith(s, "chang"))) return s + "e";  // stag(ing), arrang(ed)
  if (c == 's' && in(b, "aeiounrl")) return s + "e";
  if (c == 'l' && !vowelLetter(b) && !in(b, "rlwy")) return s + "e";  // sparkl(ing)
  if (s == "tast" || s == "wast" || s == "past") return s + "e";
  if (vowelLetter(c) || in(c, "wxyh")) return endsWith(s, "ath") ? s + "e" : s;
  if (!vowelLetter(b) && b != 'y') return s;
  if (n >= 3 && (vowelLetter(s[n - 3]) && !(s[n - 3] == 'u' && n >= 4 && s[n - 4] == 'q'))) return s;  // rain(ing)
  if (vowelGroups(s) == 1) return s + "e";  // mak(ing)
  for (const char* e : {"at", "ir", "id", "od", "ud", "ap", "ok", "um", "ot", "plet", "elet", "nor", "dor", "plor", "stor", "par", "clar", "hal"}) {
    if (endsWith(s, e)) return s + "e";  // creat(ing), explod(ed), escap(ed)
  }
  return s;
}

bool compound(const std::string& w, std::string* out) {
  for (size_t k = 2; k + 2 <= w.size(); ++k) {
    const std::string a = w.substr(0, k), b = w.substr(k);
    if (!isPart(a) || !isPart(b)) continue;
    bool t = false;
    const std::string sa = soundsOf(a, &t), sb = soundsOf(b, &t);
    if (sa.empty() || sb.empty() || sa[0] == '=' || sb[0] == '=') continue;
    *out = sa + "|" + sb;
    return true;
  }
  return false;
}

bool unvoicedEnd(const std::string& s) { return !s.empty() && in(s.back(), "ptkfT"); }
bool hissEnd(const std::string& s) { return !s.empty() && in(s.back(), "szSZCJ"); }

std::string withS(const std::string& stem) {
  if (!stem.empty() && stem[0] == '=') return stem + " zu";  // cameras
  if (hissEnd(stem)) return stem + "+iz";
  return stem + (unvoicedEnd(stem) ? "+s" : "+z");
}
std::string withEd(const std::string& stem) {
  if (!stem.empty() && in(stem.back(), "td")) return stem + "+ed";
  return stem + (unvoicedEnd(stem) || (hissEnd(stem) && !in(stem.back(), "zZJ")) ? "+t" : "+d");
}

// -s -es -ed -ing -ly -ness -less -ful: the sounds of the stem, then the ending.
bool ending(const std::string& w, std::string* out, bool* fromTable) {
  const size_t n = w.size();
  auto stem = [&](const std::string& s) { return soundsOf(s, fromTable); };
  auto usable = [&](size_t cut) { return n > cut + 1 && hasVowel(w.substr(0, n - cut)); };
  auto joined = [&](const std::string& s, const char* tail) {
    if (s.empty() || s[0] == '=') return false;
    *out = s + tail;
    return true;
  };
  if (endsWith(w, "ies") || endsWith(w, "ied")) {
    const std::string base = w.substr(0, n - 3);
    const std::string full = base.size() <= 1 || known(base + "ie") ? base + "ie" : base + "y";
    const std::string s = stem(full);
    if (s.empty() || s[0] == '=') return false;
    *out = endsWith(w, "s") ? withS(s) : withEd(s);
    return true;
  }
  // happier, happiest: happy + er / est.
  if ((endsWith(w, "ier") && n >= 6) || (endsWith(w, "iest") && n >= 7)) {
    const size_t cut = endsWith(w, "ier") ? 3 : 4;
    return joined(stem(w.substr(0, n - cut) + "y"), cut == 3 ? "+@" : "+est");
  }
  if (endsWith(w, "ing") && usable(3) && n >= 5) {
    const std::string base = stemWord(w.substr(0, n - 3));
    const bool r = endsWith(base, "r") || endsWith(base, "re");  // hearing: hi a ri n gu
    return joined(stem(base), r ? "r+ing" : "+ing");
  }
  // lover, younger, youngest: only when the table has the stem.
  for (const char* e : {"er", "est"}) {
    const size_t cut = std::strlen(e);
    if (!endsWith(w, e) || n < cut + 3) continue;
    const char* tail = cut == 2 ? "+@" : "+est";
    if (known(w.substr(0, n - cut + 1))) return joined(stem(w.substr(0, n - cut + 1)), tail);
    if (known(w.substr(0, n - cut))) return joined(stem(w.substr(0, n - cut)), tail);
  }
  // breakable, forgettable, believable.
  if (endsWith(w, "able") && n >= 7) {
    const std::string cut = w.substr(0, n - 4);
    const char c = cut.back();
    const std::string base = stemWord(cut);
    if (c != 'r' && (known(base) || in(c, "vk") || endsWith(cut, "ch") || (c == cut[cut.size() - 2] && !vowelLetter(c))))
      return joined(stem(base), "+@bl");
  }
  // unknown, unhappy (not under, unit).
  if (startsWith(w, "un") && n >= 6 && w[2] != 'i' && !startsWith(w, "under") && hasVowel(w.substr(2))) {
    const std::string s = stem(w.substr(2));
    if (s.empty() || s[0] == '=') return false;
    *out = "Un|" + s;
    return true;
  }
  if (endsWith(w, "ed") && usable(2) && n >= 4 && w[n - 3] != 'e') {
    const std::string cut = w.substr(0, n - 2);
    const size_t m = cut.size();
    // "sacred": no English stem ends in consonant + r.
    if (!(cut[m - 1] == 'r' && !vowelLetter(cut[m - 2]) && cut[m - 2] != 'r')) {
      const std::string s = stem(stemWord(cut));
      if (s.empty() || s[0] == '=') return false;
      *out = withEd(s);
      return true;
    }
  }
  if (n >= 4 && w[n - 1] == 's' && !in(w[n - 2], "sui") && (!endsWith(w, "as") || known(w.substr(0, n - 1)))) {
    std::string cut = w.substr(0, n - 1);
    if (endsWith(cut, "sse") || endsWith(cut, "xe") || endsWith(cut, "she") || endsWith(cut, "che") || (endsWith(cut, "oe") && (cut.size() > 3 || known(cut.substr(0, 2)) ) && cut != "toe") || endsWith(cut, "zze")) {
      if (!known(cut)) cut.pop_back();
    }
    if (!hasVowel(cut)) return false;
    const std::string s = stem(cut);
    if (s.empty()) return false;
    *out = withS(s);
    return true;
  }
  if (endsWith(w, "ly") && n >= 5 && usable(2)) {
    std::string base = w.substr(0, n - 2);
    if (base.back() == 'l') {  // really, but not silly
      if (!known(base) && !((endsWith(base, "al") || endsWith(base, "ful")) && base.size() >= 5)) return false;
      std::string s = stem(base);
      if (s.back() == 'l') s.pop_back();
      return joined(s, "|lI");
    }
    if (base.back() == 'i') base.back() = 'y';  // easily
    return joined(stem(base), "|lI");
  }
  if (endsWith(w, "ness") && n >= 7) return joined(stem(w[n - 5] == 'i' ? w.substr(0, n - 5) + "y" : w.substr(0, n - 4)), "|nes");
  if (endsWith(w, "ement") && n >= 8 && !vowelLetter(w[n - 6])) return joined(stem(w.substr(0, n - 4)), "|ment");  // movement
  if (endsWith(w, "less") && n >= 7) return joined(stem(w.substr(0, n - 4)), "|les");
  if (endsWith(w, "ful") && n >= 6) return joined(stem(w[n - 4] == 'i' ? w.substr(0, n - 4) + "y" : w.substr(0, n - 3)), "+fl");
  return false;
}

std::string soundsOf(const std::string& w, bool* fromTable) {
  if (const char* t = tableSounds(w)) {
    *fromTable = true;
    return t;
  }
  std::string s;
  if (compound(w, &s)) return s;
  if (ending(w, &s, fromTable)) return s;
  return Speller(w).run();
}

// ---------------------------------------------------------------------------
// Sounds -> syllables.
struct VowelText {
  char main;         // the vowel of the syllable
  const char* tail;  // syllables after it
};
VowelText vowelText(char v) {
  switch (v) {
    case 'e': case 'E': return {'e', ""};
    case 'i': case 'I': return {'i', ""};
    case 'o': case 'O': return {'o', ""};
    case 'u': case 'W': case 'Y': return {'u', ""};
    case '2': return {'e', " i"};
    case '3': return {'a', " i"};
    case '4': return {'a', " u"};
    case '5': return {'o', " i"};
    case '6': return {'i', " a"};
    case '7': return {'e', " a"};
    case '8': return {'a', " i ya"};
    case '9': return {'a', " wa"};
    case 'Q': return {'o', " a"};
    default: return {'a', ""};  // a U A @
  }
}

// Consonant + vowel in the spellings parseLyrics() reads. `v` is a i u e o,
// `y` = the small ya / yu / yo.
std::string syllable(char c, char v, bool y, bool wordStart) {
  const std::string V(1, v);
  if (y) {
    switch (c) {
      case 't': case 'C': return "ch" + V;
      case 'd': return v == 'u' ? "dhu" : "j" + V;
      case 'f': return "fy" + V;
      case 'h': return "hy" + V;
      case 'v': case 'b': return "by" + V;
        case 'l': case 'r': return "ry" + V;
      case 'k': case 'g': case 'n': case 'm': case 'p': return std::string(1, c) + "y" + V;
      case '\0': return "y" + V;
      default: break;  // no y glide: the plain syllable
    }
  }
  switch (c) {
    case '\0': return V;
    case 't': return v == 'i' ? "thi" : v == 'u' ? "twu" : "t" + V;
    case 'd': return v == 'i' ? "dhi" : v == 'u' ? "dwu" : "d" + V;
    case 's': case 'T': return v == 'i' ? "shi" : "s" + V;
    case 'D': return v == 'i' ? (wordStart ? "dhi" : "ji") : "z" + V;
    case 'z': return v == 'i' ? "ji" : "z" + V;
    case 'S': return "sh" + V;
    case 'C': return "ch" + V;
    case 'Z': case 'J': return "j" + V;
    case 'v': return "b" + V;
    case 'l': return "r" + V;
    case 'y': return v == 'i' ? "i" : v == 'e' ? "i e" : "y" + V;
    case 'w': return v == 'u' ? "u" : v == 'o' ? "wo" : "w" + V;
    default: return std::string(1, c) + V;
  }
}

// A consonant without a vowel after it.
const char* alone(char c) {
  switch (c) {
    case 'p': return "pu";
    case 'b': case 'v': return "bu";
    case 't': return "to";
    case 'd': return "do";
    case 'k': return "ku";
    case 'g': return "gu";
    case 'f': return "fu";
    case 's': case 'T': return "su";
    case 'z': case 'D': return "zu";
    case 'S': return "shu";
    case 'C': return "chi";
    case 'J': case 'Z': return "ji";
    case 'm': return "mu";
    case 'n': return "n";
    case 'l': case 'r': return "ru";
    default: return "";  // w y h
  }
}

std::string soundsToRomaji(const std::string& s) {
  if (!s.empty() && s[0] == '=') return s.substr(1);
  // Marks out of the way: `mark[k]` = an ending or a word starts at sound k.
  std::string p;
  std::vector<char> mark;
  std::vector<bool> small;
  char m = '|';
  bool sm = false;
  for (const char c : s) {
    if (c == '+' || c == '|') {
      m = c;
      continue;
    }
    if (c == '%') {
      sm = true;
      continue;
    }
    p += c;
    mark.push_back(m);
    small.push_back(sm);
    m = '\0';
    sm = false;
  }
  const size_t n = p.size();
  auto at = [&](size_t k) { return k < n ? p[k] : '\0'; };
  auto stemEnd = [&](size_t k) { return k >= n || mark[k] != '\0'; };
  std::string out;
  auto emit = [&](const std::string& t) {
    if (t.empty()) return;
    if (!out.empty()) out += ' ';
    out += t;
  };
  auto doubled = [](std::string t) {
    if (t.empty()) return t;
    return (startsWith(t, "ch") ? std::string("t") : t.substr(0, 1)) + t;
  };
  bool vowelBefore = false;  // a vowel earlier in this word
  size_t i = 0;
  while (i < n) {
    if (mark[i] == '|') vowelBefore = false;
    const char c = p[i];
    if (vowelSound(c)) {
      const VowelText v = vowelText(c);
      // player, higher: a y glides in between.
      const bool glide = i > 0 && in(p[i - 1], "23") && c == '@';
      emit(glide ? "ya" : c == 'Y' ? "yu" : std::string(1, v.main));
      out += v.tail;
      vowelBefore = true;
      ++i;
      continue;
    }
    // The small tsu: a stop right after a short vowel, at the end of a stem
    // ("not", "stopp|ing") or with only s / z behind it ("six", "lights").
    const size_t before = i;
    bool gem = small[i];
    if (!gem && i > 0 && mark[i] != '|' && shortSound(p[i - 1]) && in(c, "tkpdgCJS")) {
      gem = stemEnd(i + 1) || (in(at(i + 1), "sz") && stemEnd(i + 2) && mark[i + 1] != '|');
    }
    std::string t;
    const char next = i + 1 < n && mark[i + 1] != '|' ? p[i + 1] : '\0';
    if (vowelSound(next)) {
      const VowelText v = vowelText(next);
      const bool palatal = next == 'Y' || (next == 'a' && in(c, "kg") && !vowelBefore);
      t = syllable(c, v.main, palatal, mark[i] == '|');
      if (gem) t = doubled(t);
      emit(t);
      out += v.tail;
      vowelBefore = true;
      i += 2;
      continue;
    }
    if (c == 't' && next == 's') {
      emit(gem ? "ttsu" : "tsu");
      i += 2;
      continue;
    }
    if (c == 'd' && next == 'z') {
      emit(gem ? "zzu" : "zu");
      i += 2;
      continue;
    }
    if (c == 't' && ((next == 'r' && mark[i] == '|') || next == 'w')) {
      t = "twu";  // tree, twin
    } else if (c == 'm' && in(next, "pb")) {
      t = "n";  // remember, jump
    } else {
      t = alone(c);
    }
    if (gem) t = doubled(t);
    emit(t);
    ++i;
    // w after a consonant: sweet = su i to, queen = ku i n.
    if (next == 'w' && i + 1 < n && in(p[i + 1], "iIeoO")) {
      ++i;
    } else if (next == 'y' && i + 1 < n && vowelSound(p[i + 1]) && in(p[before], "n")) {
      // canyon: n + yo -> nyo
      const VowelText v = vowelText(p[i + 1]);
      if (v.main == 'o' || v.main == 'a' || v.main == 'u') {
        out.resize(out.size() - 1);
        out += std::string("ny") + v.main + v.tail;
        i += 2;
      }
    }
  }
  return out;
}

// ---------------------------------------------------------------------------
const char* const kLetterNames[26] = {
    "e i", "bi", "shi", "dhi", "i", "e fu", "ji", "e i chi", "a i", "je i", "ke i", "e ru", "e mu",
    "e n", "o", "pi", "kyu", "a", "e su", "thi", "yu", "bu i", "da bu ryu", "e kku su", "wa i", "zi",
};
const char* const kDigits[10] = {"ze ro", "wa n", "twu", "su ri", "fo", "fa i bu", "shi kku su", "se bu n", "e i to", "na i n"};

std::string spelled(const std::string& w) {
  std::string out;
  for (const char c : w) {
    if (c < 'a' || c > 'z') continue;
    if (!out.empty()) out += ' ';
    out += c == 'z' ? "zi" : kLetterNames[c - 'a'];
  }
  return out;
}

std::string lowered(const std::string& s) {
  std::string o;
  for (const char c : s) o += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return o;
}

std::string wordSounds(const std::string& w, bool* fromTable) {
  if (tableSounds(w)) return soundsOf(w, fromTable);
  const size_t q = w.find('\'');
  if (q == std::string::npos) return soundsOf(w, fromTable);
  // I'm, you're, it's, we'll, I've, isn't, lovin'.
  const std::string tail = w.substr(q + 1);
  if (tail == "t" && q >= 2 && w[q - 1] == 'n') return soundsOf(w.substr(0, q - 1), fromTable) + "|nt";
  const std::string base = soundsOf(w.substr(0, q), fromTable);
  if (base.empty()) return base;
  if (tail == "s") return withS(base);
  if (base[0] == '=') return base;
  if (tail == "m") return base + "m";
  if (tail == "re") return base + "|@";
  if (tail == "ll") return base + "|l";
  if (tail == "ve") return base + "|v";
  if (tail == "d") return base + "|d";
  if (tail.empty() && endsWith(w, "in'")) {
    std::string s = soundsOf(w.substr(0, q) + "g", fromTable);
    if (!s.empty()) s.pop_back();
    return s;
  }
  return base;
}

int countSyllables(const std::string& romaji) {
  int n = 0;
  bool inWord = false;
  for (const char c : romaji) {
    if (c == ' ') {
      inWord = false;
    } else if (!inWord) {
      inWord = true;
      ++n;
    }
  }
  return n;
}

}  // namespace

std::string englishWordToRomaji(const std::string& word, EnglishSource* source) {
  std::string w = lowered(word);
  while (!w.empty() && w.front() == '\'') w.erase(0, 1);
  // A quotation mark at the end, but keep lovin'.
  while (!w.empty() && w.back() == '\'' && !(w.size() > 4 && endsWith(w, "in'"))) w.pop_back();
  EnglishSource src = EnglishSource::Rule;
  std::string out;
  bool letters = false;
  for (const char c : w) letters = letters || (c >= 'a' && c <= 'z');
  if (!letters) {
    src = EnglishSource::Unreadable;
  } else if (!hasVowel(w) && !tableSounds(w)) {
    out = spelled(w);
    src = EnglishSource::Spelled;
  } else {
    bool table = false;
    out = soundsToRomaji(wordSounds(w, &table));
    if (table) src = EnglishSource::Table;
  }
  if (source) *source = src;
  return out;
}

std::vector<std::string> englishTableWords() {
  std::vector<std::string> v;
  for (const Entry& e : kTable) v.push_back(e.word);
  return v;
}

EnglishLyrics englishToRomaji(const std::string& text) {
  EnglishLyrics r;
  const size_t n = text.size();
  auto letter = [&](size_t k) { return k < n && std::isalpha(static_cast<unsigned char>(text[k])) && static_cast<unsigned char>(text[k]) < 0x80u; };
  auto digit = [&](size_t k) { return k < n && text[k] >= '0' && text[k] <= '9'; };
  // ' and the curly U+2019 of phones and word processors.
  auto quote = [&](size_t k) -> size_t {
    if (k < n && text[k] == '\'') return 1;
    return text.compare(k < n ? k : n, 3, "\xE2\x80\x99") == 0 ? 3 : 0;
  };
  size_t p = 0;
  while (p < n) {
    EnglishWord w;
    w.start = static_cast<int>(p);
    if (letter(p)) {
      std::string word;
      while (p < n) {
        if (letter(p)) {
          word += text[p++];
        } else if (const size_t q = quote(p); q > 0) {
          word += '\'';
          p += q;
        } else {
          break;
        }
      }
      w.romaji = englishWordToRomaji(word, &w.source);
    } else if (digit(p)) {
      while (digit(p)) {
        if (!w.romaji.empty()) w.romaji += ' ';
        w.romaji += kDigits[text[p++] - '0'];
      }
      w.source = EnglishSource::Number;
    } else if (static_cast<unsigned char>(text[p]) >= 0x80u && quote(p) == 0) {
      while (p < n && static_cast<unsigned char>(text[p]) >= 0x80u) ++p;
      w.source = EnglishSource::Unreadable;
    } else {
      p += quote(p) == 3 ? 3 : 1;  // spaces and punctuation
      continue;
    }
    w.len = static_cast<int>(p) - w.start;
    r.words.push_back(std::move(w));
  }
  // "thank you" is said as one: sa n kyu.
  for (size_t k = 0; k + 1 < r.words.size(); ++k) {
    EnglishWord& a = r.words[k];
    EnglishWord& b = r.words[k + 1];
    if (lowered(text.substr(static_cast<size_t>(a.start), static_cast<size_t>(a.len))) != "thank") continue;
    if (lowered(text.substr(static_cast<size_t>(b.start), static_cast<size_t>(b.len))) != "you") continue;
    a.romaji = "sa n";
    b.romaji = "kyu";
    a.source = b.source = EnglishSource::Table;
  }
  bool full = false;
  for (const EnglishWord& w : r.words) {
    const int syl = countSyllables(w.romaji);
    if (!w.romaji.empty()) {
      if (!r.romaji.empty()) r.romaji += ' ';
      r.romaji += w.romaji;
    }
    r.syllables += syl;
    if (r.syllables > kMaxSyllables) r.overSyllables = true;
    if (r.romaji.size() > static_cast<size_t>(kLyricsTextMax - 1)) r.overBytes = true;
    full = full || r.overSyllables || r.overBytes;
    if (!full) {
      r.fitting = r.romaji;
      ++r.fittingWords;
    }
  }
  return r;
}

}  // namespace og
