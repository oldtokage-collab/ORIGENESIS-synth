// PNG output (v0.76): developed images for checking by eye (og_develop).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/resources.h"

namespace og {

// 8-bit RGB PNG, `rgb` = width * height * 3 bytes, top row first.
// v0.99.29 (S1): brought to the disk before it takes its place; not so with
// `cache` (a picture that is made again when it is lost: the thumbnails).
bool writePngRgb(const std::string& path, int width, int height, const std::vector<uint8_t>& rgb,
                 std::string* error = nullptr, bool cache = false);
// Encode an 8-bit RGB PNG into memory (e.g. Web PANEL developed ImageGrid preview).
bool encodePngRgb(int width, int height, const std::vector<uint8_t>& rgb, std::vector<uint8_t>& outPng);
// The red / green / blue planes of an image grid (cols x kRows pixels).
bool saveImageGridPng(const std::string& path, const ImageGrid& grid, std::string* error = nullptr);
// A decoded / generated image (grey images are written as RGB), v0.77.
bool saveImagePng(const std::string& path, const ImageData& img, std::string* error = nullptr, bool cache = false);

}  // namespace og
