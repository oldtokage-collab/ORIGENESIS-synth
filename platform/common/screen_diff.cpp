#include "screen_diff.h"

#include <algorithm>
#include <cstring>

namespace og::platform {

ScreenRect diffAndStore(const uint32_t* cur, uint32_t* prev, int w, int h) {
  ScreenRect r;
  r.x0 = w;
  r.y0 = h;
  const size_t rowBytes = static_cast<size_t>(w) * sizeof(uint32_t);
  for (int y = 0; y < h; ++y) {
    const uint32_t* c = cur + static_cast<size_t>(y) * w;
    uint32_t* p = prev + static_cast<size_t>(y) * w;
    if (std::memcmp(c, p, rowBytes) == 0) continue;
    int a = 0, b = w - 1;
    while (c[a] == p[a]) ++a;  // the row differs, so both stop
    while (c[b] == p[b]) --b;
    r.x0 = std::min(r.x0, a);
    r.x1 = std::max(r.x1, b + 1);
    r.y0 = std::min(r.y0, y);
    r.y1 = y + 1;
    std::memcpy(p, c, rowBytes);
  }
  if (r.y1 == 0) return ScreenRect{};
  return r;
}

void toRgb565(const uint32_t* src, int w, const ScreenRect& r, uint8_t* dst, int dstStride) {
  for (int y = r.y0; y < r.y1; ++y) {
    const uint32_t* s = src + static_cast<size_t>(y) * w + r.x0;
    uint8_t* d = dst + static_cast<size_t>(y) * dstStride + static_cast<size_t>(r.x0) * 2;
    for (int x = r.x0; x < r.x1; ++x, ++s, d += 2) {
      const uint16_t v = rgb565(*s);
      std::memcpy(d, &v, 2);
    }
  }
}

}  // namespace og::platform
