// ORIGENESIS Web Editor FILES backend (v0.99.0.1, SPEC 13, 19):
// - Lists Samples/, Tapes/ (with 1-level subfolders and .json tape sets),
//   Tables/, Images/ (with Camera/), Cards/, Trash/Patches/, plus read-only
//   Screenshots/ and Backup/ (download-only).
// - Shares og::listMaterial() (Cache/material_index.tsv) and og::scanMaterialUse()
//   with the device SMP screen so multi-thousand Tapes/ folders stay fast and
//   uploads/renames/deletes immediately propagate to the device SMP list.
// - Streams uploads directly to temporary .part files in 32 KiB chunks without
//   buffering in RAM, enforces size caps (WAV 64 MiB, image/card 16 MiB, JSON
//   1 MiB) and 32 MiB free-space reserve, protects factory seeds and factory-used
//   materials, validates file formats before atomic rename, and imports patch
//   card PNGs through the exact same Synth::setPatchFromCard() path as the device.
#include "web_server.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <nlohmann/json.hpp>
#include <set>

#include "disk_writer.h"
#include "file_util.h"
#include "material_path.h"
#include "patch_json.h"
#include "patch_manage.h"
#include "patch_meta.h"
#include "resource_loader.h"
#include "tapeset.h"
#include "wav.h"
#include "web_json.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace og::platform {
namespace {

namespace fs = std::filesystem;
using json = nlohmann::json;

constexpr uint64_t kMaxWavUploadBytes = 64ULL * 1024 * 1024;
constexpr uint64_t kMaxImageUploadBytes = 16ULL * 1024 * 1024;
constexpr uint64_t kMaxCardUploadBytes = 16ULL * 1024 * 1024;
constexpr uint64_t kMaxJsonUploadBytes = 1ULL * 1024 * 1024;
constexpr const char* kSandboxCsp = "sandbox; default-src 'none'; img-src 'self'; media-src 'self'";
constexpr const char* kPartPrefix = ".og_upload_";
constexpr const char* kPartSuffix = ".part";

std::string lowerAscii(std::string s) {
  for (char& c : s) {
    if (static_cast<unsigned char>(c) < 0x80u) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return s;
}

std::string lowerExt(const std::string& pathOrName) {
  return lowerAscii(fs::path(pathOrName).extension().string());
}

bool isImageExt(const std::string& ext) {
  return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp";
}

bool isCardExt(const std::string& ext) {
  return ext == ".png" || ext == ".jpg" || ext == ".jpeg";
}

bool isValidImageMagic(const std::string& filePath, const std::string& ext) {
  std::ifstream in(fs::path(filePath), std::ios::binary);
  if (!in) return false;
  unsigned char hdr[12]{};
  in.read(reinterpret_cast<char*>(hdr), sizeof hdr);
  const std::streamsize got = in.gcount();
  if (ext == ".png") {
    static constexpr unsigned char kPng[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    return got >= 8 && std::memcmp(hdr, kPng, 8) == 0;
  }
  if (ext == ".jpg" || ext == ".jpeg") {
    return got >= 3 && hdr[0] == 0xFF && hdr[1] == 0xD8 && hdr[2] == 0xFF;
  }
  if (ext == ".bmp") {
    return got >= 2 && hdr[0] == 'B' && hdr[1] == 'M';
  }
  return false;
}

std::string contentTypeForExt(const std::string& ext) {
  if (ext == ".wav") return "audio/wav";
  if (ext == ".aif" || ext == ".aiff") return "audio/aiff";  // v0.99.9
  if (ext == ".png") return "image/png";
  if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
  if (ext == ".bmp") return "image/bmp";
  if (ext == ".json") return "application/json; charset=utf-8";
  if (ext == ".txt" || ext == ".log" || ext == ".tsv") return "text/plain; charset=utf-8";
  return "application/octet-stream";
}

std::string sanitizeDownloadFilename(const std::string& name) {
  std::string out;
  out.reserve(name.size());
  for (unsigned char c : name) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
        c == '.' || c == '_' || c == '-') {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('_');
    }
  }
  return out.empty() ? "file.bin" : out;
}

std::string canonicalFolderName(const std::string& raw) {
  const std::string l = lowerAscii(raw);
  if (l == "samples") return "Samples";
  if (l == "tapes") return "Tapes";
  if (l == "tables") return "Tables";
  if (l == "images") return "Images";
  if (l == "cards") return "Cards";
  if (l == "trash" || l == "trash/patches") return "Trash";
  if (l == "screenshots") return "Screenshots";
  if (l == "backup") return "Backup";
  return "";
}

bool toMaterialFolder(const std::string& folder, og::MaterialFolder& out) {
  if (folder == "Samples") {
    out = og::MaterialFolder::Samples;
    return true;
  }
  if (folder == "Tapes") {
    out = og::MaterialFolder::Tapes;
    return true;
  }
  if (folder == "Tables") {
    out = og::MaterialFolder::Tables;
    return true;
  }
  return false;
}

uint64_t folderMaxUploadBytes(const std::string& folder) {
  if (folder == "Samples" || folder == "Tapes" || folder == "Tables") return kMaxWavUploadBytes;
  if (folder == "Images") return kMaxImageUploadBytes;
  if (folder == "Cards") return kMaxCardUploadBytes;
  return 0;
}

long long toUnixSeconds(fs::file_time_type ft) { return og::fileTimeToUnix(ft); }

bool replaceFileAtomic(const std::string& srcPath, const std::string& dstPath, std::string* error) {
  return og::commitFile(srcPath, dstPath, error);  // v0.99.29 (S1): with fsync, and dstPath never removed first
}

// Rewrites user patches that reference an image file (analogous to renameMaterial for WAVs).
bool rewritePatchesForRenamedImage(const std::string& oldRel, const std::string& newRel, const og::MaterialUse& use,
                                   std::vector<std::string>* rewritten) {
  const auto it = use.files.find(oldRel);
  if (it == use.files.end()) return true;
  for (const std::string& file : it->second) {
    auto p = std::make_unique<og::Patch>();
    og::PatchMeta meta;
    if (!og::loadPatchFileWithMeta(file, *p, meta).ok || meta.factory) continue;
    bool changed = false;
    auto fix = [&](std::array<char, og::kWaveSourceMax>& src) {
      std::string s = src.data();
      if (!og::renameSource(s, oldRel, newRel) || s.size() >= src.size()) return;
      std::fill(src.begin(), src.end(), '\0');
      std::copy(s.begin(), s.end(), src.begin());
      changed = true;
    };
    for (og::SampleSlot& z : p->samples) fix(z.source);
    for (og::TableSlot& t : p->tables) fix(t.source);
    for (og::WaveSlot& w : p->waves) fix(w.source);
    for (og::ImageSlot& im : p->images) fix(im.source);
    if (changed && og::savePatchFileWithMeta(file, *p, meta) && rewritten) rewritten->push_back(file);
  }
  return true;
}

bool checkImageRenameFits(const std::string& oldRel, const std::string& newRel, const og::MaterialUse& use) {
  const auto it = use.files.find(oldRel);
  if (it == use.files.end()) return true;
  auto fits = [&](const std::string& src) {
    std::string s = src;
    return !og::renameSource(s, oldRel, newRel) || s.size() < og::kWaveSourceMax;
  };
  for (const std::string& file : it->second) {
    auto p = std::make_unique<og::Patch>();
    og::PatchMeta meta;
    if (!og::loadPatchFileWithMeta(file, *p, meta).ok || meta.factory) continue;
    for (const og::SampleSlot& z : p->samples) if (!fits(z.source.data())) return false;
    for (const og::TableSlot& t : p->tables) if (!fits(t.source.data())) return false;
    for (const og::WaveSlot& w : p->waves) if (!fits(w.source.data())) return false;
    for (const og::ImageSlot& im : p->images) if (!fits(im.source.data())) return false;
  }
  return true;
}

struct FileItem {
  std::string rel;
  std::string name;
  std::string sub;
  std::string kind;  // wav, tapeset, image, card, trash_patch, screenshot, backup
  uint64_t bytes = 0;
  long long mtime = 0;
  bool factory = false;
  bool readOnly = false;
  bool readable = true;
  int64_t frames = 0;
  int sampleRate = 0;
  int channels = 0;
  int bits = 0;
  double seconds = 0.0;
  std::vector<std::string> usedBy;
  std::string metaTitle;
  std::string metaCategory;
  int tapeCount = 0;
  bool tooLong = false;  // v0.99.8
};

bool isPartFileName(const std::string& name) {
  return name.size() > std::strlen(kPartPrefix) + std::strlen(kPartSuffix) &&
         name.rfind(kPartPrefix, 0) == 0 &&
         name.compare(name.size() - std::strlen(kPartSuffix), std::strlen(kPartSuffix), kPartSuffix) == 0;
}

void cleanPartFilesInDir(const fs::path& dir, int depth) {
  std::error_code ec;
  if (!fs::is_directory(dir, ec)) return;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code fe;
    const fs::file_status st = fs::symlink_status(it->path(), fe);
    if (fe || fs::is_symlink(st)) continue;
    const std::string name = it->path().filename().string();
    if (fs::is_regular_file(st) && isPartFileName(name)) {
      fs::remove(it->path(), fe);
    } else if (depth > 0 && fs::is_directory(st) && !name.empty() && name[0] != '.') {
      cleanPartFilesInDir(it->path(), depth - 1);
    }
  }
}


// A folder path written through a link (nothing is written through one).
bool throughLink(const std::string& dataDir, const std::string& rel) {
  fs::path walk(dataDir);
  size_t at = 0;
  while (at <= rel.size()) {
    const size_t slash = rel.find('/', at);
    walk /= rel.substr(at, slash == std::string::npos ? std::string::npos : slash - at);
    std::error_code ec;
    if (og::isLink(walk)) return true;
    if (slash == std::string::npos) break;
    at = slash + 1;
  }
  return false;
}

