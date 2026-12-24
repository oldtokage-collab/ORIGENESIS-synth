#include "i18n.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <unordered_map>

namespace og::ui {

namespace {

using json = nlohmann::json;
using Table = std::unordered_map<std::string, std::string>;

struct State {
  bool ready = false;
  std::string code = "en";
  std::string font = "jp";
  Table en, current;
  std::unordered_map<std::string, std::string> missing;  // ids shown as themselves
};

State& state() {
  static State s;
  return s;
}

std::string& programDir() {
  static std::string d;
  return d;
}

// `<dir>/<code>.json`, from the program's folder when it has that file.
std::string langFile(const std::string& dir, const std::string& code) {
  const std::string name = code + ".json";
  std::error_code ec;
  if (!programDir().empty() && std::filesystem::is_regular_file(programDir() + "/" + name, ec))
    return programDir() + "/" + name;
  return dir + "/" + name;
}

bool readFile(const std::string& path, json& out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  out = json::parse(text, nullptr, false, true);
  return !out.is_discarded() && out.is_object();
}

bool readTable(const std::string& path, Table& out, std::string* font, std::string* name) {
  json j;
  if (!readFile(path, j)) return false;
  out.clear();
  auto s = j.find("strings");
  if (s != j.end() && s->is_object())
    for (auto it = s->begin(); it != s->end(); ++it)
      if (it->is_string()) out[it.key()] = it->get<std::string>();
  if (font) *font = j.value("font", std::string());
  if (name) *name = j.value("language", std::string());
  return true;
}

}  // namespace

void setProgramLangDir(const std::string& dir) { programDir() = dir; }
const std::string& programLangDir() { return programDir(); }

std::string findLangDir(const std::string& dataDir) {
  std::error_code ec;
  if (!dataDir.empty() && !programDir().empty()) return dataDir + "/Lang";
  if (!dataDir.empty() && std::filesystem::exists(dataDir + "/Lang/en.json", ec)) return dataDir + "/Lang";
#ifdef OG_SOURCE_ROOT
  return std::string(OG_SOURCE_ROOT) + "/lang";
#else
  return "lang";
#endif
}

std::vector<LanguageInfo> listLanguages(const std::string& dir) {
  std::vector<LanguageInfo> out;
  auto scan = [&out](const std::string& folder) {
    if (folder.empty()) return;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(folder, ec)) {
      std::error_code fec;
      if (!e.is_regular_file(fec) || e.path().extension() != ".json") continue;
      LanguageInfo li;
      li.code = e.path().stem().string();
      if (std::any_of(out.begin(), out.end(), [&li](const LanguageInfo& o) { return o.code == li.code; })) continue;
      Table t;
      if (!readTable(e.path().string(), t, &li.font, &li.name)) continue;
      if (li.name.empty()) li.name = li.code;
      out.push_back(li);
    }
  };
  scan(programDir());  // first: its file wins
  scan(dir);
  std::sort(out.begin(), out.end(), [](const LanguageInfo& a, const LanguageInfo& b) { return a.code < b.code; });
  return out;
}

bool setLanguage(const std::string& dir, const std::string& code, std::string* error) {
  State& s = state();
  s.ready = true;
  s.missing.clear();
  std::string font;
  const std::string enFile = langFile(dir, "en");
  const bool en = readTable(enFile, s.en, &font, nullptr);
  if (!en && error) *error = "language file not found: " + enFile;
  s.code = "en";
  s.font = font.empty() ? "jp" : font;
  s.current.clear();
  if (code != "en" && !code.empty()) {
    const std::string file = langFile(dir, code);
    if (readTable(file, s.current, &font, nullptr)) {
      s.code = code;
      s.font = font.empty() ? "jp" : font;
    } else if (error && en) {
      *error = "language file not found: " + file + " (English used)";
    }
  }
  return en;
}

const std::string& languageCode() { return state().code; }
const std::string& languageFont() { return state().font; }
bool japanese() { return state().code == "ja"; }

const std::string& tr(const char* id) {
  State& s = state();
  if (!s.ready) setLanguage(findLangDir(""), "en");
  const std::string key(id);
  auto it = s.current.find(key);
  if (it != s.current.end()) return it->second;
  it = s.en.find(key);
  if (it != s.en.end()) return it->second;
  return s.missing.emplace(key, key).first->second;
}

std::string trf(const char* id, std::initializer_list<std::string> args) {
  std::string out = tr(id);
  int k = 0;
  for (const std::string& a : args) {
    const std::string mark = "{" + std::to_string(k++) + "}";
    for (size_t p = out.find(mark); p != std::string::npos; p = out.find(mark, p + a.size())) out.replace(p, mark.size(), a);
  }
  return out;
}

}  // namespace og::ui
