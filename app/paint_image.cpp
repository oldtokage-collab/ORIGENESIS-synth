#include "paint_image.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

#include "file_util.h"
#include "image_write.h"

namespace og {

PaintLayout paintLayoutFor(int cols, float aspect) {
  PaintLayout best;
  cols = std::clamp(cols, 1, kPaintMaxSide);
  if (!(aspect > 0.0f)) aspect = kPaintNewAspect;
  double bestErr = 1e9;
  for (int m = 1; cols * m <= kPaintMaxSide; ++m) {
    for (int k = 1; kPaintRows * k <= kPaintMaxSide; ++k) {
      const double a = static_cast<double>(cols * m) / (kPaintRows * k);
      const double err = std::fabs(std::log(a / aspect));
      if (err < bestErr - 1e-9) {
        bestErr = err;
        best.cols = cols;
        best.colRepeat = m;
        best.rowRepeat = k;
      }
    }
  }
  return best;
}

bool paintCanvasFromImage(const ImageData& img, PaintLayout& layout, std::vector<uint8_t>& rgb8,
                          const PaintLayout* tagged) {
  if (img.width <= 0 || img.height <= 0 || img.channels <= 0) return false;
  if (img.width > kPaintMaxSide || img.height % kPaintRows != 0) return false;
  const int k = img.height / kPaintRows;
  if (k < 1 || kPaintRows * k > kPaintMaxSide) return false;
  if (img.fileWidth > 0 && img.fileWidth != img.width) return false;  // shrunk when read
  auto px = [&](int x, int y, int c) { return img.channel(x, y, c); };
  // Rows repeat k times.
  for (int r = 0; r < kPaintRows; ++r)
    for (int j = 1; j < k; ++j)
      for (int x = 0; x < img.width; ++x)
        for (int c = 0; c < 3; ++c)
          if (px(x, r * k + j, c) != px(x, r * k, c)) return false;
  // The column repeat the file was saved with (its tag), when the pixels hold it.
  int m = 1;
  if (tagged && tagged->valid() && tagged->fileWidth() == img.width && tagged->rowRepeat == k) {
    const int cand = tagged->colRepeat;
    bool same = true;
    for (int y = 0; y < kPaintRows && same; ++y)
      for (int x = 0; x < img.width && same; ++x)
        if (x % cand != 0)
          for (int c = 0; c < 3; ++c)
            if (px(x, y * k, c) != px(x - x % cand, y * k, c)) {
              same = false;
              break;
            }
    if (same) m = cand;
  }
  layout.cols = img.width / m;
  layout.colRepeat = m;
  layout.rowRepeat = k;
  rgb8.assign(static_cast<size_t>(layout.cols) * kPaintRows * 3, 0);
  for (int y = 0; y < kPaintRows; ++y)
    for (int x = 0; x < layout.cols; ++x)
      for (int c = 0; c < 3; ++c) {
        const float v = px(x * m, y * k, c);
        rgb8[(static_cast<size_t>(y) * layout.cols + x) * 3 + c] =
            static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(v * 255.0f)), 0, 255));
      }
  return true;
}

void paintCanvasFromGrid(const ImageGrid& grid, std::vector<uint8_t>& rgb8) {
  const int cols = grid.cols();
  rgb8.assign(static_cast<size_t>(std::max(0, cols)) * kPaintRows * 3, 0);
  for (int y = 0; y < kPaintRows; ++y)
    for (int x = 0; x < cols; ++x)
      for (int c = 0; c < 3; ++c) {
        const float v = grid.color() ? grid.at(ImageGrid::Red + c, y, x) : grid.at(ImageGrid::Luma, y, x);
        rgb8[(static_cast<size_t>(y) * cols + x) * 3 + c] =
            static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(v * 255.0f)), 0, 255));
      }
}

void paintCanvasToImage(const PaintLayout& layout, const uint8_t* rgb8, ImageData& img, int c0, int c1) {
  const int w = layout.fileWidth();
  const size_t n = static_cast<size_t>(w) * kPaintRows * 3;
  if (img.width != w || img.height != kPaintRows || img.channels != 3 || img.pixels.size() != n) {
    img.width = w;
    img.height = kPaintRows;
    img.channels = 3;
    img.pixels.assign(n, 0.0f);
    c0 = 0;
    c1 = layout.cols;
  }
  img.fileWidth = w;
  img.fileHeight = layout.fileHeight();
  c0 = std::clamp(c0, 0, layout.cols);
  c1 = std::clamp(c1, 0, layout.cols);
  const int m = layout.colRepeat;
  for (int y = 0; y < kPaintRows; ++y)
    for (int x = c0; x < c1; ++x) {
      const uint8_t* s = rgb8 + (static_cast<size_t>(y) * layout.cols + x) * 3;
      for (int j = 0; j < m; ++j) {
        float* d = img.pixels.data() + (static_cast<size_t>(y) * w + x * m + j) * 3;
        // As the loader converts a decoded byte (app/resource_loader.cpp).
        for (int c = 0; c < 3; ++c) d[c] = s[c] / 255.0f;
      }
    }
}

