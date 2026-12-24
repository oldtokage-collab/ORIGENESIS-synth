#include "resource_loader.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <memory>

#include "file_util.h"
#include "jpeg_decode.h"
#include "material_path.h"
#include "wav.h"

// stb_image is compiled in image_decode.cpp; only the declarations here.
#include <stb/stb_image.h>

namespace og {

bool loadAudioFile(const std::string& path, AudioData& out, std::string& error) {
  WavData w;
  if (!readWav(path, w, &error)) return false;
  out.channels = w.channels;
  out.sampleRate = w.sampleRate;
  out.samples = std::move(w.samples);
  if (out.channels > 2) {
    // Keep the first two channels.
    out.samples.resize(2);
    out.channels = 2;
  }
  if (out.frames() == 0) {
    error = "empty audio file";
    return false;
  }
  return true;
}

bool checkImageFileHeader(const std::string& path, int* outW, int* outH, std::string* error) {
  std::FILE* fp = openFileUtf8(path, "rb");
  if (!fp) {
    if (error) *error = "cannot open image file";
    return false;
  }
  int w = 0, h = 0, n = 0;
  const int infoOk = stbi_info_from_file(fp, &w, &h, &n);
  std::fclose(fp);
  if (!infoOk) {
    if (error) {
      *error = "invalid or unsupported image header: " +
               std::string(stbi_failure_reason() ? stbi_failure_reason() : "?");
    }
    return false;
  }
  if (!isAllowedImageDimensions(w, h)) {
    if (error) {
      *error = "image dimensions too large (" + std::to_string(w) + "x" + std::to_string(h) + ")";
    }
    return false;
  }
  if (outW) *outW = w;
  if (outH) *outH = h;
  return true;
}

bool loadImageFile(const std::string& path, ImageData& out, std::string& error) {
  int iw = 0, ih = 0;
  if (!checkImageFileHeader(path, &iw, &ih, &error)) {
    error = "cannot decode image " + path + ": " + error;
    return false;
  }

  int w = 0, h = 0, n = 0;
  int origW = 0, origH = 0;
  int stbiOrient = 1;
  JpegDecoded jdec;
  unsigned char* stbiPx = nullptr;
  const unsigned char* px = nullptr;

  // v0.99.22: on platforms with libjpeg-turbo, decode oversized JPEGs at a
  // reduced IDCT scale (>= kImageLoadMax) and apply EXIF Orientation (1..8)
  // before exact box-average resizing.
  if (hasLibjpegScaledDecode()) {
    std::string jerr;
    if (decodeJpegScaledFromFile(path, kImageLoadMax, JpegScaleMode::AtLeast, 0, jdec, &jerr)) {
      w = jdec.width;
      h = jdec.height;
      n = jdec.channels;
      origW = jdec.origWidth;
      origH = jdec.origHeight;
      px = jdec.pixels.data();
    } else if (!jerr.empty()) {
      error = "cannot decode image " + path + ": " + jerr;
      return false;
    }
  }

  if (!px) {
    std::FILE* fp = openFileUtf8(path, "rb");
    if (!fp) {
      error = "cannot decode image " + path + ": cannot open file";
      return false;
    }
    stbiPx = stbi_load_from_file(fp, &w, &h, &n, 0);
    std::fclose(fp);
    if (!stbiPx) {
      error = "cannot decode image " + path + ": " + (stbi_failure_reason() ? stbi_failure_reason() : "?");
      return false;
    }
    origW = w;
    origH = h;
    px = stbiPx;
    stbiOrient = readJpegExifOrientationFromFile(path);
  }

  const int ch = n >= 3 ? 3 : 1;
  // v0.98.3.1: a picture larger than kImageLoadMax on a side (a camera photo,
  // 3280 x 2464 = 97 MB as floats) is shrunk here, from the decoded bytes, by
  // averaging the pixels each output pixel covers (as ImageGrid::build does),
  // the aspect kept. Smaller pictures (the factory photo, 1024 x 683) are
  // converted as before, bit for bit.
  int ow = origW, oh = origH;
  if (origW > kImageLoadMax || origH > kImageLoadMax) {
    const double s = std::max(static_cast<double>(origW) / kImageLoadMax, static_cast<double>(origH) / kImageLoadMax);
    ow = std::clamp(static_cast<int>(std::lround(origW / s)), 1, kImageLoadMax);
    oh = std::clamp(static_cast<int>(std::lround(origH / s)), 1, kImageLoadMax);
  }
  out.width = ow;
  out.height = oh;
  out.channels = ch;
  out.fileWidth = origW;
  out.fileHeight = origH;
  out.pixels.assign(static_cast<size_t>(ow) * oh * ch, 0.0f);
  if (ow == w && oh == h) {
    for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
      for (int c = 0; c < ch; ++c) out.pixels[i * ch + c] = px[i * n + c] / 255.0f;
    }
  } else {
    std::vector<int> xs(static_cast<size_t>(ow) + 1);
    for (int x = 0; x <= ow; ++x) xs[static_cast<size_t>(x)] = static_cast<int>(static_cast<int64_t>(x) * w / ow);
    std::vector<uint32_t> acc(static_cast<size_t>(ow) * ch);
    for (int oy = 0; oy < oh; ++oy) {
      const int y0 = static_cast<int>(static_cast<int64_t>(oy) * h / oh);
      const int y1 = std::max(y0 + 1, static_cast<int>(static_cast<int64_t>(oy + 1) * h / oh));
      std::fill(acc.begin(), acc.end(), 0u);
      for (int y = y0; y < y1; ++y) {
        const unsigned char* row = px + static_cast<size_t>(y) * w * n;
        for (int ox = 0; ox < ow; ++ox) {
          const int x0 = xs[static_cast<size_t>(ox)];
          const int x1 = std::max(x0 + 1, xs[static_cast<size_t>(ox) + 1]);
          for (int x = x0; x < x1; ++x)
            for (int c = 0; c < ch; ++c) acc[static_cast<size_t>(ox) * ch + c] += row[static_cast<size_t>(x) * n + c];
        }
      }
      for (int ox = 0; ox < ow; ++ox) {
        const int x0 = xs[static_cast<size_t>(ox)];
        const int x1 = std::max(x0 + 1, xs[static_cast<size_t>(ox) + 1]);
        const double count = 255.0 * (x1 - x0) * (y1 - y0);
        for (int c = 0; c < ch; ++c)
          out.pixels[(static_cast<size_t>(oy) * ow + ox) * ch + c] =
              static_cast<float>(acc[static_cast<size_t>(ox) * ch + c] / count);
      }
    }
  }
  if (stbiPx) stbi_image_free(stbiPx);
  if (stbiOrient > 1) {
    applyExifOrientationF32(out.pixels, out.width, out.height, out.channels, stbiOrient);
    if (stbiOrient >= 5) std::swap(out.fileWidth, out.fileHeight);
  }
  return true;
}

