#include "jpeg_decode.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <utility>

#include "file_util.h"
#include "resource_loader.h"

#ifdef OG_HAVE_LIBJPEG
#include <csetjmp>
#include <jpeglib.h>
#endif

namespace og {

bool hasLibjpegScaledDecode() {
#ifdef OG_HAVE_LIBJPEG
  return true;
#else
  return false;
#endif
}

int parseExifOrientationFromApp1(const uint8_t* payload, size_t len) {
  if (!payload || len < 14 || std::memcmp(payload, "Exif\0\0", 6) != 0) return 1;
  const uint8_t* t = payload + 6;
  const size_t tlen = len - 6;
  bool little = false;
  if (t[0] == 'I' && t[1] == 'I') {
    little = true;
  } else if (t[0] == 'M' && t[1] == 'M') {
    little = false;
  } else {
    return 1;
  }
  auto rd16 = [&](size_t off) -> uint16_t {
    if (off + 2 > tlen) return 0;
    return little ? static_cast<uint16_t>(t[off] | (static_cast<uint16_t>(t[off + 1]) << 8))
                  : static_cast<uint16_t>((static_cast<uint16_t>(t[off]) << 8) | t[off + 1]);
  };
  auto rd32 = [&](size_t off) -> uint32_t {
    if (off + 4 > tlen) return 0;
    return little ? (static_cast<uint32_t>(t[off]) | (static_cast<uint32_t>(t[off + 1]) << 8) |
                     (static_cast<uint32_t>(t[off + 2]) << 16) | (static_cast<uint32_t>(t[off + 3]) << 24))
                  : ((static_cast<uint32_t>(t[off]) << 24) | (static_cast<uint32_t>(t[off + 1]) << 16) |
                     (static_cast<uint32_t>(t[off + 2]) << 8) | static_cast<uint32_t>(t[off + 3]));
  };
  if (rd16(2) != 42) return 1;
  const uint32_t ifd0 = rd32(4);
  if (ifd0 > tlen || tlen - ifd0 < 2) return 1;
  const uint16_t count = rd16(ifd0);
  for (uint16_t i = 0; i < count; ++i) {
    const size_t e = static_cast<size_t>(ifd0) + 2 + static_cast<size_t>(i) * 12;
    if (e + 12 > tlen) break;
    const uint16_t tag = rd16(e);
    const uint16_t type = rd16(e + 2);
    const uint32_t cnt = rd32(e + 4);
    if (tag == 0x0112 && type == 3 && cnt >= 1) {
      const uint16_t val = rd16(e + 8);
      return (val >= 1 && val <= 8) ? static_cast<int>(val) : 1;
    }
  }
  return 1;
}

int readJpegExifOrientationFromMemory(const uint8_t* data, size_t len) {
  if (!isJpegMagic(data, len)) return 1;
  size_t pos = 2;
  int segments = 0;
  while (pos + 2 <= len && segments < 64) {
    if (data[pos] != 0xFF) break;
    while (pos < len && data[pos] == 0xFF) ++pos;
    if (pos >= len) break;
    const uint8_t marker = data[pos++];
    if (marker == 0xD9 || marker == 0xDA) break;  // EOI or SOS
    if (marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) continue;
    if (pos + 2 > len) break;
    const size_t segLen = (static_cast<size_t>(data[pos]) << 8) | data[pos + 1];
    pos += 2;
    if (segLen < 2 || pos + (segLen - 2) > len) break;
    const size_t payloadLen = segLen - 2;
    ++segments;
    if (marker == 0xE1 && payloadLen >= 14 && std::memcmp(data + pos, "Exif\0\0", 6) == 0) {
      return parseExifOrientationFromApp1(data + pos, payloadLen);
    }
    pos += payloadLen;
  }
  return 1;
}

int readJpegExifOrientationFromFile(const std::string& path) {
  std::FILE* fp = openFileUtf8(path, "rb");
  if (!fp) return 1;
  uint8_t magic[2] = {};
  if (std::fread(magic, 1, 2, fp) != 2 || !isJpegMagic(magic, 2)) {
    std::fclose(fp);
    return 1;
  }
  int result = 1;
  int segments = 0;
  while (segments < 64) {
    int b = std::fgetc(fp);
    if (b != 0xFF) break;
    while (b == 0xFF) b = std::fgetc(fp);
    if (b == EOF) break;
    const uint8_t marker = static_cast<uint8_t>(b);
    if (marker == 0xD9 || marker == 0xDA) break;  // EOI or SOS
    if (marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) continue;
    uint8_t lenBuf[2] = {};
    if (std::fread(lenBuf, 1, 2, fp) != 2) break;
    const size_t segLen = (static_cast<size_t>(lenBuf[0]) << 8) | lenBuf[1];
    if (segLen < 2) break;
    const size_t payloadLen = segLen - 2;
    ++segments;
    if (marker == 0xE1 && payloadLen >= 14 && payloadLen <= 65533) {
      std::vector<uint8_t> buf(payloadLen);
      if (std::fread(buf.data(), 1, payloadLen, fp) != payloadLen) break;
      if (std::memcmp(buf.data(), "Exif\0\0", 6) == 0) {
        result = parseExifOrientationFromApp1(buf.data(), buf.size());
        break;
      }
    } else {
      if (std::fseek(fp, static_cast<long>(payloadLen), SEEK_CUR) != 0) break;
    }
  }
  std::fclose(fp);
  return result;
}

namespace {

template <typename T>
void applyExifOrientationImpl(std::vector<T>& pixels, int& w, int& h, int ch, int orient) {
  if (orient <= 1 || orient > 8 || w <= 0 || h <= 0 || ch <= 0) return;
  const size_t expected = static_cast<size_t>(w) * static_cast<size_t>(h) * static_cast<size_t>(ch);
  if (pixels.size() < expected) return;

  const int rw = w;
  const int rh = h;
  const int uw = (orient >= 5) ? rh : rw;
  const int uh = (orient >= 5) ? rw : rh;
  std::vector<T> dst(static_cast<size_t>(uw) * static_cast<size_t>(uh) * static_cast<size_t>(ch));
  const size_t csz = static_cast<size_t>(ch);

  for (int ry = 0; ry < rh; ++ry) {
    for (int rx = 0; rx < rw; ++rx) {
      int ux = rx, uy = ry;
      switch (orient) {
        case 2: ux = rw - 1 - rx; uy = ry; break;
        case 3: ux = rw - 1 - rx; uy = rh - 1 - ry; break;
        case 4: ux = rx;          uy = rh - 1 - ry; break;
        case 5: ux = ry;          uy = rx; break;
        case 6: ux = rh - 1 - ry; uy = rx; break;
        case 7: ux = rh - 1 - ry; uy = rw - 1 - rx; break;
        case 8: ux = ry;          uy = rw - 1 - rx; break;
        default: break;
      }
      const T* srcPx = pixels.data() + (static_cast<size_t>(ry) * rw + rx) * csz;
      T* dstPx = dst.data() + (static_cast<size_t>(uy) * uw + ux) * csz;
      for (size_t c = 0; c < csz; ++c) dstPx[c] = srcPx[c];
    }
  }
  pixels.swap(dst);
  w = uw;
  h = uh;
}

}  // namespace

void applyExifOrientationU8(std::vector<uint8_t>& pixels, int& w, int& h, int channels, int orientation) {
  applyExifOrientationImpl(pixels, w, h, channels, orientation);
}

void applyExifOrientationF32(std::vector<float>& pixels, int& w, int& h, int channels, int orientation) {
  applyExifOrientationImpl(pixels, w, h, channels, orientation);
}

#ifdef OG_HAVE_LIBJPEG
namespace {

struct JpegErrMgr {
  jpeg_error_mgr pub;
  jmp_buf jmp;
  char msg[JMSG_LENGTH_MAX];
};

void jpegErrorExit(j_common_ptr cinfo) {
  auto* err = reinterpret_cast<JpegErrMgr*>(cinfo->err);
  (*cinfo->err->format_message)(cinfo, err->msg);
  longjmp(err->jmp, 1);
}

void jpegOutputMessage(j_common_ptr) {
  // Suppress stderr warnings from libjpeg on malformed inputs.
}

void chooseScale(jpeg_decompress_struct& cinfo, int maxSide, JpegScaleMode mode) {
  const int origW = static_cast<int>(cinfo.image_width);
  const int origH = static_cast<int>(cinfo.image_height);
  if (maxSide <= 0 || std::max(origW, origH) <= maxSide) {
    cinfo.scale_num = 8;
    cinfo.scale_denom = 8;
    jpeg_calc_output_dimensions(&cinfo);
    return;
  }
  cinfo.scale_denom = 8;
  if (mode == JpegScaleMode::FitInside) {
    unsigned int chosen = 1;
    for (unsigned int n = 8; n >= 1; --n) {
      cinfo.scale_num = n;
      jpeg_calc_output_dimensions(&cinfo);
      if (static_cast<int>(std::max(cinfo.output_width, cinfo.output_height)) <= maxSide) {
        chosen = n;
        break;
      }
    }
    cinfo.scale_num = chosen;
    jpeg_calc_output_dimensions(&cinfo);
  } else {
    unsigned int chosen = 8;
    for (unsigned int n = 1; n <= 8; ++n) {
      cinfo.scale_num = n;
      jpeg_calc_output_dimensions(&cinfo);
      if (static_cast<int>(std::max(cinfo.output_width, cinfo.output_height)) >= maxSide) {
        chosen = n;
        break;
      }
    }
    cinfo.scale_num = chosen;
    jpeg_calc_output_dimensions(&cinfo);
  }
}

// Keep all non-trivial C++ objects in the caller so setjmp/longjmp never
// bypasses a destructor.
bool runDecompress(std::FILE* fp, const uint8_t* memData, size_t memLen,
                   int maxSide, JpegScaleMode mode, int wantChannels,
                   JpegDecoded& out, int& outOrient, char errBuf[JMSG_LENGTH_MAX],
                   bool& fallbackToStb) {
  errBuf[0] = '\0';
  fallbackToStb = false;
  outOrient = 1;

  jpeg_decompress_struct cinfo{};
  JpegErrMgr jerr{};
  jerr.msg[0] = '\0';
  cinfo.err = jpeg_std_error(&jerr.pub);
  jerr.pub.error_exit = jpegErrorExit;
  jerr.pub.output_message = jpegOutputMessage;

  if (setjmp(jerr.jmp) != 0) {
    std::snprintf(errBuf, JMSG_LENGTH_MAX, "%s", jerr.msg[0] ? jerr.msg : "JPEG decode error");
    jpeg_destroy_decompress(&cinfo);
    out.pixels.clear();
    return false;
  }

  jpeg_create_decompress(&cinfo);
  jpeg_save_markers(&cinfo, JPEG_APP0 + 1, 0xFFFF);
  if (fp) {
    jpeg_stdio_src(&cinfo, fp);
  } else {
    jpeg_mem_src(&cinfo, const_cast<unsigned char*>(memData), static_cast<unsigned long>(memLen));
  }

  if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
    std::snprintf(errBuf, JMSG_LENGTH_MAX, "invalid JPEG header");
    jpeg_destroy_decompress(&cinfo);
    return false;
  }

