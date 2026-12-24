#include "reset.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

#include "file_util.h"
#include "first_run.h"

namespace og {
namespace {

namespace fs = std::filesystem;

constexpr const char* kStageDirName = ".factory_stage";
constexpr const char* kOldDirName = ".factory_old";
constexpr const char* kMarkerName = ".reset_in_progress";

// User-only folders / files moved into Backup/reset_.../ on factory reset.
const char* const kUserOnlyItems[] = {
    "Patterns", "DevelopPresets", "Trash", "Screenshots", "init.json"};

}  // namespace

void syncFileDescriptor(std::FILE* f) {
  if (!f) return;
  std::fflush(f);
#ifndef _WIN32
  ::fsync(::fileno(f));
#endif
}

bool copyFileDurable(const fs::path& src, const fs::path& dst, std::string* error) {
  std::error_code ec;
  fs::create_directories(dst.parent_path(), ec);
  if (ec) {
    if (error) *error = "cannot create folder " + dst.parent_path().string() + ": " + ec.message();
    return false;
  }
  std::ifstream in(src, std::ios::binary);
  if (!in) {
    if (error) *error = "cannot open " + src.string();
    return false;
  }
  const fs::path tmp = dst.string() + ".tmp";
  std::FILE* out = std::fopen(tmp.string().c_str(), "wb");
  if (!out) {
    if (error) *error = "cannot create " + tmp.string();
    return false;
  }
  char buf[65536];
  bool ok = true;
  while (in) {
    in.read(buf, sizeof buf);
    const std::streamsize got = in.gcount();
    if (got > 0) {
      if (std::fwrite(buf, 1, static_cast<size_t>(got), out) != static_cast<size_t>(got)) {
        ok = false;
        break;
      }
    }
  }
  if (!in.eof() && in.fail()) ok = false;
  if (ok) syncFileDescriptor(out);
  if (std::fclose(out) != 0) ok = false;
  if (!ok) {
    fs::remove(tmp, ec);
    if (error) *error = "failed writing " + dst.string();
    return false;
  }
  std::string err;
  if (!replaceFile(tmp.string(), dst.string(), &err)) {  // v0.99.29: dst is never removed first
    fs::remove(tmp, ec);
    if (error) *error = "cannot place " + dst.string() + ": " + err;
    return false;
  }
  return true;
}

namespace {

bool filesIdentical(const fs::path& a, const fs::path& b) {
  std::error_code ec;
  const auto sa = fs::file_size(a, ec);
  if (ec) return false;
  const auto sb = fs::file_size(b, ec);
  if (ec || sa != sb) return false;
  std::ifstream fa(a, std::ios::binary);
  std::ifstream fb(b, std::ios::binary);
  if (!fa || !fb) return false;
  char ba[16384], bb[16384];
  while (fa && fb) {
    fa.read(ba, sizeof ba);
    fb.read(bb, sizeof bb);
    const std::streamsize na = fa.gcount();
    const std::streamsize nb = fb.gcount();
    if (na != nb) return false;
    if (na > 0 && std::memcmp(ba, bb, static_cast<size_t>(na)) != 0) return false;
  }
  return fa.eof() && fb.eof();
}

// Returns a non-colliding path if `dst` already exists ("foo.json" -> "foo_2.json").
fs::path nonCollidingPath(const fs::path& dst) {
  std::error_code ec;
  if (!fs::exists(dst, ec)) return dst;
  const fs::path parent = dst.parent_path();
  const std::string stem = dst.stem().string();
  const std::string ext = dst.extension().string();
  for (int n = 2; n < 10000; ++n) {
    const fs::path cand = parent / (stem + "_" + std::to_string(n) + ext);
    if (!fs::exists(cand, ec)) return cand;
  }
  return parent / (stem + "_99999" + ext);
}

// Moves a file or directory `src` to `dst` (preferring O(1) rename; falling back
// to durable copy + remove only if rename fails across filesystems). Never
// overwrites an existing target.
bool movePathPreserve(const fs::path& src, const fs::path& dstRaw, std::string* error) {
  std::error_code ec;
  if (!fs::exists(src, ec)) return true;
  const fs::path dst = nonCollidingPath(dstRaw);
  fs::create_directories(dst.parent_path(), ec);
  if (ec) {
    if (error) *error = "cannot create backup folder " + dst.parent_path().string() + ": " + ec.message();
    return false;
  }
  fs::rename(src, dst, ec);
  if (!ec) return true;
  // Cross-device fallback: copy durably, then remove source.
  if (fs::is_directory(src, ec)) {
    fs::create_directories(dst, ec);
    if (ec) {
      if (error) *error = "cannot create backup folder " + dst.string() + ": " + ec.message();
      return false;
    }
    for (fs::recursive_directory_iterator it(src, ec), end; !ec && it != end; it.increment(ec)) {
      const fs::path rel = fs::relative(it->path(), src, ec);
      const fs::path target = dst / rel;
      if (it->is_directory(ec)) {
        fs::create_directories(target, ec);
      } else if (it->is_regular_file(ec)) {
        if (!copyFileDurable(it->path(), target, error)) return false;
      }
    }
    if (ec) {
      if (error) *error = "cannot copy directory " + src.string() + ": " + ec.message();
      return false;
    }
    fs::remove_all(src, ec);
    return true;
  }
  if (!copyFileDurable(src, dst, error)) return false;
  fs::remove(src, ec);
  return true;
}

// Moves every user-created or modified entry out of `liveDir` into `backupDir`
// by comparing against `seedDir`. Subdirectories that do not exist in `seedDir`
// (e.g. Images/Camera/, Tapes/MK2 Flute/) are moved in a single O(1) rename().
bool extractUserEntries(const fs::path& liveDir,
                        const fs::path& seedDir,
                        const fs::path& backupDir,
                        int& movedCount,
                        std::string* error) {
  std::error_code ec;
  if (!fs::is_directory(liveDir, ec)) return true;
  std::vector<fs::path> entries;
  for (fs::directory_iterator it(liveDir, ec), end; !ec && it != end; it.increment(ec)) {
    entries.push_back(it->path());
  }
  if (ec) {  // v0.99.29 (R6): a list cut short would leave user files behind to be removed
    if (error) *error = "cannot read folder " + liveDir.string() + ": " + ec.message();
    return false;
  }
  std::sort(entries.begin(), entries.end());
  for (const fs::path& p : entries) {
    const fs::path name = p.filename();
    const fs::path seedMatch = seedDir / name;
    const fs::path backupTarget = backupDir / name;
    const bool isDir = fs::is_directory(p, ec);
    if (isDir) {
      if (!fs::is_directory(seedMatch, ec)) {
        // Whole user subdirectory (e.g. Camera photos, user tape library): O(1) rename.
        if (!movePathPreserve(p, backupTarget, error)) return false;
        ++movedCount;
      } else {
        if (!extractUserEntries(p, seedMatch, backupTarget, movedCount, error)) return false;
      }
    } else if (fs::is_regular_file(p, ec) || fs::is_symlink(p, ec)) {
      const bool identical = fs::is_regular_file(seedMatch, ec) && filesIdentical(p, seedMatch);
      if (!identical) {
        if (!movePathPreserve(p, backupTarget, error)) return false;
        ++movedCount;
      }
    }
  }
  return true;
}

bool countFactorySeed(const fs::path& factoryDir, uint64_t& totalBytes, int& totalFiles) {
  totalBytes = 0;
  totalFiles = 0;
  std::error_code ec;
  for (const char* sub : kSeedFolders) {
    const fs::path dir = factoryDir / sub;
    if (!fs::is_directory(dir, ec)) return false;
    for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
      if (it->is_regular_file(ec)) {
        totalBytes += it->file_size(ec);
        ++totalFiles;
      }
    }
    if (ec) return false;
  }
  return totalFiles > 0;
}

void removeRegenerableCaches(const fs::path& dataRoot) {
  std::error_code ec;
  fs::remove_all(dataRoot / "Cache" / "Thumbs", ec);
  fs::remove(dataRoot / "Cache" / "material_index.tsv", ec);
}

bool moveUserOnlyItems(const fs::path& dataRoot, const fs::path& backupRoot, int& movedCount, std::string* error) {
  std::error_code ec;
  for (const char* name : kUserOnlyItems) {
    const fs::path src = dataRoot / name;
    if (fs::exists(src, ec)) {
      if (!movePathPreserve(src, backupRoot / name, error)) return false;
      ++movedCount;
    }
  }
  const fs::path rec = dataRoot / "Cache" / "recovery";
  if (fs::is_directory(rec, ec) && !fs::is_empty(rec, ec)) {
    if (!movePathPreserve(rec, backupRoot / "recovery", error)) return false;
    ++movedCount;
  }
  return true;
}

}  // namespace