int folderErrorStatus(const std::string& err) {
  if (err == "no such folder") return 404;
  if (err == "exists" || err == "not empty") return 409;
  if (err == "factory material") return 403;
  return 400;
}

}  // namespace

// --- Cache & Cleanup Helpers ------------------------------------------------

void WebServer::cleanupStalePartFiles() const {
  if (cfg_.paths.dataDir.empty()) return;
  cleanPartFilesInDir(fs::path(cfg_.paths.samplesDir()), og::kMaterialMaxDepth);
  cleanPartFilesInDir(fs::path(cfg_.paths.tapesDir()), og::kMaterialMaxDepth);
  cleanPartFilesInDir(fs::path(cfg_.paths.tablesDir()), og::kMaterialMaxDepth);
  cleanPartFilesInDir(fs::path(cfg_.paths.imagesDir()), 1);
  cleanPartFilesInDir(fs::path(cfg_.paths.cardsDir()), 0);
}

void WebServer::buildFactorySeedIndex() {
  factorySeedSet_.clear();
  if (cfg_.paths.factoryDir.empty()) return;
  std::error_code ec;
  const fs::path root(cfg_.paths.factoryDir);
  if (!fs::is_directory(root, ec)) return;
  for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code fe;
    if (!it->is_regular_file(fe)) continue;
    const fs::path rel = fs::relative(it->path(), root, fe);
    if (!fe && !rel.empty()) {
      factorySeedSet_.insert(rel.generic_string());
    }
  }
}

bool WebServer::isFactorySeedFast(const std::string& normalizedRel) const {
  if (factorySeedSet_.empty()) return og::isFactorySeedPath(cfg_.paths, normalizedRel);
  return factorySeedSet_.count(normalizedRel) > 0;
}

void WebServer::markFilesMutated(const std::string& folder, bool markDeviceSmp) {
  const uint64_t ver = filesVersion_.fetch_add(1, std::memory_order_acq_rel) + 1;
  if (markDeviceSmp) {
    filesDirtyForDevice_.store(true, std::memory_order_release);
  }
  {
    std::lock_guard<std::mutex> lk(listCacheMu_);
    og::MaterialFolder mf;
    if (toMaterialFolder(folder, mf)) {
      listCache_[static_cast<size_t>(mf)].valid = false;
    } else {
      for (auto& c : listCache_) c.valid = false;
    }
  }
  if (http_.running()) {
    http_.broadcastSse("files", json{{"filesVersion", ver}, {"folder", folder}}.dump());
  }
}

og::MaterialUse WebServer::getCachedMaterialUse() {
  uint64_t libVer = 0;
  {
    std::lock_guard<std::mutex> lk(snapMu_);
    libVer = snap_.libraryVersion;
  }
  const uint64_t fVer = filesVersion_.load(std::memory_order_acquire);
  {
    std::lock_guard<std::mutex> lk(useCacheMu_);
    if (useCacheLibVer_ == libVer && useCacheFilesVer_ == fVer) {
      return useCache_;
    }
  }
  og::MaterialUse fresh = og::scanMaterialUse(cfg_.paths.patchesDir(), cfg_.paths.dataDir);
  {
    std::lock_guard<std::mutex> lk(useCacheMu_);
    useCache_ = fresh;
    useCacheLibVer_ = libVer;
    useCacheFilesVer_ = fVer;
  }
  return fresh;
}

std::vector<og::MaterialFile> WebServer::getCachedMaterialList(og::MaterialFolder folder, bool forceRefresh) {
  const size_t idx = static_cast<size_t>(folder);
  const uint64_t fVer = filesVersion_.load(std::memory_order_acquire);
  const auto now = std::chrono::steady_clock::now();
  if (!forceRefresh) {
    std::lock_guard<std::mutex> lk(listCacheMu_);
    const MaterialListCache& c = listCache_[idx];
    if (c.valid && c.filesVer == fVer &&
        std::chrono::duration_cast<std::chrono::milliseconds>(now - c.fetchedAt).count() < 10000) {
      return c.items;
    }
  }
  std::vector<og::MaterialFile> fresh = og::listMaterial(cfg_.paths.dataDir, folder);
  {
    std::lock_guard<std::mutex> lk(listCacheMu_);
    MaterialListCache& c = listCache_[idx];
    c.filesVer = fVer;
    c.fetchedAt = std::chrono::steady_clock::now();
    c.valid = true;
    c.items = fresh;
  }
  return fresh;
}

// --- Streaming Upload Handler (.part -> validate -> atomic rename) ----------

