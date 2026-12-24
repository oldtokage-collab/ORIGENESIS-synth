// Develop presets (v0.76, SPEC 11.1): a whole set of develop settings saved
// apart from patches (device folder DevelopPresets/), plus built-in presets.
// A preset replaces all develop settings of an image slot.
#pragma once

#include <string>
#include <vector>

#include "core/develop.h"
#include "patch_json.h"

namespace og {

struct DevelopPreset {
  std::string name;
  DevelopSettings settings;
};

// Built-in presets: Monochrome, High Contrast, Low Key, High Key, Soft,
// Gritty Film.
const std::vector<DevelopPreset>& builtinDevelopPresets();
// By name, ignoring case; '_' may stand for a space.
bool findBuiltinDevelopPreset(const std::string& name, DevelopSettings& out);

// "DevelopPresets/<name>.json", relative to the data folder.
std::string developPresetPath(const std::string& name);

// {"format": 1, "name": "...", "develop": {...}}
std::string developPresetToJson(const std::string& name, const DevelopSettings& d);
PatchIoResult developPresetFromJson(const std::string& text, std::string& name, DevelopSettings& out);
bool saveDevelopPreset(const std::string& path, const std::string& name, const DevelopSettings& d,
                       std::string* error = nullptr);
PatchIoResult loadDevelopPreset(const std::string& path, std::string& name, DevelopSettings& out);

// v0.99.4: the presets in list order (the IMG screen and the Web PAINT): the
// built-in ones, then those of <dataDir>/DevelopPresets by name (user = true).
struct DevelopPresetEntry {
  std::string name;
  DevelopSettings settings;
  bool user = false;
};
std::vector<DevelopPresetEntry> listDevelopPresets(const std::string& dataDir);

}  // namespace og
