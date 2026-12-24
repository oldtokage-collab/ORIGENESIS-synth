// v0.78: Image Synth exports before any Engine exists (renderModeNote()
// builds the DSP tables itself; before v0.78 the export was silent), and
// patch cards (SPEC 11.3).
//
// The "noengine" suite runs in its own process under CTest, so nothing has
// built the tables yet when it starts (run alone: og_tests noengine).
#include <cmath>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>
#include <stb/stb_image_write.h>

#include "card_font.h"
#include "core/dsp_util.h"
#include "core/patch.h"
#include "core/prepared_patch.h"
#include "file_util.h"
#include "modes/mode_render.h"
#include "patch_card.h"
#include "patch_json.h"
#include "resource_loader.h"
#include "test.h"

using namespace og;

namespace {

// A colour picture with a few lit rows.
struct PictureLoader : ResourceLoader {
  bool loadImage(const std::string&, ImageData& out, std::string&) override {
    out.width = 64;
    out.height = 128;
    out.channels = 3;
    out.pixels.assign(64 * 128 * 3, 0.0f);
    for (int y = 40; y < 48; ++y)
      for (int x = 0; x < 64; ++x)
        for (int c = 0; c < 3; ++c) out.pixels[(static_cast<size_t>(y) * 64 + x) * 3 + c] = 0.8f;
    return true;
  }
};

double rms(const float* x, int64_t n) {
  double e = 0.0;
  for (int64_t i = 0; i < n; ++i) e += static_cast<double>(x[i]) * x[i];
  return n > 0 ? std::sqrt(e / static_cast<double>(n)) : 0.0;
}

}  // namespace

TEST(noengine, imagesynth_export_without_engine) {
  // Through preparePatch(), as an app does when it loads a patch before it
  // creates the engine.
  Patch p = makeInitPatch();
  p.samples[0].set("imagesynth:picture.png?seconds=0.5&normalize=0");
  PictureLoader loader;
  auto pp = std::make_unique<PreparedPatch>();
  preparePatch(p, *pp, &loader, 48000.0);
  CHECK(pp->warnings.empty());
  const SampleData* sd = pp->res.samples[0].data;
  REQUIRE(sd != nullptr);
  std::vector<float> lv0(static_cast<size_t>(sd->frames()));  // v0.98.8.6: 16 bit
  for (size_t i = 0; i < lv0.size(); ++i) lv0[i] = sd->at(0, static_cast<int64_t>(i));
  CHECK(rms(lv0.data(), sd->frames()) > 1e-3);
  // renderModeNote() directly.
  ImageData img;
  std::string err;
  REQUIRE(loader.loadImage("", img, err));
  ImageGrid grid;
  grid.build(img);
  PatchResources res;
  res.images[0] = &grid;
  const auto params = defaultModeParams(SynthMode::ImageSynth);
  AudioData a;
  REQUIRE(renderModeNote(SynthMode::ImageSynth, params.data(), res, 60.0, 0.5, 48000.0, a));
  CHECK(rms(a.samples[0].data(), static_cast<int64_t>(a.samples[0].size())) > 1e-3);
}

// --- patch cards (SPEC 11.3) ---------------------------------------------------