std::string formatByteSize(uint64_t bytes) {
  char buf[32];
  constexpr double kKB = 1024.0;
  constexpr double kMB = 1024.0 * 1024.0;
  constexpr double kGB = 1024.0 * 1024.0 * 1024.0;
  if (bytes >= static_cast<uint64_t>(kGB)) {
    std::snprintf(buf, sizeof buf, "%.1f GB", static_cast<double>(bytes) / kGB);
  } else if (bytes >= static_cast<uint64_t>(100.0 * kMB)) {
    std::snprintf(buf, sizeof buf, "%.0f MB", static_cast<double>(bytes) / kMB);
  } else if (bytes >= static_cast<uint64_t>(kMB)) {
    std::snprintf(buf, sizeof buf, "%.1f MB", static_cast<double>(bytes) / kMB);
  } else if (bytes >= static_cast<uint64_t>(kKB)) {
    std::snprintf(buf, sizeof buf, "%.0f KB", static_cast<double>(bytes) / kKB);
  } else {
    std::snprintf(buf, sizeof buf, "%llu B", static_cast<unsigned long long>(bytes));
  }
  return buf;
}

std::string backupTimestamp(std::time_t now) {
  if (now == 0) now = std::time(nullptr);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &now);
#else
  localtime_r(&now, &tm);