bool WebServer::handleStreamRequest(const HttpRequest& req, uint64_t contentLength, HttpBodyReader& reader,
                                    HttpResponse& resp) {
  if (req.method != "POST" || req.path != "/api/files/upload") return false;
  try {

  if (!checkHost(req, resp)) return true;
  if (!checkAuth(req, resp)) return true;
  if (!checkCsrf(req, resp)) return true;

  const std::string rawFolder = req.queryParam("folder");
  const std::string folder = canonicalFolderName(rawFolder);
  const std::string sub = req.queryParam("sub");
  const std::string name = req.queryParam("name");
  const bool overwrite = (req.queryParam("overwrite") == "1" || req.queryParam("overwrite") == "true");
  const bool forceImport = (req.queryParam("force") == "1" || req.queryParam("force") == "true");
  const std::string importParam = req.queryParam("import");
  const bool doImport = (folder == "Cards") && (importParam != "0" && importParam != "false");

  if (folder == "Screenshots" || folder == "Backup") {
    resp.status = 403;
    resp.body = json{{"ok", false}, {"readOnly", true}, {"error", folder + " is download-only"}}.dump();
    return true;
  }
  if (folder.empty() || folder == "Trash") {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"uploads are not allowed in this folder\"}";
    return true;
  }
  if (!og::validFileName(name)) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"invalid name\"}";
    return true;
  }
  if (!sub.empty()) {
    // v0.99.8: Samples / Tapes / Tables: a folder kMaterialMaxDepth deep; Images: Images/<one folder>.
    const bool material = folder == "Samples" || folder == "Tapes" || folder == "Tables";
    bool subSegsOk = true;
    if (material) {
      std::vector<std::string> subSegs;
      subSegsOk = og::materialSubOk(sub) && og::cleanRelPath(sub, &subSegs) &&
                  !throughLink(cfg_.paths.dataDir, folder + "/" + sub);
      for (const std::string& seg : subSegs) subSegsOk = subSegsOk && og::validFolderName(seg);
    } else {
      subSegsOk = (folder == "Images") && og::validFolderName(sub);
    }
    if (!subSegsOk) {
      resp.status = 400;
      resp.body = "{\"ok\":false,\"error\":\"invalid subfolder name\"}";
      return true;
    }
  }

  const std::string ext = lowerExt(name);
  uint64_t maxBytes = 0;
  bool checkMatLen = false;
  if (folder == "Samples" || folder == "Tables") {
    // v0.99.9: AIFF too in Samples (Tables keep WAV frames).
    if (!(ext == ".wav" || (folder == "Samples" && og::isAiffExt(ext)))) {
      resp.status = 400;
      resp.body = folder == "Samples" ? "{\"ok\":false,\"error\":\"only .wav, .aif and .aiff files are supported in Samples\"}"
                                      : "{\"ok\":false,\"error\":\"only .wav files are supported in this folder\"}";
      return true;
    }
    maxBytes = kMaxWavUploadBytes;
    checkMatLen = true;
  } else if (folder == "Tapes") {
    if (og::isAudioExt(ext)) {  // v0.99.9: .aif / .aiff too
      maxBytes = kMaxWavUploadBytes;
      checkMatLen = true;
    } else if (ext == ".json" && sub.empty()) {
      maxBytes = kMaxJsonUploadBytes;
      checkMatLen = false;
    } else {
      resp.status = 400;
      resp.body = "{\"ok\":false,\"error\":\"only .wav, .aif, .aiff (or top-level .json tape set) files are supported in Tapes\"}";
      return true;
    }
  } else if (folder == "Images") {
    if (!isImageExt(ext)) {
      resp.status = 400;
      resp.body = "{\"ok\":false,\"error\":\"only .png, .jpg, .jpeg, .bmp files are supported in Images\"}";
      return true;
    }
    maxBytes = kMaxImageUploadBytes;
    checkMatLen = true;
  } else if (folder == "Cards") {
    if (!isCardExt(ext)) {
      resp.status = 400;
      resp.body = "{\"ok\":false,\"error\":\"only .png, .jpg, .jpeg patch card files are supported in Cards\"}";
      return true;
    }
    maxBytes = kMaxCardUploadBytes;
    checkMatLen = false;
  }

  const std::string rel = sub.empty() ? (folder + "/" + name) : (folder + "/" + sub + "/" + name);
  const og::WebPathResult chk = og::validateWebPath(cfg_.paths, rel, og::WebAccess::Write, checkMatLen);
  if (!chk.ok) {
    resp.status = (chk.factoryProtected || chk.readOnlyFolder) ? 403 : 400;
    resp.body = jsonDumpSafe(json{{"ok", false},
                                  {"factory", chk.factoryProtected},
                                  {"readOnly", chk.readOnlyFolder},
                                  {"error", chk.error}});
    return true;
  }

  // Also protect materials referenced by any factory patch (even if factoryDir is unset).
  const og::MaterialUse use = getCachedMaterialUse();
  const std::string clash = og::materialNameClash(cfg_.paths.dataDir, chk.normalizedRel);
  if (use.factory.count(chk.normalizedRel) || (!clash.empty() && (og::isFactorySeedPath(cfg_.paths, clash) || use.factory.count(clash)))) {
    resp.status = 403;
    resp.body = "{\"ok\":false,\"factory\":true,\"error\":\"factory file cannot be overwritten\"}";
    return true;
  }

  if (contentLength == 0) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"empty upload\"}";
    return true;
  }
  if (contentLength > maxBytes) {
    resp.status = 413;
    resp.body = json{{"ok", false}, {"maxBytes", maxBytes}, {"error", "file exceeds size limit"}}.dump();
    return true;
  }

  struct UploadBudgetGuard {
    std::mutex& mu;
    uint64_t& reserved;
    int& active;
    uint64_t bytes = 0;
    bool held = false;
    ~UploadBudgetGuard() {
      if (held) {
        std::lock_guard<std::mutex> lk(mu);
        reserved = (reserved >= bytes) ? (reserved - bytes) : 0;
        if (active > 0) --active;
      }
    }
  };
  UploadBudgetGuard budgetGuard{uploadBudgetMu_, reservedUploadBytes_, activeUploads_, 0, false};
  {
    std::lock_guard<std::mutex> lk(uploadBudgetMu_);
    if (activeUploads_ >= kMaxConcurrentUploads) {
      resp.status = 503;
      resp.body = "{\"ok\":false,\"error\":\"too many concurrent uploads\"}";
      return true;
    }
    const uint64_t freeBytes = og::freeSpace(cfg_.paths.dataDir);
    const uint64_t availBytes = (freeBytes > reservedUploadBytes_) ? (freeBytes - reservedUploadBytes_) : 0;
    if (availBytes < contentLength || (availBytes - contentLength) < cfg_.reserveFreeBytes) {
      resp.status = 507;
      resp.body = json{{"ok", false},
                       {"freeBytes", freeBytes},
                       {"reservedBytes", reservedUploadBytes_},
                       {"reserveBytes", cfg_.reserveFreeBytes},
                       {"requiredBytes", contentLength + cfg_.reserveFreeBytes},
                       {"saveFailed", true},
                       {"what", "save"},
                       {"reason", og::writeFaultName(og::WriteFault::Full)},
                       {"error", "insufficient free disk space (32 MB reserve required)"}}
                      .dump();
      return true;
    }
    reservedUploadBytes_ += contentLength;
    ++activeUploads_;
    budgetGuard.bytes = contentLength;
    budgetGuard.held = true;
  }

  if (!clash.empty() && !overwrite) {
    resp.status = 409;
    resp.body = json{{"ok", false}, {"exists", true}, {"path", clash}, {"error", "file already exists"}}.dump();
    return true;
  }

  // Ensure parent folder exists (e.g. Cards/, Images/Camera/, Tapes/<subDir>/) and re-verify containment.
  const fs::path dstPath(chk.fullPath);
  const fs::path parentDir = dstPath.parent_path();
  std::error_code ec;
  og::clearWriteFault();
  fs::create_directories(parentDir, ec);
  if (ec) {
    og::noteWriteFault(ec);
    saveFailed(resp, "save", "cannot create the target folder: " + ec.message());
    return true;
  }
  const og::WebPathResult postDirChk = og::validateWebPath(cfg_.paths, rel, og::WebAccess::Write, checkMatLen);
  if (!postDirChk.ok) {
    resp.status = 403;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", postDirChk.error}});
    return true;
  }

  // Stream directly to a hidden .part file using a fixed 32 KiB buffer (never RAM-buffered).
  const uint64_t seq = uploadSeq_.fetch_add(1, std::memory_order_relaxed);
  const fs::path partPath = parentDir / (std::string(kPartPrefix) + std::to_string(seq) + kPartSuffix);
  const std::string partStr = partPath.string();
  std::FILE* fp = og::openFileUtf8(partStr, "wb");
  if (!fp) {
    og::noteWriteFault(errno);
    saveFailed(resp, "save", "cannot open the temporary upload file " + partStr);
    return true;
  }

  auto cleanupPart = [&]() {
    if (fp) {
      std::fclose(fp);
      fp = nullptr;
    }
    std::error_code rmEc;
    fs::remove(partPath, rmEc);
  };

  if (!reader.sendContinueIfExpected()) {
    cleanupPart();
    resp.status = 408;
    resp.body = "{\"ok\":false,\"error\":\"client disconnected\"}";
    return true;
  }

  std::vector<char> buf(32768);
  uint64_t written = 0;
  bool readErr = false;
  bool writeErr = false;
  while (reader.remaining() > 0) {
    const int64_t got = reader.read(buf.data(), buf.size());
    if (got < 0) {
      readErr = true;
      break;
    }
    if (got == 0) break;
    if (written + static_cast<uint64_t>(got) > maxBytes) {
      cleanupPart();
      resp.status = 413;
      resp.body = json{{"ok", false}, {"maxBytes", maxBytes}, {"error", "file exceeds size limit"}}.dump();
      return true;
    }
    const size_t n = static_cast<size_t>(got);
    if (std::fwrite(buf.data(), 1, n, fp) != n) {
      og::noteWriteFault(errno);
      writeErr = true;
      break;
    }
    written += static_cast<uint64_t>(n);
  }
  if (!readErr && !writeErr && std::fflush(fp) != 0) {
    og::noteWriteFault(errno);
    writeErr = true;
  }
  if (fp) {
    if (std::fclose(fp) != 0) {
      og::noteWriteFault(errno);
      writeErr = true;
    }
    fp = nullptr;
  }

  if (writeErr) {
    cleanupPart();
    saveFailed(resp, "save", "cannot write " + partStr, 507);
    return true;
  }
  if (readErr || written != contentLength) {
    cleanupPart();
    resp.status = 408;
    resp.body = json{{"ok", false},
                     {"error", reader.timedOut() ? "upload timed out" : "incomplete upload"}}
                    .dump();
    return true;
  }

  // Validate file contents on disk before renaming into place.
  og::WavInfo wavInfo;
  std::unique_ptr<og::CardReadResult> cardRes;
  if (og::isAudioExt(ext)) {
    std::string werr;
    // v0.99.9: the file's own kind (an AIFF named .wav is refused, and so is
    // a WAV named .aif): the name tells the lists what to read.
    const bool ok = og::readWavInfo(partStr, wavInfo, &werr);
    if (!ok || wavInfo.aiff != og::isAiffExt(ext)) {
      cleanupPart();
      resp.status = 400;
      const std::string kindName = og::isAiffExt(ext) ? "AIFF" : "WAV";
      resp.body = json{{"ok", false},
                       {"unsupported", true},
                       {"error", ok ? (og::isAiffExt(ext) ? "not an AIFF file" : "not a WAV file")
                                    : werr.empty() ? ("invalid " + kindName + " file") : ("invalid " + kindName + ": " + werr)}}
                      .dump();
      return true;
    }
  } else if (folder == "Tapes" && ext == ".json") {
    std::string text, terr;
    og::TapeSet ts;
    if (!og::readTextFile(partStr, text) || !og::tapeSetFromJson(text, ts, &terr)) {
      cleanupPart();
      resp.status = 400;
      resp.body = json{{"ok", false}, {"error", terr.empty() ? "invalid tape set JSON" : terr}}.dump();
      return true;
    }
  } else if (folder == "Images") {
    std::string imgErr;
    if (!isValidImageMagic(partStr, ext) || !og::checkImageFileHeader(partStr, nullptr, nullptr, &imgErr)) {
      cleanupPart();
      resp.status = 400;
      resp.body = jsonDumpSafe(json{{"ok", false},
                                    {"error", imgErr.empty() ? "invalid or unsupported image file" : imgErr}});
      return true;
    }
  } else if (folder == "Cards") {
    cardRes.reset(new og::CardReadResult(og::readPatchCard(partStr)));
    if (!cardRes->ok) {
      cleanupPart();
      resp.status = 400;
      resp.body = json{{"ok", false},
                       {"isCard", cardRes->isCard},
                       {"newer", cardRes->newer},
                       {"error", cardRes->newer ? "card requires a newer version of ORIGENESIS"
                                 : !cardRes->isCard ? "not a valid ORIGENESIS patch card"
                                                    : (cardRes->error.empty() ? "cannot read patch card" : cardRes->error)}}
                      .dump();
      return true;
    }
  }

  std::string renErr;
  if (!replaceFileAtomic(partStr, postDirChk.fullPath, &renErr)) {
    cleanupPart();
    saveFailed(resp, "save", renErr);
    return true;
  }
  // The file it replaces differs in its letters' case only: a file of its own
  // on case-sensitive filesystems. v0.99.29: removed after the new one is in
  // its place (before: first, and lost when the new one could not be written).
  if (!clash.empty() && clash != chk.normalizedRel) {
    const fs::path other = fs::path(cfg_.paths.dataDir) / clash;
    std::error_code rmEc;
    if (fs::exists(other, rmEc) && !fs::equivalent(other, postDirChk.fullPath, rmEc) && !rmEc) fs::remove(other, rmEc);
  }

  // Keep material_index.tsv synchronized immediately for Samples/Tapes/Tables.
  og::MaterialFolder mf;
  if (toMaterialFolder(folder, mf) && og::isAudioExt(ext)) {
    getCachedMaterialList(mf, true);
  }
  markFilesMutated(folder, true);

  json out = {
      {"ok", true},
      {"path", chk.normalizedRel},
      {"folder", folder},
      {"bytes", written},
      {"freeBytes", og::freeSpace(cfg_.paths.dataDir)},
  };
  if (og::isAudioExt(ext)) {
    out["sampleRate"] = wavInfo.sampleRate;
    out["channels"] = wavInfo.channels;
    out["bits"] = wavInfo.bits;
    out["frames"] = wavInfo.frames;
    out["seconds"] = wavInfo.sampleRate > 0 ? static_cast<double>(wavInfo.frames) / wavInfo.sampleRate : 0.0;
  }

  // Patch card upload imports straight onto the device (same as PATCH > CARD > IMPORT).
  if (folder == "Cards" && doImport && cardRes) {
    auto cmd = std::make_shared<PendingCmd>();
    cmd->kind = CmdKind::ImportCard;
    cmd->path = chk.normalizedRel;
    cmd->flag1 = forceImport;
    cmd->cardResult = std::move(*cardRes);
    const CmdResult ir = dispatchToUi(cmd);
    json ij = json::parse(ir.jsonBody, nullptr, false);
    if (ir.httpStatus == 200 && ij.is_object()) {
      out["imported"] = true;
      out["patchName"] = jsonStr(ij, "patchName");
      if (ij.contains("resources")) out["resources"] = ij["resources"];
      if (ij.contains("warnings")) out["warnings"] = ij["warnings"];
    } else if (ir.httpStatus == 409) {
      out["imported"] = false;
      out["unsaved"] = true;
    } else {
      out["imported"] = false;
      out["importError"] = ij.is_object() ? jsonStr(ij, "error", "import failed") : std::string("import failed");
    }
  }

  resp.status = 200;
  resp.body = jsonDumpSafe(out);
  return true;
  } catch (const json::exception&) {
    resp = HttpResponse{};
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"invalid request\"}";
    return true;
  } catch (const std::exception&) {
    resp = HttpResponse{};
    resp.status = 500;
    resp.body = "{\"ok\":false,\"error\":\"internal error\"}";
    return true;
  } catch (...) {
    resp = HttpResponse{};
    resp.status = 500;
    resp.body = "{\"ok\":false,\"error\":\"internal error\"}";
    return true;
  }
}

