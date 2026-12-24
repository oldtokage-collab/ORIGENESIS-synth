#include "paths.h"

#include <filesystem>
#include <vector>

namespace og {

const char* const kFactoryFolders[kFactoryFolderCount] = {
    "Patches", "Samples", "Tapes", "Images", "Tables", "Lang"};

bool isValidFactoryDir(const std::string& dir) {
  namespace fs = std::filesystem;
  if (dir.empty()) return false;
  std::error_code ec;
  const fs::path root(dir);
  if (!fs::is_directory(root, ec)) return false;
  for (const char* sub : kFactoryFolders) {
    if (!fs::is_directory(root / sub, ec)) return false;
  }
  if (!fs::is_regular_file(root / "Lang" / "en.json", ec)) return false;
  bool hasPatch = false;
  for (fs::directory_iterator it(root / "Patches", ec), end; !ec && it != end; it.increment(ec)) {
    if (it->is_regular_file(ec) && it->path().extension() == ".json") {
      hasPatch = true;
      break;
    }
  }
  return hasPatch;
}

bool isValidWebDir(const std::string& dir) {
  namespace fs = std::filesystem;
  if (dir.empty()) return false;
  std::error_code ec;
  return fs::is_regular_file(fs::path(dir) / "index.html", ec);
}

AppPaths resolveAppPaths(const std::string& explicitDataDir,
                         const std::string& programPath,
                         const std::string& explicitFactoryDir) {
  namespace fs = std::filesystem;
  AppPaths out;
  if (!explicitDataDir.empty()) {
    out.dataDir = explicitDataDir;
  } else {
#ifdef OG_DATA_DIR
    out.dataDir = OG_DATA_DIR;
#else
    out.dataDir = "data";
#endif
  }

  fs::path exeDir;
  if (!programPath.empty()) {
    std::error_code ec;
    fs::path exe = fs::path(programPath);
    if (!exe.is_absolute()) {
      const fs::path abs = fs::absolute(exe, ec);
      if (!ec) exe = abs;
    }
    exeDir = exe.parent_path();
  }

  // Resolve webDir (read-only static assets for the Web editor, v0.99.0).
  {
    std::vector<fs::path> webCandidates;
    if (!exeDir.empty()) {
      webCandidates.push_back(exeDir / "web");
      webCandidates.push_back(exeDir.parent_path() / "share" / "origenesis" / "web");
      webCandidates.push_back(exeDir.parent_path() / "web");
      webCandidates.push_back(exeDir.parent_path().parent_path() / "web");
    }
    webCandidates.push_back(fs::path(out.dataDir) / "bin" / "web");
#ifdef OG_WEB_DIR
    webCandidates.push_back(fs::path(OG_WEB_DIR));
#endif
    for (const fs::path& cand : webCandidates) {
      const std::string s = cand.lexically_normal().string();
      if (isValidWebDir(s)) {
        out.webDir = s;
        break;
      }
    }
  }

  if (!explicitFactoryDir.empty()) {
    out.factoryDir = explicitFactoryDir;
    return out;
  }

  std::vector<fs::path> candidates;
  if (!exeDir.empty()) {
    candidates.push_back(exeDir / "factory");
    candidates.push_back(exeDir.parent_path() / "share" / "origenesis" / "factory");
    candidates.push_back(exeDir.parent_path() / "factory");
    candidates.push_back(exeDir.parent_path().parent_path() / "factory");
  }
  candidates.push_back(fs::path(out.dataDir) / "bin" / "factory");
#ifdef OG_FACTORY_DIR
  candidates.push_back(fs::path(OG_FACTORY_DIR));
#endif

  const fs::path storeFactory =
      exeDir.empty() ? fs::path() : (exeDir.parent_path() / "share" / "origenesis" / "factory").lexically_normal();
  for (const fs::path& cand : candidates) {
    const std::string s = cand.lexically_normal().string();
    if (isValidFactoryDir(s)) {
      out.factoryDir = s;
      out.packaged = !storeFactory.empty() && cand.lexically_normal() == storeFactory;
      break;
    }
  }
  return out;
}

}  // namespace og