namespace {

std::vector<std::string> allPatchFiles() {
  std::vector<std::string> out;
  for (const char* dir : {"/assets/patches", "/patches/factory", "/tests/fixtures/factory_v0.98"}) {
    for (const auto& e : std::filesystem::recursive_directory_iterator(std::string(OG_SOURCE_DIR) + dir)) {
      if (e.is_regular_file() && e.path().extension() == ".json") out.push_back(e.path().string());
    }
  }
  return out;
}

// Every channel on, 16 envelopes of 64 points, a full matrix: too large for one QR code.
Patch heavyPatch() {
  Patch p = makeInitPatch();
  uint32_t r = 1;
  auto rnd = [&r] {
    r = r * 1664525u + 1013904223u;
    return static_cast<float>(r >> 8) / 16777216.0f;
  };
  for (int c = 0; c < 3; ++c) {
    p.channels[c].enabled = true;
    p.channels[c].setMode(SynthMode::FM);
    for (int i = 0; i < 60; ++i) p.channels[c].params[static_cast<size_t>(i)] *= 0.5f + rnd();
  }
  for (size_t e = 0; e < p.envelopes.size(); ++e) p.envelopes[e] = envRandomSteps(64, 0.125f, 7 + static_cast<uint32_t>(e), true);
  for (int i = 0; i < 16; ++i) {
    p.matrix[static_cast<size_t>(i)].source = ModSource::Env1;
    p.matrix[static_cast<size_t>(i)].dest = static_cast<ModDest>(1 + i);
    p.matrix[static_cast<size_t>(i)].amount = rnd() - 0.5f;
  }
  sanitize(p);
  return p;
}

ImageData smallSpectrogram() {
  ImageData img;
  img.width = 64;
  img.height = 128;
  img.channels = 3;
  img.pixels.assign(64 * 128 * 3, 0.0f);
  for (int y = 0; y < 128; y += 9)
    for (int x = 0; x < 64; ++x) img.pixels[(static_cast<size_t>(y) * 64 + x) * 3] = 0.8f;
  return img;
}

std::vector<uint8_t> jpegOf(const PatchCard& card, int quality) {
  std::vector<uint8_t> out;
  stbi_write_jpg_to_func(
      [](void* ctx, void* data, int size) {
        auto* v = static_cast<std::vector<uint8_t>*>(ctx);
        v->insert(v->end(), static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
      },
      &out, card.width, card.height, 3, card.rgb.data(), quality);
  return out;
}

const char kJapaneseName[] = "\xE3\x82\xAC\xE3\x83\xA9\xE3\x82\xB9\xE3\x81\xAE\xE3\x83\x99\xE3\x83\xAB (\xE8\xA9\xA6\xE4\xBD\x9C)";

}  // namespace

TEST(card, compact_json_round_trip) {
  // Every test and factory patch, and a very large one, come back exactly
  // from the compact JSON.
  const std::vector<std::string> files = allPatchFiles();
  REQUIRE(files.size() > 70);
  int checked = 0;
  for (const std::string& f : files) {
    Patch p;
    if (!loadPatchFile(f, p).ok) continue;
    Patch back;
    CHECK(patchFromCompactJson(patchToCompactJson(p), kCardFormat, back).ok);
    if (patchToJson(back) != patchToJson(p)) ogtest::fail(__FILE__, __LINE__, "compact round trip differs: " + f);
    ++checked;
  }
  CHECK(checked == static_cast<int>(files.size()));
  const Patch heavy = heavyPatch();
  Patch back;
  REQUIRE(patchFromCompactJson(patchToCompactJson(heavy), kCardFormat, back).ok);
  CHECK(patchToJson(back) == patchToJson(heavy));
  // The compact JSON is much smaller than the full one.
  Patch fm;
  REQUIRE(loadPatchFile(std::string(OG_SOURCE_DIR) + "/tests/fixtures/factory_v0.98/04_FM_Glass_Bells.json", fm).ok);
  CHECK(patchToCompactJson(fm).size() * 3 < patchToJson(fm, -1).size());
}

TEST(card, defaults_snapshot) {
  // Every default stored for the current card format is still the code's
  // default. If this fails, a default changed: add a new card format with a
  // new snapshot instead (SPEC 11.3). New keys (new parameters) are allowed.
  using nlohmann::json;
  const json stored = json::parse(cardDefaultsSnapshot(kCardFormat));
  const json now = json::parse(currentCardDefaults());
  std::function<void(const json&, const json&, const std::string&)> same = [&](const json& a, const json& b,
                                                                              const std::string& path) {
    if (a.is_object()) {
      for (auto it = a.begin(); it != a.end(); ++it) {
        if (!b.is_object() || !b.contains(it.key())) {
          ogtest::fail(__FILE__, __LINE__, "default removed: " + path + "." + it.key());
          continue;
        }
        same(*it, b[it.key()], path + "." + it.key());
      }
    } else if (a.is_array()) {
      if (!b.is_array() || a.size() != b.size()) {
        ogtest::fail(__FILE__, __LINE__, "default changed: " + path);
        return;
      }
      for (size_t i = 0; i < a.size(); ++i) same(a[i], b[i], path + "[" + std::to_string(i) + "]");
    } else if (a != b) {
      ogtest::fail(__FILE__, __LINE__, "default changed: " + path + " " + a.dump() + " -> " + b.dump());
    }
  };
  same(stored, now, "defaults");
  // v0.79: every default of the code is in the snapshot (a new mode or
  // parameter must be appended with og_card --update-defaults).
  std::vector<std::string> added, changed;
  appendCardDefaults(cardDefaultsSnapshot(kCardFormat), added, changed);
  for (const std::string& a : added)
    ogtest::fail(__FILE__, __LINE__, "default missing from the snapshot (run og_card --update-defaults): " + a);
  CHECK(changed.empty());
  CHECK(cardDefaultsSnapshot(kCardFormat + 1).empty());
}

TEST(card, old_cards_keep_their_defaults) {
  // A value left out of the compact JSON is read with the defaults of the
  // card's format, not with the code's current ones.
  const Patch p = makeInitPatch();  // VA, default drift
  const std::string compact = patchToCompactJson(p);
  nlohmann::json snap = nlohmann::json::parse(cardDefaultsSnapshot(kCardFormat));
  const float drift = snap["modes"]["0"]["drift"].get<float>();
  snap["modes"]["0"]["drift"] = 0.25f;  // as if the card's format had another default
  Patch older, current;
  REQUIRE(patchFromCompactJsonWith(compact, snap.dump(), older).ok);
  REQUIRE(patchFromCompactJson(compact, kCardFormat, current).ok);
  const int i = modeOps(SynthMode::VA).layout->find("drift");
  CHECK(older.channels[0].params[static_cast<size_t>(i)] == 0.25f);
  CHECK(current.channels[0].params[static_cast<size_t>(i)] == drift);
}

TEST(card, chunk_and_qr) {
  Patch p;
  REQUIRE(loadPatchFile(std::string(OG_SOURCE_DIR) + "/tests/fixtures/factory_v0.98/08_Sampler_Soft_Keys.json", p).ok);
  p.setName(kJapaneseName);  // the font cannot draw it; the data keeps it
  PatchCard card;
  CardOptions opt;
  opt.caption = "C4  3.0 s";
  REQUIRE(makePatchCard(p, smallSpectrogram(), opt, card));
  CHECK(card.width == kCardWidth && card.height == kCardHeight);
  CHECK(card.displayName == "??????" " (" "??" ")");  // split: no trigraph
  CHECK(card.qrVersion > 0 && card.qrVersion <= kCardMaxQrVersion && card.qrModuleSize >= 3);
  REQUIRE(card.resources.size() == 3);
  CHECK(card.resources[0] == "Samples/epiano_c3.wav");
  const std::string want = patchToJson(p);
  // 1. The PNG as written: the iTXt chunk.
  CardReadResult r = readPatchCardBytes(encodePatchCardPng(card, true));
  REQUIRE(r.ok);
  CHECK(r.source == CardSource::Chunk && r.format == kCardFormat);
  CHECK(patchToJson(r.patch) == want);
  CHECK(std::string(r.patch.name.data()) == kJapaneseName);
  CHECK(r.resources.size() == 3);
  // 2. Without the chunk: the QR code.
  r = readPatchCardBytes(encodePatchCardPng(card, false));
  REQUIRE(r.ok);
  CHECK(r.source == CardSource::Qr);
  CHECK(patchToJson(r.patch) == want);
  // 3. JPEG (no chunks; compression artefacts): the QR code.
  for (int q : {90, 75, 50}) {
    r = readPatchCardBytes(jpegOf(card, q));
    if (!r.ok || r.source != CardSource::Qr || patchToJson(r.patch) != want) {
      ogtest::fail(__FILE__, __LINE__, "JPEG quality " + std::to_string(q) + ": " + r.error);
    }
  }
}

TEST(card, too_large_for_qr_and_errors) {
  // Too large for one QR code: chunk only, and the card says so.
  PatchCard card;
  REQUIRE(makePatchCard(heavyPatch(), smallSpectrogram(), CardOptions{}, card));
  CHECK(card.qrVersion == 0 && card.qrPayload.empty());
  CardReadResult r = readPatchCardBytes(encodePatchCardPng(card, true));
  REQUIRE(r.ok);
  CHECK(r.source == CardSource::Chunk);
  CHECK(patchToJson(r.patch) == patchToJson(heavyPatch()));
  r = readPatchCardBytes(encodePatchCardPng(card, false));
  CHECK(!r.ok && !r.isCard);
  // A picture that is not a card.
  std::string bytes;
  REQUIRE(readTextFile(std::string(OG_SOURCE_DIR) + "/assets/images/landscape.png", bytes));
  r = readPatchCardBytes(std::vector<uint8_t>(bytes.begin(), bytes.end()));
  CHECK(!r.ok && !r.isCard);
  CHECK(r.error.find("not an ORIGENESIS patch card") != std::string::npos);
  // A newer card format is refused (chunk only, no QR code to fall back on).
  CardOptions noQr;
  noQr.qr = false;
  REQUIRE(makePatchCard(makeInitPatch(), smallSpectrogram(), noQr, card));
  nlohmann::json cj = nlohmann::json::parse(card.chunkText);
  cj["format"] = kCardFormat + 1;
  card.chunkText = cj.dump();
  r = readPatchCardBytes(encodePatchCardPng(card, true));
  CHECK(!r.ok && r.isCard);
  CHECK(r.error.find("newer") != std::string::npos);
}

TEST(card, font_fallback) {
  CHECK(fontText("Bell 01") == "Bell 01");
  CHECK(fontText("\xE3\x82\xAC\xE3\x83\xA9\xE3\x82\xB9 A") == "??? A");
  CHECK(fontText("caf\xC3\xA9") == "caf?");
  CHECK(fontText("tab\there") == "tab?here");
  std::vector<uint8_t> canvas(40 * 10 * 3, 0);
  CHECK(drawFontText(canvas.data(), 40, 10, 0, 0, "AB", 1, 255, 255, 255) == 12);
  bool lit = false;
  for (uint8_t v : canvas) lit = lit || v != 0;
  CHECK(lit);
}
