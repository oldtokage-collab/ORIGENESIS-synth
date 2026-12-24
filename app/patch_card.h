// Patch cards (SPEC 11.3, v0.78): a patch as one PNG picture - the
// spectrogram of its sound, its name and modes, and the patch data twice:
//   1. an iTXt chunk "ORIGENESIS" (zlib): the card JSON with the full patch;
//   2. a QR code: "OGPC", the card format, then zlib of the compact patch
//      JSON (only values that differ from the defaults of that card format).
// Reading tries the chunk first, then the QR code.
//
// Card format rule (SPEC 11.3, CLAUDE.md): the compact JSON leaves out
// default values, so a card must be read with the defaults of its own card
// format. Changing an existing default (mode / slot parameters, envelopes,
// LFOs, FX, ...) needs a new card format, whose defaults snapshot is added to
// card_defaults.inc; the test card.defaults_snapshot catches a changed default.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/patch.h"
#include "core/resources.h"
#include "patch_json.h"
#include "patch_meta.h"

namespace og {

inline constexpr int kCardFormat = 2;  // v0.98.2: VOCODER GATE 0.3 -> 0.55
inline constexpr int kCardWidth = 1200;
inline constexpr int kCardHeight = 630;
inline constexpr int kCardMaxQrVersion = 25;  // about 1 KB at error correction M
// v0.99.20: a picture with a longer side is shrunk to it before the QR is read
// (a phone photo of 4000 px or more; keeps ZXing decode fast and under ~3.5 MB).
inline constexpr int kCardReadMaxSide = 2560;

// Compact patch JSON of the current card format.
std::string patchToCompactJson(const Patch& p);
// Compact JSON of card format `format` -> patch.
PatchIoResult patchFromCompactJson(const std::string& compact, int format, Patch& out);
// The same with an explicit defaults snapshot (JSON text; tests).
PatchIoResult patchFromCompactJsonWith(const std::string& compact, const std::string& snapshot, Patch& out);
// Defaults snapshot of a card format ("" if unknown) and of the current code.
std::string cardDefaultsSnapshot(int format);
std::string currentCardDefaults();
// Append-only update of a snapshot (JSON text) to the code's defaults (v0.79):
// adds what the code has and the snapshot lacks (new modes, parameters, ...),
// never changes a stored value. `added` / `changed` list the paths; when
// `changed` is not empty the result must not be used (a changed default
// needs a new card format).
std::string appendCardDefaults(const std::string& stored, std::vector<std::string>& added,
                               std::vector<std::string>& changed);

// Files a patch needs (samples, tapes, images, tables, wave files).
std::vector<std::string> patchResources(const Patch& p);

// v0.95.1 (SPEC 19 #82): the card's text in TrueType faces (the UI's), so
// Japanese and Chinese names show as they are. Without one the 5 x 7 dot
// font draws (ASCII, '?' for the rest). Only the picture changes: the card
// format stays.
class CardTextRenderer {
 public:
  virtual ~CardTextRenderer() = default;
  virtual int width(const std::string& utf8, int px) = 0;
  // Draws `utf8` (em `px` pixels, its top at `top`) in `gray` into an RGB8
  // picture of w x h; returns the width drawn.
  virtual int draw(uint8_t* rgb, int w, int h, int x, int top, const std::string& utf8, int px, uint8_t gray) = 0;
};

struct CardOptions {
  bool qr = true;       // false: chunk only
  std::string caption;  // what the spectrogram plays, e.g. "C4  3.0 s"
  CardTextRenderer* text = nullptr;  // v0.95.1
  const PatchMeta* meta = nullptr;   // v0.95.1: category, tags, author into the card (never the id)
};

struct PatchCard {
  int width = 0, height = 0;
  std::vector<uint8_t> rgb;          // the picture, RGB8
  std::string chunkText;             // card JSON (iTXt, before compression)
  std::vector<uint8_t> qrPayload;    // empty when there is no QR code
  int qrVersion = 0;                 // 0: no QR code
  int qrModuleSize = 0;              // pixels per module
  size_t compactBytes = 0;           // compact JSON before compression
  std::vector<std::string> resources;
  std::string displayName;           // the name as drawn (the 5 x 7 font: "?" outside ASCII)
};

// `spectrogram`: the patch's sound as a spectrogram (any size, RGB 0..1).
bool makePatchCard(const Patch& p, const ImageData& spectrogram, const CardOptions& opt, PatchCard& card,
                   std::string* error = nullptr);
// PNG bytes of the card, with or without the iTXt chunk.
std::vector<uint8_t> encodePatchCardPng(const PatchCard& card, bool withChunk = true);
bool writePatchCard(const std::string& path, const PatchCard& card, std::string* error = nullptr);

enum class CardSource { None, Chunk, Qr };
struct CardReadResult {
  bool ok = false;
  bool isCard = false;  // an ORIGENESIS chunk or QR code was found
  bool newer = false;   // a newer version's card: unknown format, mode, parameter, ... (v0.79)
  CardSource source = CardSource::None;
  int format = 0;
  Patch patch;
  std::vector<std::string> resources;
  PatchMeta meta;  // v0.95.1: category, tags, author (no id)
  std::vector<std::string> warnings;
  std::string error;
};
// PNG / JPEG / BMP file bytes: the chunk first, then the QR code.
CardReadResult readPatchCardBytes(const std::vector<uint8_t>& file);
CardReadResult readPatchCard(const std::string& path);

}  // namespace og
