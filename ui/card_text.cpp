#include "card_text.h"

#include <algorithm>

#include "gfx/canvas.h"

namespace og::ui {

int FontCardText::width(const std::string& utf8, int px) { return fonts_.width(face(px), px, utf8); }

int FontCardText::draw(uint8_t* rgb, int w, int h, int x, int top, const std::string& utf8, int px, uint8_t gray) {
  // The text white on black in a canvas of its own, then laid on the picture
  // with the white as coverage.
  const int tw = width(utf8, px) + 4, th = px * 2;
  if (tw <= 4 || x >= w || top >= h) return 0;
  Canvas c(tw, th);
  c.clear(0);
  const int base = fonts_.ascent(face(px), px);
  fonts_.draw(c, face(px), px, 0, base, utf8, 0xFFFFFF);
  for (int yy = 0; yy < th; ++yy) {
    const int py = top + yy;
    if (py < 0 || py >= h) continue;
    for (int xx = 0; xx < tw; ++xx) {
      const int pxl = x + xx;
      if (pxl < 0 || pxl >= w) continue;
      const float a = static_cast<float>((c.at(xx, yy) >> 16) & 255) / 255.0f;
      if (a <= 0.0f) continue;
      uint8_t* o = &rgb[(static_cast<size_t>(py) * static_cast<size_t>(w) + static_cast<size_t>(pxl)) * 3];
      for (int k = 0; k < 3; ++k) o[k] = static_cast<uint8_t>(static_cast<float>(o[k]) * (1.0f - a) + static_cast<float>(gray) * a);
    }
  }
  return tw - 4;
}

}  // namespace og::ui
