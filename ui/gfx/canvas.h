// 320 x 170 frame buffer and the shapes the screens are drawn with
// (UI_SPEC 3, 16.1). Platform independent: the simulator and the device copy
// the pixels to their own display.
//
// Pixels are 0xRRGGBB (no alpha). Every shape takes a colour and an opacity
// 0..1 and blends over what is there, so the "Glow" (UI_SPEC 2.1) is the same
// shape drawn a few times, larger and fainter.
#pragma once

#include <cstdint>
#include <vector>

namespace og::ui {

using Color = uint32_t;  // 0xRRGGBB

inline constexpr int kScreenW = 320;
inline constexpr int kScreenH = 170;

struct Rect {
  int x = 0, y = 0, w = 0, h = 0;
  int right() const { return x + w; }
  int bottom() const { return y + h; }
};

class Canvas {
 public:
  explicit Canvas(int w = kScreenW, int h = kScreenH);

  int width() const { return w_; }
  int height() const { return h_; }
  const std::vector<Color>& pixels() const { return px_; }
  Color at(int x, int y) const { return px_[static_cast<size_t>(y * w_ + x)]; }

  // Drawing is limited to the clip rectangle (the whole canvas by default).
  void setClip(const Rect& r);
  void resetClip();
  const Rect& clip() const { return clip_; }

  void clear(Color c);
  // One pixel, blended with opacity `a` (0..1).
  void blend(int x, int y, Color c, float a = 1.0f);
  void fillRect(const Rect& r, Color c, float a = 1.0f);
  // Rounded rectangle: filled, or a 1-pixel outline. Radius in pixels.
  void fillRound(const Rect& r, int radius, Color c, float a = 1.0f);
  void strokeRound(const Rect& r, int radius, Color c, float a = 1.0f);
  void hline(int x0, int x1, int y, Color c, float a = 1.0f);
  void vline(int x, int y0, int y1, Color c, float a = 1.0f);
  // Anti-aliased line (Xiaolin Wu), `width` 1 or more (thicker lines are
  // drawn as parallel strokes).
  void line(float x0, float y0, float x1, float y1, Color c, float a = 1.0f, float width = 1.0f);
  // Soft light around a rounded rectangle: `spread` rings fading outwards
  // (UI_SPEC 2.1: only on what is selected or moving).
  void glow(const Rect& r, int radius, Color c, int spread = 3, float strength = 0.35f);
  // 8-bit coverage mask (glyphs, icons) at (x, y) in colour `c`.
  // Every pixel moved towards `over`'s by `a` (0..1); both of one size (v0.99.36).
  void mixOver(const Canvas& over, float a);
  void mask(int x, int y, int w, int h, const uint8_t* cov, int stride, Color c, float a = 1.0f);

  // 8-bit RGB copy (PNG output), optionally scaled up by an integer factor.
  std::vector<uint8_t> rgb(int scale = 1) const;

 private:
  bool inClip(int x, int y) const {
    return x >= clip_.x && y >= clip_.y && x < clip_.x + clip_.w && y < clip_.y + clip_.h;
  }
  int w_, h_;
  std::vector<Color> px_;
  Rect clip_;
};

// Colour helpers.
inline constexpr Color rgbColor(int r, int g, int b) {
  return static_cast<Color>(((r & 255) << 16) | ((g & 255) << 8) | (b & 255));
}
Color mix(Color a, Color b, float t);  // a..b, t = 0..1

}  // namespace og::ui
