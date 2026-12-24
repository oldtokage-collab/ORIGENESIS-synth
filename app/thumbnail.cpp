#include "thumbnail.h"

#include <algorithm>
#include <filesystem>
#include <memory>
#include <vector>

#include "core/engine.h"
#include "core/event.h"
#include "core/spectrogram.h"
#include "image_write.h"
#include "patch_json.h"
#include "resource_loader.h"

namespace og {

namespace fs = std::filesystem;

std::string thumbnailPath(const std::string& dataDir, const std::string& patchFile) {
  return dataDir + "/Cache/Thumbs/" + fs::path(patchFile).stem().string() + ".png";
}

bool thumbnailStale(const std::string& dataDir, const std::string& patchFile) {
  std::error_code ec;
  const std::string t = thumbnailPath(dataDir, patchFile);
  if (!fs::exists(t, ec)) return true;
  return fs::last_write_time(t, ec) < fs::last_write_time(patchFile, ec);
}

bool renderSpectrogramImage(const Patch& patch, ResourceLoader* loader, double noteSeconds, double totalSeconds, int cols,
                            ImageData& out, const std::atomic<bool>* stop, std::string* error) {
  constexpr double kSr = 48000.0;
  constexpr int kBlock = 256;
  auto engine = std::make_unique<Engine>();
  engine->prepare(kSr, kBlock);
  if (!engine->setPatch(patch, loader)) {
    if (error) *error = "patch hand-over failed";
    return false;
  }
  engine->postEvent(Event::noteOn(60, 0.8f));
  const int total = static_cast<int>(totalSeconds * kSr), offAt = static_cast<int>(noteSeconds * kSr);
  std::vector<float> left(static_cast<size_t>(total)), right(static_cast<size_t>(total));
  bool off = false;
  for (int pos = 0; pos < total; pos += kBlock) {
    if (stop && stop->load(std::memory_order_relaxed)) {
      if (error) *error = "stopped";
      return false;
    }
    if (!off && pos >= offAt) {
      Event e;
      e.type = EventType::NoteOff;
      e.note = 60;
      engine->postEvent(e);
      off = true;
    }
    const int n = std::min(kBlock, total - pos);
    engine->process(left.data() + pos, right.data() + pos, n);
    // v0.98.8.6.1 (review #6): sample levels a voice asked for, as og_render does.
    if (const PreparedPatch* cur = engine->currentPatch()) buildAskedLevels(*cur);
  }
  SpectrogramSettings ss;  // as the patch card (og_card)
  ss.pitch.rows = 128;
  ss.pitch.lowHz = 50.0f;
  ss.pitch.highHz = 10000.0f;
  ss.cols = cols;
  ss.colsPerSecond = 64.0f;  // og_card
  Spectrogram sp;
  if (!analyzeSpectrogram(left.data(), right.data(), left.size(), kSr, ss, sp, error)) return false;
  out = sp.image;
  return true;
}

bool renderThumbnail(const Patch& patch, ResourceLoader* loader, ImageData& out, const std::atomic<bool>* stop,
                     std::string* error) {
  return renderSpectrogramImage(patch, loader, 2.0, kThumbSeconds, 96, out, stop, error);
}

bool makeThumbnailFile(const std::string& dataDir, const std::string& patchFile, const std::atomic<bool>* stop,
                       std::string* error) {
  Patch p;
  const PatchIoResult r = loadPatchFile(patchFile, p);
  if (!r.ok) {
    if (error) *error = r.error;
    return false;
  }
  FileResourceLoader loader(dataDir, true);  // v0.99.8: the data folder's material folders only
  ImageData img;
  if (!renderThumbnail(p, &loader, img, stop, error)) return false;
  const std::string path = thumbnailPath(dataDir, patchFile);
  std::error_code ec;
  fs::create_directories(fs::path(path).parent_path(), ec);
  return saveImagePng(path, img, error, true);
}

}  // namespace og
