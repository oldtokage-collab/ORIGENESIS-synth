#include "gfx/font.h"

#include <cmath>
#include <fstream>
#include <iterator>
#include <map>

#include "stb/stb_truetype.h"

namespace og::ui {

const char* faceFile(Face f) {
  switch (f) {
    case Face::Mono: return "JetBrainsMono-Regular.ttf";
    case Face::MonoBold: return "JetBrainsMono-Bold.ttf";
    case Face::Display: return "SpaceGrotesk-Medium.ttf";
    case Face::DisplayBold: return "SpaceGrotesk-Bold.ttf";
    case Face::Jp: return "NotoSansJP-Regular.otf";
    case Face::Sc: return "NotoSansSC-Regular.otf";
    case Face::Tc: return "NotoSansTC-Regular.otf";
    case Face::Text:
    case Face::kCount: break;
  }
  return "";
}

struct Fonts::FaceData {
  std::vector<unsigned char> file;
  stbtt_fontinfo info{};
  int ascent = 0, descent = 0, lineGap = 0;  // font units
  std::map<int, Sized> sizes;
};

Fonts::Fonts() = default;
Fonts::~Fonts() = default;

uint32_t nextCodepoint(std::string_view s, size_t& i) {
  const auto b = [&](size_t k) { return static_cast<uint8_t>(s[k]); };
  const uint8_t c = b(i);
  int n = 0;
  uint32_t cp = 0;
  if (c < 0x80) {
    ++i;
    return c;
  } else if ((c & 0xE0) == 0xC0) {
    n = 1;
    cp = c & 0x1F;
  } else if ((c & 0xF0) == 0xE0) {
    n = 2;
    cp = c & 0x0F;
  } else if ((c & 0xF8) == 0xF0) {
    n = 3;
    cp = c & 0x07;
  } else {
    ++i;
    return 0xFFFD;
  }
  if (i + static_cast<size_t>(n) >= s.size()) {  // truncated sequence
    i = s.size();
    return 0xFFFD;
  }
  for (int k = 1; k <= n; ++k) {
    const uint8_t t = b(i + static_cast<size_t>(k));
    if ((t & 0xC0) != 0x80) {
      i += static_cast<size_t>(k);
      return 0xFFFD;
    }
    cp = (cp << 6) | (t & 0x3F);
  }
  i += static_cast<size_t>(n) + 1;
  return cp;
}

namespace {

std::unique_ptr<Fonts::FaceData> readFace(const std::string& path, std::string* error);

}  // namespace

bool Fonts::load(const std::string& dir, std::string* error) {
  dir_ = dir;
  tried_.fill(false);
  for (Face f : {Face::Mono, Face::MonoBold, Face::Display, Face::DisplayBold}) {
    auto fd = readFace(dir + "/" + faceFile(f), error);
    if (!fd) return false;
    faces_[static_cast<size_t>(f)] = std::move(fd);
    tried_[static_cast<size_t>(f)] = true;
  }
  if (!ensure(cjk_[0])) {
    if (error) *error = std::string("font not found: ") + dir + "/" + faceFile(cjk_[0]);
    return false;
  }
  loaded_ = true;
  return true;
}

void Fonts::setCjkFirst(const std::string& font) {
  if (font == "sc") cjk_ = {Face::Sc, Face::Tc, Face::Jp};
  else if (font == "tc") cjk_ = {Face::Tc, Face::Sc, Face::Jp};
  else cjk_ = {Face::Jp, Face::Sc, Face::Tc};
  if (!dir_.empty()) ensure(cjk_[0]);
}

bool Fonts::ensure(Face f) {
  const size_t k = static_cast<size_t>(f);
  if (faces_[k]) return true;
  if (tried_[k] || dir_.empty()) return false;
  tried_[k] = true;  // a missing file is not looked for again
  faces_[k] = readFace(dir_ + "/" + faceFile(f), nullptr);
  return faces_[k] != nullptr;
}

Face Fonts::resolve(Face f) const {
  if (f != Face::Text) return f;
  for (Face c : cjk_)
    if (faces_[static_cast<size_t>(c)]) return c;
  return Face::Mono;
}

namespace {

std::unique_ptr<Fonts::FaceData> readFace(const std::string& path, std::string* error) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    if (error) *error = "font not found: " + path;
    return nullptr;
  }
  auto fd = std::make_unique<Fonts::FaceData>();
  fd->file.assign(std::istreambuf_iterator<char>(in), {});
  const int off = stbtt_GetFontOffsetForIndex(fd->file.data(), 0);
  if (off < 0 || !stbtt_InitFont(&fd->info, fd->file.data(), off)) {
    if (error) *error = "not a usable font: " + path;
    return nullptr;
  }
  stbtt_GetFontVMetrics(&fd->info, &fd->ascent, &fd->descent, &fd->lineGap);
  return fd;
}

}  // namespace