// --- GET /api/files ---------------------------------------------------------

void WebServer::handleGetFiles(const HttpRequest& req, HttpResponse& resp) {
  const std::string folder = canonicalFolderName(req.queryParam("folder").empty() ? "Samples" : req.queryParam("folder"));
  if (folder.empty()) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"unknown folder\"}";
    return;
  }

  const std::string subFilter = req.queryParam("sub");
  const std::string query = lowerAscii(req.queryParam("q"));
  const std::string sortBy = lowerAscii(req.queryParam("sort"));
  const bool forceRefresh = (req.queryParam("refresh") == "1");
  int offset = std::atoi(req.queryParam("offset").c_str());
  int limit = req.queryParam("limit").empty() ? 100 : std::atoi(req.queryParam("limit").c_str());
  if (offset < 0) offset = 0;
  if (limit < 1) limit = 100;
  if (limit > 500) limit = 500;

  const bool readOnly = (folder == "Screenshots" || folder == "Backup");
  const og::MaterialUse use = (folder == "Samples" || folder == "Tapes" || folder == "Tables" || folder == "Images")
                                  ? getCachedMaterialUse()
                                  : og::MaterialUse{};

  std::vector<FileItem> items;
  std::map<std::string, int> subCounts;
  int rootCount = 0;

  // v0.99.8: nav=1 lists one folder (dir, "" the top) of Samples / Tapes /
  // Tables: its files and the folders directly in it, never the ones below.
  const bool nav = req.queryParam("nav") == "1";
  const std::string navDir = req.queryParam("dir");
  json navFolders = json::array();
  og::MaterialFolder mf;
  if (toMaterialFolder(folder, mf)) {
    std::vector<og::MaterialFile> mats;
    if (nav) {
      if (!og::materialSubOk(navDir)) {
        resp.status = 400;
        resp.body = "{\"ok\":false,\"error\":\"invalid folder\"}";
        return;
      }
      og::MaterialDir d = getCachedMaterialDir(mf, navDir, forceRefresh);
      if (!d.ok) {
        resp.status = 404;
        resp.body = jsonDumpSafe(json{{"ok", false}, {"missingFolder", true}, {"folder", folder}, {"dir", navDir}, {"error", "no such folder"}});
        return;
      }
      mats = std::move(d.files);
      for (const std::string& name : d.folders) {
        // A file inside it (any depth) used by a patch.
        const std::string pre = folder + "/" + (navDir.empty() ? std::string() : navDir + "/") + name + "/";
        const auto uit = use.users.lower_bound(pre);
        navFolders.push_back({{"name", name}, {"used", uit != use.users.end() && uit->first.compare(0, pre.size(), pre) == 0}});
      }
    } else {
      mats = getCachedMaterialList(mf, forceRefresh);
    }
    items.reserve(mats.size() + 16);
    for (const og::MaterialFile& m : mats) {
      FileItem fi;
      fi.rel = m.rel;
      fi.name = m.name;
      fi.sub = m.folder;
      fi.kind = "wav";
      fi.bytes = m.bytes;
      fi.mtime = m.mtime;
      fi.readable = m.readable;
      fi.frames = m.frames;
      fi.sampleRate = m.sampleRate;
      fi.channels = m.channels;
      fi.bits = m.bits;
      fi.seconds = m.seconds();
      fi.tooLong = m.tooLong;
      fi.factory = isFactorySeedFast(m.rel) || (use.factory.count(m.rel) > 0);
      auto uit = use.users.find(m.rel);
      if (uit != use.users.end()) fi.usedBy = uit->second;
      if (fi.sub.empty()) ++rootCount;
      else ++subCounts[fi.sub];
      items.push_back(std::move(fi));
    }
    if (folder == "Tapes" && (!nav || navDir.empty())) {
      // Also expose saved tape sets (Tapes/*.json).
      const std::vector<og::TapeSetFile> sets = og::listTapeSets(cfg_.paths.dataDir);
      std::error_code ec;
      for (const og::TapeSetFile& s : sets) {
        const fs::path p = fs::path(cfg_.paths.dataDir) / s.rel;
        if (fs::is_symlink(fs::symlink_status(p, ec))) continue;
        FileItem fi;
        fi.rel = s.rel;
        fi.name = fs::path(s.rel).filename().string();
        fi.kind = "tapeset";
        fi.bytes = static_cast<uint64_t>(fs::file_size(p, ec));
        const auto ft = fs::last_write_time(p, ec);
        if (!ec) fi.mtime = toUnixSeconds(ft);
        fi.factory = isFactorySeedFast(s.rel);
        fi.metaTitle = s.name;
        fi.tapeCount = s.count;
        ++rootCount;
        items.push_back(std::move(fi));
      }
    }
  } else if (folder == "Images") {
    const fs::path dir(cfg_.paths.imagesDir());
    auto scanImgDir = [&](const fs::path& d, const std::string& subName) {
      std::error_code ec;
      if (!fs::is_directory(d, ec)) return;
      for (fs::directory_iterator it(d, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code fe;
        const fs::file_status st = fs::symlink_status(it->path(), fe);
        if (fe || fs::is_symlink(st) || !fs::is_regular_file(st)) continue;
        const std::string fname = it->path().filename().string();
        if (fname.empty() || fname[0] == '.') continue;
        if (!isImageExt(lowerExt(fname))) continue;
        FileItem fi;
        fi.sub = subName;
        fi.name = subName.empty() ? fname : (subName + "/" + fname);
        fi.rel = "Images/" + fi.name;
        fi.kind = "image";
        fi.bytes = static_cast<uint64_t>(it->file_size(fe));
        const auto ft = it->last_write_time(fe);
        if (!fe) fi.mtime = toUnixSeconds(ft);
        fi.factory = isFactorySeedFast(fi.rel) || (use.factory.count(fi.rel) > 0);
        auto uit = use.users.find(fi.rel);
        if (uit != use.users.end()) fi.usedBy = uit->second;
        if (subName.empty()) ++rootCount;
        else ++subCounts[subName];
        items.push_back(std::move(fi));
      }
    };
    scanImgDir(dir, "");
    std::error_code ec;
    if (fs::is_directory(dir, ec)) {
      for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code de;
        const fs::file_status st = fs::symlink_status(it->path(), de);
        const std::string dname = it->path().filename().string();
        if (!de && !fs::is_symlink(st) && !og::isLink(*it) && fs::is_directory(st) && !dname.empty() && dname[0] != '.') {
          scanImgDir(it->path(), dname);
        }
      }
    }
  } else if (folder == "Cards") {
    const fs::path dir(cfg_.paths.cardsDir());
    std::error_code ec;
    if (fs::is_directory(dir, ec)) {
      for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code fe;
        const fs::file_status st = fs::symlink_status(it->path(), fe);
        if (fe || fs::is_symlink(st) || !fs::is_regular_file(st)) continue;
        const std::string fname = it->path().filename().string();
        if (fname.empty() || fname[0] == '.' || !isCardExt(lowerExt(fname))) continue;
        FileItem fi;
        fi.name = fname;
        fi.rel = "Cards/" + fname;
        fi.kind = "card";
        fi.bytes = static_cast<uint64_t>(it->file_size(fe));
        const auto ft = it->last_write_time(fe);
        if (!fe) fi.mtime = toUnixSeconds(ft);
        fi.factory = isFactorySeedFast(fi.rel);
        items.push_back(std::move(fi));
      }
    }
  } else if (folder == "Trash") {
    const fs::path dir(cfg_.paths.trashPatchesDir());
    std::error_code ec;
    if (fs::is_directory(dir, ec)) {
      for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code fe;
        const fs::file_status st = fs::symlink_status(it->path(), fe);
        if (fe || fs::is_symlink(st) || !fs::is_regular_file(st)) continue;
        const std::string fname = it->path().filename().string();
        if (fname.empty() || fname[0] == '.' || lowerExt(fname) != ".json") continue;
        FileItem fi;
        fi.name = fname;
        fi.rel = "Trash/Patches/" + fname;
        fi.kind = "trash_patch";
        fi.bytes = static_cast<uint64_t>(it->file_size(fe));
        const auto ft = it->last_write_time(fe);
        if (!fe) fi.mtime = toUnixSeconds(ft);
        auto p = std::make_unique<og::Patch>();
        og::PatchMeta meta;
        if (og::loadPatchFileWithMeta(it->path().string(), *p, meta).ok) {
          fi.metaTitle = p->name.data();
          fi.metaCategory = meta.category;
        } else {
          fi.readable = false;
        }
        items.push_back(std::move(fi));
      }
    }
  } else if (folder == "Screenshots") {
    const fs::path dir(cfg_.paths.screenshotsDir());
    std::error_code ec;
    if (fs::is_directory(dir, ec)) {
      for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code fe;
        const fs::file_status st = fs::symlink_status(it->path(), fe);
        if (fe || fs::is_symlink(st) || !fs::is_regular_file(st)) continue;
        const std::string fname = it->path().filename().string();
        if (fname.empty() || fname[0] == '.' || !isImageExt(lowerExt(fname))) continue;
        FileItem fi;
        fi.name = fname;
        fi.rel = "Screenshots/" + fname;
        fi.kind = "screenshot";
        fi.bytes = static_cast<uint64_t>(it->file_size(fe));
        const auto ft = it->last_write_time(fe);
        if (!fe) fi.mtime = toUnixSeconds(ft);
        fi.readOnly = true;
        items.push_back(std::move(fi));
      }
    }
  } else if (folder == "Backup") {
    const fs::path rootDir(cfg_.paths.backupDir());
    std::function<void(const fs::path&, const std::string&, int)> walkBackup =
        [&](const fs::path& d, const std::string& relPrefix, int depth) {
          std::error_code ec;
          if (!fs::is_directory(d, ec)) return;
          for (fs::directory_iterator it(d, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code fe;
            const fs::file_status st = fs::symlink_status(it->path(), fe);
            if (fe || fs::is_symlink(st)) continue;
            const std::string fname = it->path().filename().string();
            if (fname.empty() || fname[0] == '.') continue;
            const std::string subRel = relPrefix.empty() ? fname : (relPrefix + "/" + fname);
            if (fs::is_regular_file(st)) {
              FileItem fi;
              fi.name = subRel;
              fi.rel = "Backup/" + subRel;
              const size_t sl = subRel.find('/');
              if (sl != std::string::npos) {
                fi.sub = subRel.substr(0, sl);
                ++subCounts[fi.sub];
              } else {
                ++rootCount;
              }
              fi.kind = "backup";
              fi.bytes = static_cast<uint64_t>(it->file_size(fe));
              const auto ft = it->last_write_time(fe);
              if (!fe) fi.mtime = toUnixSeconds(ft);
              fi.readOnly = true;
              items.push_back(std::move(fi));
            } else if (fs::is_directory(st) && depth < 3) {
              // Max depth matches validateWebPath Backup maxDepth = 5 (Backup + 4 segments).
              walkBackup(it->path(), subRel, depth + 1);
            }
          }
        };
    walkBackup(rootDir, "", 0);
  }

  const size_t totalCount = items.size();

  // Filter by subfolder and search query.
  std::vector<FileItem*> filtered;
  filtered.reserve(items.size());
  for (FileItem& fi : items) {
    if (!subFilter.empty()) {
      if (subFilter == ".") {
        if (!fi.sub.empty()) continue;
      } else if (fi.sub != subFilter) {
        continue;
      }
    }
    if (!query.empty()) {
      bool hit = lowerAscii(fi.name).find(query) != std::string::npos ||
                 lowerAscii(fi.metaTitle).find(query) != std::string::npos;
      if (!hit) {
        for (const std::string& u : fi.usedBy) {
          if (lowerAscii(u).find(query) != std::string::npos) {
            hit = true;
            break;
          }
        }
      }
      if (!hit) continue;
    }
    filtered.push_back(&fi);
  }

  // Sort filtered results.
  if (sortBy == "newest" || (sortBy.empty() && (folder == "Trash" || folder == "Screenshots" || folder == "Backup"))) {
    std::sort(filtered.begin(), filtered.end(), [](const FileItem* a, const FileItem* b) {
      if (a->mtime != b->mtime) return a->mtime > b->mtime;
      return lowerAscii(a->name) < lowerAscii(b->name);
    });
  } else if (sortBy == "size") {
    std::sort(filtered.begin(), filtered.end(), [](const FileItem* a, const FileItem* b) {
      if (a->bytes != b->bytes) return a->bytes > b->bytes;
      return lowerAscii(a->name) < lowerAscii(b->name);
    });
  } else if (sortBy == "length") {
    std::sort(filtered.begin(), filtered.end(), [](const FileItem* a, const FileItem* b) {
      if (std::fabs(a->seconds - b->seconds) > 1e-4) return a->seconds > b->seconds;
      return lowerAscii(a->name) < lowerAscii(b->name);
    });
  } else {
    // Default name order (matches SMP > FILES: root files first, then subfolders grouped).
    std::sort(filtered.begin(), filtered.end(), [](const FileItem* a, const FileItem* b) {
      if (a->sub != b->sub) return a->sub.empty() || (!b->sub.empty() && lowerAscii(a->sub) < lowerAscii(b->sub));
      return lowerAscii(a->name) < lowerAscii(b->name);
    });
  }

  const size_t filteredCount = filtered.size();
  const size_t start = std::min<size_t>(static_cast<size_t>(offset), filteredCount);
  const size_t end = std::min<size_t>(start + static_cast<size_t>(limit), filteredCount);

  json filesArr = json::array();
  for (size_t i = start; i < end; ++i) {
    const FileItem& fi = *filtered[i];
    json o = {
        {"rel", fi.rel},
        {"name", fi.name},
        {"sub", fi.sub},
        {"kind", fi.kind},
        {"bytes", fi.bytes},
        {"mtime", fi.mtime},
        {"factory", fi.factory},
        {"readOnly", fi.readOnly},
        {"readable", fi.readable},
    };
    if (fi.kind == "wav") {
      o["frames"] = fi.frames;
      o["sampleRate"] = fi.sampleRate;
      o["channels"] = fi.channels;
      o["bits"] = fi.bits;
      o["seconds"] = fi.seconds;
      if (fi.tooLong) o["tooLong"] = true;  // v0.99.8: too long a path for a patch
    }
    if (!fi.usedBy.empty()) o["usedBy"] = fi.usedBy;
    if (!fi.metaTitle.empty()) o["title"] = fi.metaTitle;
    if (!fi.metaCategory.empty()) o["category"] = fi.metaCategory;
    if (fi.kind == "tapeset") o["tapeCount"] = fi.tapeCount;
    filesArr.push_back(std::move(o));
  }

  json subsArr = json::array();
  for (const auto& kv : subCounts) {
    subsArr.push_back({{"name", kv.first}, {"count", kv.second}});
  }

  json root = {
      {"ok", true},
      {"folder", folder},
      {"readOnly", readOnly},
      {"uploadAllowed", !readOnly && folder != "Trash"},
      {"maxBytes", folderMaxUploadBytes(folder)},
      {"maxJsonBytes", kMaxJsonUploadBytes},
      {"freeBytes", og::freeSpace(cfg_.paths.dataDir)},
      {"reserveBytes", cfg_.reserveFreeBytes},
      {"filesVersion", filesVersion_.load(std::memory_order_acquire)},
      {"total", totalCount},
      {"filtered", filteredCount},
      {"offset", start},
      {"limit", limit},
      {"rootCount", rootCount},
      {"subfolders", subsArr},
      {"files", filesArr},
  };
  if (nav) {  // v0.99.8
    root["nav"] = true;
    root["dir"] = navDir;
    root["folders"] = navFolders;
    root["maxDepth"] = og::kMaterialMaxDepth;
    const int depth = navDir.empty() ? 0 : 1 + static_cast<int>(std::count(navDir.begin(), navDir.end(), '/'));
    root["canNest"] = depth < og::kMaterialMaxDepth;
  }
  resp.status = 200;
  resp.setHeader("Cache-Control", "no-store");
  resp.body = jsonDumpSafe(root);
}

