#include "recovery.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <nlohmann/json.hpp>

#include "core/resources.h"
#include "disk_writer.h"
#include "file_util.h"
#include "material.h"
#include "sample_edit.h"

namespace og {
namespace {

namespace fs = std::filesystem;

std::string infoPath(const std::string& dir) { return dir + "/recovery.json"; }
std::string patchPath(const std::string& dir) { return dir + "/patch.json"; }
// v0.99.29 (R11): loop.wav, loop_2.wav, ...: more than one when an earlier one
// could not be restored yet.
constexpr int kMaxLoops = 99;
std::string loopPath(const std::string& dir, int n = 1) {
  return n <= 1 ? dir + "/loop.wav" : dir + "/loop_" + std::to_string(n) + ".wav";
}

std::vector<std::string> keptLoops(const std::string& dir) {
  std::vector<std::string> out;
  std::error_code ec;
  for (int n = 1; n <= kMaxLoops; ++n)
    if (fs::is_regular_file(loopPath(dir, n), ec)) out.push_back(loopPath(dir, n));
  return out;
}

void removeKept(const std::string& dir) {
  std::error_code ec;
  for (const std::string& p : keptLoops(dir)) fs::remove(p, ec);
  for (const std::string& p : {infoPath(dir), patchPath(dir)}) fs::remove(p, ec);
}

bool writeInfo(const std::string& dir, const RecoveryInfo& r, std::string* error) {
  const nlohmann::json j = {{"format", kRecoveryFormat},
                            {"saved_at", r.savedAt},
                            {"patch", r.hasPatch},
                            {"patch_name", r.patchName},
                            {"source_file", r.sourceFile},
                            {"factory", r.factory},
                            {"loop", r.hasLoop},
                            {"loop_seconds", r.loopSeconds}};
  return writeFileAtomic(infoPath(dir), j.dump(2) + "\n", error);
}

// v0.99.29 (R7): a value of another type counts as not there (json::value()
// throws, and nothing catches it at the start).
const nlohmann::json* field(const nlohmann::json& j, const char* key) {
  const auto it = j.find(key);
  return it == j.end() ? nullptr : &*it;
}
bool boolField(const nlohmann::json& j, const char* key) {
  const nlohmann::json* v = field(j, key);
  return v && v->is_boolean() && v->get<bool>();
}
std::string textField(const nlohmann::json& j, const char* key) {
  const nlohmann::json* v = field(j, key);
  return v && v->is_string() ? v->get<std::string>() : std::string();
}
long long intField(const nlohmann::json& j, const char* key) {
  const nlohmann::json* v = field(j, key);
  return v && v->is_number_integer() ? v->get<long long>() : 0;
}
double numberField(const nlohmann::json& j, const char* key) {
  const nlohmann::json* v = field(j, key);
  return v && v->is_number() ? v->get<double>() : 0.0;
}

}  // namespace

std::string recoveryDir(const std::string& dataDir) { return joinPath(dataDir.empty() ? "." : dataDir, "Cache/recovery"); }

bool saveRecovery(const std::string& dataDir, const Patch* patch, const PatchMeta* meta, const std::string& sourceFile,
                  bool factory, const std::vector<float>& left, const std::vector<float>& right, double sampleRate,
                  RecoveryInfo* info, std::string* error, bool keepLoops) {
  const std::string dir = recoveryDir(dataDir);
  const std::vector<std::string> before = keepLoops ? keptLoops(dir) : std::vector<std::string>();
  double beforeSeconds = 0.0;
  if (before.empty()) {
    removeKept(dir);  // only the last end's
  } else {
    RecoveryInfo old;
    if (readRecovery(dataDir, old) && old.hasLoop) beforeSeconds = old.loopSeconds;
  }
  const bool loop = !left.empty() && left.size() == right.size() && sampleRate > 0.0;
  if (!patch && !loop) return true;
  std::error_code ec;
  fs::create_directories(dir, ec);
  RecoveryInfo r;
  bool ok = true;
  // The list last: a list on the disk means its files are complete.
  if (patch) {
    ok = savePatchFileWithMeta(patchPath(dir), *patch, meta ? *meta : PatchMeta{}, error);
    r.hasPatch = ok;
    r.patchName = patch->name.data();
    r.sourceFile = fileName(sourceFile);
    r.factory = factory;
  }
  std::string newLoop;
  for (int n = 1; n <= kMaxLoops && newLoop.empty(); ++n)
    if (!fs::exists(loopPath(dir, n), ec)) newLoop = loopPath(dir, n);
  if (ok && loop) {
    AudioData a;
    a.channels = 2;
    a.sampleRate = sampleRate;
    a.samples = {left, right};
    ok = !newLoop.empty() && saveSampleWav(newLoop, a, error);
    r.hasLoop = ok;
    r.loopSeconds = static_cast<double>(left.size()) / sampleRate;
  }
  auto fail = [&] {
    if (before.empty())
      removeKept(dir);
    else if (loop)
      fs::remove(newLoop, ec);
    return false;
  };
  if (!ok) return fail();
  if (!before.empty()) {
    r.hasLoop = true;
    r.loopSeconds += beforeSeconds;
  }
  r.savedAt = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
  if (!writeInfo(dir, r, error)) return fail();
  if (info) *info = r;
  return true;
}

bool readRecovery(const std::string& dataDir, RecoveryInfo& info, Patch* patch, PatchMeta* meta) {
  const std::string dir = recoveryDir(dataDir);
  std::string text;
  if (!readTextFile(infoPath(dir), text)) return false;
  const nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
  if (!j.is_object() || intField(j, "format") != kRecoveryFormat) return false;
  RecoveryInfo r;
  r.hasPatch = boolField(j, "patch");
  r.patchName = textField(j, "patch_name");
  r.sourceFile = textField(j, "source_file");
  r.factory = boolField(j, "factory");
  r.hasLoop = boolField(j, "loop");
  r.loopSeconds = numberField(j, "loop_seconds");
  r.savedAt = intField(j, "saved_at");
  if (r.hasPatch) {
    Patch p;
    PatchMeta m;
    if (!loadPatchFileWithMeta(patchPath(dir), p, m).ok) {
      r.hasPatch = false;
    } else {
      if (patch) *patch = p;
      if (meta) *meta = m;
    }
  }
  if (r.hasLoop && keptLoops(dir).empty()) r.hasLoop = false;
  if (!r.hasPatch && !r.hasLoop) return false;
  info = r;
  return true;
}

bool restoreRecoveryLoop(const std::string& dataDir, std::string* rel, std::string* error) {
  const std::string dir = recoveryDir(dataDir);
  const std::string root = dataDir.empty() ? "." : dataDir;
  std::error_code ec;
  fs::create_directories(root + "/Samples", ec);
  const std::vector<std::string> loops = keptLoops(dir);
  if (loops.empty()) {
    if (error) *error = "no loop is kept";
    return false;
  }
  int n = 1;
  for (const std::string& loop : loops) {
    bool moved = false;
    for (; n < 1000 && !moved; ++n) {
      char stem[32];
      std::snprintf(stem, sizeof stem, "LOOP_AUTO_%03d", n);
      const std::string r = std::string("Samples/") + stem + ".wav";
      if (!materialNameClash(root, r).empty() || fs::exists(root + "/" + r, ec)) continue;
      std::string err;
      if (!commitFile(loop, root + "/" + r, &err)) {
        if (error) *error = "cannot move the loop to " + r + ": " + err;
        return false;
      }
      if (rel) *rel = r;
      moved = true;
    }
    if (!moved) {
      if (error) *error = "no free LOOP_AUTO name";
      return false;
    }
  }
  return true;
}

void keepRecoveryLoops(const std::string& dataDir) {
  const std::string dir = recoveryDir(dataDir);
  RecoveryInfo r;
  if (!readRecovery(dataDir, r) || !r.hasLoop) return;
  r.hasPatch = r.factory = false;
  r.patchName.clear();
  r.sourceFile.clear();
  // The list first: until it is written the patch is still offered too.
  if (!writeInfo(dir, r, nullptr)) return;
  std::error_code ec;
  fs::remove(patchPath(dir), ec);
}

void discardRecovery(const std::string& dataDir) { removeKept(recoveryDir(dataDir)); }

}  // namespace og
