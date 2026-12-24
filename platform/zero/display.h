// The device's panel (v0.98.0): ST7789V on SPI (320 x 170, RGB565), driven
// by the kernel's panel-mipi-dbi DRM driver.
//
//   DRM    our own dumb buffer on the panel's DRM device; DIRTYFB sends the
//          changed rectangle and returns when the panel has it. The first
//          choice: the program decides when and what is sent.
//   fbdev  /dev/fb0 (the kernel's fbdev emulation, what M5's own apps use):
//          the changed rows are written, the kernel sends them later at its
//          own pace (deferred I/O, about 15 - 19 updates a second measured).
//          The fallback.
#pragma once

#include <memory>
#include <string>

#include "screen_diff.h"

namespace og::zero {

// The panel's DRM device: `path`, or (empty) /dev/dri/cardputer-zero-internal,
// else the first card with a connected w x h output. Null with `error`.
std::unique_ptr<platform::Display> openDrmDisplay(const std::string& path, int w, int h, std::string* error);

// `path`: "" = /dev/fb0. Null with `error` (not w x h, not RGB565).
std::unique_ptr<platform::Display> openFbDisplay(const std::string& path, int w, int h, std::string* error);

}  // namespace og::zero
