// v0.98.11.6 (UI_SPEC 5.5, SPEC 16): what the program keeps for recovery when
// it ends with unsaved things (ESC held 2.5 s, or told to end by the launcher /
// the system): the patch with its unsaved edits and the looper's unsaved loop,
// in <data>/Cache/recovery/ (patch.json, loop.wav, recovery.json). Only the
// last end's; the next start offers them back (restore or discard).
#pragma once

#include <string>
#include <vector>

#include "core/patch.h"
#include "patch_meta.h"

namespace og {

inline constexpr int kRecoveryFormat = 1;

struct RecoveryInfo {
  bool hasPatch = false;
  std::string patchName;   // the patch's name as it was
  std::string sourceFile;  // the file it was loaded from ("" for INIT / a card)
  bool factory = false;    // that file was a factory patch
  bool hasLoop = false;
  double loopSeconds = 0.0;
  long long savedAt = 0;   // seconds since 1970
};

// The folder (<data>/Cache/recovery).
std::string recoveryDir(const std::string& dataDir);

// Writes what is given (patch: nullptr for none; loop: empty `left` for none)
// and replaces anything kept before. Nothing given: removes the folder's files.
// `keepLoops` (v0.99.29, R11): the loops kept before stay (they could not be
// restored yet); a new one is written beside them (loop_2.wav, ...).
bool saveRecovery(const std::string& dataDir, const Patch* patch, const PatchMeta* meta, const std::string& sourceFile,
                  bool factory, const std::vector<float>& left, const std::vector<float>& right, double sampleRate,
                  RecoveryInfo* info = nullptr, std::string* error = nullptr, bool keepLoops = false);

// What is kept (false: nothing, or not readable / another format). `patch` and
// `meta` (may be nullptr) receive the patch.
bool readRecovery(const std::string& dataDir, RecoveryInfo& info, Patch* patch = nullptr, PatchMeta* meta = nullptr);

// The kept loop (or loops) becomes Samples/LOOP_AUTO_NNN.wav (the first free
// number); `rel` receives that path. False: what could not be moved is still
// kept.
bool restoreRecoveryLoop(const std::string& dataDir, std::string* rel, std::string* error = nullptr);

// v0.99.29 (R11): the patch was restored but a loop could not be: only the
// loops stay kept, for the next start.
void keepRecoveryLoops(const std::string& dataDir);

// Removes what is kept.
void discardRecovery(const std::string& dataDir);

}  // namespace og
