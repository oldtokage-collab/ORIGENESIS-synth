// English lyrics -> romaji (app/lyrics_en.h). The word lists with the scores
// are outside the repository; here: the decisions of the author, the endings,
// the readings of common words, and what must never happen (unreadable romaji,
// over the limits).
#include <cstring>
#include <fstream>

#include "core/lyrics.h"
#include "lyrics_en.h"
#include "test.h"

using namespace og;

namespace {

bool singable(const std::string& romaji) {
  std::array<Syllable, kMaxSyllables> syl{};
  std::vector<std::string> errors;
  parseLyrics(romaji.c_str(), syl, &errors);
  return errors.empty();
}

void expect(const char* english, const char* romaji) {
  const std::string got = englishToRomaji(english).romaji;
  if (got != romaji) ogtest::fail(__FILE__, __LINE__, std::string(english) + ": " + got + " (expected " + romaji + ")");
}

}  // namespace

TEST(lyrics_en, decisions_of_the_author) {
  expect("sun", "sa n");      // the last n is a note of its own
  expect("day", "de i");      // ay: two
  expect("name", "ne mu");    // a + consonant + e: one
  expect("stop", "su to ppu");  // small tsu after a short vowel
  expect("tree", "twu ri");
  expect("street", "su to ri to");
  expect("hello world", "ha ro wa ru do");  // no long vowels
}

TEST(lyrics_en, letters_not_pronounced) {
  expect("knee wrap thumb sign", "ni ra ppu sa mu sa i n");
  expect("night though daughter", "na i to zo do ta");
  expect("castle listen talk half", "kya su ru ri su n to ku ha fu");
}

TEST(lyrics_en, endings_and_compounds) {
  expect("stopped making loves cities", "su to ppu to me ki n gu ra bu zu shi thi zu");
  expect("sunlight something", "sa n ra i to sa mu shi n gu");
  expect("I'm don't it's lovin'", "a i mu do n to i ttsu ra bi n");
  expect("It\xE2\x80\x99s", "i ttsu");  // the curly apostrophe
  expect("Thank you!", "sa n kyu");
  expect("DJ 2", "dhi je i twu");
}

TEST(lyrics_en, spans_and_unreadable_parts) {
  const EnglishLyrics r = englishToRomaji("go, \xE6\x97\xA5 now");
  CHECK(r.words.size() == 3);
  if (r.words.size() != 3) return;
  CHECK(r.words[1].source == EnglishSource::Unreadable);
  CHECK(r.words[1].start == 4 && r.words[1].len == 3);
  CHECK(r.words[2].start == 8 && r.words[2].len == 3);
  CHECK(r.romaji == "go na u");
  CHECK(englishToRomaji("").words.empty());
  CHECK(englishToRomaji(" ... ' ").romaji.empty());
}

TEST(lyrics_en, limits_cut_between_words) {
  std::string text;
  for (int i = 0; i < 40; ++i) text += "robot ";  // 3 syllables each
  const EnglishLyrics r = englishToRomaji(text);
  CHECK(r.syllables == 120);
  CHECK(r.overSyllables);
  CHECK(r.fittingWords == 21);  // 63 syllables
  CHECK(r.fitting.size() < static_cast<size_t>(kLyricsTextMax));
  std::array<Syllable, kMaxSyllables> syl{};
  CHECK(parseLyrics(r.fitting.c_str(), syl) == 63);
  CHECK(!englishToRomaji("robot").overSyllables);
}

// The words of tests/fixtures/lyrics_en_words.tsv keep their readings. When a
// rule changes one on purpose, change the line there too.
TEST(lyrics_en, common_words) {
  std::ifstream in(std::string(OG_SOURCE_DIR) + "/tests/fixtures/lyrics_en_words.tsv", std::ios::binary);
  REQUIRE(in.good());
  std::string line;
  int n = 0;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const size_t tab = line.find('\t');
    if (line.empty() || line[0] == '#' || tab == std::string::npos) continue;
    ++n;
    expect(line.substr(0, tab).c_str(), line.substr(tab + 1).c_str());
    if (!singable(line.substr(tab + 1))) ogtest::fail(__FILE__, __LINE__, "not singable: " + line);
  }
  CHECK(n > 2500);
}

