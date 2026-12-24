// og_help: writes the keys of every screen (the table of the help screen,
// ui/help_table.cpp) as Markdown, one file a language, for the manual.
//
//   og_help [--out docs/keys] [--lang lang]
#include <cstdio>
#include <fstream>
#include <string>

#include "help_export.h"
#include "i18n.h"

int main(int argc, char** argv) {
  std::string out = "docs/keys", dir = og::ui::findLangDir("");
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--out" && i + 1 < argc) out = argv[++i];
    else if (a == "--lang" && i + 1 < argc) dir = argv[++i];
    else return std::fprintf(stderr, "og_help [--out DIR] [--lang DIR]\n"), 2;
  }
  for (const og::ui::LanguageInfo& l : og::ui::listLanguages(dir)) {
    std::string err;
    if (!og::ui::setLanguage(dir, l.code, &err)) return std::fprintf(stderr, "%s\n", err.c_str()), 1;
    const std::string path = out + "/" + l.code + ".md";
    std::ofstream f(path, std::ios::binary);
    f << og::ui::helpMarkdown();
    if (!f.flush()) return std::fprintf(stderr, "cannot write %s\n", path.c_str()), 1;
    std::printf("%s\n", path.c_str());
  }
  return 0;
}
