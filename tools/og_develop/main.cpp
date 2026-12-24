// og_develop: develops an image slot of a patch and writes the result as PNG
// (SPEC 11.1), so the develop settings can be checked by eye without a
// screen. It can also change the develop settings and write the patch back.
//
//   og_develop --patch P.json [--slot 1..4] [--data dir] --out developed.png
//
// Options:
//   --original <png>       the undeveloped image of the slot (for comparison)
//   --preset <name|file>   replace the slot's develop settings by a built-in
//                          preset (name) or a preset file (.json)
//   --set key=value        change one develop value (repeatable, applied after
//                          --preset), e.g. --set exposure=1.5,
//                          --set sharpen_direction=horizontal,
//                          --set "tone_curve=[[0,0],[64,40],[192,215],[255,255]]"
//   --write-patch <json>   save the patch with the changed settings
//   --save-preset <json>   save the slot's settings as a preset file
//   --name <text>          preset name for --save-preset (default: file name)
//   --time <n>             develop n times and print the time per run
//   --list-presets         print the built-in presets
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "config.h"
#include "core/develop.h"
#include "core/prepared_patch.h"
#include "develop_presets.h"
#include "file_util.h"
#include "image_write.h"
#include "patch_json.h"
#include "resource_loader.h"

namespace {

void usage() {
  std::fprintf(stderr,
               "%s og_develop %s\n"
               "usage: og_develop --patch P.json [--slot 1..4] [--data dir] [--out developed.png]\n"
               "       [--original source.png] [--preset name|file.json] [--set key=value ...]\n"
               "       [--write-patch out.json] [--save-preset file.json [--name text]] [--time n]\n"
               "       og_develop --list-presets\n",
               og::config::kProductName, og::config::kVersion);
}

// "1.5", "true", "[[0,0],[255,255]]" are JSON already; anything else
// ("horizontal") becomes a JSON string.
std::string jsonValue(const std::string& v) {
  if (v.empty()) return "\"\"";
  const char c = v[0];
  if (v == "true" || v == "false" || c == '[' || c == '"' || c == '-' || c == '+' || c == '.' ||
      (c >= '0' && c <= '9'))
    return v[0] == '+' ? v.substr(1) : v;
  return "\"" + v + "\"";
}

}  // namespace