TEST(lyrics_en, forms_of_words) {
  expect("walk walks walked walking", "wo ku wo ku su wo ku to wo ki n gu");
  expect("wasted escaped invited", "we su te ddo e su ke pu to i n ba i te ddo");
  expect("happier happiest younger longest", "ha ppi a ha ppi e su to ya n ga ro n ge su to");
  expect("unknown unbreakable", "a n no n a n bu re ka bu ru");
  expect("you're we'll they've can't", "yu a wi ru ze i bu kya n to");
  expect("human future", "hyu ma n fyu cha");
}

// Words the author's second list found (v0.99.31), with their forms.
TEST(lyrics_en, second_list) {
  expect("breathe breathes breathing breath", "bu ri zu bu ri zu zu bu ri ji n gu bu re su");
  expect("forest forests", "fo re su to fo re su tsu");
  expect("fantasy fantasies", "fa n ta ji fa n ta ji zu");
  expect("native natives", "ne thi bu ne thi bu zu");
  expect("pressure pressures", "pu re ssha pu re ssha zu");
  expect("ancient frozen", "e n she n to fu ro zu n");
}

TEST(lyrics_en, any_input) {
  CHECK(englishToRomaji("HELLO World").romaji == englishToRomaji("hello world").romaji);
  CHECK(englishToRomaji("love-song").romaji == englishToRomaji("love song").romaji);
  CHECK(englishToRomaji("hello, world! (oh) \"yes\"").romaji == englishToRomaji("hello world oh yes").romaji);
  // Only Japanese, symbols, control characters, broken UTF-8: nothing to sing.
  for (const char* t : {"\xE3\x81\x82\xE3\x81\x84", "!?&%$#", "\t\n\x01", "\xE3\x81", "\xFF\xFE", "\xF0\x9F\x8E\xB5"}) {
    CHECK(englishToRomaji(t).romaji.empty());
    CHECK(englishToRomaji(t).syllables == 0);
  }
  // Mixed: the English words stay.
  CHECK(englishToRomaji("\xE5\x90\x9B love \xE3\x81\xA8 you").romaji == "ra bu yu");
  // Very long: one word without spaces, and many words.
  const EnglishLyrics one = englishToRomaji(std::string(20000, 'a'));
  CHECK(one.overSyllables);
  CHECK(one.fitting.empty() && one.fittingWords == 0);
  std::string many;
  for (int i = 0; i < 5000; ++i) many += "sunshine ";
  const EnglishLyrics r = englishToRomaji(many);
  CHECK(r.words.size() == 5000 && r.overSyllables);
  CHECK(r.fitting.size() < static_cast<size_t>(kLyricsTextMax) && singable(r.fitting));
}

// Any letters give romaji the VOICE parser can read, and never a crash.
TEST(lyrics_en, any_letters_are_singable) {
  uint32_t x = 12345;
  for (int k = 0; k < 20000; ++k) {
    std::string w;
    x = x * 1664525u + 1013904223u;
    const int len = 1 + static_cast<int>((x >> 16) % 10);
    for (int i = 0; i < len; ++i) {
      x = x * 1664525u + 1013904223u;
      w += "abcdefghijklmnopqrstuvwxyz'eaiou"[(x >> 16) % 32];
    }
    if (!singable(englishWordToRomaji(w))) {
      ogtest::fail(__FILE__, __LINE__, w + ": " + englishWordToRomaji(w));
      return;
    }
  }
}

TEST(lyrics_en, table_is_small_and_singable) {
  const std::vector<std::string> words = englishTableWords();
  CHECK(words.size() <= 1000);  // the limit set by the author
  for (const std::string& w : words) {
    const std::string r = englishWordToRomaji(w);
    if (r.empty() || !singable(r)) ogtest::fail(__FILE__, __LINE__, w + ": " + r);
  }
}
