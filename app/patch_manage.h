// Patch management (v0.98.11, SPEC 16, 19; UI_SPEC 12): creating an INIT
// patch, duplicating a patch file, and deleting a user patch (moving it to
// Trash/Patches/ with thumbnail and favorite cleanup). Shared between the
// device UI and the Web editor (v0.99). App layer, off the audio thread.
#pragma once

#include <string>

#include "core/patch.h"
#include "patch_meta.h"
#include "settings.h"

namespace og {

// Default new ("INIT") patch: channel A VA saw, slot 1 Filter (LP24, cutoff
// 20000 Hz, reso 0), standard ADSR amp envelope, channels B/C off, no mod,
// FX or materials, name "INIT".
Patch makeNewPatch();

// Loads "<dataDir>/init.json" when present and valid (forcing name "INIT");
// otherwise returns makeNewPatch().
Patch loadInitPatch(const std::string& dataDir);

// The lasting key used by settings.favorites (meta.id, or "file:<filename>"
// when meta.id is empty).
std::string patchFavoriteKey(const std::string& patchPath, const PatchMeta& meta);

// Computes the next non-colliding duplicate name and file path in `patchDir`:
// "<base> 2", "<base> 3", ... (if `baseName` ends with " <N>" where N >= 2,
// increments from N + 1 so "My Pad 2" -> "My Pad 3"). Checks both existing
// patch names and file names (case-insensitively).
std::string nextDuplicateName(const std::string& patchDir, const std::string& baseName,
                              std::string* outFilePath = nullptr);

struct DuplicatePatchResult {
  bool ok = false;
  std::string file;        // full path of the created patch file
  std::string name;        // patch name written inside the JSON
  PatchMeta meta;          // new id, factory = false, category / tags / author kept
  bool thumbCopied = false;
  std::string error;
};

// Duplicates `srcPath` into `patchDir` atomically (.tmp -> rename). Gives the
// copy a new meta.id, clears meta.factory, keeps category / tags / author /
// material references, does not copy ★, and copies the spectrogram thumbnail
// in `<dataDir>/Cache/Thumbs/` when present.
DuplicatePatchResult duplicatePatchFile(const std::string& dataDir, const std::string& patchDir,
                                        const std::string& srcPath);

// Next non-colliding path in `<dataDir>/Trash/Patches/` for a deleted patch
// ("<stem>.json", or "<stem>_2.json", "<stem>_3.json", ...).
std::string nextTrashPatchPath(const std::string& dataDir, const std::string& patchPath);

struct DeletePatchResult {
  bool ok = false;
  bool isFactory = false;   // refused because meta.factory is true
  std::string trashPath;    // where the file was moved ("<dataDir>/Trash/Patches/...")
  bool thumbRemoved = false;
  bool favoriteRemoved = false;
  std::string error;
};

// Deletes a user patch by moving it to `<dataDir>/Trash/Patches/` (never
// overwriting an existing file there), removing its thumbnail from
// `<dataDir>/Cache/Thumbs/`, and removing its key from `settings->favorites`
// (saving to `settingsPath` atomically when non-empty). Refuses factory
// patches (`isFactory = true`). Never deletes material files.
DeletePatchResult deletePatchFile(const std::string& dataDir, const std::string& patchPath,
                                  Settings* settings = nullptr, const std::string& settingsPath = "");

}  // namespace og