std::string FileResourceLoader::resolve(const std::string& source, std::string* error) const {
  std::string s = source;
  if (s.rfind("file:", 0) == 0) s = s.substr(5);
  // v0.99.8: the app's data folder: only inside its material folders.
  if (confined_) return confinedMaterialPath(dir_, s, error);
  return joinPath(dir_, s);
}

bool FileResourceLoader::loadAudio(const std::string& source, AudioData& out, std::string& error) {
  const std::string path = resolve(source, &error);
  return !path.empty() && loadAudioFile(path, out, error);
}

bool FileResourceLoader::loadImage(const std::string& source, ImageData& out, std::string& error) {
  const std::string path = resolve(source, &error);
  return !path.empty() && loadImageFile(path, out, error);
}

bool FileResourceLoader::loadWave(const std::string& source, std::vector<float>& cycle, std::string& error) {
  std::string path = source;
  int row = -1;
  const size_t q = path.find("?row=");
  if (q != std::string::npos) {
    row = std::atoi(path.c_str() + q + 5);
    path.resize(q);
  }
  std::string ext;
  const size_t dot = path.find_last_of('.');
  if (dot != std::string::npos) ext = path.substr(dot + 1);
  for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  if (ext == "wav" || ext == "aif" || ext == "aiff") {  // v0.99.9: a table from an AIFF too
    AudioData a;
    if (!loadAudio(path, a, error)) return false;
    std::vector<float> frames = tableFromAudio(a, TableNormalize::Row);
    if (frames.size() < static_cast<size_t>(kWaveSize)) {
      error = "no audio";
      return false;
    }
    cycle.assign(frames.begin(), frames.begin() + kWaveSize);
    return true;
  }
  ImageData img;
  if (!loadImage(path, img, error)) return false;
  if (row < 0 || row >= img.height) row = img.height / 2;
  // One row as a one-row image.
  ImageData one;
  one.width = img.width;
  one.height = 1;
  one.channels = img.channels;
  one.pixels.assign(img.pixels.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(row) * img.width * img.channels),
                    img.pixels.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(row + 1) * img.width * img.channels));
  std::vector<float> frames = tableFromImage(one, 1, true, TableNormalize::Row);
  cycle = frames;
  return cycle.size() == static_cast<size_t>(kWaveSize);
}

}  // namespace og
