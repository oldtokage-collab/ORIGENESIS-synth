// Patch meta information (v0.95, UI_SPEC 12, SPEC 19 #81): the "meta"
// object of a patch file. The engine never sees it (it is not sound):
//
//   "meta": { "id": "1b4e28ba-...", "category": "BELL", "tags": ["metal"],
//             "author": "mika", "app_version": "0.95" }
//
// Patches without it (older ones, made on a PC) read with an empty meta.
// The facts the screen shows about a patch (its modes, poly / mono, the
// material it needs, IMU / camera) are not stored: patchFacts() finds them
// in the patch itself.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/patch.h"
#include "patch_json.h"

namespace og {

inline constexpr int kPatchCategoryCount = 14;
// The categories in their order on the screen (stored as these names).
extern const char* const kPatchCategories[kPatchCategoryCount];
inline constexpr int kMaxTags = 8;
inline constexpr int kTagMax = 16;       // characters
inline constexpr int kNameInputMax = 24;  // characters typed on the device (the patch keeps up to 31)

struct PatchMeta {
  std::string id;          // UUID; empty: not saved on the device yet
  std::string category;    // one of kPatchCategories, or empty
  std::vector<std::string> tags;
  std::string author;
  std::string appVersion;  // the version that saved it ("0.95")
  bool factory = false;    // a factory patch: never overwritten (saved as a new one)
};

// -1 when `name` is not a category.
int patchCategoryIndex(const std::string& name);
// a-z, 0-9 and '-', 1..kTagMax characters.
bool validTag(const std::string& tag);
// Reads the "meta" object of a patch file's JSON (missing: empty meta, true).
bool metaFromJson(const std::string& text, PatchMeta& out);
// The patch JSON with its "meta" object.
std::string patchToJsonWithMeta(const Patch& p, const PatchMeta& m, int indent = 2);
PatchIoResult loadPatchFileWithMeta(const std::string& path, Patch& out, PatchMeta& meta);
// Through a temporary file and a rename (SPEC 16).
bool savePatchFileWithMeta(const std::string& path, const Patch& p, const PatchMeta& m, std::string* error = nullptr);

// A new random id (UUID version 4).
std::string newPatchId();
// The file name of a patch name: "FM Glass Bells Dark" -> "fm_glass_bells_dark"
// (lower case, spaces and '-' -> '_', other characters left out; "patch"
// when nothing is left).
std::string patchFileStem(const std::string& name);

// v0.99.0: Computes a non-colliding file path in `patchDir` for `name`
// ("<stem>.json", or "<stem>_2.json", "<stem>_3.json", ... case-insensitively).
// Prevents Japanese/Chinese-only names (whose ASCII stem is "patch") from
// colliding when saved as new files.
std::string nextUniquePatchPath(const std::string& patchDir, const std::string& name);

struct UpdatePatchMetaResult {
  bool ok = false;
  bool isFactory = false;
  Patch patch;
  PatchMeta meta;
  std::string error;
};

// v0.99.0: Updates name (UTF-8 safe <= 31 bytes), category, tags (validTag
// only, max kMaxTags), and author (UTF-8 safe <= 63 bytes) of an existing
// user patch file in-place atomically without changing its filename or meta.id.
// Refuses factory patches (`isFactory = true`).
UpdatePatchMetaResult updatePatchMetadataFile(const std::string& patchPath,
                                              const std::string& name,
                                              const std::string& category,
                                              const std::vector<std::string>& tags,
                                              const std::string& author);

// What the screen tells about a patch without its author.
struct PatchFacts {
  bool enabled[3] = {false, false, false};
  SynthMode modes[3] = {SynthMode::VA, SynthMode::VA, SynthMode::VA};
  int voices = 1;               // 1 = MONO
  bool material = false;        // samples, tapes, tables, pictures or WAV waves (files)
  std::vector<std::string> files;  // the material's file names
  bool imu = false, camera = false;  // used as matrix sources
};
PatchFacts patchFacts(const Patch& p);
// True when any active modulation slot (dest != None and amount != 0) uses a
// camera source (brightness, hue or motion) as its source or via. Allocation-free.
bool patchUsesCamera(const Patch& p);

}  // namespace og