  for (jpeg_saved_marker_ptr m = cinfo.marker_list; m != nullptr; m = m->next) {
    if (m->marker == JPEG_APP0 + 1 && m->data_length >= 14 &&
        std::memcmp(m->data, "Exif\0\0", 6) == 0) {
      outOrient = parseExifOrientationFromApp1(m->data, m->data_length);
      break;
    }
  }

  const int origW = static_cast<int>(cinfo.image_width);
  const int origH = static_cast<int>(cinfo.image_height);
  if (!isAllowedImageDimensions(origW, origH)) {
    std::snprintf(errBuf, JMSG_LENGTH_MAX, "image dimensions too large (%dx%d)", origW, origH);
    jpeg_destroy_decompress(&cinfo);
    return false;
  }

  // libjpeg does not convert CMYK/YCCK to RGB; let stb_image handle those rare files.
  if (cinfo.jpeg_color_space == JCS_CMYK || cinfo.jpeg_color_space == JCS_YCCK) {
    fallbackToStb = true;
    jpeg_destroy_decompress(&cinfo);
    return false;
  }

  if (wantChannels == 1) {
    cinfo.out_color_space = JCS_GRAYSCALE;
  } else if (wantChannels == 3) {
    cinfo.out_color_space = JCS_RGB;
  } else {
    cinfo.out_color_space = (cinfo.jpeg_color_space == JCS_GRAYSCALE) ? JCS_GRAYSCALE : JCS_RGB;
  }
  cinfo.dct_method = JDCT_ISLOW;
  chooseScale(cinfo, maxSide, mode);

