// First start and upgrades of the Store build (SPEC 16, 17; store-deb).
//
// The Store .deb installs the program and a read-only factory copy under
// /usr/share/APPLaunch/ as root and cannot write the user's home. og_zero
// fills the data folder (~/ORIGENESIS) itself:
//
//   - first start (no <data>/.factory_version): every factory file of
//     Patches/, Samples/, Tapes/, Images/ and Tables/ that the data folder does
//     not have is copied (files already there are never replaced);
//   - a newer program (.factory_version names another version, or the factory
//     copy has files it does not list): only factory files that are new
//     since then are added, so a factory patch the user
//     deleted on purpose does not come back, and nothing the user changed is
//     overwritten.
//
// Lang/ is not copied: the program reads its own languages from the factory
// copy (ui::setProgramLangDir), the data folder's Lang/ only adds languages.
//
// Power cuts: each file is written as "<file>.tmp", fsynced and renamed, and
// .factory_version is written last (also through a rename). An interrupted
// start therefore copies the rest at the next start. The free space is checked
// first (files to copy + kFactorySafetyMarginBytes); without it nothing is
// copied and the next start tries again.
//
// App layer only: never call on the audio thread.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "paths.h"

namespace og {

// The factory folders copied into the data folder (Lang/ is not: see above).
inline constexpr int kSeedFolderCount = 5;
extern const char* const kSeedFolders[kSeedFolderCount];

struct FactorySeedResult {
  bool checked = false;    // .factory_version was missing, named another version or missed files
  bool firstRun = false;   // there was no .factory_version
  std::string previousVersion;
  int copied = 0;
  uint64_t copiedBytes = 0;
  std::vector<std::string> added;  // data-relative paths ("Patches/x.json")
  bool noSpace = false;            // nothing copied: not enough free space
  uint64_t neededBytes = 0;        // with the margin (when noSpace)
  uint64_t freeBytes = 0;
  std::string error;               // a copy or the version file failed
  bool ok() const { return !noSpace && error.empty(); }
};

// The factory files under the seed folders, as sorted data-relative paths with
// '/' separators. Regular files only (links are skipped).
std::vector<std::string> listFactorySeedFiles(const std::string& factoryDir);

// Seeds `paths.dataDir` from `paths.factoryDir` as described above, for the
// program version `version`. Does nothing when factoryDir is not a valid
// factory copy. `freeBytesOverride` (tests) replaces the measured free space.
FactorySeedResult seedFactoryData(const AppPaths& paths, const std::string& version,
                                  int64_t freeBytesOverride = -1);

}  // namespace og
