// A 5 x 7 dot font for the patch card (v0.78): printable ASCII only.
// Characters it cannot draw (Japanese names, ...) are drawn as '?'; the
// card's data always keeps the real text (SPEC 11.3).
#pragma once

#include <cstdint>
#include <string>

namespace og {

inline constexpr int kFontW = 5;
inline constexpr int kFontH = 7;
inline constexpr int kFontAdvance = 6;  // glyph width + 1 column of space

// The text as the font draws it: one '?' per character (UTF-8 code point)
// outside printable ASCII.
std::string fontText(const std::string& utf8);

// Draws `utf8` (converted by fontText()) into an RGB8 canvas of w x h at
// (x, y), each dot `scale` x `scale` pixels. Clipped to the canvas.
// Returns the width drawn in pixels.
int drawFontText(uint8_t* rgb, int w, int h, int x, int y, const std::string& utf8, int scale, uint8_t r,
                 uint8_t g, uint8_t b);

}  // namespace og
