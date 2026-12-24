// The start screen (v0.99.36, LOGO_SPLASH_SPEC): the logo drawn line by line in
// 1.9 s, shown for 2.5 s, gone in 0.6 s. The logo is the author's own drawing
// (docs: assets/web/index.html has the same paths); its colours are the same in
// every theme.
//
// prepare() turns the paths into small coverage tables once: for each of the
// 4 x 4 points of a pixel, how far along the line it is reached. A frame then
// only counts points. No sound, no engine: the platform draws it while the
// patches load, the Session after that (session.h).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "gfx/canvas.h"

namespace og::ui {

class Fonts;

class Splash {
 public:
  static constexpr double kDrawnSec = 1.9;  // the logo and the version stand
  static constexpr double kFadeAtSec = 4.4;  // 2.5 s later
  static constexpr double kFadeSec = 0.6;
  static constexpr Color kGround = 0x0E1117, kRed = 0xE8343A, kWhite = 0xF2F2F2;

  // The words (the fonts are the UI thread's), then the logo's tables, which
  // may be made on another thread. Before both, draw() shows the ground.
  void prepareText(Fonts& f, const std::string& version);
  void prepareLogo();
  // The whole picture `sec` after the start.
  void draw(Canvas& c, double sec) const;
  // The tables given back.
  void release();

  // How much of the splash is left when the fade began at `fadeAt` (1: all, 0: over).
  static float left(double sec, double fadeAt);

 private:
  struct Shape {
    int x0 = 0, y0 = 0, w = 0, h = 0;
    size_t at = 0, all = 0;         // into cov_, all_
    double from = 0.0, to = 0.0;    // drawn from .. to (seconds)
    Color color = 0;
    bool peak = false;              // the N: its two peaks flash
  };
  struct Path;
  void add(const Path& p, float half, float hollow, double from, double to, Color color, bool peak = false);

  std::vector<uint8_t> cov_;  // 16 per pixel: 0..254 of the line's length, 255 never
  std::vector<uint8_t> all_;  // per pixel, how many of the 16 the whole line covers
  std::vector<Shape> shapes_;
  std::vector<uint8_t> text_;  // one coverage per pixel of the bottom kTextH rows; the version, then the hint
};

}  // namespace og::ui
