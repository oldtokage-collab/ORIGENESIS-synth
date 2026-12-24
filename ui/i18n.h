// Languages (v0.95, UI_SPEC 2.4, SPEC 19 #81). Every sentence the screens
// show (messages, explanations, confirmations, help) comes from a language
// file, `Lang/<code>.json` in the data folder (the repository's `lang/`):
//
//   { "language": "日本語", "font": "jp",
//     "strings": { "patch.unsaved_load": "保存していない変更があります。…", ... } }
//
// Dropping in a file adds a language. A sentence missing from a language is
// shown in English; one missing from English shows its id. `{0}`, `{1}` ...
// are replaced by the arguments of trf(). Item names (CUTOFF, PATTERN ...)
// are not translated. UI thread only.
#pragma once

#include <initializer_list>
#include <string>
#include <vector>

namespace og::ui {

struct LanguageInfo {
  std::string code;  // file name without .json: "en", "ja", "zh-Hans", ...
  std::string name;  // as the language calls itself
  std::string font;  // CJK face first: "jp", "sc", "tc" ("" = jp)
};

// The program's own language files (store-deb, STORE_PLAN 3.3): the Lang/ of
// the factory copy that came with the program ("" = none, the default). When
// set, a language file found there is always read from there, so language
// files older than the program (left in the data folder) cannot hide new
// sentences; the `dir` given below (the data folder's Lang/) only adds
// languages the program does not have. Set once at start, UI thread.
void setProgramLangDir(const std::string& dir);
const std::string& programLangDir();

// The language files of `dir` and of the program's folder (sorted by code;
// the program's file wins for the same code).
std::vector<LanguageInfo> listLanguages(const std::string& dir);

// Reads English and `code` from `dir` (English alone when `code` is "en" or
// missing), each from the program's folder first. False with `error` when
// English cannot be read; the ids are shown then.
bool setLanguage(const std::string& dir, const std::string& code, std::string* error = nullptr);
const std::string& languageCode();
const std::string& languageFont();  // "jp", "sc", "tc"
bool japanese();                    // the kana of VOICE lyrics are shown (else romaji)

// The sentence `id` in the current language.
const std::string& tr(const char* id);
// With `{0}`, `{1}` ... replaced.
std::string trf(const char* id, std::initializer_list<std::string> args);

// The folder of the language files: `dataDir`/Lang when it has any, else the
// repository's lang/ (OG_SOURCE_ROOT, tests and tools). With a program
// language folder set, `dataDir`/Lang whenever `dataDir` is given (it may hold
// only added languages, or nothing).
std::string findLangDir(const std::string& dataDir);

}  // namespace og::ui
