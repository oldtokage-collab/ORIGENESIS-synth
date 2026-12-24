#include "card_check.h"

#include <algorithm>
#include <cmath>

#include <stb/stb_image_write.h>

#include "patch_json.h"

namespace og {

namespace {

void appendBytes(void* ctx, void* data, int size) {
  auto* v = static_cast<std::vector<uint8_t>*>(ctx);
  v->insert(v->end(), static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
}

}  // namespace

RgbPicture cardPicture(const PatchCard& card) {
  RgbPicture p;
  p.w = card.width;
  p.h = card.height;
  p.px = card.rgb;
  return p;
}

RgbPicture shrinkDropPartial(const RgbPicture& s, int pct) {
  RgbPicture d;
  d.w = s.w * pct / 100;
  d.h = s.h * pct / 100;
  d.px.assign(static_cast<size_t>(d.w) * d.h * 3, 0);
  const double f = pct / 100.0;
  for (int y = 0; y < d.h; ++y)
    for (int x = 0; x < d.w; ++x)
      for (int k = 0; k < 3; ++k) {
        double sum = 0.0;
        int n = 0;
        for (int yy = static_cast<int>(y / f); yy < static_cast<int>((y + 1) / f) && yy < s.h; ++yy)
          for (int xx = static_cast<int>(x / f); xx < static_cast<int>((x + 1) / f) && xx < s.w; ++xx) {
            sum += s.px[(static_cast<size_t>(yy) * s.w + xx) * 3 + k];
            ++n;
          }
        d.px[(static_cast<size_t>(y) * d.w + x) * 3 + k] = static_cast<uint8_t>(n ? sum / n + 0.5 : 0);
      }
  return d;
}

RgbPicture resizeSmooth(const RgbPicture& s, double f) {
  RgbPicture d;
  d.w = std::max(1, static_cast<int>(std::lround(s.w * f)));
  d.h = std::max(1, static_cast<int>(std::lround(s.h * f)));
  d.px.assign(static_cast<size_t>(d.w) * d.h * 3, 0);
  const double fx = static_cast<double>(d.w) / s.w, fy = static_cast<double>(d.h) / s.h;
  for (int y = 0; y < d.h; ++y) {
    const double y0 = y / fy, y1 = (y + 1) / fy;
    for (int x = 0; x < d.w; ++x) {
      const double x0 = x / fx, x1 = (x + 1) / fx;
      double acc[3] = {0, 0, 0}, wsum = 0;
      for (int yy = static_cast<int>(y0); yy < s.h && yy < y1; ++yy) {
        const double wy = std::min<double>(yy + 1, y1) - std::max<double>(yy, y0);
        if (wy <= 0) continue;
        for (int xx = static_cast<int>(x0); xx < s.w && xx < x1; ++xx) {
          const double wx = std::min<double>(xx + 1, x1) - std::max<double>(xx, x0);
          if (wx <= 0) continue;
          const double w = wx * wy;
          const uint8_t* p = &s.px[(static_cast<size_t>(yy) * s.w + xx) * 3];
          for (int k = 0; k < 3; ++k) acc[k] += p[k] * w;
          wsum += w;
        }
      }
      for (int k = 0; k < 3; ++k)
        d.px[(static_cast<size_t>(y) * d.w + x) * 3 + k] = static_cast<uint8_t>(wsum > 0 ? acc[k] / wsum + 0.5 : 0);
    }
  }
  return d;
}

RgbPicture rotatePicture(const RgbPicture& s, double degrees, uint8_t background) {
  const double a = degrees * 3.14159265358979323846 / 180.0, c = std::cos(a), sn = std::sin(a);
  const int pad = static_cast<int>(std::max(s.w, s.h) * std::fabs(sn) / 2) + 8;
  RgbPicture d;
  d.w = s.w + 2 * pad;
  d.h = s.h + 2 * pad;
  d.px.assign(static_cast<size_t>(d.w) * d.h * 3, background);
  const double cx = d.w / 2.0, cy = d.h / 2.0;
  for (int y = 0; y < d.h; ++y)
    for (int x = 0; x < d.w; ++x) {
      const double u = c * (x - cx) + sn * (y - cy) + s.w / 2.0, v = -sn * (x - cx) + c * (y - cy) + s.h / 2.0;
      const int ix = static_cast<int>(std::floor(u)), iy = static_cast<int>(std::floor(v));
      if (ix < 0 || iy < 0 || ix + 1 >= s.w || iy + 1 >= s.h) continue;
      const double tx = u - ix, ty = v - iy;
      for (int k = 0; k < 3; ++k) {
        auto at = [&](int px, int py) { return static_cast<double>(s.px[(static_cast<size_t>(py) * s.w + px) * 3 + k]); };
        const double val = at(ix, iy) * (1 - tx) * (1 - ty) + at(ix + 1, iy) * tx * (1 - ty) +
                           at(ix, iy + 1) * (1 - tx) * ty + at(ix + 1, iy + 1) * tx * ty;
        d.px[(static_cast<size_t>(y) * d.w + x) * 3 + k] = static_cast<uint8_t>(val + 0.5);
      }
    }
  return d;
}

RgbPicture softenPicture(const RgbPicture& s) {
  RgbPicture d = s;
  for (int y = 1; y + 1 < s.h; ++y)
    for (int x = 1; x + 1 < s.w; ++x)
      for (int k = 0; k < 3; ++k) {
        int sum = 0;
        for (int j = -1; j <= 1; ++j)
          for (int i = -1; i <= 1; ++i) sum += s.px[(static_cast<size_t>(y + j) * s.w + x + i) * 3 + k];
        d.px[(static_cast<size_t>(y) * s.w + x) * 3 + k] = static_cast<uint8_t>((sum + 4) / 9);
      }
  return d;
}

std::vector<uint8_t> encodeJpeg(const RgbPicture& p, int quality) {
  std::vector<uint8_t> out;
  stbi_write_jpg_to_func(appendBytes, &out, p.w, p.h, 3, p.px.data(), quality);
  return out;
}

std::vector<uint8_t> encodePng(const RgbPicture& p) {
  std::vector<uint8_t> out;
  stbi_write_png_to_func(appendBytes, &out, p.w, p.h, 3, p.px.data(), p.w * 3);
  return out;
}

std::vector<CardPictureCheck> checkCardPictures(const PatchCard& card, const Patch& patch) {
  const std::string want = patchToJson(patch);
  const CardSource viaQr = card.qrVersion > 0 ? CardSource::Qr : CardSource::None;
  auto reads = [&](const std::vector<uint8_t>& bytes, CardSource expect) {
    const CardReadResult r = readPatchCardBytes(bytes);
    return r.ok && r.source == expect && patchToJson(r.patch) == want;
  };
  const RgbPicture pic = cardPicture(card);
  constexpr uint8_t kTable = 128;  // what is around a turned photo
  std::vector<CardPictureCheck> out;
  auto add = [&](const char* name, bool required, bool ok) { out.push_back({name, required, ok}); };
  // Near the card as written.
  add("as written", true, reads(encodePatchCardPng(card, true), CardSource::Chunk));
  add("without the chunk", true, reads(encodePatchCardPng(card, false), viaQr));
  for (int q : {90, 75, 50, 30}) {
    const std::string n = "JPEG " + std::to_string(q);
    out.push_back({n, true, reads(encodeJpeg(pic, q), viaQr)});
  }
  add("200 % size", true, reads(encodePng(resizeSmooth(pic, 2.0)), viaQr));
  add("400 % size", true, reads(encodePng(resizeSmooth(pic, 4.0)), viaQr));
  // Photo-like (reported, not required, until the QR is made for photos).
  add("75 % size (JPEG 75)", false, reads(encodeJpeg(shrinkDropPartial(pic, 75), 75), viaQr));
  add("50 % size (JPEG 75)", false, reads(encodeJpeg(shrinkDropPartial(pic, 50), 75), viaQr));
  add("75 % smooth", false, reads(encodePng(resizeSmooth(pic, 0.75)), viaQr));
  add("rotated 2 deg", false, reads(encodePng(rotatePicture(pic, 2.0, kTable)), viaQr));
  add("rotated 5 deg", false, reads(encodePng(rotatePicture(pic, 5.0, kTable)), viaQr));
  add("photo 75 % 3 deg JPEG 75", false,
      reads(encodeJpeg(rotatePicture(resizeSmooth(pic, 0.75), 3.0, kTable), 75), viaQr));
  add("photo soft 60 % 2 deg JPEG 70", false,
      reads(encodeJpeg(rotatePicture(resizeSmooth(softenPicture(pic), 0.6), 2.0, kTable), 70), viaQr));
  return out;
}

}  // namespace og