Fonts::FaceData* Fonts::data(Face f) { return faces_[static_cast<size_t>(resolve(f))].get(); }

Fonts::Sized& Fonts::sized(Face f, int px) {
  FaceData* d = data(f);
  Sized& s = d->sizes[px];
  if (s.scale == 0.0f) s.scale = stbtt_ScaleForMappingEmToPixels(&d->info, static_cast<float>(px));
  return s;
}

const Fonts::Glyph& Fonts::glyph(Face f, int px, uint32_t cp, Face& used) {
  used = resolve(f);
  if (stbtt_FindGlyphIndex(&data(used)->info, static_cast<int>(cp)) == 0) {
    // Not in this face: the CJK faces in the language's order (read on first need).
    for (Face c : cjk_) {
      if (c == used || !ensure(c)) continue;
      if (stbtt_FindGlyphIndex(&data(c)->info, static_cast<int>(cp)) != 0) {
        used = c;
        break;
      }
    }
  }
  Sized& s = sized(used, px);
  auto it = s.glyphs.find(cp);
  if (it != s.glyphs.end()) return it->second;
  FaceData* d = data(used);
  Glyph g;
  int adv = 0, lsb = 0;
  stbtt_GetCodepointHMetrics(&d->info, static_cast<int>(cp), &adv, &lsb);
  g.advance = static_cast<int>(std::lround(static_cast<float>(adv) * s.scale * 64.0f));
  // v0.99.25: Noto Sans CJK's proportional ASCII space (~0.22 em) shrinks to
  // ~1.5 px at 7 px (kTiny), visually fusing adjacent English words. Keep a
  // minimum 3 px advance on proportional CJK/Text faces.
  if (cp == ' ' && (used == Face::Jp || used == Face::Sc || used == Face::Tc)) {
    g.advance = std::max(g.advance, 3 * 64);
  }
  int x0, y0, x1, y1;
  stbtt_GetCodepointBitmapBox(&d->info, static_cast<int>(cp), s.scale, s.scale, &x0, &y0, &x1, &y1);
  g.x0 = x0;
  g.y0 = y0;
  g.w = std::max(0, x1 - x0);
  g.h = std::max(0, y1 - y0);
  if (g.w > 0 && g.h > 0) {
    g.bitmap.resize(static_cast<size_t>(g.w * g.h));
    stbtt_MakeCodepointBitmap(&d->info, g.bitmap.data(), g.w, g.h, g.w, s.scale, s.scale, static_cast<int>(cp));
  }
  return s.glyphs.emplace(cp, std::move(g)).first->second;
}

int Fonts::draw(Canvas& c, Face f, int px, int x, int baseline, std::string_view text, Color col, float a) {
  if (!loaded_) return 0;
  int pen = x * 64;
  size_t i = 0;
  while (i < text.size()) {
    const uint32_t cp = nextCodepoint(text, i);
    Face used;
    const Glyph& g = glyph(f, px, cp, used);
    const int gx = (pen + 32) / 64 + g.x0;
    if (!g.bitmap.empty()) c.mask(gx, baseline + g.y0, g.w, g.h, g.bitmap.data(), g.w, col, a);
    pen += g.advance;
  }
  return (pen + 32) / 64 - x;
}

int Fonts::width(Face f, int px, std::string_view text) {
  if (!loaded_) return 0;
  int pen = 0;
  size_t i = 0;
  while (i < text.size()) {
    const uint32_t cp = nextCodepoint(text, i);
    Face used;
    pen += glyph(f, px, cp, used).advance;
  }
  return (pen + 32) / 64;
}

int Fonts::ascent(Face f, int px) {
  if (!loaded_) return px;
  return static_cast<int>(std::lround(static_cast<float>(data(f)->ascent) * sized(f, px).scale));
}

int Fonts::descent(Face f, int px) {
  if (!loaded_) return 0;
  return static_cast<int>(std::lround(-static_cast<float>(data(f)->descent) * sized(f, px).scale));
}

size_t Fonts::cachedGlyphs() const {
  size_t n = 0;
  for (const auto& fd : faces_)
    if (fd)
      for (const auto& kv : fd->sizes) n += kv.second.glyphs.size();
  return n;
}

}  // namespace og::ui
