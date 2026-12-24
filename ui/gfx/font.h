// TrueType / OpenType text (UI_SPEC 2.2): JetBrains Mono for numbers, names
// and Latin text, Space Grotesk for headings and the logo, Noto Sans JP / SC /
// TC for Japanese and Chinese. Glyphs are rasterised on first use
// (stb_truetype) and cached per face and size, so only the characters
// actually shown are made. A character the chosen face does not have (kana
// in the mono face) is taken from the CJK faces in the language's order
// (v0.95, UI_SPEC 2.4: Japanese JP SC TC, Simplified Chinese SC TC JP,
// Traditional Chinese TC SC JP, the others JP SC TC). `Face::Text` is the
// first of them: the face of sentences. Only the first CJK face is read at
// start; the others when a character needs them.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "gfx/canvas.h"

namespace og::ui {

enum class Face : uint8_t { Mono, MonoBold, Display, DisplayBold, Text, Jp, Sc, Tc, kCount };

// File names inside the font folder (assets/fonts).
const char* faceFile(Face f);

class Fonts {
 public:
  struct FaceData;  // one font file (font.cpp)
  Fonts();
  ~Fonts();
  Fonts(const Fonts&) = delete;
  Fonts& operator=(const Fonts&) = delete;

  // Reads every face from `dir`. False (with `error`) if one is missing.
  // v0.95: the CJK faces are read when first needed.
  bool load(const std::string& dir, std::string* error = nullptr);
  const std::string& dir() const { return dir_; }  // v0.97.1: the font folder (SET > INFO > LICENSE)
  // v0.95: the CJK order of a language ("jp", "sc", "tc": that face first).
  void setCjkFirst(const std::string& font);
  bool loaded() const { return loaded_; }

  // Draws UTF-8 `text` with its baseline at `baseline`; returns the advance
  // (pixels). `px` = font size (em) in pixels.
  int draw(Canvas& c, Face f, int px, int x, int baseline, std::string_view text, Color col, float a = 1.0f);
  int width(Face f, int px, std::string_view text);
  // Ascent / descent (positive, pixels, rounded) of a face at a size.
  int ascent(Face f, int px);
  int descent(Face f, int px);
  // Glyphs made so far (all faces and sizes): the cache, for the bench.
  size_t cachedGlyphs() const;

 private:
  struct Glyph {
    int x0 = 0, y0 = 0, w = 0, h = 0;  // bitmap box relative to the pen / baseline
    int advance = 0;                    // 1/64 pixel
    std::vector<uint8_t> bitmap;
  };
  struct Sized {
    float scale = 0.0f;
    std::unordered_map<uint32_t, Glyph> glyphs;
  };
  const Glyph& glyph(Face f, int px, uint32_t cp, Face& used);
  Sized& sized(Face f, int px);
  FaceData* data(Face f);
  Face resolve(Face f) const;   // Text -> the first CJK face
  bool ensure(Face f);          // reads a CJK face on first use
  std::string dir_;
  std::array<Face, 3> cjk_{Face::Jp, Face::Sc, Face::Tc};
  std::array<bool, static_cast<size_t>(Face::kCount)> tried_{};

  bool loaded_ = false;
  std::array<std::unique_ptr<FaceData>, static_cast<size_t>(Face::kCount)> faces_;
};

// Next code point of UTF-8 text (malformed bytes give U+FFFD).
uint32_t nextCodepoint(std::string_view s, size_t& i);

}  // namespace og::ui