namespace {

constexpr const char* kTagKey = "OGPaint";

uint32_t crc32(const uint8_t* p, size_t n, uint32_t crc = 0) {
  crc = ~crc;
  for (size_t i = 0; i < n; ++i) {
    crc ^= p[i];
    for (int b = 0; b < 8; ++b) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}

uint32_t be32(const uint8_t* p) {
  return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
         (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

void putBe32(std::vector<uint8_t>& v, uint32_t x) {
  v.push_back(static_cast<uint8_t>(x >> 24));
  v.push_back(static_cast<uint8_t>(x >> 16));
  v.push_back(static_cast<uint8_t>(x >> 8));
  v.push_back(static_cast<uint8_t>(x));
}

// Puts a tEXt chunk right after IHDR (signature 8 + IHDR 25 bytes).
void addLayoutTag(const PaintLayout& layout, std::vector<uint8_t>& png) {
  if (png.size() < 33) return;
  char text[48];
  std::snprintf(text, sizeof text, "%d %d %d", layout.cols, layout.colRepeat, layout.rowRepeat);
  std::vector<uint8_t> body;
  for (const char* c = "tEXt"; *c; ++c) body.push_back(static_cast<uint8_t>(*c));
  for (const char* c = kTagKey; *c; ++c) body.push_back(static_cast<uint8_t>(*c));
  body.push_back(0);
  for (const char* c = text; *c; ++c) body.push_back(static_cast<uint8_t>(*c));
  std::vector<uint8_t> chunk;
  putBe32(chunk, static_cast<uint32_t>(body.size() - 4));
  chunk.insert(chunk.end(), body.begin(), body.end());
  putBe32(chunk, crc32(body.data(), body.size()));
  png.insert(png.begin() + 33, chunk.begin(), chunk.end());
}

void expand(const PaintLayout& layout, const uint8_t* rgb8, std::vector<uint8_t>& out) {
  const int w = layout.fileWidth(), h = layout.fileHeight();
  out.resize(static_cast<size_t>(w) * h * 3);
  for (int y = 0; y < h; ++y) {
    const uint8_t* srow = rgb8 + static_cast<size_t>(y / layout.rowRepeat) * layout.cols * 3;
    uint8_t* drow = out.data() + static_cast<size_t>(y) * w * 3;
    for (int x = 0; x < w; ++x) {
      const uint8_t* s = srow + static_cast<size_t>(x / layout.colRepeat) * 3;
      drow[x * 3] = s[0];
      drow[x * 3 + 1] = s[1];
      drow[x * 3 + 2] = s[2];
    }
  }
}

}  // namespace

bool encodePaintPng(const PaintLayout& layout, const uint8_t* rgb8, std::vector<uint8_t>& png) {
  if (!layout.valid() || !rgb8) return false;
  std::vector<uint8_t> full;
  expand(layout, rgb8, full);
  if (!encodePngRgb(layout.fileWidth(), layout.fileHeight(), full, png)) return false;
  addLayoutTag(layout, png);
  return true;
}

bool parsePaintLayoutTag(const uint8_t* png, size_t size, PaintLayout& layout) {
  static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
  if (!png || size < 8 || std::memcmp(png, sig, 8) != 0) return false;
  size_t pos = 8;
  while (pos + 12 <= size) {
    const uint32_t len = be32(png + pos);
    if (len > size - pos - 12) return false;
    const uint8_t* type = png + pos + 4;
    const uint8_t* data = png + pos + 8;
    if (std::memcmp(type, "IDAT", 4) == 0 || std::memcmp(type, "IEND", 4) == 0) return false;
    const size_t keyLen = std::strlen(kTagKey);
    if (std::memcmp(type, "tEXt", 4) == 0 && len > keyLen + 1 && std::memcmp(data, kTagKey, keyLen) == 0 &&
        data[keyLen] == 0) {
      const std::string text(reinterpret_cast<const char*>(data + keyLen + 1), len - keyLen - 1);
      PaintLayout l;
      if (std::sscanf(text.c_str(), "%d %d %d", &l.cols, &l.colRepeat, &l.rowRepeat) == 3 && l.valid() &&
          l.fileWidth() <= kPaintMaxSide && l.fileHeight() <= kPaintMaxSide) {
        layout = l;
        return true;
      }
      return false;
    }
    pos += 12 + len;
  }
  return false;
}

bool readPaintLayoutTag(const std::string& path, PaintLayout& layout) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  // The tag sits right after IHDR: the head of the file is enough.
  std::vector<uint8_t> head(512);
  f.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
  head.resize(static_cast<size_t>(f.gcount()));
  return parsePaintLayoutTag(head.data(), head.size(), layout);
}

bool writePaintPng(const std::string& path, const PaintLayout& layout, const uint8_t* rgb8, std::string* error) {
  std::vector<uint8_t> png;
  if (!encodePaintPng(layout, rgb8, png)) {
    if (error) *error = "cannot encode the picture";
    return false;
  }
  namespace fs = std::filesystem;
  std::error_code ec;
  fs::create_directories(fs::path(path).parent_path(), ec);
  // Written beside the file, then renamed over it (never half a picture).
  // v0.99.29 (S2): a write that fails only at the close is noticed, and what
  // is there is never removed to make room.
  return writeFileAtomic(path, std::string(reinterpret_cast<const char*>(png.data()), png.size()), error);
}

std::string nextPaintName(const std::string& dataDir) {
  namespace fs = std::filesystem;
  int top = 0;
  std::error_code ec;
  const fs::path dir = fs::path(dataDir) / kPaintFolder;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string n = it->path().filename().string();
    int v = 0;
    if (n.size() > 10 && n.rfind("PAINT_", 0) == 0 && std::sscanf(n.c_str() + 6, "%d", &v) == 1) top = std::max(top, v);
  }
  char buf[64];
  std::snprintf(buf, sizeof buf, "%s/PAINT_%03d.png", kPaintFolder, top + 1);
  return buf;
}

}  // namespace og
