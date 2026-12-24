// The patch card's text in the UI's TrueType faces (v0.95.1, SPEC 19 #82):
// JetBrains Mono, the name in Space Grotesk Bold, Japanese and Chinese from
// the Noto faces in the language's order. UI thread only (the glyph cache).
#pragma once

#include "gfx/font.h"
#include "patch_card.h"

namespace og::ui {

class FontCardText : public og::CardTextRenderer {
 public:
  explicit FontCardText(Fonts& fonts) : fonts_(fonts) {}
  int width(const std::string& utf8, int px) override;
  int draw(uint8_t* rgb, int w, int h, int x, int top, const std::string& utf8, int px, uint8_t gray) override;

 private:
  Face face(int px) const { return px >= 30 ? Face::DisplayBold : Face::Mono; }
  Fonts& fonts_;
};

}  // namespace og::ui