#endif
  char buf[32];
  std::strftime(buf, sizeof buf, "%Y%m%d_%H%M", &tm);
  return buf;
}

std::string nextSettingsBackupPath(const std::string& dataDir,
                                   const std::string& prefix,
                                   std::time_t now,
                                   std::string* outRel) {
  const std::string stamp = backupTimestamp(now);
  const fs::path backupRoot = fs::path(dataDir) / "Backup";
  std::error_code ec;
  const std::string first = prefix + stamp + ".json";
  if (!fs::exists(backupRoot / first, ec)) {
    if (outRel) *outRel = "Backup/" + first;
    return (backupRoot / first).string();
  }
  for (int n = 2; n < 10000; ++n) {
    const std::string name = prefix + stamp + "_" + std::to_string(n) + ".json";
    if (!fs::exists(backupRoot / name, ec)) {
      if (outRel) *outRel = "Backup/" + name;
      return (backupRoot / name).string();
    }
  }
  const std::string fallback = prefix + stamp + "_99999.json";
  if (outRel) *outRel = "Backup/" + fallback;
  return (backupRoot / fallback).string();
}

std::string nextFactoryBackupDir(const std::string& dataDir, std::time_t now, std::string* outRel) {
  const std::string stamp = backupTimestamp(now);
  const fs::path backupRoot = fs::path(dataDir) / "Backup";
  std::error_code ec;
  const std::string first = "reset_" + stamp;
  if (!fs::exists(backupRoot / first, ec)) {
    if (outRel) *outRel = "Backup/" + first + "/";
    return (backupRoot / first).string();
  }
  for (int n = 2; n < 10000; ++n) {
    const std::string name = "reset_" + stamp + "_" + std::to_string(n);
    if (!fs::exists(backupRoot / name, ec)) {
      if (outRel) *outRel = "Backup/" + name + "/";
      return (backupRoot / name).string();
    }
  }
  const std::string fallback = "reset_" + stamp + "_99999";
  if (outRel) *outRel = "Backup/" + fallback + "/";
  return (backupRoot / fallback).string();
}

