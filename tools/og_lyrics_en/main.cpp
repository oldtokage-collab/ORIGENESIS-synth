// og_lyrics_en: English lyrics -> romaji (app/lyrics_en.h).
//
//   og_lyrics_en "hello world"          the romaji, then one line per word
//   og_lyrics_en --list words.tsv ...   compares with lists (english<TAB>romaji)
//   og_lyrics_en --leak check.tsv ...   words of a check list that are in the
//                                       table of exceptions (must be none)
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "core/lyrics.h"
#include "lyrics_en.h"

namespace {

struct Row {
  std::string english, romaji;
};

bool readList(const char* path, std::vector<Row>* rows) {
  std::ifstream f(path);
  if (!f) {
    std::fprintf(stderr, "cannot open %s\n", path);
    return false;
  }
  std::string line;
  bool head = true;
  while (std::getline(f, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const size_t t = line.find('\t');
    if (!head && t != std::string::npos) rows->push_back({line.substr(0, t), line.substr(t + 1)});
    head = false;
  }
  return true;
}

// Every syllable must be readable by the VOICE parser, one per romaji group.
bool singable(const og::EnglishLyrics& r) {
  std::array<og::Syllable, og::kMaxSyllables> syl{};
  std::vector<std::string> errors;
  const int n = og::parseLyrics(r.fitting.c_str(), syl, &errors);
  return errors.empty() && (r.overSyllables || r.overBytes || n == r.syllables);
}

int compareList(const char* path) {
  std::vector<Row> rows;
  if (!readList(path, &rows)) return 1;
  int same = 0, unread = 0;
  std::string misses;
  for (const Row& row : rows) {
    const og::EnglishLyrics r = og::englishToRomaji(row.english);
    if (!singable(r)) ++unread;
    if (r.romaji == row.romaji) {
      ++same;
    } else {
      misses += "| " + row.english + " | `" + row.romaji + "` | `" + r.romaji + "` |\n";
    }
  }
  const int n = static_cast<int>(rows.size());
  std::printf("## %s\n\n%d / %d exact (%.1f %%), not singable: %d\n\n", path, same, n, n ? 100.0 * same / n : 0.0, unread);
  if (!misses.empty()) std::printf("| english | expected | converted |\n|---|---|---|\n%s\n", misses.c_str());
  return 0;
}

int leaks(const char* path) {
  std::vector<Row> rows;
  if (!readList(path, &rows)) return 1;
  int n = 0;
  for (const Row& row : rows) {
    for (const std::string& w : og::englishTableWords()) {
      if (w != row.english) continue;
      std::printf("in the table: %s\n", w.c_str());
      ++n;
    }
  }
  std::printf("%s: %d of %d words are in the table\n", path, n, static_cast<int>(rows.size()));
  return n ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "og_lyrics_en \"text\" | --list a.tsv ... | --leak a.tsv ...\n");
    return 2;
  }
  int rc = 0;
  if (!std::strcmp(argv[1], "--list")) {
    for (int i = 2; i < argc; ++i) rc |= compareList(argv[i]);
    return rc;
  }
  if (!std::strcmp(argv[1], "--leak")) {
    std::printf("table: %d words\n", static_cast<int>(og::englishTableWords().size()));
    for (int i = 2; i < argc; ++i) rc |= leaks(argv[i]);
    return rc;
  }
  static const char* const kSource[] = {"rule", "table", "letters", "number", "unreadable"};
  for (int i = 1; i < argc; ++i) {
    const std::string text = argv[i];
    const og::EnglishLyrics r = og::englishToRomaji(text);
    std::printf("%s\n  %d syllables, %d bytes%s%s%s\n", r.romaji.c_str(), r.syllables, static_cast<int>(r.romaji.size()),
                r.overSyllables ? ", over 64 syllables" : "", r.overBytes ? ", over 383 bytes" : "",
                singable(r) ? "" : ", NOT SINGABLE");
    for (const og::EnglishWord& w : r.words) {
      std::printf("  %-14s %-24s %s\n", text.substr(static_cast<size_t>(w.start), static_cast<size_t>(w.len)).c_str(),
                  w.romaji.c_str(), kSource[static_cast<int>(w.source)]);
    }
  }
  return rc;
}
