// og_thumb: spectrogram thumbnails of the patches of a data folder (v0.95,
// UI_SPEC 12.1). For every <data>/Patches/*.json whose thumbnail is missing
// or older than the patch, writes <data>/Cache/Thumbs/<name>.png.
//
//   og_thumb --data DIR [--all]
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "config.h"
#include "thumbnail.h"

int main(int argc, char** argv) {
  std::string data;
  bool all = false;
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--data") == 0 && i + 1 < argc) data = argv[++i];
    else if (std::strcmp(argv[i], "--all") == 0) all = true;
    else {
      std::fprintf(stderr, "og_thumb %s\nusage: og_thumb --data DIR [--all]\n", og::config::kVersion);
      return 2;
    }
  }
  if (data.empty()) {
    std::fprintf(stderr, "og_thumb: --data DIR is needed\n");
    return 2;
  }
  namespace fs = std::filesystem;
  std::vector<std::string> files;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(data + "/Patches", ec))
    if (e.is_regular_file(ec) && e.path().extension() == ".json") files.push_back(e.path().string());
  std::sort(files.begin(), files.end());
  int made = 0, failed = 0;
  for (const std::string& f : files) {
    if (!all && !og::thumbnailStale(data, f)) continue;
    std::string err;
    if (og::makeThumbnailFile(data, f, nullptr, &err)) {
      ++made;
    } else {
      ++failed;
      std::fprintf(stderr, "og_thumb: %s: %s\n", fs::path(f).filename().string().c_str(), err.c_str());
    }
  }
  std::printf("og_thumb: %d made, %d failed, %zu patches\n", made, failed, files.size());
  return failed ? 1 : 0;
}