SettingsResetResult resetSettingsFile(const std::string& dataDir, const SettingsResetOptions& opt) {
  SettingsResetResult res;
  if (dataDir.empty()) {
    res.error = "data folder is empty";
    return res;
  }
  std::error_code ec;
  fs::create_directories(dataDir, ec);
  if (ec) {
    res.error = "cannot access data folder: " + ec.message();
    return res;
  }

  const std::string settingsPath = joinPath(dataDir, "settings.json");
  Settings fresh = makeFreshSettings(opt.defaultBuffer, opt.defaultPeriods);

  if (fs::exists(settingsPath, ec)) {
    res.hadPrevious = true;
    Settings prev;
    if (loadSettingsFile(settingsPath, prev).ok) {
      if (opt.keepFavorites) fresh.favorites = prev.favorites;
      if (opt.keepAuthor) fresh.author = prev.author;
      if (opt.keepLanguage && !prev.language.empty()) fresh.language = prev.language;
    } else {
      res.previousCorrupt = true;
    }
    std::string rel;
    const std::string bpath = nextSettingsBackupPath(dataDir, "settings_", opt.now, &rel);
    std::string err;
    if (!copyFileDurable(settingsPath, bpath, &err)) {
      res.error = "cannot back up settings.json: " + err;
      return res;
    }
    res.backupPath = bpath;
    res.backupRel = rel;
  }

  std::string err;
  if (!saveSettingsFile(settingsPath, fresh, &err)) {
    res.error = "cannot save settings.json: " + err;
    return res;
  }
  res.applied = fresh;
  res.ok = true;
  return res;
}

CorruptSettingsRecovery recoverCorruptSettings(const std::string& dataDir,
                                               int defaultBuffer,
                                               int defaultPeriods,
                                               std::time_t now) {
  CorruptSettingsRecovery res;
  res.fresh = makeFreshSettings(defaultBuffer, defaultPeriods);
  if (dataDir.empty()) {
    res.error = "data folder is empty";
    return res;
  }
  const std::string settingsPath = joinPath(dataDir, "settings.json");
  std::error_code ec;
  if (fs::exists(settingsPath, ec)) {
    std::string rel;
    const std::string bpath = nextSettingsBackupPath(dataDir, "settings_broken_", now, &rel);
    std::string err;
    if (!copyFileDurable(settingsPath, bpath, &err)) {
      res.error = err;  // v0.99.29 (S3): no backup, nothing written over it
      return res;
    }
    res.backedUp = true;
    res.backupPath = bpath;
    res.backupRel = rel;
  }
  res.written = saveSettingsFile(settingsPath, res.fresh, &res.error);
  return res;
}

FactoryResetPlan planFactoryReset(const AppPaths& paths, const FactoryResetOptions& opt) {
  FactoryResetPlan plan;
  plan.factoryValid = isValidFactoryDir(paths.factoryDir);
  if (!plan.factoryValid) {
    plan.error = "factory seed folder not found";
    return plan;
  }
  if (!countFactorySeed(paths.factoryDir, plan.factoryBytes, plan.factoryFiles)) {
    plan.factoryValid = false;
    plan.error = "factory seed folder is incomplete";
    return plan;
  }
  plan.requiredBytes = plan.factoryBytes + kFactorySafetyMarginBytes;

  if (opt.overrideAvailableBytes != std::numeric_limits<uint64_t>::max()) {
    plan.availableBytes = opt.overrideAvailableBytes;
  } else {
    std::error_code ec;
    fs::path probe = paths.dataDir;
    while (!probe.empty() && !fs::exists(probe, ec)) probe = probe.parent_path();
    const fs::space_info sp = fs::space(probe.empty() ? fs::path(".") : probe, ec);
    if (ec || sp.available == static_cast<uintmax_t>(-1)) {
      plan.error = "cannot check free disk space";
      return plan;
    }
    plan.availableBytes = static_cast<uint64_t>(sp.available);
  }

  nextFactoryBackupDir(paths.dataDir, opt.now, &plan.backupRel);
  plan.enoughSpace = plan.availableBytes >= plan.requiredBytes;
  if (!plan.enoughSpace) {
    plan.error = "not enough free disk space";
    return plan;
  }
  plan.ok = true;
  return plan;
}

