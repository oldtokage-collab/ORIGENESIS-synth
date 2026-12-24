// File-based resource loader (app layer): WAV files for samples, tapes and
// wave tables, images (PNG / JPEG / BMP / ...) for wave tables and, from
// v0.4, Image Synth / Image Filter. Paths in patches are relative to a data
// folder (on the device: the ORIGENESIS folder, SPEC 16).
#pragma once

#include <cstdint>
#include <string>

#include "core/prepared_patch.h"

namespace og {

bool loadAudioFile(const std::string& path, AudioData& out, std::string& error);
// v0.98.3.1: pictures larger than this on a side are shrunk as they are read
// (the aspect kept): Image Synth / Image Filter use at most 1024 columns and
// 128 rows (ImageGrid); a wave table resamples each row to 2048 samples.
inline constexpr int kImageLoadMax = 1024;
// v0.99.9.3: pre-decode image header limits to block PNG/image decompression bombs
// before stb_image allocates pixel buffers (camera photos 3280x2464 pass easily).
inline constexpr int kMaxDecodeImageSide = 8192;
inline constexpr uint64_t kMaxDecodeImagePixels = 32ULL * 1024 * 1024;
inline bool isAllowedImageDimensions(int w, int h, int maxSide = kMaxDecodeImageSide,
                                     uint64_t maxPixels = kMaxDecodeImagePixels) {
  return w > 0 && h > 0 && w <= maxSide && h <= maxSide &&
         static_cast<uint64_t>(w) * static_cast<uint64_t>(h) <= maxPixels;
}
bool checkImageFileHeader(const std::string& path, int* outW = nullptr, int* outH = nullptr,
                          std::string* error = nullptr);
bool loadImageFile(const std::string& path, ImageData& out, std::string& error);

class FileResourceLoader : public ResourceLoader {
 public:
  // v0.99.8: `confined` (the app's own data folder): a source is read only
  // when it names a file inside Samples/, Tapes/, Tables/ or Images/ whose
  // real place (links followed) is inside that folder ("../", absolute
  // paths and links leading out are refused). Tools reading patches next to
  // their files (og_render's "../../samples/x.wav") leave it off.
  explicit FileResourceLoader(std::string dataDir, bool confined = false) : dir_(std::move(dataDir)), confined_(confined) {}

  // "Tables/x.wav": the first 2048 samples (shorter files are stretched to
  // one cycle). "Images/x.png?row=N": row N of an image (default: middle).
  bool loadWave(const std::string& source, std::vector<float>& cycle, std::string& error) override;
  bool loadAudio(const std::string& source, AudioData& out, std::string& error) override;
  bool loadImage(const std::string& source, ImageData& out, std::string& error) override;

  // The file of `source`; "" (with `error`) when a confined loader refuses it.
  std::string resolve(const std::string& source, std::string* error = nullptr) const;
  bool confined() const { return confined_; }

 private:
  std::string dir_;
  bool confined_ = false;
};

}  // namespace og
