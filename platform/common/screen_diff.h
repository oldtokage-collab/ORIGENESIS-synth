// The part of the screen that changed, and its pixels as RGB565 (v0.98.0).
//
// The device's panel hangs on SPI: a whole 320 x 170 frame is 108,800 bytes
// (about 15 ms of transfer at 60 MHz), so only the rectangle that changed
// since the last frame is sent. Pure C++ (tested on the PC); the device's
// displays (platform/zero) do the writing.
#pragma once

#include <cstdint>

namespace og::platform {

// [x0, x1) x [y0, y1) in pixels.
struct ScreenRect {
  int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  bool empty() const { return x1 <= x0 || y1 <= y0; }
  int width() const { return empty() ? 0 : x1 - x0; }
  int height() const { return empty() ? 0 : y1 - y0; }
  int area() const { return width() * height(); }
};

// The bounding box of the pixels of `cur` that differ from `prev` (both
// w x h); the changed rows of `prev` are brought up to date. Empty when
// nothing changed.
ScreenRect diffAndStore(const uint32_t* cur, uint32_t* prev, int w, int h);

// 0xRRGGBB -> RGB565.
inline constexpr uint16_t rgb565(uint32_t c) {
  return static_cast<uint16_t>(((c >> 8) & 0xF800u) | ((c >> 5) & 0x07E0u) | ((c >> 3) & 0x001Fu));
}

// Writes the pixels of `r` (of the picture `src`, `w` pixels wide) as RGB565
// in the machine's byte order. `dst` is pixel (0, 0) of a buffer with
// `dstStride` bytes per row; only the pixels of `r` are touched.
void toRgb565(const uint32_t* src, int w, const ScreenRect& r, uint8_t* dst, int dstStride);

// A display of the device: where the frames go (platform/zero: DRM, fbdev).
class Display {
 public:
  virtual ~Display() = default;
  virtual const char* name() const = 0;
  // Sends the pixels of `r` (of the w x h picture `px`, 0xRRGGBB) to the
  // panel. False when it failed.
  virtual bool present(const uint32_t* px, const ScreenRect& r) = 0;
  // True: present() returns when the panel has the pixels. False: the kernel
  // sends them later, at its own pace.
  virtual bool synchronous() const = 0;
};

}  // namespace og::platform