FactoryResetResult runFactoryReset(const AppPaths& paths,
                                   const FactoryResetOptions& opt,
                                   const ResetProgressFn& progress) {
  FactoryResetResult res;
  const FactoryResetPlan plan = planFactoryReset(paths, opt);
  if (!plan.factoryValid) {
    res.missingFactory = true;
    res.error = plan.error;
    return res;
  }
  if (!plan.enoughSpace) {
    res.lowSpace = true;
    res.error = plan.error;
    return res;
  }

  const fs::path dataRoot(paths.dataDir);
  const fs::path factoryRoot(paths.factoryDir);
  const fs::path stageRoot = dataRoot / kStageDirName;
  const fs::path oldRoot = dataRoot / kOldDirName;
  const fs::path markerPath = dataRoot / kMarkerName;

  auto emit = [&](ResetPhase phase, int done, int total) {
    if (progress) progress(ResetProgress{phase, done, total});
  };

  std::error_code ec;
  fs::create_directories(dataRoot, ec);
  if (ec) {
    res.error = "cannot create data folder: " + ec.message();
    return res;
  }

  // Build fresh settings (favorites & author cleared; language kept when requested).
  Settings fresh = makeFreshSettings(opt.defaultBuffer, opt.defaultPeriods);
  if (opt.keepLanguage && fs::exists(dataRoot / "settings.json", ec)) {
    Settings prev;
    if (loadSettingsFile((dataRoot / "settings.json").string(), prev).ok && !prev.language.empty()) {
      fresh.language = prev.language;
    }
  }

  // --- Phase 1: Stage factory seed into .factory_stage/ (live data untouched) ---
  fs::remove_all(stageRoot, ec);
  fs::remove_all(oldRoot, ec);
  fs::create_directories(stageRoot, ec);
  if (ec) {
    res.error = "cannot create staging folder: " + ec.message();
    return res;
  }

  int copied = 0;
  const int totalFiles = std::max(1, plan.factoryFiles);
  emit(ResetPhase::Staging, 0, totalFiles);

  for (const char* sub : kSeedFolders) {
    const fs::path srcDir = factoryRoot / sub;
    const fs::path dstDir = stageRoot / sub;
    fs::create_directories(dstDir, ec);
    if (ec) {
      fs::remove_all(stageRoot, ec);
      res.error = "cannot stage " + std::string(sub) + ": " + ec.message();
      return res;
    }
    std::vector<fs::path> files;
    for (fs::recursive_directory_iterator it(srcDir, ec), end; !ec && it != end; it.increment(ec)) {
      if (it->is_regular_file(ec)) files.push_back(it->path());
    }
    std::sort(files.begin(), files.end());
    for (const fs::path& srcFile : files) {
      const fs::path rel = fs::relative(srcFile, srcDir, ec);
      std::string err;
      if (!copyFileDurable(srcFile, dstDir / rel, &err)) {
        fs::remove_all(stageRoot, ec);
        res.error = err;
        return res;
      }
      ++copied;
      emit(ResetPhase::Staging, copied, totalFiles);
    }
  }

  std::string err;
  if (!saveSettingsFile((stageRoot / "settings.json").string(), fresh, &err)) {
    fs::remove_all(stageRoot, ec);
    res.error = "cannot stage settings.json: " + err;
    return res;
  }

  // --- Phase 2: Marker + atomic swap & backup (fast O(1) renames) ---
  emit(ResetPhase::BackingUp, 0, kSeedFolderCount + 2);
  std::string backupRel;
  const fs::path backupRoot = nextFactoryBackupDir(paths.dataDir, opt.now, &backupRel);
  fs::create_directories(backupRoot, ec);
  if (ec) {
    fs::remove_all(stageRoot, ec);
    res.error = "cannot create backup folder: " + ec.message();
    return res;
  }

  const nlohmann::json marker = {{"format", 1}, {"backup", backupRel}};
  if (!writeFileAtomic(markerPath.string(), marker.dump() + "\n", &err)) {
    fs::remove_all(stageRoot, ec);
    res.error = "cannot write reset marker: " + err;
    return res;
  }

  int movedCount = 0;
  // Swap settings.json first.
  if (fs::exists(dataRoot / "settings.json", ec)) {
    if (!movePathPreserve(dataRoot / "settings.json", backupRoot / "settings.json", &err)) {
      res.error = err;
      return res;
    }
    ++movedCount;
  }
  if (!movePathPreserve(stageRoot / "settings.json", dataRoot / "settings.json", &err)) {
    res.error = err;
    return res;
  }
  emit(ResetPhase::Applying, 1, kSeedFolderCount + 2);

  // Swap each of the 5 factory data folders (Lang/ is read from the program's
  // factory copy and is not copied into the data folder).
  fs::create_directories(oldRoot, ec);
  for (int i = 0; i < kSeedFolderCount; ++i) {
    const char* sub = kSeedFolders[i];
    const fs::path liveSub = dataRoot / sub;
    const fs::path stageSub = stageRoot / sub;
    const fs::path oldSub = oldRoot / sub;
    const fs::path backupSub = backupRoot / sub;

    if (!extractUserEntries(liveSub, stageSub, backupSub, movedCount, &err)) {
      res.error = err;
      return res;
    }
    if (fs::exists(liveSub, ec)) {
      fs::rename(liveSub, oldSub, ec);
      if (ec) {
        // Fallback: remove identical factory files in place before placing stageSub.
        fs::remove_all(liveSub, ec);
      }
    }
    fs::rename(stageSub, liveSub, ec);
    if (ec) {
      res.error = "cannot activate factory " + std::string(sub) + ": " + ec.message();
      return res;
    }
    fs::remove_all(oldSub, ec);
    emit(ResetPhase::Applying, 2 + i, kSeedFolderCount + 2);
  }

  // Back up any user-added or modified language files under dataDir/Lang/ and
  // remove dataDir/Lang/ instead of recreating it (v0.99.12: languages come
  // from the program's factory copy).
  const fs::path liveLang = dataRoot / "Lang";
  if (fs::is_directory(liveLang, ec)) {
    if (!extractUserEntries(liveLang, factoryRoot / "Lang", backupRoot / "Lang", movedCount, &err)) {
      res.error = err;
      return res;
    }
    fs::remove_all(liveLang, ec);
  }

  // Move user-only folders/files (Patterns, DevelopPresets, Trash, Screenshots, init.json, Cache/recovery).
  if (!moveUserOnlyItems(dataRoot, backupRoot, movedCount, &err)) {
    res.error = err;
    return res;
  }

  // Clean regenerable caches and staging artifacts.
  emit(ResetPhase::Cleaning, kSeedFolderCount + 1, kSeedFolderCount + 2);
  removeRegenerableCaches(dataRoot);
  fs::remove_all(oldRoot, ec);
  fs::remove_all(stageRoot, ec);
  fs::remove(markerPath, ec);

  emit(ResetPhase::Done, kSeedFolderCount + 2, kSeedFolderCount + 2);
  res.ok = true;
  res.backupPath = backupRoot.string();
  res.backupRel = backupRel;
  res.movedItems = movedCount;
  res.restoredFiles = copied;
  res.applied = fresh;
  return res;
}

