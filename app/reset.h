// Settings reset and factory reset (v0.98.13, SPEC 15, 16, 19).
// Runs strictly with regular user privileges (Store-ready: never touches OS
// settings, sudo, or root files). Shared between the device UI, CLI
// (--reset-settings), and future Web editor (v0.99).
// App layer only: never call on the audio thread.
#pragma once

#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <functional>
#include <limits>
#include <string>

#include "paths.h"
#include "settings.h"

namespace og {

// Extra disk headroom required beyond the factory seed size before starting a
// factory reset (staging copy + atomic metadata headroom).
inline constexpr uint64_t kFactorySafetyMarginBytes = 16ULL * 1024ULL * 1024ULL;

// Flushes and fsyncs an open file (no-op on Windows beyond the flush).
void syncFileDescriptor(std::FILE* f);

// Copies `src` to `dst` through "<dst>.tmp" + fsync + rename, so a power cut
// leaves either the old state or the whole file (never a partial `dst`).
// Creates dst's folder. Replaces an existing `dst`.
bool copyFileDurable(const std::filesystem::path& src, const std::filesystem::path& dst, std::string* error);

// Formats a byte count concisely for the UI ("15.1 MB", "1.8 GB", "512 KB").
std::string formatByteSize(uint64_t bytes);

// Local wall-clock timestamp "YYYYMMDD_HHMM" (`now == 0` uses current time).
std::string backupTimestamp(std::time_t now = 0);

// Next non-colliding backup file under `<dataDir>/Backup/`, e.g.
// "<dataDir>/Backup/settings_20261205_1530.json" (or "_2.json", ...).
// `outRel` receives "Backup/settings_....json" when non-null.
std::string nextSettingsBackupPath(const std::string& dataDir,
                                   const std::string& prefix = "settings_",
                                   std::time_t now = 0,
                                   std::string* outRel = nullptr);

// Next non-colliding factory reset backup directory under `<dataDir>/Backup/`,
// e.g. "<dataDir>/Backup/reset_20261205_1530" (or "_2", ...).
// `outRel` receives "Backup/reset_.../" when non-null.
std::string nextFactoryBackupDir(const std::string& dataDir,
                                 std::time_t now = 0,
                                 std::string* outRel = nullptr);

struct SettingsResetOptions {
  bool keepFavorites = true;
  bool keepAuthor = true;
  bool keepLanguage = true;
  int defaultBuffer = 0;   // 0 = DeviceSettings default (256); Zero uses 128
  int defaultPeriods = 0;  // 0 = DeviceSettings default (2); Zero uses 3
  std::time_t now = 0;
};

struct SettingsResetResult {
  bool ok = false;
  bool hadPrevious = false;
  bool previousCorrupt = false;
  std::string backupPath;  // empty when no settings.json existed before
  std::string backupRel;
  Settings applied;
  std::string error;
};

// Resets `<dataDir>/settings.json` to defaults while backing up any existing
// settings.json to `Backup/settings_YYYYMMDD_HHMM.json`. Never touches patches,
// materials, recordings, photos, patterns, or OS settings.
SettingsResetResult resetSettingsFile(const std::string& dataDir,
                                      const SettingsResetOptions& opt = {});

// The defaults with the platform's audio buffer (0: the settings' own).
Settings makeFreshSettings(int defaultBuffer, int defaultPeriods);

struct CorruptSettingsRecovery {
  bool backedUp = false;
  bool written = false;  // v0.99.29 (S3): the fresh settings are in settings.json
  std::string backupPath;
  std::string backupRel;
  Settings fresh;
  std::string error;
};

// Called at startup when `<dataDir>/settings.json` exists but cannot be parsed.
// Copies the broken file to `Backup/settings_broken_YYYYMMDD_HHMM.json` and
// writes clean platform defaults to `<dataDir>/settings.json`. v0.99.29 (S3):
// without a backup the broken file stays as it is (written = false): the
// caller runs on `fresh` and must not save over it.
CorruptSettingsRecovery recoverCorruptSettings(const std::string& dataDir,
                                               int defaultBuffer = 0,
                                               int defaultPeriods = 0,
                                               std::time_t now = 0);

enum class ResetPhase : uint8_t { Idle = 0, Staging, BackingUp, Applying, Cleaning, Done };

struct ResetProgress {
  ResetPhase phase = ResetPhase::Idle;
  int done = 0;
  int total = 0;
};

using ResetProgressFn = std::function<void(const ResetProgress&)>;

struct FactoryResetOptions {
  bool keepLanguage = true;
  int defaultBuffer = 0;
  int defaultPeriods = 0;
  std::time_t now = 0;
  // Testing hook: when not UINT64_MAX, overrides filesystem free space check.
  uint64_t overrideAvailableBytes = std::numeric_limits<uint64_t>::max();
};

struct FactoryResetPlan {
  bool ok = false;            // factoryValid && enoughSpace
  bool factoryValid = false;
  bool enoughSpace = false;
  uint64_t factoryBytes = 0;
  int factoryFiles = 0;
  uint64_t requiredBytes = 0;
  uint64_t availableBytes = 0;
  std::string backupRel;      // planned "Backup/reset_YYYYMMDD_HHMM/"
  std::string error;
};

// Pre-flight inspection (read-only; modifies nothing on disk).
FactoryResetPlan planFactoryReset(const AppPaths& paths, const FactoryResetOptions& opt = {});

struct FactoryResetResult {
  bool ok = false;
  bool lowSpace = false;
  bool missingFactory = false;
  std::string backupPath;
  std::string backupRel;
  int movedItems = 0;
  int restoredFiles = 0;
  Settings applied;
  std::string error;
};

// Restores settings and the 5 factory data folders (Patches, Samples, Tapes,
// Images, Tables) from `paths.factoryDir`, moving every user-created or
// modified file (including any user-added files under Lang/, plus Patterns/,
// DevelopPresets/, Trash/, Screenshots/, init.json, Cache/recovery/) to
// `Backup/reset_YYYYMMDD_HHMM/` without deleting any user data. Languages are
// read from the program's factory copy, so dataDir/Lang/ is not recreated.
// Power-loss safe: stages factory files in `.factory_stage/` before modifying
// any live folder, then swaps atomically with `.reset_in_progress`.
FactoryResetResult runFactoryReset(const AppPaths& paths,
                                   const FactoryResetOptions& opt = {},
                                   const ResetProgressFn& progress = {});

struct InterruptedResetResult {
  bool recovered = false;     // .reset_in_progress was found and completed
  bool failed = false;        // v0.99.29 (R6): found, but something could not be moved (error); tried again at the next start
  std::string error;
  bool cleanedStage = false;  // stale Phase-1 .factory_stage was cleaned up
  std::string backupRel;
  std::string message;
};

// Called at startup before scanning patches or loading settings. If a previous
// factory reset was interrupted by power loss, safely completes any pending
// swap or cleans up stale staging folders so ORIGENESIS always boots cleanly.
// v0.99.29 (R6): a folder whose user files cannot all be moved to the backup
// is left as it is, with the marker and the staged files, for the next start.
InterruptedResetResult recoverInterruptedReset(const std::string& dataDir);

}  // namespace og
