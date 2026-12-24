// Patch <-> JSON (SPEC 16). App layer: may allocate and throw internally,
// never used from the audio thread.
#pragma once

#include <string>
#include <vector>

#include "core/patch.h"

namespace og {

struct PatchIoResult {
  bool ok = false;
  std::string error;                  // set when ok == false
  std::vector<std::string> warnings;  // unknown values, clamped fields, ...
};

// Parse a patch. Missing fields keep their defaults, unknown keys are ignored,
// enum values may be numbers (canonical) or names.
PatchIoResult patchFromJson(const std::string& text, Patch& out);
// Serialize a patch (enums are written as numbers).
std::string patchToJson(const Patch& p, int indent = 2);

// Develop settings of an image slot (v0.76, SPEC 11.1) as a JSON object.
// Reading applies the keys present onto `out` (the others keep their
// values) and sanitizes; writing lists only values that differ from the
// defaults (an empty object for the defaults).
PatchIoResult developFromJson(const std::string& text, DevelopSettings& out);
std::string developToJson(const DevelopSettings& d, int indent = 2);
// True for a key of the develop JSON object ("exposure", "tone_curve", ...).
bool isDevelopKey(const std::string& key);

PatchIoResult loadPatchFile(const std::string& path, Patch& out);
// Saved through a temporary file and a rename so a power loss never leaves a
// broken patch (SPEC 16).
bool savePatchFile(const std::string& path, const Patch& p, std::string* error = nullptr);

}  // namespace og