Settings makeFreshSettings(int defaultBuffer, int defaultPeriods) {
  Settings s;
  if (defaultBuffer > 0) s.device.buffer = defaultBuffer;
  if (defaultPeriods > 0) s.device.periods = defaultPeriods;
  sanitize(s.device);
  return s;
}

InterruptedResetResult recoverInterruptedReset(const std::string& dataDir) {
  InterruptedResetResult res;
  if (dataDir.empty()) return res;
  const fs::path dataRoot(dataDir);
  const fs::path stageRoot = dataRoot / kStageDirName;
  const fs::path oldRoot = dataRoot / kOldDirName;
  const fs::path markerPath = dataRoot / kMarkerName;

  std::error_code ec;
  if (!fs::exists(markerPath, ec)) {
    // Power loss during Phase 1 (before any live folder was touched): clean stale temp dirs.
    if (fs::exists(stageRoot, ec) || fs::exists(oldRoot, ec)) {
      fs::remove_all(stageRoot, ec);
      fs::remove_all(oldRoot, ec);
      res.cleanedStage = true;
      res.message = "cleaned up incomplete factory reset staging folder";
    }
    return res;
  }

  // Power loss during Phase 2: complete any remaining swaps from .factory_stage/.
  std::string backupRel;
  std::string text;
  if (readTextFile(markerPath.string(), text)) {
    nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
    if (j.is_object() && j.contains("backup") && j["backup"].is_string()) {
      backupRel = j["backup"].get<std::string>();
    }
  }
  fs::path backupRoot;
  if (!backupRel.empty()) {
    backupRoot = dataRoot / backupRel;
  } else {
    backupRoot = nextFactoryBackupDir(dataDir, 0, &backupRel);
  }
  fs::create_directories(backupRoot, ec);

  // v0.99.29 (R6): what cannot be moved to the backup stays where it is, and
  // the marker and the staged files stay too: the next start tries again.
  int movedCount = 0;
  auto note = [&res](const std::string& what) {
    if (res.error.empty()) res.error = what;
  };
  std::string err;

  if (fs::exists(stageRoot / "settings.json", ec)) {
    // The ones there now go to the backup too (as settings_2.json when the
    // backup has one already: made since the first try).
    if (!movePathPreserve(dataRoot / "settings.json", backupRoot / "settings.json", &err) ||
        !movePathPreserve(stageRoot / "settings.json", dataRoot / "settings.json", &err)) {
      note(err);
    }
  }

  fs::create_directories(oldRoot, ec);
  for (const char* sub : kSeedFolders) {
    const fs::path stageSub = stageRoot / sub;
    if (!fs::is_directory(stageSub, ec)) continue;
    const fs::path liveSub = dataRoot / sub;
    const fs::path oldSub = oldRoot / sub;
    const fs::path backupSub = backupRoot / sub;
    if (fs::exists(liveSub, ec)) {
      if (!extractUserEntries(liveSub, stageSub, backupSub, movedCount, &err)) {
        note(err);
        continue;
      }
      fs::remove_all(oldSub, ec);  // left by the first try: factory files only
      fs::rename(liveSub, oldSub, ec);
      if (ec) fs::remove_all(liveSub, ec);  // the user's files are out: factory files only
    }
    fs::rename(stageSub, liveSub, ec);
    if (ec) {
      note("cannot activate factory " + std::string(sub) + ": " + ec.message());
      if (!fs::exists(liveSub, ec)) fs::rename(oldSub, liveSub, ec);  // the program runs on the old files
      continue;
    }
    fs::remove_all(oldSub, ec);
  }

  if (!moveUserOnlyItems(dataRoot, backupRoot, movedCount, &err)) note(err);
  if (!res.error.empty()) {
    res.failed = true;
    res.backupRel = backupRel;
    res.message = "factory reset not finished, tried again at the next start: " + res.error;
    return res;
  }
  removeRegenerableCaches(dataRoot);
  fs::remove_all(oldRoot, ec);
  fs::remove_all(stageRoot, ec);
  fs::remove(markerPath, ec);

  res.recovered = true;
  res.backupRel = backupRel;
  res.message = "finished interrupted factory reset (backup: " + backupRel + ")";
  return res;
}

}  // namespace og
