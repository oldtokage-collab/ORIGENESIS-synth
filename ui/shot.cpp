#include "shot.h"

#include <cstdio>
#include <filesystem>
#include <memory>
#include <vector>

#include "disk_writer.h"
#include "gfx/font.h"
#include "image_write.h"

namespace og::ui {

bool saveScreenshot(const Canvas& c, const std::string& base, std::string* error) {
  for (int scale : {1, 3}) {
    const std::string path = base + (scale == 1 ? "_1x.png" : "_3x.png");
    if (!writePngRgb(path, c.width() * scale, c.height() * scale, c.rgb(scale), error)) return false;
  }
  return true;
}

void saveScreenshotInBackground(const Canvas& c, const std::string& base, const std::string& program) {
  struct Shot {
    int w[2], h[2];
    std::vector<uint8_t> rgb[2];
  };
  auto s = std::make_shared<Shot>();
  for (int i : {0, 1}) {
    const int scale = i == 0 ? 1 : 3;
    s->w[i] = c.width() * scale;
    s->h[i] = c.height() * scale;
    s->rgb[i] = c.rgb(scale);
  }
  og::runOnDiskThread([s, base, program] {
    std::string e;
    const bool ok = writePngRgb(base + "_1x.png", s->w[0], s->h[0], s->rgb[0], &e) &&
                    writePngRgb(base + "_3x.png", s->w[1], s->h[1], s->rgb[1], &e);
    if (ok) std::printf("screenshot: %s_1x.png / _3x.png\n", base.c_str());
    else std::fprintf(stderr, "%s: screenshot: %s\n", program.c_str(), e.c_str());
    std::fflush(stdout);
  });
}

std::string findFontDir(const std::string& explicitDir, const std::string& programPath) {
  namespace fs = std::filesystem;
  if (!explicitDir.empty()) return explicitDir;
  std::error_code ec;
  auto has = [&](const fs::path& d) { return fs::exists(d / faceFile(Face::Mono), ec); };
  if (has("assets/fonts")) return "assets/fonts";
  if (!programPath.empty()) {
    fs::path p = fs::path(programPath).parent_path();
    // Store .deb layout: <prefix>/bin/og_zero and <prefix>/share/origenesis/fonts.
    if (!p.empty() && has(p.parent_path() / "share" / "origenesis" / "fonts"))
      return (p.parent_path() / "share" / "origenesis" / "fonts").string();
    for (int up = 0; up < 4 && !p.empty(); ++up, p = p.parent_path())
      if (has(p / "assets" / "fonts")) return (p / "assets" / "fonts").string();
  }
#ifdef OG_DEFAULT_FONT_DIR
  return OG_DEFAULT_FONT_DIR;
#else
  return "assets/fonts";
#endif
}

std::string findProjectDir(const std::string& rel, const std::string& explicitDir, const std::string& programPath) {
  namespace fs = std::filesystem;
  if (!explicitDir.empty()) return explicitDir;
  std::error_code ec;
  if (fs::is_directory(rel, ec)) return rel;
  if (!programPath.empty()) {
    fs::path p = fs::path(programPath).parent_path();
    for (int up = 0; up < 4 && !p.empty(); ++up, p = p.parent_path())
      if (fs::is_directory(p / rel, ec)) return (p / rel).string();
  }
#ifdef OG_SOURCE_ROOT
  return std::string(OG_SOURCE_ROOT) + "/" + rel;
#else
  return rel;
#endif
}

std::string findDataDir(const std::string& explicitDir) {
  if (!explicitDir.empty()) return explicitDir;
#ifdef OG_DATA_DIR
  return OG_DATA_DIR;
#else
  return "data";
#endif
}

}  // namespace og::ui
