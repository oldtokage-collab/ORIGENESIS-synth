#include "first_run.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>

#include "reset.h"

namespace og {

const char* const kSeedFolders[kSeedFolderCount] = {"Patches", "Samples", "Tapes", "Images", "Tables"};

namespace {

namespace fs = std::filesystem;

// Line 1: the version that last checked the data folder. Then one line per
// factory file that version knew (data-relative). Missing or unreadable: a
// first start.
bool readVersionFile(const std::string& path, std::string& version, std::set<std::string>& known) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  std::string line;
  bool first = true;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (first) {
      version = line;
      first = false;
    } else if (!line.empty()) {
      known.insert(line);
    }
  }
  return !first && !version.empty();
}

bool writeVersionFile(const std::string& path, const std::string& version, const std::vector<std::string>& files,
                      std::string* error) {
  const std::string tmp = path + ".tmp";
  std::FILE* f = std::fopen(tmp.c_str(), "wb");
  if (!f) {
    if (error) *error = "cannot create " + tmp;
    return false;
  }
  bool ok = std::fprintf(f, "%s\n", version.c_str()) > 0;
  for (const std::string& rel : files) ok = ok && std::fprintf(f, "%s\n", rel.c_str()) > 0;
  if (ok) syncFileDescriptor(f);
  if (std::fclose(f) != 0) ok = false;
  std::error_code ec;
  if (!ok) {
    fs::remove(tmp, ec);
    if (error) *error = "failed writing " + path;
    return false;
  }
  fs::rename(tmp, path, ec);
  if (ec) {  // Windows: rename does not replace
    fs::remove(path, ec);
    ec.clear();
    fs::rename(tmp, path, ec);
  }
  if (ec) {
    fs::remove(tmp, ec);
    if (error) *error = "cannot place " + path + ": " + ec.message();
    return false;
  }
  return true;
}

}  // namespace

std::vector<std::string> listFactorySeedFiles(const std::string& factoryDir) {
  std::vector<std::string> out;
  if (factoryDir.empty()) return out;
  const fs::path root(factoryDir);
  for (const char* sub : kSeedFolders) {
    std::error_code ec;
    const fs::path dir = root / sub;
    if (!fs::is_directory(dir, ec)) continue;
    for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
      std::error_code fec;
      if (it->is_symlink(fec) || !it->is_regular_file(fec)) continue;
      out.push_back(fs::relative(it->path(), root, fec).generic_string());
    }
  }
  std::sort(out.begin(), out.end());
  return out;
}

FactorySeedResult seedFactoryData(const AppPaths& paths, const std::string& version, int64_t freeBytesOverride) {
  FactorySeedResult r;
  if (!isValidFactoryDir(paths.factoryDir) || paths.dataDir.empty()) return r;

  std::set<std::string> known;
  const bool hadFile = readVersionFile(paths.factoryVersionFile(), r.previousVersion, known);
  if (!hadFile) known.clear();
  // A few dozen names: listed at every start, so a factory copy that changed
  // without a new version number (a rebuilt package) is noticed too.
  const std::vector<std::string> files = listFactorySeedFiles(paths.factoryDir);
  if (hadFile && r.previousVersion == version &&
      std::all_of(files.begin(), files.end(), [&known](const std::string& f) { return known.count(f) > 0; }))
    return r;
  r.checked = true;
  r.firstRun = !hadFile;

  const fs::path dataRoot(paths.dataDir);
  const fs::path factoryRoot(paths.factoryDir);
  std::error_code ec;
  fs::create_directories(dataRoot, ec);
  if (ec) {
    r.error = "cannot create " + paths.dataDir + ": " + ec.message();
    return r;
  }

  std::vector<std::string> todo;
  uint64_t bytes = 0;
  for (const std::string& rel : files) {
    if (known.count(rel)) continue;  // an older version had it: the user's to keep or delete
    std::error_code e;
    if (fs::exists(dataRoot / rel, e) || fs::is_symlink(dataRoot / rel, e)) continue;
    todo.push_back(rel);
    bytes += fs::file_size(factoryRoot / rel, e);
  }

  if (!todo.empty()) {
    uint64_t freeBytes = 0;
    if (freeBytesOverride >= 0) {
      freeBytes = static_cast<uint64_t>(freeBytesOverride);
    } else {
      const fs::space_info si = fs::space(dataRoot, ec);
      freeBytes = ec ? 0 : static_cast<uint64_t>(si.available);
    }
    r.freeBytes = freeBytes;
    if (freeBytes < bytes + kFactorySafetyMarginBytes) {
      r.noSpace = true;
      r.neededBytes = bytes + kFactorySafetyMarginBytes;
      return r;
    }
    for (const std::string& rel : todo) {
      std::string err;
      if (!copyFileDurable(factoryRoot / rel, dataRoot / rel, &err)) {
        r.error = err;
        return r;  // .factory_version stays as it was: the next start goes on
      }
      std::error_code e;
      r.copiedBytes += fs::file_size(dataRoot / rel, e);
      r.added.push_back(rel);
      ++r.copied;
    }
  }
  // Every seed folder exists afterwards, even an empty one (the screens list them).
  for (const char* sub : kSeedFolders) fs::create_directories(dataRoot / sub, ec);
  std::string err;
  if (!writeVersionFile(paths.factoryVersionFile(), version, files, &err)) r.error = err;
  return r;
}

}  // namespace og