// --- GET /api/files/download ------------------------------------------------

void WebServer::handleFileDownload(const HttpRequest& req, HttpResponse& resp) const {
  const std::string rel = req.queryParam("path");
  const bool inlineView = (req.queryParam("inline") == "1");
  const og::WebPathResult chk = og::validateWebPath(cfg_.paths, rel, og::WebAccess::Read);
  if (!chk.ok) {
    resp.status = 403;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", chk.error}});
    return;
  }
  std::error_code ec;
  if (!fs::is_regular_file(chk.fullPath, ec)) {
    resp.status = 404;
    resp.body = "{\"ok\":false,\"error\":\"file not found\"}";
    return;
  }

  const std::string fname = fs::path(chk.fullPath).filename().string();
  const std::string ext = lowerExt(fname);
  if (inlineView && og::isAiffExt(ext)) {
    // v0.99.9: an AIFF is played as a WAV (not every browser plays AIFF):
    // its first minute, 16 bit.
    og::WavData d;
    std::string err;
    og::WavInfo info;
    const size_t maxFrames = og::readWavInfo(chk.fullPath, info) ? static_cast<size_t>(info.sampleRate) * 60 : 0;
    if (maxFrames == 0 || !og::readWavPart(chk.fullPath, d, 0, maxFrames, &err)) {
      resp.status = 415;
      resp.body = json{{"ok", false}, {"unsupported", true}, {"error", err.empty() ? "cannot read this AIFF" : err}}.dump();
      return;
    }
    const std::vector<uint8_t> b = og::wavBytes(d, og::WavFormat::Pcm16);
    resp.status = 200;
    resp.body.assign(reinterpret_cast<const char*>(b.data()), b.size());
    resp.contentType = "audio/wav";
    resp.setHeader("Content-Security-Policy", kSandboxCsp);
    resp.setHeader("Cache-Control", "no-store");
    return;
  }
  resp.status = 200;
  resp.filePath = chk.fullPath;
  resp.contentType = contentTypeForExt(ext);
  resp.setHeader("Content-Security-Policy", kSandboxCsp);
  resp.setHeader("Cache-Control", (inlineView && isImageExt(ext)) ? "private, max-age=300" : "no-store");
  if (!inlineView) {
    resp.setHeader("Content-Disposition", "attachment; filename=\"" + sanitizeDownloadFilename(fname) + "\"");
  }
}

// --- GET /api/files/peaks ---------------------------------------------------

