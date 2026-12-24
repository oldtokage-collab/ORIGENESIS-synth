// og_photo (v0.91.1): a photo (JPEG / PNG / ...) -> a PNG for ORIGENESIS's
// pictures, small enough for what an image holds (SPEC 11.1: 128 rows, at
// most 1024 columns), without the shooting information.
//
//   og_photo IN OUT.png [--max-width N] [--max-height N]
//
// - The EXIF orientation is applied (cameras and phones store upright photos
//   sideways with a tag; the decoder ignores it), then the photo is shrunk
//   to fit N x N (default 1024 x 1024, the aspect kept, never enlarged) by
//   averaging the pixels it covers in linear light.
// - The PNG carries the pixels only: no EXIF, GPS, maker notes, colour
//   profile or text chunks (the writer adds none).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <stb/stb_image.h>

#include "image_write.h"

namespace {

// EXIF orientation (1..8) from the APP1 segment of a JPEG; 1 if none.
int exifOrientation(const std::vector<uint8_t>& d) {
  if (d.size() < 4 || d[0] != 0xFF || d[1] != 0xD8) return 1;
  size_t p = 2;
  while (p + 4 <= d.size()) {
    if (d[p] != 0xFF) return 1;
    const uint8_t m = d[p + 1];
    if (m == 0xFF) {  // fill byte
      ++p;
      continue;
    }
    if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) {
      p += 2;
      continue;
    }
    if (m == 0xDA || m == 0xD9) return 1;  // the image data: no EXIF before it
    const size_t len = static_cast<size_t>(d[p + 2]) << 8 | d[p + 3];
    if (len < 2 || p + 2 + len > d.size()) return 1;
    if (m == 0xE1 && len >= 16 && std::memcmp(&d[p + 4], "Exif\0\0", 6) == 0) {
      const uint8_t* t = &d[p + 10];
      const size_t tl = len - 8;
      const bool le = t[0] == 'I';
      auto u16 = [&](size_t o) -> uint32_t {
        if (o + 2 > tl) return 0;
        return le ? (t[o] | t[o + 1] << 8) : (t[o] << 8 | t[o + 1]);
      };
      auto u32 = [&](size_t o) -> uint32_t {
        if (o + 4 > tl) return 0;
        return le ? (u16(o) | u16(o + 2) << 16) : (u16(o) << 16 | u16(o + 2));
      };
      const size_t ifd = u32(4);
      const uint32_t n = u16(ifd);
      for (uint32_t k = 0; k < n; ++k) {
        const size_t e = ifd + 2 + 12 * static_cast<size_t>(k);
        if (u16(e) == 0x0112) {
          const uint32_t o = u16(e + 8);
          return o >= 1 && o <= 8 ? static_cast<int>(o) : 1;
        }
      }
      return 1;
    }
    p += 2 + len;
  }
  return 1;
}

float toLinear(int v) {
  const float c = static_cast<float>(v) / 255.0f;
  return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

uint8_t toSrgb(float l) {
  l = std::clamp(l, 0.0f, 1.0f);
  const float c = l <= 0.0031308f ? l * 12.92f : 1.055f * std::pow(l, 1.0f / 2.4f) - 0.055f;
  return static_cast<uint8_t>(std::lround(c * 255.0f));
}

void usage() { std::fprintf(stderr, "usage: og_photo IN OUT.png [--max-width N] [--max-height N]\n"); }

}  // namespace

int main(int argc, char** argv) {
  std::string in, out;
  int maxW = 1024, maxH = 1024;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if (a == "--max-width") maxW = std::max(1, std::atoi(next().c_str()));
    else if (a == "--max-height") maxH = std::max(1, std::atoi(next().c_str()));
    else if (in.empty()) in = a;
    else if (out.empty()) out = a;
    else {
      usage();
      return 2;
    }
  }
  if (in.empty() || out.empty()) {
    usage();
    return 2;
  }
  std::ifstream f(in, std::ios::binary);
  const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (bytes.empty()) {
    std::fprintf(stderr, "og_photo: cannot read %s\n", in.c_str());
    return 1;
  }
  int w = 0, h = 0, n = 0;
  unsigned char* px = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &n, 3);
  if (!px) {
    std::fprintf(stderr, "og_photo: cannot decode %s: %s\n", in.c_str(), stbi_failure_reason());
    return 1;
  }
  const int orient = exifOrientation(bytes);
  // Upright size, and the source pixel of upright pixel (x, y).
  const bool swap = orient >= 5;
  const int uw = swap ? h : w, uh = swap ? w : h;
  auto source = [&](int x, int y, int& sx, int& sy) {
    switch (orient) {
      case 2: sx = w - 1 - x; sy = y; break;
      case 3: sx = w - 1 - x; sy = h - 1 - y; break;
      case 4: sx = x; sy = h - 1 - y; break;
      case 5: sx = y; sy = x; break;
      case 6: sx = y; sy = h - 1 - x; break;
      case 7: sx = w - 1 - y; sy = h - 1 - x; break;
      case 8: sx = w - 1 - y; sy = x; break;
      default: sx = x; sy = y; break;
    }
  };
  const double scale = std::min({1.0, static_cast<double>(maxW) / uw, static_cast<double>(maxH) / uh});
  const int ow = std::max(1, static_cast<int>(std::lround(uw * scale)));
  const int oh = std::max(1, static_cast<int>(std::lround(uh * scale)));
  std::array<float, 256> lin{};
  for (int v = 0; v < 256; ++v) lin[static_cast<size_t>(v)] = toLinear(v);
  std::vector<uint8_t> rgb(static_cast<size_t>(ow) * oh * 3);
  for (int oy = 0; oy < oh; ++oy) {
    const int y0 = static_cast<int>(static_cast<long long>(oy) * uh / oh);
    const int y1 = std::max(y0 + 1, static_cast<int>(static_cast<long long>(oy + 1) * uh / oh));
    for (int ox = 0; ox < ow; ++ox) {
      const int x0 = static_cast<int>(static_cast<long long>(ox) * uw / ow);
      const int x1 = std::max(x0 + 1, static_cast<int>(static_cast<long long>(ox + 1) * uw / ow));
      double acc[3] = {0.0, 0.0, 0.0};
      for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
          int sx, sy;
          source(x, y, sx, sy);
          const unsigned char* s = px + (static_cast<size_t>(sy) * w + sx) * 3;
          for (int c = 0; c < 3; ++c) acc[c] += lin[s[c]];
        }
      const double count = static_cast<double>(y1 - y0) * (x1 - x0);
      for (int c = 0; c < 3; ++c)
        rgb[(static_cast<size_t>(oy) * ow + ox) * 3 + static_cast<size_t>(c)] = toSrgb(static_cast<float>(acc[c] / count));
    }
  }
  stbi_image_free(px);
  std::string err;
  if (!og::writePngRgb(out, ow, oh, rgb, &err)) {
    std::fprintf(stderr, "og_photo: %s\n", err.c_str());
    return 1;
  }
  std::printf("%s: %d x %d (orientation %d) -> %s: %d x %d\n", in.c_str(), w, h, orient, out.c_str(), ow, oh);
  return 0;
}