  jpeg_start_decompress(&cinfo);

  const int outW = static_cast<int>(cinfo.output_width);
  const int outH = static_cast<int>(cinfo.output_height);
  const int outCh = static_cast<int>(cinfo.output_components);
  if (outW <= 0 || outH <= 0 || (outCh != 1 && outCh != 3)) {
    std::snprintf(errBuf, JMSG_LENGTH_MAX, "unsupported JPEG output format");
    jpeg_destroy_decompress(&cinfo);
    return false;
  }

  out.origWidth = origW;
  out.origHeight = origH;
  out.width = outW;
  out.height = outH;
  out.channels = outCh;
  const size_t stride = static_cast<size_t>(outW) * static_cast<size_t>(outCh);
  out.pixels.resize(stride * static_cast<size_t>(outH));

  while (cinfo.output_scanline < cinfo.output_height) {
    JSAMPROW row = out.pixels.data() + static_cast<size_t>(cinfo.output_scanline) * stride;
    jpeg_read_scanlines(&cinfo, &row, 1);
  }

  jpeg_finish_decompress(&cinfo);
  jpeg_destroy_decompress(&cinfo);
  return true;
}

}  // namespace
#endif  // OG_HAVE_LIBJPEG

bool decodeJpegScaledFromMemory(const uint8_t* data, size_t len, int maxSide,
                                JpegScaleMode mode, int wantChannels,
                                JpegDecoded& out, std::string* error) {
  if (error) error->clear();
  out = JpegDecoded{};
#ifdef OG_HAVE_LIBJPEG
  if (!isJpegMagic(data, len)) return false;
  char errBuf[JMSG_LENGTH_MAX] = {};
  bool fallback = false;
  int orient = 1;
  if (runDecompress(nullptr, data, len, maxSide, mode, wantChannels, out, orient, errBuf, fallback)) {
    if (orient > 1) {
      applyExifOrientationU8(out.pixels, out.width, out.height, out.channels, orient);
      if (orient >= 5) std::swap(out.origWidth, out.origHeight);
    }
    return true;
  }
  if (!fallback && error && errBuf[0]) *error = errBuf;
  return false;
#else
  (void)data;
  (void)len;
  (void)maxSide;
  (void)mode;
  (void)wantChannels;
  return false;
#endif
}