void WebServer::handleFilePeaks(const HttpRequest& req, HttpResponse& resp) const {
  const std::string rel = req.queryParam("path");
  int cols = req.queryParam("cols").empty() ? 128 : std::atoi(req.queryParam("cols").c_str());
  cols = std::clamp(cols, 16, 256);

  const og::WebPathResult chk = og::validateWebPath(cfg_.paths, rel, og::WebAccess::Read);
  if (!chk.ok) {
    resp.status = 403;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", chk.error}});
    return;
  }
  if (!og::isAudioExt(lowerExt(chk.fullPath))) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"peaks are only available for WAV and AIFF files\"}";
    return;
  }
  std::error_code stEc;
  const uint64_t fsize = fs::file_size(chk.fullPath, stEc);
  const auto ftime = fs::last_write_time(chk.fullPath, stEc);
  const long long mtime = stEc ? 0LL : toUnixSeconds(ftime);
  const std::string cacheKey = chk.normalizedRel + "|" + std::to_string(mtime) + "|" +
                               std::to_string(fsize) + "|" + std::to_string(cols);
  {
    std::lock_guard<std::mutex> lk(peakCacheMu_);
    for (auto& e : peakCache_) {
      if (e.key == cacheKey) {
        e.seq = ++peakCacheSeq_;
        resp.status = 200;
        resp.body = e.jsonBody;
        resp.setHeader("Cache-Control", "private, max-age=3600");
        return;
      }
    }
  }
  std::vector<float> peaks;
  std::string err;
  if (!og::readWavPeaks(chk.fullPath, cols, peaks, &err)) {
    resp.status = 400;
    resp.body = json{{"ok", false}, {"error", err.empty() ? "cannot read WAV peaks" : err}}.dump();
    return;
  }
  json arr = json::array();
  for (float v : peaks) {
    arr.push_back(std::round(std::clamp(v, 0.0f, 1.0f) * 1000.0) / 1000.0);
  }
  const std::string body = json{{"ok", true}, {"peaks", arr}}.dump();
  {
    std::lock_guard<std::mutex> lk(peakCacheMu_);
    constexpr size_t kMaxPeakCacheEntries = 32;
    if (peakCache_.size() >= kMaxPeakCacheEntries) {
      auto oldest = std::min_element(peakCache_.begin(), peakCache_.end(),
                                     [](const PeakCacheEntry& a, const PeakCacheEntry& b) { return a.seq < b.seq; });
      if (oldest != peakCache_.end()) peakCache_.erase(oldest);
    }
    peakCache_.push_back(PeakCacheEntry{cacheKey, body, ++peakCacheSeq_});
  }
  resp.status = 200;
  resp.body = body;
  resp.setHeader("Cache-Control", "private, max-age=3600");
}

// --- POST /api/files/rename -------------------------------------------------

void WebServer::handleFileRename(const HttpRequest& req, HttpResponse& resp) {
  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  const std::string rel = jsonStr(j, "path");
  const std::string newName = jsonStr(j, "newName");
  const og::WebPathResult chk = og::validateWebPath(cfg_.paths, rel, og::WebAccess::Write);
  if (!chk.ok) {
    resp.status = (chk.factoryProtected || chk.readOnlyFolder) ? 403 : 400;
    resp.body = jsonDumpSafe(json{{"ok", false},
                                  {"factory", chk.factoryProtected},
                                  {"readOnly", chk.readOnlyFolder},
                                  {"error", chk.error}});
    return;
  }
  if (chk.folder == "Trash" || chk.folder == "Patches") {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"rename is not supported in this folder\"}";
    return;
  }

  auto cmd = std::make_shared<PendingCmd>();
  cmd->kind = CmdKind::RenameFile;
  cmd->path = chk.normalizedRel;
  cmd->newName = newName;
  const CmdResult r = dispatchToUi(cmd);
  resp.status = r.httpStatus;
  resp.body = r.jsonBody;
}

// --- DELETE /api/files ------------------------------------------------------

void WebServer::handleFileDelete(const HttpRequest& req, HttpResponse& resp) {
  const std::string rel = req.queryParam("path");
  const og::WebPathResult chk = og::validateWebPath(cfg_.paths, rel, og::WebAccess::Delete);
  if (!chk.ok) {
    resp.status = (chk.factoryProtected || chk.readOnlyFolder) ? 403 : 400;
    resp.body = jsonDumpSafe(json{{"ok", false},
                                  {"factory", chk.factoryProtected},
                                  {"readOnly", chk.readOnlyFolder},
                                  {"error", chk.error}});
    return;
  }
  if (chk.folder == "Patches") {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"use /api/patches/:id to delete patches\"}";
    return;
  }

  const og::MaterialUse use = getCachedMaterialUse();
  if (use.factory.count(chk.normalizedRel)) {
    resp.status = 403;
    resp.body = "{\"ok\":false,\"factory\":true,\"error\":\"factory material cannot be deleted\"}";
    return;
  }

  std::error_code ec;
  if (!fs::is_regular_file(chk.fullPath, ec)) {
    resp.status = 404;
    resp.body = "{\"ok\":false,\"error\":\"file not found\"}";
    return;
  }

  const og::SaveTurn turn;  // v0.99.29 (S1)
  if (!turn) {
    refuseSaving(resp);
    return;
  }
  std::string err;
  if (!og::deleteMaterial(cfg_.paths.dataDir, chk.normalizedRel, &err)) {
    saveFailed(resp, "delete", err);
    return;
  }

  og::MaterialFolder mf;
  if (toMaterialFolder(chk.folder, mf) && og::isAudioExt(lowerExt(chk.normalizedRel))) {
    getCachedMaterialList(mf, true);
  }
  markFilesMutated(chk.folder, chk.folder != "Trash");

  resp.status = 200;
  resp.body = json{{"ok", true}, {"path", chk.normalizedRel}, {"freeBytes", og::freeSpace(cfg_.paths.dataDir)}}.dump();
}

// --- POST /api/files/restore (Trash/Patches -> Patches) ---------------------

void WebServer::handleFileRestore(const HttpRequest& req, HttpResponse& resp) {
  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  const std::string rel = jsonStr(j, "path");
  const og::WebPathResult chk = og::validateWebPath(cfg_.paths, rel, og::WebAccess::Delete);
  if (!chk.ok || chk.folder != "Trash" || lowerExt(chk.normalizedRel) != ".json") {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"only Trash/Patches/*.json can be restored\"}";
    return;
  }

  auto cmd = std::make_shared<PendingCmd>();
  cmd->kind = CmdKind::RestorePatch;
  cmd->path = chk.normalizedRel;
  const CmdResult r = dispatchToUi(cmd);
  resp.status = r.httpStatus;
  resp.body = r.jsonBody;
}

// --- POST /api/cards/import -------------------------------------------------

void WebServer::handleCardImport(const HttpRequest& req, HttpResponse& resp) {
  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  const std::string rel = jsonStr(j, "path");
  const bool force = jsonBool(j, "force", false);
  const og::WebPathResult chk = og::validateWebPath(cfg_.paths, rel, og::WebAccess::Read);
  if (!chk.ok || (chk.folder != "Cards" && chk.folder != "Images")) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"invalid patch card path\"}";
    return;
  }
  std::error_code ec;
  if (!fs::is_regular_file(chk.fullPath, ec)) {
    resp.status = 404;
    resp.body = "{\"ok\":false,\"error\":\"card file not found\"}";
    return;
  }
  std::unique_ptr<og::CardReadResult> cr(new og::CardReadResult(og::readPatchCard(chk.fullPath)));
  if (!cr->ok) {
    resp.status = 400;
    resp.body = json{{"ok", false},
                     {"isCard", cr->isCard},
                     {"newer", cr->newer},
                     {"error", cr->newer ? "card requires a newer version of ORIGENESIS"
                               : !cr->isCard ? "not a valid ORIGENESIS patch card"
                                             : (cr->error.empty() ? "cannot read patch card" : cr->error)}}
                    .dump();
    return;
  }

  auto cmd = std::make_shared<PendingCmd>();
  cmd->kind = CmdKind::ImportCard;
  cmd->path = chk.normalizedRel;
  cmd->flag1 = force;
  cmd->cardResult = std::move(*cr);
  const CmdResult r = dispatchToUi(cmd);
  resp.status = r.httpStatus;
  resp.body = r.jsonBody;
}

// --- UI-thread Execution of Mutating File Commands --------------------------

