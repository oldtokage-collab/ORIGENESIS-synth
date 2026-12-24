// Spectrogram thumbnails of patches (v0.95, UI_SPEC 12.1, SPEC 19 #81): the
// patch plays C4 for 2 s (and its tail up to 3 s in all), analysed like the
// patch card's picture (SPEC 11.2), kept as a PNG in the data folder's
// Cache/Thumbs/<patch file name>.png. Factory patches get theirs when the
// data folder is built (og_thumb); the device makes the others only while
// nothing sounds (the UI stops a render as soon as a note starts).
#pragma once

#include <atomic>
#include <string>

#include "core/patch.h"
#include "core/prepared_patch.h"
#include "core/resources.h"

namespace og {

inline constexpr double kThumbSeconds = 3.0;

// "<dataDir>/Cache/Thumbs/<stem>.png" for a patch file.
std::string thumbnailPath(const std::string& dataDir, const std::string& patchFile);
// True when the thumbnail is missing or older than the patch file.
bool thumbnailStale(const std::string& dataDir, const std::string& patchFile);

// Renders and analyses `patch` (resources through `loader`) into `out`
// (columns x 128 rows, RGB 0..1). False when `stop` became true (checked
// every block) or the patch cannot be prepared.
bool renderThumbnail(const Patch& patch, ResourceLoader* loader, ImageData& out, const std::atomic<bool>* stop = nullptr,
                     std::string* error = nullptr);
// v0.95.1: the same with the note length, the length in all and the columns
// (0: 64 a second, as og_card); the card's picture uses C4 3 s in 4.5 s.
bool renderSpectrogramImage(const Patch& patch, ResourceLoader* loader, double noteSeconds, double totalSeconds, int cols,
                            ImageData& out, const std::atomic<bool>* stop = nullptr, std::string* error = nullptr);
// Loads the patch file, renders it and writes the PNG (folders made).
bool makeThumbnailFile(const std::string& dataDir, const std::string& patchFile, const std::atomic<bool>* stop = nullptr,
                       std::string* error = nullptr);

}  // namespace og