bool decodeJpegScaledFromFile(const std::string& path, int maxSide,
                              JpegScaleMode mode, int wantChannels,
                              JpegDecoded& out, std::string* error) {
  if (error) error->clear();
  out = JpegDecoded{};
#ifdef OG_HAVE_LIBJPEG
  std::FILE* fp = openFileUtf8(path, "rb");
  if (!fp) {
    if (error) *error = "cannot open " + path;
    return false;
  }
  uint8_t magic[2] = {};
  const bool isJpg = (std::fread(magic, 1, 2, fp) == 2 && isJpegMagic(magic, 2));
  if (!isJpg) {
    std::fclose(fp);
    return false;
  }
  if (std::fseek(fp, 0, SEEK_SET) != 0) {
    std::fclose(fp);
    return false;
  }
  char errBuf[JMSG_LENGTH_MAX] = {};
  bool fallback = false;
  int orient = 1;
  const bool ok = runDecompress(fp, nullptr, 0, maxSide, mode, wantChannels, out, orient, errBuf, fallback);
  std::fclose(fp);
  if (ok) {
    if (orient > 1) {
      applyExifOrientationU8(out.pixels, out.width, out.height, out.channels, orient);
      if (orient >= 5) std::swap(out.origWidth, out.origHeight);
    }
    return true;
  }
  if (!fallback && error && errBuf[0]) *error = errBuf;
  return false;
#else
  (void)path;
  (void)maxSide;
  (void)mode;
  (void)wantChannels;
  return false;
#endif
}

}  // namespace og
