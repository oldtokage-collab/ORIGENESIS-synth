// v0.99.20: patch cards read back from pictures (tools/common/card_check.h).
// The 64 factory cards are made as the device makes them (C4 for 3.0 s, the
// UI fonts) and must read back from every picture near the card as written;
// the photo-like pictures are printed as a table (not required yet).
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "card_check.h"
#include "card_text.h"
#include "core/patch.h"
#include "core/spectrogram.h"
#include "gfx/font.h"
#include "offline_render.h"
#include "patch_card.h"
#include "patch_json.h"
#include "patch_meta.h"
#include "resource_loader.h"
#include "score.h"
#include "shot.h"
#include "test.h"

using namespace og;

namespace {

namespace fs = std::filesystem;

std::vector<fs::path> factoryFiles() {
  std::vector<fs::path> out;
  for (const auto& e : fs::directory_iterator(std::string(OG_SOURCE_DIR) + "/patches/factory"))
    if (e.is_regular_file() && e.path().extension() == ".json") out.push_back(e.path());
  std::sort(out.begin(), out.end());
  return out;
}

// The card the device's SAVE CARD makes (ui/patch.cpp): C4 for 3.0 s.
bool makeDeviceCard(const Patch& p, const PatchMeta& m, ui::Fonts* fonts, PatchCard& card, std::string& err) {
  FileResourceLoader loader(OG_TEST_DATA_DIR);
  RenderOptions opt;
  opt.loader = &loader;
  Score score;
  if (!parseScore("0 note 60 100 3.000\n", score, err)) return false;
  RenderResult rr;
  if (!renderOffline(p, score, opt, rr, err)) return false;
  SpectrogramSettings ss;
  ss.pitch.rows = 128;
  ss.pitch.lowHz = 50.0f;
  ss.pitch.highHz = 10000.0f;
  ss.colsPerSecond = 64.0f;
  Spectrogram sp;
  if (!analyzeSpectrogram(rr.left.data(), rr.right.data(), rr.left.size(), opt.sampleRate, ss, sp, &err)) return false;
  CardOptions co;
  co.caption = "C4  3.0 s";
  co.meta = &m;
  std::unique_ptr<ui::FontCardText> ttf;
  if (fonts) ttf = std::make_unique<ui::FontCardText>(*fonts);
  co.text = ttf.get();
  return makePatchCard(p, sp.image, co, card, &err);
}

}  // namespace

TEST(card_photo, factory_cards_read_back_from_pictures) {
  ui::Fonts fonts;
  const bool haveFonts = fonts.load(ui::findFontDir(std::string(OG_SOURCE_DIR) + "/assets/fonts"));
  CHECK(haveFonts);
  std::map<std::string, int> passed;
  std::vector<std::string> order;
  int cards = 0;
  std::printf("  card                             QR   photo-like (ok = read)\n");
  for (const fs::path& f : factoryFiles()) {
    Patch p;
    PatchMeta m;
    REQUIRE(loadPatchFileWithMeta(f.string(), p, m).ok);
    PatchCard card;
    std::string err;
    const bool made = makeDeviceCard(p, m, haveFonts ? &fonts : nullptr, card, err);
    if (!made) std::printf("  %s: %s\n", f.filename().string().c_str(), err.c_str());
    REQUIRE(made);
    REQUIRE(card.qrVersion > 0);
    ++cards;
    std::string photo;
    for (const CardPictureCheck& c : checkCardPictures(card, p)) {
      if (passed.find(c.name) == passed.end()) {
        passed[c.name] = 0;
        order.push_back(c.name);
      }
      passed[c.name] += c.ok ? 1 : 0;
      if (c.required && !c.ok) std::printf("  %s: %s FAILED\n", f.filename().string().c_str(), c.name.c_str());
      if (c.required) CHECK(c.ok);
      if (!c.required) photo += c.ok ? " ok" : " --";
    }
    std::printf("  %-32.32s v%-3d%s\n", f.stem().string().c_str(), card.qrVersion, photo.c_str());
  }
  CHECK(cards == 64);
  std::printf("  read back (of %d cards):\n", cards);
  for (const std::string& n : order) std::printf("    %-32s %2d\n", n.c_str(), passed[n]);
}

TEST(card_photo, big_picture_is_shrunk_before_reading) {
  // A card 4 times as large (4800 x 2520, a phone photo's size), without the
  // chunk: shrunk to kCardReadMaxSide, the QR still reads.
  Patch p;
  PatchMeta m;
  REQUIRE(loadPatchFileWithMeta(std::string(OG_SOURCE_DIR) + "/patches/factory/34_Robot_Talk_Vocoder.json", p, m).ok);
  ImageData spec;
  spec.width = 64;
  spec.height = 128;
  spec.channels = 3;
  spec.pixels.assign(64 * 128 * 3, 0.0f);
  CardOptions co;
  co.meta = &m;
  PatchCard card;
  REQUIRE(makePatchCard(p, spec, co, card));
  const RgbPicture big = resizeSmooth(cardPicture(card), 4.0);
  CHECK(std::max(big.w, big.h) > kCardReadMaxSide);
  const CardReadResult r = readPatchCardBytes(encodePng(big));
  CHECK(r.ok);
  CHECK(r.source == CardSource::Qr);
  CHECK(r.ok && patchToJson(r.patch) == patchToJson(p));
}
