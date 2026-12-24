// Painted images (v0.99.4, Web PAINT, SPEC 13.1): a picture painted at the
// resolution Image Synth plays (ImageGrid: `cols` columns x 128 rows, 8-bit
// RGB) and saved as a PNG that reads back to exactly the same grid.
//
// The PNG repeats each painted row `rowRepeat` times and each painted column
// `colRepeat` times, so that its width / height comes close to the picture's
// aspect (2:1 for a new picture, a photo's own when painting over it) while
// ImageGrid::build() averages back the very same values, bit for bit. A
// small column count (64, 128) is widened (colRepeat > 1): the grid then
// holds each painted column as steps, which keeps dots crisp.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/resources.h"

namespace og {

inline constexpr int kPaintRows = ImageGrid::kRows;
inline constexpr int kPaintMaxSide = 1024;  // kImageLoadMax: read without shrinking
// The column counts offered for a new picture (SPEC 19).
inline constexpr int kPaintColumnChoices[5] = {64, 128, 256, 512, 1024};
inline constexpr int kPaintDefaultColumns = 1024;
inline constexpr float kPaintNewAspect = 2.0f;  // a new picture is saved 2:1 (1024 x 512)

struct PaintLayout {
  int cols = 0;       // painted columns
  int colRepeat = 1;  // m: file columns per painted column
  int rowRepeat = 1;  // k: file rows per grid row
  int fileWidth() const { return cols * colRepeat; }
  int fileHeight() const { return kPaintRows * rowRepeat; }
  bool valid() const { return cols > 0 && colRepeat > 0 && rowRepeat > 0; }
};

// The file layout for `cols` painted columns closest to `aspect` (w / h):
// the width stays <= 1024 and the height <= 1024; ties keep fewer repeats.
PaintLayout paintLayoutFor(int cols, float aspect);

// A picture read from a file is a painted one when its height is 128 x k and
// its rows repeat that way. Then `layout` and `rgb8` (cols x 128 x 3, top row
// first) give back the painted canvas exactly. The column repeat cannot be
// told from the pixels (a plain picture repeats any way): it comes from the
// file's layout tag (`tagged`, readPaintLayoutTag) when that fits the
// picture, else it is 1 (every file column painted on its own).
bool paintCanvasFromImage(const ImageData& img, PaintLayout& layout, std::vector<uint8_t>& rgb8,
                          const PaintLayout* tagged = nullptr);
// The PNG keeps its layout in a tEXt chunk ("OGPaint": "cols m k"), written
// by encodePaintPng. False when the file has none (any other picture).
bool readPaintLayoutTag(const std::string& path, PaintLayout& layout);
bool parsePaintLayoutTag(const uint8_t* png, size_t size, PaintLayout& layout);

// An undeveloped grid as a canvas (8-bit; a photo to paint over).
void paintCanvasFromGrid(const ImageGrid& grid, std::vector<uint8_t>& rgb8);

// The canvas as the image the PNG decodes to, kept at 128 rows (the grid is
// the same): fileWidth() x 128, 3 channels, with fileWidth / fileHeight set
// to the PNG's own size (the grid's aspect). `img` keeps its buffer; the
// columns c0 .. c1 - 1 of the canvas are written (all: 0, cols).
void paintCanvasToImage(const PaintLayout& layout, const uint8_t* rgb8, ImageData& img, int c0, int c1);

// The PNG file (fileWidth() x fileHeight(), RGB).
bool encodePaintPng(const PaintLayout& layout, const uint8_t* rgb8, std::vector<uint8_t>& png);
bool writePaintPng(const std::string& path, const PaintLayout& layout, const uint8_t* rgb8, std::string* error = nullptr);

// "Images/Paint/PAINT_001.png": the next free number in <dataDir>/Images/Paint.
std::string nextPaintName(const std::string& dataDir);
inline constexpr const char* kPaintFolder = "Images/Paint";

}  // namespace og