WebServer::CmdResult WebServer::executeFileUiCommand(PendingCmd& cmd, og::ui::Synth& synth) {
  CmdResult r;
  switch (cmd.kind) {
    case CmdKind::RenameFile: {
      const og::WebPathResult chk = og::validateWebPath(cfg_.paths, cmd.path, og::WebAccess::Write);
      if (!chk.ok) {
        r.httpStatus = (chk.factoryProtected || chk.readOnlyFolder) ? 403 : 400;
        r.jsonBody = json{{"ok", false}, {"factory", chk.factoryProtected}, {"error", chk.error}}.dump();
        return r;
      }
      std::error_code ec;
      if (!fs::is_regular_file(chk.fullPath, ec)) {
        r.httpStatus = 404;
        r.jsonBody = "{\"ok\":false,\"error\":\"file not found\"}";
        return r;
      }

      const og::MaterialUse use = og::scanMaterialUse(cfg_.paths.patchesDir(), cfg_.paths.dataDir);
      if (use.factory.count(chk.normalizedRel)) {
        r.httpStatus = 403;
        r.jsonBody = "{\"ok\":false,\"factory\":true,\"error\":\"factory material cannot be renamed\"}";
        return r;
      }

      const std::string ext = lowerExt(chk.normalizedRel);
      std::string stem = cmd.newName;
      if (stem.size() > ext.size() && lowerAscii(stem.substr(stem.size() - ext.size())) == ext) {
        stem.erase(stem.size() - ext.size());
      }

      og::MaterialFolder mf;
      if (toMaterialFolder(chk.folder, mf) && og::isAudioExt(ext)) {
        if (!og::validFileStem(stem)) {
          r.httpStatus = 400;
          r.jsonBody = "{\"ok\":false,\"error\":\"invalid name\"}";
          return r;
        }
        // v0.99.29 (S1): the patches that name it are written again: on the disk thread.
        struct Renamed {
          std::string rel, err;
          std::vector<std::string> rewritten;
        };
        auto res = std::make_shared<Renamed>();
        const std::shared_ptr<PendingCmd> self = cmd.shared_from_this();
        const bool begun = synth.startSave(
            [res, dir = cfg_.paths.dataDir, rel = chk.normalizedRel, stem, use](std::string& e) {
              const bool ok = og::renameMaterial(dir, rel, stem, use, res->rel, &res->rewritten, &res->err);
              e = res->err;
              return ok;
            },
            [this, self, res, &synth, mf, folder = chk.folder, oldRel = chk.normalizedRel](bool ok, const std::string&) {
              CmdResult a;
              if (ok) {
                synth.renameSource(oldRel, res->rel);
                if (!res->rewritten.empty()) {
                  synth.rescanLibrary(res->rewritten);
                  a.mutatedLibrary = true;
                }
                getCachedMaterialList(mf, true);
                markFilesMutated(folder, true);
                a.mutatedState = true;
                a.jsonBody = jsonDumpSafe(json{{"ok", true},
                                               {"oldPath", oldRel},
                                               {"path", res->rel},
                                               {"rewritten", res->rewritten.size()}});
              } else {
                const bool disk = og::writeFault() != og::WriteFault::None;
                a.httpStatus = (res->err == "factory material") ? 403 : (res->err == "exists" ? 409 : disk ? 500 : 400);
                a.jsonBody = disk ? saveFailedBody("rename")
                                  : jsonDumpSafe(json{{"ok", false}, {"exists", res->err == "exists"}, {"error", res->err}});
              }
              answerLater(self, std::move(a));
            },
            &saveOwner_);
        return begun ? saveLater(cmd) : savingResult();
      }

      // Images, Cards, or Tapes/*.json rename.
      if (!og::validFileStem(stem) || !og::validFileName(stem + ext)) {
        r.httpStatus = 400;
        r.jsonBody = "{\"ok\":false,\"error\":\"invalid name\"}";
        return r;
      }
      const size_t slash = chk.normalizedRel.rfind('/');
      const std::string prefix = (slash == std::string::npos) ? std::string() : chk.normalizedRel.substr(0, slash + 1);
      const std::string newRel = prefix + stem + ext;
      const bool checkMatLen = (chk.folder == "Images");
      if (checkMatLen && newRel.size() >= static_cast<size_t>(og::kWaveSourceMax)) {
        r.httpStatus = 400;
        r.jsonBody = "{\"ok\":false,\"error\":\"too long\"}";
        return r;
      }
      const og::WebPathResult dstChk = og::validateWebPath(cfg_.paths, newRel, og::WebAccess::Write, checkMatLen);
      if (!dstChk.ok) {
        r.httpStatus = dstChk.factoryProtected ? 403 : 400;
        r.jsonBody = jsonDumpSafe(json{{"ok", false}, {"factory", dstChk.factoryProtected}, {"error", dstChk.error}});
        return r;
      }
      if (newRel == chk.normalizedRel) {
        r.jsonBody = json{{"ok", true}, {"oldPath", chk.normalizedRel}, {"path", newRel}, {"rewritten", 0}}.dump();
        return r;
      }
      if (!og::materialNameClash(cfg_.paths.dataDir, newRel, chk.normalizedRel).empty()) {
        r.httpStatus = 409;
        r.jsonBody = "{\"ok\":false,\"exists\":true,\"error\":\"file already exists\"}";
        return r;
      }
      if (chk.folder == "Images" && !checkImageRenameFits(chk.normalizedRel, newRel, use)) {
        r.httpStatus = 400;
        r.jsonBody = "{\"ok\":false,\"error\":\"new path is too long for referencing patch\"}";
        return r;
      }
      struct Renamed {
        std::vector<std::string> rewritten;
      };
      auto res = std::make_shared<Renamed>();
      const std::shared_ptr<PendingCmd> self = cmd.shared_from_this();
      const bool image = chk.folder == "Images";
      const bool begun = synth.startSave(
          [res, image, from = chk.fullPath, to = dstChk.fullPath, oldRel = chk.normalizedRel, newRel, use](std::string& e) {
            std::error_code rec;
            fs::rename(from, to, rec);
            if (rec) {
              og::noteWriteFault(rec);
              e = rec.message();
              return false;
            }
            if (image) rewritePatchesForRenamedImage(oldRel, newRel, use, &res->rewritten);
            return true;
          },
          [this, self, res, image, &synth, folder = chk.folder, oldRel = chk.normalizedRel, newRel](bool ok, const std::string&) {
            CmdResult a;
            if (ok) {
              if (image) {
                synth.renameSource(oldRel, newRel);
                if (!res->rewritten.empty()) {
                  synth.rescanLibrary(res->rewritten);
                  a.mutatedLibrary = true;
                }
              }
              markFilesMutated(folder, folder == "Tapes");
              a.mutatedState = true;
              a.jsonBody = jsonDumpSafe(json{{"ok", true}, {"oldPath", oldRel}, {"path", newRel}, {"rewritten", res->rewritten.size()}});
            } else {
              a.httpStatus = 500;
              a.jsonBody = saveFailedBody("rename");
            }
            answerLater(self, std::move(a));
          },
          &saveOwner_);
      return begun ? saveLater(cmd) : savingResult();
    }

    case CmdKind::RestorePatch: {
      const og::WebPathResult srcChk = og::validateWebPath(cfg_.paths, cmd.path, og::WebAccess::Delete);
      if (!srcChk.ok || srcChk.folder != "Trash") {
        r.httpStatus = 400;
        r.jsonBody = "{\"ok\":false,\"error\":\"invalid trash patch path\"}";
        return r;
      }
      std::error_code ec;
      if (!fs::is_regular_file(srcChk.fullPath, ec)) {
        r.httpStatus = 404;
        r.jsonBody = "{\"ok\":false,\"error\":\"file not found in Trash\"}";
        return r;
      }
      auto p = std::make_unique<og::Patch>();
      og::PatchMeta meta;
      if (!og::loadPatchFileWithMeta(srcChk.fullPath, *p, meta).ok) {
        r.httpStatus = 400;
        r.jsonBody = "{\"ok\":false,\"error\":\"corrupted patch JSON cannot be restored\"}";
        return r;
      }

      const fs::path patchDir(cfg_.paths.patchesDir());
      fs::create_directories(patchDir, ec);
      const std::string baseStem = fs::path(srcChk.fullPath).stem().string();
      std::string targetName = baseStem + ".json";
      fs::path dst = patchDir / targetName;
      int n = 2;
      while (fs::exists(dst, ec) || og::isFactorySeedPath(cfg_.paths, "Patches/" + targetName) ||
             !og::materialNameClash(cfg_.paths.dataDir, "Patches/" + targetName).empty()) {
        targetName = baseStem + "_" + std::to_string(n++) + ".json";
        dst = patchDir / targetName;
      }

      og::clearWriteFault();
      fs::rename(srcChk.fullPath, dst, ec);
      if (ec) {
        og::noteWriteFault(ec);
        std::fprintf(stderr, "web: restore: %s: %s\n", dst.string().c_str(), ec.message().c_str());
        r.httpStatus = 500;
        r.jsonBody = saveFailedBody("restore");
        return r;
      }

      synth.rescanLibrary();
      markFilesMutated("Trash", false);
      r.mutatedLibrary = true;
      r.mutatedState = true;
      r.jsonBody = json{{"ok", true},
                        {"restoredFile", targetName},
                        {"name", std::string(p->name.data())}}
                       .dump();
      return r;
    }

    case CmdKind::ImportCard: {
      if (synth.edited() && !cmd.flag1) {
        r.httpStatus = 409;
        r.jsonBody = "{\"ok\":false,\"unsaved\":true,\"error\":\"unsaved edits\"}";
        return r;
      }
      std::vector<std::string> warnings;
      synth.setPatchFromCard(cmd.cardResult.patch, cmd.cardResult.meta, &warnings);
      r.mutatedState = true;
      r.jsonBody = json{{"ok", true},
                        {"imported", true},
                        {"patchName", synth.patchName()},
                        {"resources", cmd.cardResult.resources},
                        {"warnings", warnings}}
                       .dump();
      return r;
    }

    case CmdKind::MoveMaterial: {  // v0.99.8
      const og::WebPathResult chk = og::validateWebPath(cfg_.paths, cmd.path, og::WebAccess::Write);
      std::error_code ec;
      if (!chk.ok || !fs::is_regular_file(chk.fullPath, ec)) {
        r.httpStatus = chk.ok ? 404 : 400;
        r.jsonBody = json{{"ok", false}, {"error", chk.ok ? "file not found" : chk.error}}.dump();
        return r;
      }
      const og::MaterialUse use = og::scanMaterialUse(cfg_.paths.patchesDir(), cfg_.paths.dataDir);
      struct Moved {
        std::string rel, err;
        std::vector<std::string> rewritten;
      };
      auto res = std::make_shared<Moved>();
      const std::shared_ptr<PendingCmd> self = cmd.shared_from_this();
      const bool begun = synth.startSave(
          [res, dir = cfg_.paths.dataDir, rel = chk.normalizedRel, to = cmd.textVal, use](std::string& e) {
            const bool ok = og::moveMaterial(dir, rel, to, use, res->rel, &res->rewritten, &res->err);
            e = res->err;
            return ok;
          },
          [this, self, res, &synth, folder = chk.folder, oldRel = chk.normalizedRel](bool ok, const std::string&) {
            CmdResult a;
            if (ok) {
              synth.renameSource(oldRel, res->rel);
              if (!res->rewritten.empty()) {
                synth.rescanLibrary(res->rewritten);
                a.mutatedLibrary = true;
              }
              markFilesMutated(folder, true);
              a.mutatedState = true;
              a.jsonBody = jsonDumpSafe(json{{"ok", true}, {"oldPath", oldRel}, {"path", res->rel}, {"rewritten", res->rewritten.size()}});
            } else {
              const bool disk = og::writeFault() != og::WriteFault::None;
              a.httpStatus = disk ? 500 : folderErrorStatus(res->err);
              a.jsonBody = disk ? saveFailedBody("move")
                                : jsonDumpSafe(json{{"ok", false}, {"exists", res->err == "exists"}, {"error", res->err}});
            }
            answerLater(self, std::move(a));
          },
          &saveOwner_);
      return begun ? saveLater(cmd) : savingResult();
    }

    case CmdKind::MissingCommand: {  // v0.99.8
      json more = json::array();
      int fixed = 0;
      if (cmd.textVal == "relink") {
        std::vector<std::pair<std::string, std::string>> pairs;
        for (size_t i = 0; i + 1 < cmd.paths.size(); i += 2) pairs.emplace_back(cmd.paths[i], cmd.paths[i + 1]);
        fixed = synth.relinkSources(pairs);
        if (fixed == 0) {
          r.httpStatus = 409;
          r.jsonBody = "{\"ok\":false,\"error\":\"the patch does not use that file (or the new path is too long)\"}";
          return r;
        }
        // One file found: the others of its old folder in its new one.
        if (pairs.size() == 1)
          for (const auto& m : synth.sameFolderMoves(pairs[0].first, pairs[0].second)) more.push_back({m.first, m.second});
        r.mutatedState = true;
      }
      r.jsonBody = json{{"ok", true},
                        {"patchName", synth.patchName()},
                        {"edited", synth.edited()},
                        {"missing", synth.missingFiles()},
                        {"fixed", fixed},
                        {"more", more}}
                       .dump();
      return r;
    }

    default:
      r.httpStatus = 400;
      r.jsonBody = "{\"ok\":false,\"error\":\"unknown file command\"}";
      return r;
  }
}

