// Centralized data and factory-seed path resolution (v0.98.13, SPEC 16 & 17).
// Keeping path resolution in one place prepares ORIGENESIS for the M5 Store
// (.deb under /usr/share/APPLaunch/) where the read-only program/factory tree
// lives separately from the user's writable data folder.
#pragma once

#include <string>

#include "file_util.h"

namespace og {

struct AppPaths {
  std::string dataDir;     // writable user data folder (~/ORIGENESIS, --data)
  std::string factoryDir;  // read-only factory seed folder ("" if unavailable)
  std::string webDir;      // v0.99.0: read-only Web editor static assets folder ("" if unavailable)
  // Store .deb layout: the program sits in <prefix>/bin and its factory seed in
  // <prefix>/share/origenesis/factory (/usr/share/APPLaunch/...). Only then is
  // the data folder seeded from the factory copy at start (app/first_run.h).
  bool packaged = false;

  std::string settingsFile() const { return joinPath(dataDir, "settings.json"); }
  std::string backupDir() const { return joinPath(dataDir, "Backup"); }
  std::string patchesDir() const { return joinPath(dataDir, "Patches"); }
  std::string samplesDir() const { return joinPath(dataDir, "Samples"); }
  std::string tapesDir() const { return joinPath(dataDir, "Tapes"); }
  std::string imagesDir() const { return joinPath(dataDir, "Images"); }
  std::string tablesDir() const { return joinPath(dataDir, "Tables"); }
  std::string cardsDir() const { return joinPath(dataDir, "Cards"); }
  std::string langDir() const { return joinPath(dataDir, "Lang"); }
  std::string patternsDir() const { return joinPath(dataDir, "Patterns"); }
  std::string developPresetsDir() const { return joinPath(dataDir, "DevelopPresets"); }
  std::string trashDir() const { return joinPath(dataDir, "Trash"); }
  std::string trashPatchesDir() const { return joinPath(trashDir(), "Patches"); }
  std::string cacheDir() const { return joinPath(dataDir, "Cache"); }
  std::string webSessionsFile() const { return joinPath(cacheDir(), "web_sessions.json"); }
  std::string screenshotsDir() const { return joinPath(dataDir, "Screenshots"); }
  std::string initPatchFile() const { return joinPath(dataDir, "init.json"); }
  std::string factoryVersionFile() const { return joinPath(dataDir, ".factory_version"); }
};

// The six factory-seeded folders (order matches deploy.sh / CMake og_data).
inline constexpr int kFactoryFolderCount = 6;
extern const char* const kFactoryFolders[kFactoryFolderCount];

// True when `dir` contains all six factory folders, at least one .json patch
// under Patches/, and Lang/en.json.
bool isValidFactoryDir(const std::string& dir);

// True when `dir` contains Web editor static files (at least index.html).
bool isValidWebDir(const std::string& dir);

// Resolves writable dataDir and read-only factoryDir in one place.
// factoryDir search order:
//   1. explicitFactoryDir (when non-empty)
//   2. <exeDir>/factory                         (~/ORIGENESIS/bin/factory)
//   3. <exeDir>/../share/origenesis/factory     (Store .deb layout)
//   4. <exeDir>/../factory, <exeDir>/../../factory (PC build tree)
//   5. OG_FACTORY_DIR compile-time default      (PC build/factory)
AppPaths resolveAppPaths(const std::string& explicitDataDir,
                         const std::string& programPath = "",
                         const std::string& explicitFactoryDir = "");

}  // namespace og
