#include "patch_manage.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <set>

#include "config.h"
#include "file_util.h"
#include "thumbnail.h"

namespace og {
namespace {

namespace fs = std::filesystem;

std::string lowerAscii(std::string s) {
  for (char& c : s) {
    if (static_cast<unsigned char>(c) < 0x80) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return s;
}

std::string trimRightSpaces(std::string s) {
  while (!s.empty() && s.back() == ' ') s.pop_back();
  return s;
}

// Truncates `s` to at most `maxBytes` bytes without splitting a UTF-8 sequence.
std::string truncateUtf8(const std::string& s, size_t maxBytes) {
  if (s.size() <= maxBytes) return s;
  size_t n = maxBytes;
  while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
  return trimRightSpaces(s.substr(0, n));
}

// Splits a trailing " <N>" (N >= 2) so "My Pad 2" becomes ("My Pad", 3).
void splitCopyNumber(const std::string& name, std::string& base, int& startNum) {
  const std::string t = trimRightSpaces(name);
  base = t.empty() ? std::string("Patch") : t;
  startNum = 2;
  const size_t sp = base.rfind(' ');
  if (sp == std::string::npos || sp == 0 || sp + 1 >= base.size()) return;
  const std::string tail = base.substr(sp + 1);
  if (tail.size() > 6 || tail[0] == '0') return;
  for (char c : tail) {
    if (c < '0' || c > '9') return;
  }
  const int n = std::atoi(tail.c_str());
  if (n >= 2) {
    base = trimRightSpaces(base.substr(0, sp));
    if (base.empty()) base = "Patch";
    startNum = n + 1;
  }
}

std::string readPatchNameFast(const std::string& path) {
  std::string text;
  if (!readTextFile(path, text)) return "";
  const auto j = nlohmann::json::parse(text, nullptr, false, true);
  if (j.is_discarded() || !j.is_object()) return "";
  auto it = j.find("name");
  return (it != j.end() && it->is_string()) ? it->get<std::string>() : std::string();
}

}  // namespace

Patch makeNewPatch() {
  Patch p = makeInitPatch();
  p.setName("INIT");
  p.channels[0].enabled = true;
  p.channels[0].slots[0].setType(ProcType::Filter);
  p.channels[0].setSlotParam(0, "filter_type", 4.0f);  // LP24
  p.channels[0].setSlotParam(0, "cutoff", 20000.0f);
  p.channels[0].setSlotParam(0, "reso", 0.0f);
  p.channels[0].setSlotParam(0, "keytrack", 0.0f);
  p.channels[0].setSlotParam(0, "drive", 0.0f);
  return p;
}

Patch loadInitPatch(const std::string& dataDir) {
  if (!dataDir.empty()) {
    const std::string customPath = joinPath(dataDir, "init.json");
    std::error_code ec;
    if (fs::is_regular_file(customPath, ec)) {
      Patch p;
      if (loadPatchFile(customPath, p).ok) {
        p.setName("INIT");
        return p;
      }
    }
  }
  return makeNewPatch();
}

std::string patchFavoriteKey(const std::string& patchPath, const PatchMeta& meta) {
  if (!meta.id.empty()) return meta.id;
  const std::string fn = fs::path(patchPath).filename().string();
  return fn.empty() ? std::string() : "file:" + fn;
}

std::string nextDuplicateName(const std::string& patchDir, const std::string& baseName,
                              std::string* outFilePath) {
  std::set<std::string> usedFiles;
  std::set<std::string> usedNames;
  std::error_code ec;
  if (!patchDir.empty()) {
    for (const auto& entry : fs::directory_iterator(patchDir, ec)) {
      if (!entry.is_regular_file(ec) || entry.path().extension() != ".json") continue;
      usedFiles.insert(lowerAscii(entry.path().filename().string()));
      const std::string n = readPatchNameFast(entry.path().string());
      if (!n.empty()) usedNames.insert(lowerAscii(n));
    }
  }

  std::string base;
  int startNum = 2;
  splitCopyNumber(baseName, base, startNum);

  const size_t maxBytes = static_cast<size_t>(kPatchNameMax - 1);
  for (int n = startNum; n < startNum + 10000; ++n) {
    const std::string suffix = " " + std::to_string(n);
    const size_t avail = maxBytes > suffix.size() ? maxBytes - suffix.size() : 0;
    std::string head = truncateUtf8(base, avail);
    if (head.empty()) head = "Patch";
    const std::string candidateName = head + suffix;
    const std::string candidateFile = patchFileStem(candidateName) + ".json";
    if (usedNames.count(lowerAscii(candidateName)) == 0 &&
        usedFiles.count(lowerAscii(candidateFile)) == 0) {
      if (outFilePath) *outFilePath = joinPath(patchDir, candidateFile);
      return candidateName;
    }
  }
  // Fallback (practically unreachable).
  const std::string fallback = "Patch " + std::to_string(startNum + 10000);
  if (outFilePath) *outFilePath = joinPath(patchDir, patchFileStem(fallback) + ".json");
  return fallback;
}

DuplicatePatchResult duplicatePatchFile(const std::string& dataDir, const std::string& patchDir,
                                        const std::string& srcPath) {
  DuplicatePatchResult res;
  Patch p;
  PatchMeta m;
  const PatchIoResult loaded = loadPatchFileWithMeta(srcPath, p, m);
  if (!loaded.ok) {
    res.error = loaded.error.empty() ? "cannot read source patch" : loaded.error;
    return res;
  }

  const std::string srcName = p.name[0] != '\0' ? std::string(p.name.data())
                                                : fs::path(srcPath).stem().string();
  std::string dstPath;
  const std::string newName = nextDuplicateName(patchDir, srcName, &dstPath);

  p.setName(newName.c_str());
  m.id = newPatchId();
  m.factory = false;
  m.appVersion = config::kVersion;

  std::error_code ec;
  if (!patchDir.empty()) fs::create_directories(patchDir, ec);
  if (!savePatchFileWithMeta(dstPath, p, m, &res.error)) return res;

  // Copy spectrogram thumbnail when available (best-effort, atomic write).
  if (!dataDir.empty()) {
    const std::string srcThumb = thumbnailPath(dataDir, srcPath);
    const std::string dstThumb = thumbnailPath(dataDir, dstPath);
    if (srcThumb != dstThumb && fs::is_regular_file(srcThumb, ec)) {
      std::string bytes;
      if (readTextFile(srcThumb, bytes)) {
        fs::create_directories(fs::path(dstThumb).parent_path(), ec);
        if (writeCacheFile(dstThumb, bytes)) res.thumbCopied = true;
      }
    }
  }

  res.ok = true;
  res.file = dstPath;
  res.name = newName;
  res.meta = m;
  return res;
}

std::string nextTrashPatchPath(const std::string& dataDir, const std::string& patchPath) {
  const std::string trashDir =
      dataDir.empty() ? joinPath(parentPath(patchPath), ".trash") : joinPath(dataDir, "Trash/Patches");
  std::set<std::string> used;
  std::error_code ec;
  for (const auto& entry : fs::directory_iterator(trashDir, ec)) {
    if (entry.is_regular_file(ec)) used.insert(lowerAscii(entry.path().filename().string()));
  }
  std::string stem = fs::path(patchPath).stem().string();
  if (stem.empty()) stem = "patch";
  const std::string first = stem + ".json";
  if (used.count(lowerAscii(first)) == 0) return joinPath(trashDir, first);
  for (int n = 2; n < 100000; ++n) {
    const std::string cand = stem + "_" + std::to_string(n) + ".json";
    if (used.count(lowerAscii(cand)) == 0) return joinPath(trashDir, cand);
  }
  return joinPath(trashDir, stem + "_99999.json");
}

DeletePatchResult deletePatchFile(const std::string& dataDir, const std::string& patchPath,
                                  Settings* settings, const std::string& settingsPath) {
  DeletePatchResult res;
  std::error_code ec;
  if (!fs::is_regular_file(patchPath, ec)) {
    res.error = "not found";
    return res;
  }

  std::string text;
  if (!readTextFile(patchPath, text, &res.error)) return res;
  PatchMeta meta;
  metaFromJson(text, meta);
  if (meta.factory) {
    res.isFactory = true;
    res.error = "factory patch cannot be deleted";
    return res;
  }

  const std::string dst = nextTrashPatchPath(dataDir, patchPath);
  fs::create_directories(fs::path(dst).parent_path(), ec);
  if (ec) {
    noteWriteFault(ec);
    res.error = "cannot create trash folder: " + ec.message();
    return res;
  }

  // Move to Trash/Patches/ atomically; fall back to atomic write + remove across devices.
  fs::rename(patchPath, dst, ec);
  if (ec) {
    ec.clear();
    if (!writeFileAtomic(dst, text, &res.error)) return res;
    if (!fs::remove(patchPath, ec) || ec) {
      if (ec) noteWriteFault(ec);
      fs::remove(dst, ec);
      res.error = "cannot remove source patch";
      return res;
    }
  }
  res.trashPath = dst;

  // Clean up cached spectrogram thumbnail (never fatal).
  if (!dataDir.empty()) {
    const std::string thumb = thumbnailPath(dataDir, patchPath);
    std::error_code tec;
    if (fs::is_regular_file(thumb, tec) && fs::remove(thumb, tec)) {
      res.thumbRemoved = true;
    }
  }

  // Clean up favorites entry in settings (both meta.id and file:<name>).
  if (settings) {
    const std::string idKey = meta.id;
    const std::string fileKey = "file:" + fs::path(patchPath).filename().string();
    auto& favs = settings->favorites;
    const size_t before = favs.size();
    favs.erase(std::remove_if(favs.begin(), favs.end(),
                              [&](const std::string& k) {
                                return (!idKey.empty() && k == idKey) || k == fileKey;
                              }),
               favs.end());
    if (favs.size() != before) {
      res.favoriteRemoved = true;
      if (!settingsPath.empty()) saveSettingsFile(settingsPath, *settings);
    }
  }

  res.ok = true;
  return res;
}

}  // namespace og