// --- v0.99.8: folders, moving, missing material --------------------------------

og::MaterialDir WebServer::getCachedMaterialDir(og::MaterialFolder folder, const std::string& sub, bool forceRefresh) {
  const std::string key = std::string(og::materialFolderName(folder)) + "/" + sub;
  const uint64_t fVer = filesVersion_.load(std::memory_order_acquire);
  const auto now = std::chrono::steady_clock::now();
  if (!forceRefresh) {
    std::lock_guard<std::mutex> lk(listCacheMu_);
    const auto it = dirCache_.find(key);
    if (it != dirCache_.end() && it->second.filesVer == fVer &&
        std::chrono::duration_cast<std::chrono::milliseconds>(now - it->second.fetchedAt).count() < 10000) {
      return it->second.dir;
    }
  }
  og::MaterialDir fresh = og::listMaterialDir(cfg_.paths.dataDir, folder, sub);
  {
    std::lock_guard<std::mutex> lk(listCacheMu_);
    if (dirCache_.size() >= 8 && !dirCache_.count(key)) {  // the folder fetched longest ago goes
      auto oldest = dirCache_.begin();
      for (auto it = dirCache_.begin(); it != dirCache_.end(); ++it)
        if (it->second.fetchedAt < oldest->second.fetchedAt) oldest = it;
      dirCache_.erase(oldest);
    }
    MaterialDirCache& c = dirCache_[key];
    c.filesVer = fVer;
    c.fetchedAt = std::chrono::steady_clock::now();
    c.dir = fresh;
  }
  return fresh;
}


void WebServer::handleFileMove(const HttpRequest& req, HttpResponse& resp) {
  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  const std::string rel = jsonStr(j, "path");
  const std::string toDir = jsonStr(j, "toDir");
  const og::WebPathResult chk = og::validateWebPath(cfg_.paths, rel, og::WebAccess::Write);
  og::MaterialFolder mf;
  if (!chk.ok) {
    resp.status = (chk.factoryProtected || chk.readOnlyFolder) ? 403 : 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"factory", chk.factoryProtected}, {"error", chk.error}});
    return;
  }
  if (!toMaterialFolder(chk.folder, mf) || !og::isAudioExt(lowerExt(chk.normalizedRel))) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"only WAV and AIFF files of Samples, Tapes and Tables can be moved\"}";
    return;
  }
  if (!og::materialSubOk(toDir) || (!toDir.empty() && throughLink(cfg_.paths.dataDir, chk.folder + "/" + toDir))) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"invalid folder\"}";
    return;
  }
  auto cmd = std::make_shared<PendingCmd>();
  cmd->kind = CmdKind::MoveMaterial;
  cmd->path = chk.normalizedRel;
  cmd->textVal = toDir;
  const CmdResult r = dispatchToUi(cmd);
  resp.status = r.httpStatus;
  resp.body = r.jsonBody;
}

void WebServer::handleFolderMake(const HttpRequest& req, HttpResponse& resp) {
  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  og::MaterialFolder mf;
  if (!toMaterialFolder(jsonStr(j, "folder"), mf)) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"folders are made in Samples, Tapes and Tables only\"}";
    return;
  }
  const std::string top = og::materialFolderName(mf);
  const std::string dir = jsonStr(j, "dir");
  const std::string name = jsonStr(j, "name");
  if (!dir.empty() && (!og::materialSubOk(dir) || throughLink(cfg_.paths.dataDir, top + "/" + dir))) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"invalid folder\"}";
    return;
  }
  const og::SaveTurn turn;  // v0.99.29 (S1)
  if (!turn) {
    refuseSaving(resp);
    return;
  }
  std::string newSub, err;
  if (!og::makeMaterialFolder(cfg_.paths.dataDir, mf, dir, name, &newSub, &err)) {
    if (og::writeFault() != og::WriteFault::None) {
      saveFailed(resp, "mkdir", err);
      return;
    }
    resp.status = folderErrorStatus(err);
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", err}});
    return;
  }
  markFilesMutated(top, true);
  resp.status = 200;
  resp.body = jsonDumpSafe(json{{"ok", true}, {"folder", top}, {"dir", newSub}});
}

void WebServer::handleFolderRemove(const HttpRequest& req, HttpResponse& resp) {
  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  og::MaterialFolder mf;
  if (!toMaterialFolder(jsonStr(j, "folder"), mf)) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"folders are removed in Samples, Tapes and Tables only\"}";
    return;
  }
  const std::string top = og::materialFolderName(mf);
  const std::string dir = jsonStr(j, "dir");
  if (dir.empty() || !og::materialSubOk(dir) || throughLink(cfg_.paths.dataDir, top + "/" + dir)) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"invalid folder\"}";
    return;
  }
  const og::SaveTurn turn;  // v0.99.29 (S1)
  if (!turn) {
    refuseSaving(resp);
    return;
  }
  std::string err;
  if (!og::removeMaterialFolder(cfg_.paths.dataDir, mf, dir, &err)) {
    if (og::writeFault() != og::WriteFault::None) {
      saveFailed(resp, "delete", err);
      return;
    }
    resp.status = folderErrorStatus(err);
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", err}});
    return;
  }
  markFilesMutated(top, true);
  resp.status = 200;
  resp.body = jsonDumpSafe(json{{"ok", true}, {"folder", top}, {"dir", dir}});
}

void WebServer::handleGetMissing(HttpResponse& resp) {
  auto cmd = std::make_shared<PendingCmd>();
  cmd->kind = CmdKind::MissingCommand;
  cmd->textVal = "list";
  const CmdResult r = dispatchToUi(cmd);
  resp.status = r.httpStatus;
  resp.setHeader("Cache-Control", "no-store");
  resp.body = r.jsonBody;
}

void WebServer::handleMissingFind(const HttpRequest& req, HttpResponse& resp) {
  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  const std::string rel = jsonStr(j, "path");
  if (!og::cleanRelPath(rel)) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"invalid path\"}";
    return;
  }
  // Read-only, folder entries only (no file opened); at most 50 000 entries / 10 s.
  const size_t sl = rel.rfind('/');
  const std::string base = (sl == std::string::npos) ? rel : rel.substr(sl + 1);
  const og::MaterialFound f = og::findMaterialByName(cfg_.paths.dataDir, og::materialTopOf(rel), base);
  resp.status = 200;
  resp.body = jsonDumpSafe(json{{"ok", true},
                                {"path", rel},
                                {"top", og::materialTopOf(rel)},
                                {"candidates", f.rels},
                                {"partial", f.partial},
                                {"entries", f.entries},
                                {"ms", f.ms}});
}

void WebServer::handleMissingRelink(const HttpRequest& req, HttpResponse& resp) {
  json j;
  std::string jErr;
  if (!parseRequestJsonObject(req.body, j, jErr)) {
    resp.status = 400;
    resp.body = jsonDumpSafe(json{{"ok", false}, {"error", jErr}});
    return;
  }
  static constexpr size_t kMaxRelinkPairs = 64;
  if (!j.contains("pairs") || !j["pairs"].is_array() || j["pairs"].empty()) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"pairs: [[from, to], ...]\"}";
    return;
  }
  if (j["pairs"].size() > kMaxRelinkPairs) {
    resp.status = 400;
    resp.body = "{\"ok\":false,\"error\":\"too many pairs (max 64)\"}";
    return;
  }
  auto cmd = std::make_shared<PendingCmd>();
  cmd->kind = CmdKind::MissingCommand;
  cmd->textVal = "relink";
  for (const json& pr : j["pairs"]) {
    if (!pr.is_array() || pr.size() != 2 || !pr[0].is_string() || !pr[1].is_string()) {
      resp.status = 400;
      resp.body = "{\"ok\":false,\"error\":\"pairs: [[from, to], ...]\"}";
      return;
    }
    // The new place: a material file that can be read (inside its folder, a patch can hold it).
    const og::WebPathResult chk = og::validateWebPath(cfg_.paths, pr[1].get<std::string>(), og::WebAccess::Read, true);
    std::error_code ec;
    if (!chk.ok || !og::isMaterialTop(chk.folder) || !fs::is_regular_file(chk.fullPath, ec)) {
      resp.status = 400;
      resp.body = jsonDumpSafe(json{{"ok", false}, {"error", chk.ok ? "not a material file" : chk.error}, {"path", pr[1]}});
      return;
    }
    cmd->paths.push_back(pr[0].get<std::string>());
    cmd->paths.push_back(chk.normalizedRel);
  }
  const CmdResult r = dispatchToUi(cmd);
  resp.status = r.httpStatus;
  resp.body = r.jsonBody;
}

}  // namespace og::platform
