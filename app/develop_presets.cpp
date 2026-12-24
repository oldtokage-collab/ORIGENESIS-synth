#include "develop_presets.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <nlohmann/json.hpp>

#include "file_util.h"

namespace og {
namespace {

using json = nlohmann::json;

constexpr int kPresetFormat = 1;

std::vector<DevelopPreset> makeBuiltins() {
  std::vector<DevelopPreset> v;
  DevelopSettings d;
  d.saturation = -100.0f;  // R = G = B: mono sound
  v.push_back({"Monochrome", d});

  d = DevelopSettings{};
  d.contrast = 70.0f;
  d.whites = 30.0f;
  d.blacks = -30.0f;
  d.clarity = 30.0f;
  v.push_back({"High Contrast", d});

  d = DevelopSettings{};
  d.exposure = -1.0f;
  d.highlights = 20.0f;
  d.shadows = -40.0f;
  d.blacks = -30.0f;
  d.contrast = 20.0f;
  v.push_back({"Low Key", d});

  d = DevelopSettings{};
  d.exposure = 1.0f;
  d.highlights = -40.0f;
  d.shadows = 50.0f;
  d.contrast = -20.0f;
  v.push_back({"High Key", d});

  d = DevelopSettings{};
  d.contrast = -40.0f;
  d.highlights = -20.0f;
  d.texture = -40.0f;
  d.clarity = -50.0f;
  v.push_back({"Soft", d});

  d = DevelopSettings{};
  d.clarity = 20.0f;
  d.saturation = -30.0f;
  d.curvePoints = 4;
  d.curve[0] = {0.0f, 25.0f};  // faded blacks
  d.curve[1] = {64.0f, 60.0f};
  d.curve[2] = {192.0f, 200.0f};
  d.curve[3] = {255.0f, 240.0f};
  d.vignetteAmount = -30.0f;
  d.grainAmount = 60.0f;
  d.grainSize = 40.0f;
  d.grainRoughness = 70.0f;
  v.push_back({"Gritty Film", d});
  for (DevelopPreset& p : v) sanitize(p.settings);
  return v;
}

// Lower case, '_' as a space ("high_contrast" finds "High Contrast").
std::string lower(std::string s) {
  for (char& c : s) c = c == '_' ? ' ' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

}  // namespace

const std::vector<DevelopPreset>& builtinDevelopPresets() {
  static const std::vector<DevelopPreset> presets = makeBuiltins();
  return presets;
}

bool findBuiltinDevelopPreset(const std::string& name, DevelopSettings& out) {
  for (const DevelopPreset& p : builtinDevelopPresets()) {
    if (lower(p.name) == lower(name)) {
      out = p.settings;
      return true;
    }
  }
  return false;
}

std::string developPresetPath(const std::string& name) { return "DevelopPresets/" + name + ".json"; }

std::vector<DevelopPresetEntry> listDevelopPresets(const std::string& dataDir) {
  namespace fs = std::filesystem;
  std::vector<DevelopPresetEntry> out;
  for (const DevelopPreset& p : builtinDevelopPresets()) out.push_back({p.name, p.settings, false});
  std::error_code ec;
  const fs::path root = fs::path(dataDir.empty() ? std::string(".") : dataDir) / "DevelopPresets";
  if (!fs::is_directory(root, ec)) return out;
  std::vector<DevelopPresetEntry> user;
  for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
    if (it->path().extension() != ".json") continue;
    DevelopPresetEntry e;
    e.user = true;
    if (loadDevelopPreset(it->path().string(), e.name, e.settings).ok) {
      if (e.name.empty()) e.name = it->path().stem().string();
      user.push_back(e);
    }
  }
  std::sort(user.begin(), user.end(), [](const DevelopPresetEntry& a, const DevelopPresetEntry& b) { return a.name < b.name; });
  out.insert(out.end(), user.begin(), user.end());
  return out;
}

std::string developPresetToJson(const std::string& name, const DevelopSettings& d) {
  json j;
  j["format"] = kPresetFormat;
  j["name"] = name;
  j["develop"] = json::parse(developToJson(d));
  return j.dump(2) + "\n";
}

PatchIoResult developPresetFromJson(const std::string& text, std::string& name, DevelopSettings& out) {
  PatchIoResult res;
  json j = json::parse(text, nullptr, false, true);
  if (j.is_discarded() || !j.is_object()) {
    res.error = "preset must be a JSON object";
    return res;
  }
  auto dv = j.find("develop");
  if (dv == j.end() || !dv->is_object()) {
    res.error = "missing \"develop\"";
    return res;
  }
  DevelopSettings d;  // a preset replaces every setting
  res = developFromJson(dv->dump(), d);
  if (!res.ok) return res;
  auto n = j.find("name");
  name = n != j.end() && n->is_string() ? n->get<std::string>() : std::string();
  out = d;
  return res;
}

bool saveDevelopPreset(const std::string& path, const std::string& name, const DevelopSettings& d,
                       std::string* error) {
  return writeFileAtomic(path, developPresetToJson(name, d), error);
}

PatchIoResult loadDevelopPreset(const std::string& path, std::string& name, DevelopSettings& out) {
  PatchIoResult res;
  std::string text;
  if (!readTextFile(path, text, &res.error)) return res;
  return developPresetFromJson(text, name, out);
}

}  // namespace og
