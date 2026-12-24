// Scaled JPEG decoding via libjpeg-turbo and shared EXIF Orientation helpers
// (v0.99.22). On platforms built with OG_HAVE_LIBJPEG (Cardputer Zero / Linux),
// oversized smartphone JPEG photos are decoded directly at a reduced IDCT scale
// factor (scale_num / 8), cutting peak RAM and decode time by ~5-10x compared
// to full-resolution stb_image decoding. On platforms without libjpeg (Windows),
// the decode functions return false with no error so callers fall back to
// stb_image while sharing the exact same EXIF Orientation (1..8) parser and
// pixel transform.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace og {

struct JpegDecoded {
  std::vector<uint8_t> pixels;
  int width = 0;       // decoded output width (after EXIF orientation)
  int height = 0;      // decoded output height (after EXIF orientation)
  int origWidth = 0;   // original JPEG width (after EXIF orientation)
  int origHeight = 0;  // original JPEG height (after EXIF orientation)
  int channels = 0;    // 1 (grayscale) or 3 (RGB)
};

inline bool isJpegMagic(const uint8_t* data, size_t len) {
  return data && len >= 2 && data[0] == 0xFF && data[1] == 0xD8;
}

bool hasLibjpegScaledDecode();

// Parse EXIF Orientation tag (0x0112, values 1..8) from an APP1 segment payload
// (starting with "Exif\0\0"). Returns 1 when absent or malformed.
int parseExifOrientationFromApp1(const uint8_t* payload, size_t len);

// Scan a JPEG file or memory buffer for an EXIF APP1 Orientation tag (1..8).
// Returns 1 for non-JPEG, missing EXIF, or malformed headers.
int readJpegExifOrientationFromMemory(const uint8_t* data, size_t len);
int readJpegExifOrientationFromFile(const std::string& path);

// Apply EXIF Orientation (1..8) in-place to an interleaved pixel buffer
// (`w * h * channels` elements). For orientations 5..8, `w` and `h` are swapped.
void applyExifOrientationU8(std::vector<uint8_t>& pixels, int& w, int& h, int channels, int orientation);
void applyExifOrientationF32(std::vector<float>& pixels, int& w, int& h, int channels, int orientation);

// Scale target when maxSide > 0:
// - FitInside: largest scale_num/8 whose longer side is <= maxSide
//   (used for patch card QR decoding to avoid a second full-frame shrink).
// - AtLeast: smallest scale_num/8 whose longer side stays >= maxSide
//   (used for Images/ loading before exact box-average resizing to kImageLoadMax).
enum class JpegScaleMode { FitInside, AtLeast };

// Decode a JPEG from memory or a file path (applying EXIF Orientation 1..8).
// `wantChannels`: 1 = grayscale, 3 = RGB, 0 = native (1 if grayscale else 3).
// On failure: if `error` is populated (non-empty), the image is invalid or
// exceeds dimension limits; if `error` remains empty, the caller should fall
// back to stb_image (e.g., no libjpeg compiled in, non-JPEG, or CMYK JPEG).
bool decodeJpegScaledFromMemory(const uint8_t* data, size_t len, int maxSide,
                                JpegScaleMode mode, int wantChannels,
                                JpegDecoded& out, std::string* error = nullptr);

bool decodeJpegScaledFromFile(const std::string& path, int maxSide,
                              JpegScaleMode mode, int wantChannels,
                              JpegDecoded& out, std::string* error = nullptr);

}  // namespace og