int main(int argc, char** argv) {
  std::string patchPath, dataDir, outPath, originalPath, preset, writePatch, savePreset, presetName;
  std::vector<std::string> sets;
  int slot = 1, timeRuns = 0;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto value = [&](const char* name) -> std::string {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "missing value for %s\n", name);
        std::exit(2);
      }
      return argv[++i];
    };
    if (a == "--patch") patchPath = value("--patch");
    else if (a == "--slot") slot = std::atoi(value("--slot").c_str());
    else if (a == "--data") dataDir = value("--data");
    else if (a == "--out") outPath = value("--out");
    else if (a == "--original") originalPath = value("--original");
    else if (a == "--preset") preset = value("--preset");
    else if (a == "--set") sets.push_back(value("--set"));
    else if (a == "--write-patch") writePatch = value("--write-patch");
    else if (a == "--save-preset") savePreset = value("--save-preset");
    else if (a == "--name") presetName = value("--name");
    else if (a == "--time") timeRuns = std::atoi(value("--time").c_str());
    else if (a == "--list-presets") {
      for (const og::DevelopPreset& p : og::builtinDevelopPresets()) {
        std::printf("%s: %s\n", p.name.c_str(), og::developToJson(p.settings, -1).c_str());
      }
      return 0;
    } else if (a == "--help" || a == "-h") {
      usage();
      return 0;
    } else {
      std::fprintf(stderr, "unknown option %s\n", a.c_str());
      usage();
      return 2;
    }
  }
  if (patchPath.empty() || slot < 1 || slot > og::kNumImageSlots) {
    usage();
    return 2;
  }

  og::Patch patch;
  const og::PatchIoResult pr = og::loadPatchFile(patchPath, patch);
  if (!pr.ok) {
    std::fprintf(stderr, "patch %s: %s\n", patchPath.c_str(), pr.error.c_str());
    return 1;
  }
  for (const std::string& w : pr.warnings) std::fprintf(stderr, "patch warning: %s\n", w.c_str());
  og::ImageSlot& im = patch.images[static_cast<size_t>(slot - 1)];
  if (im.empty()) {
    std::fprintf(stderr, "image slot %d of %s is empty\n", slot, patchPath.c_str());
    return 1;
  }

  // Settings changes.
  if (!preset.empty()) {
    std::string name;
    og::DevelopSettings d;
    const bool file = preset.size() > 5 && preset.compare(preset.size() - 5, 5, ".json") == 0;
    if (file) {
      const og::PatchIoResult r = og::loadDevelopPreset(preset, name, d);
      if (!r.ok) {
        std::fprintf(stderr, "preset %s: %s\n", preset.c_str(), r.error.c_str());
        return 1;
      }
      for (const std::string& w : r.warnings) std::fprintf(stderr, "preset warning: %s\n", w.c_str());
    } else if (!og::findBuiltinDevelopPreset(preset, d)) {
      std::fprintf(stderr, "unknown preset '%s' (see --list-presets)\n", preset.c_str());
      return 2;
    }
    im.develop = d;
  }
  for (const std::string& s : sets) {
    const size_t eq = s.find('=');
    const std::string key = eq == std::string::npos ? s : s.substr(0, eq);
    if (eq == std::string::npos || !og::isDevelopKey(key)) {
      std::fprintf(stderr, "--set %s: unknown develop key or missing value\n", s.c_str());
      return 2;
    }
    const og::PatchIoResult r = og::developFromJson("{\"" + key + "\": " + jsonValue(s.substr(eq + 1)) + "}", im.develop);
    if (!r.ok || !r.warnings.empty()) {
      std::fprintf(stderr, "--set %s: %s\n", s.c_str(), r.ok ? r.warnings[0].c_str() : r.error.c_str());
      return 2;
    }
  }
  if (!writePatch.empty()) {
    std::string err;
    if (!og::savePatchFile(writePatch, patch, &err)) {
      std::fprintf(stderr, "%s\n", err.c_str());
      return 1;
    }
  }
  if (!savePreset.empty()) {
    std::string name = presetName;
    if (name.empty()) {
      name = og::fileName(savePreset);
      if (name.size() > 5 && name.compare(name.size() - 5, 5, ".json") == 0) name.resize(name.size() - 5);
    }
    std::string err;
    if (!og::saveDevelopPreset(savePreset, name, im.develop, &err)) {
      std::fprintf(stderr, "%s\n", err.c_str());
      return 1;
    }
  }

  // Develop (the same path the engine uses, preparePatch()).
  if (dataDir.empty()) {
    dataDir = og::parentPath(patchPath);
    if (dataDir.empty()) dataDir = ".";
  }
  og::FileResourceLoader loader(dataDir);
  auto pp = std::make_unique<og::PreparedPatch>();
  og::preparePatch(patch, *pp, &loader);
  const og::ImageGrid* developed = pp->res.images[static_cast<size_t>(slot - 1)];
  if (!developed) {
    for (const std::string& w : pp->warnings) std::fprintf(stderr, "resource error: %s\n", w.c_str());
    std::fprintf(stderr, "image slot %d did not load (data folder '%s')\n", slot, dataDir.c_str());
    return 1;
  }
  const og::ImageGrid* source = pp->sourceImages[static_cast<size_t>(slot - 1)]
                                    ? pp->sourceImages[static_cast<size_t>(slot - 1)].get()
                                    : developed;
  std::printf("slot %d: %s, %d x %d -> %d x %d\n", slot, im.source.data(), source->cols(), og::ImageGrid::kRows,
              developed->cols(), og::ImageGrid::kRows);
  std::printf("develop: %s%s\n", og::developToJson(im.develop, -1).c_str(),
              og::isIdentity(im.develop) ? " (no change)" : "");
  std::string err;
  if (!outPath.empty() && !og::saveImageGridPng(outPath, *developed, &err)) {
    std::fprintf(stderr, "%s\n", err.c_str());
    return 1;
  }
  if (!originalPath.empty() && !og::saveImageGridPng(originalPath, *source, &err)) {
    std::fprintf(stderr, "%s\n", err.c_str());
    return 1;
  }
  if (timeRuns > 0) {
    og::ImageDeveloper dev;
    og::ImageGrid out;
    const uint32_t seed = og::developSeed(patch.seed, slot - 1);
    dev.run(*source, im.develop, seed, out);  // first run sizes the buffers
    double best = 1e30, total = 0.0;
    for (int r = 0; r < timeRuns; ++r) {
      const auto t0 = std::chrono::steady_clock::now();
      dev.run(*source, im.develop, seed, out);
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      best = std::min(best, ms);
      total += ms;
    }
    std::printf("develop time: %.3f ms per run (best %.3f ms, %d runs)\n", total / timeRuns, best, timeRuns);
  }
  return 0;
}
