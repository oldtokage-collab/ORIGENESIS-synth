#include "image_write.h"

#include <algorithm>
#include <cmath>

// stb_image_write is compiled in image_encode.cpp; only the declarations here.
#include <stb/stb_image_write.h>

#include "file_util.h"

namespace og {

bool writePngRgb(const std::string& path, int width, int height, const std::vector<uint8_t>& rgb,
                 std::string* error, bool cache) {
  if (width <= 0 || height <= 0 || rgb.size() < static_cast<size_t>(width) * height * 3) {
    if (error) *error = "empty image";
    return false;
  }
  std::vector<uint8_t> png;
  if (!encodePngRgb(width, height, rgb, png)) {
    if (error) *error = "cannot write " + path;
    return false;
  }
  const std::string data(reinterpret_cast<const char*>(png.data()), png.size());
  if (!cache) return writeFileAtomic(path, data, error);
  if (writeCacheFile(path, data)) return true;
  if (error) *error = "cannot write " + path;
  return false;
}

bool encodePngRgb(int width, int height, const std::vector<uint8_t>& rgb, std::vector<uint8_t>& outPng) {
  outPng.clear();
  if (width <= 0 || height <= 0 || rgb.size() < static_cast<size_t>(width) * height * 3) return false;
  outPng.reserve(static_cast<size_t>(width) * height);
  auto sink = [](void* ctx, void* data, int size) {
    if (!ctx || !data || size <= 0) return;
    auto* v = static_cast<std::vector<uint8_t>*>(ctx);
    const auto* p = static_cast<const uint8_t*>(data);
    v->insert(v->end(), p, p + size);
  };
  return stbi_write_png_to_func(sink, &outPng, width, height, 3, rgb.data(), width * 3) != 0 && !outPng.empty();
}

bool saveImageGridPng(const std::string& path, const ImageGrid& grid, std::string* error) {
  const int w = grid.cols(), h = ImageGrid::kRows;
  std::vector<uint8_t> rgb(static_cast<size_t>(w) * h * 3);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      for (int c = 0; c < 3; ++c) {
        const float v = std::clamp(grid.at(ImageGrid::Red + c, y, x), 0.0f, 1.0f);
        rgb[(static_cast<size_t>(y) * w + x) * 3 + c] = static_cast<uint8_t>(std::lround(v * 255.0f));
      }
    }
  }
  return writePngRgb(path, w, h, rgb, error);
}

bool saveImagePng(const std::string& path, const ImageData& img, std::string* error, bool cache) {
  std::vector<uint8_t> rgb(static_cast<size_t>(img.width) * img.height * 3);
  for (int y = 0; y < img.height; ++y) {
    for (int x = 0; x < img.width; ++x) {
      for (int c = 0; c < 3; ++c) {
        const float v = std::clamp(img.channel(x, y, c), 0.0f, 1.0f);
        rgb[(static_cast<size_t>(y) * img.width + x) * 3 + c] = static_cast<uint8_t>(std::lround(v * 255.0f));
      }
    }
  }
  return writePngRgb(path, img.width, img.height, rgb, error, cache);
}

}  // namespace og
