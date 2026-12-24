// v0.99.20: read a patch card back from pictures made from it: as written,
// without the chunk, as JPEG (what a file share or chat app does), and in
// photo-like ways (shrunk smoothly, turned a little, soft, JPEG). Shared by
// og_card --check and the card_photo tests.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/patch.h"
#include "patch_card.h"

namespace og {

struct CardPictureCheck {
  std::string name;     // e.g. "JPEG 75", "rotated 2 deg"
  bool required = true;  // near the card as written: every factory card must pass
  bool ok = false;
};

// Every check in a fixed order: the required ones first, then the
// photo-like ones. `patch` is what the card must give back.
std::vector<CardPictureCheck> checkCardPictures(const PatchCard& card, const Patch& patch);

// Picture helpers (RGB, 3 bytes a pixel), also for the tests.
struct RgbPicture {
  int w = 0, h = 0;
  std::vector<uint8_t> px;
};
RgbPicture cardPicture(const PatchCard& card);
RgbPicture shrinkDropPartial(const RgbPicture& s, int pct);  // og_card's shrink before v0.99.20
RgbPicture resizeSmooth(const RgbPicture& s, double f);      // area average, partial pixels weighted
RgbPicture rotatePicture(const RgbPicture& s, double degrees, uint8_t background);
RgbPicture softenPicture(const RgbPicture& s);  // 3 x 3 box blur
std::vector<uint8_t> encodeJpeg(const RgbPicture& p, int quality);
std::vector<uint8_t> encodePng(const RgbPicture& p);

}  // namespace og
