#include "patch_card.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>

#include <qrcodegen/qrcodegen.hpp>
#include <ReadBarcode.h>
// stb is compiled in image_decode.cpp / image_encode.cpp; only the declarations.
#include <stb/stb_image.h>
#include <stb/stb_image_write.h>

#include "card_font.h"
#include "config.h"
#include "core/prepared_patch.h"
#include "file_util.h"
#include "jpeg_decode.h"
#include "modes/mode.h"
#include "proc/proc.h"
#include "resource_loader.h"

// Defined by stb_image_write (not declared in its header).
extern "C" unsigned char* stbi_zlib_compress(unsigned char* data, int data_len, int* out_len, int quality);

namespace og {
namespace {

using json = nlohmann::json;

// Embedded defaults snapshots, one per card format (card_defaults.inc).
#include "card_defaults.inc"

const char kQrMagic[4] = {'O', 'G', 'P', 'C'};
const char kChunkKeyword[] = "ORIGENESIS";

// --- compact JSON ------------------------------------------------------------

// Keys kept even when equal to the default: they decide how the rest is read
// (a listed channel turns on unless "enabled" says otherwise, "mode" / "type"
// set the parameter defaults).
bool keepKey(const std::string& k) {
  return k == "format" || k == "name" || k == "enabled" || k == "mode" || k == "type";
}
// Envelopes are read as a whole object.
bool atomic(const json& j) { return j.is_object() && j.contains("points"); }

// Equality that also tells -0.0 from 0.0 (json's == does not), so the
// compact JSON brings back exactly the same values.
bool exactEqual(const json& a, const json& b) {
  if (a.type() != b.type()) return a == b;
  if (a.is_number_float()) {
    const double x = a.get<double>(), y = b.get<double>();
    return x == y && std::signbit(x) == std::signbit(y);
  }
  if (a.is_object()) {
    if (a.size() != b.size()) return false;
    for (auto it = a.begin(); it != a.end(); ++it) {
      auto jt = b.find(it.key());
      if (jt == b.end() || !exactEqual(*it, *jt)) return false;
    }
    return true;
  }
  if (a.is_array()) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
      if (!exactEqual(a[i], b[i])) return false;
    return true;
  }
  return a == b;
}

// Writes into `out` what of `a` differs from `ref`; false: nothing differs.
// Unchanged array elements become null (every reader skips null); an object
// that lacks a key of `ref` is written whole as {"=": object}.
bool diffJson(const json& a, const json& ref, json& out) {
  if (a.is_object() && ref.is_object()) {
    bool missing = false;
    for (auto it = ref.begin(); it != ref.end(); ++it) missing = missing || !a.contains(it.key());
    if (atomic(a) || missing) {
      if (exactEqual(a, ref)) return false;
      out = missing && !atomic(a) ? json{{"=", a}} : a;
      return true;
    }
    json o = json::object();
    bool changed = false;
    for (auto it = a.begin(); it != a.end(); ++it) {
      const std::string& k = it.key();
      auto r = ref.find(k);
      if (keepKey(k)) {
        o[k] = *it;
        changed = changed || r == ref.end() || !exactEqual(*r, *it);
        continue;
      }
      json d;
      if (r == ref.end()) {
        o[k] = *it;
        changed = true;
      } else if (diffJson(*it, *r, d)) {
        o[k] = d;
        changed = true;
      }
    }
    if (!changed && o.empty()) return false;
    out = o;
    return true;
  }
  if (a.is_array() && ref.is_array() && a.size() == ref.size()) {
    json arr = json::array();
    bool any = false;
    for (size_t i = 0; i < a.size(); ++i) {
      json d;
      if (diffJson(a[i], ref[i], d)) {
        arr.push_back(d);
        any = true;
      } else {
        arr.push_back(nullptr);
      }
    }
    if (!any) return false;
    while (!arr.empty() && arr.back().is_null()) arr.erase(arr.end() - 1);
    out = arr;
    return true;
  }
  if (exactEqual(a, ref)) return false;
  out = a;
  return true;
}

json mergeJson(const json& ref, const json& c) {
  if (c.is_null()) return ref;
  if (c.is_object() && c.size() == 1 && c.contains("=")) return c["="];
  if (c.is_object() && ref.is_object() && !atomic(c)) {
    json r = ref;
    for (auto it = c.begin(); it != c.end(); ++it) {
      r[it.key()] = r.contains(it.key()) ? mergeJson(r[it.key()], *it) : *it;
    }
    return r;
  }
  if (c.is_array() && ref.is_array()) {
    json r = ref;
    for (size_t i = 0; i < c.size(); ++i) {
      if (i < r.size()) {
        r[i] = mergeJson(r[i], c[i]);
      } else {
        r.push_back(c[i]);
      }
    }
    return r;
  }
  return c;
}

// The patch the reader starts from for a patch of this structure: defaults,
// with the channels' on / off, modes and slot types of `p`.
Patch referencePatch(const Patch& p) {
  Patch r;
  for (int c = 0; c < config::kNumChannels; ++c) {
    r.channels[c].enabled = p.channels[c].enabled;
    r.channels[c].setMode(p.channels[c].mode);
    for (size_t s = 0; s < r.channels[c].slots.size(); ++s) r.channels[c].slots[s].setType(p.channels[c].slots[s].type);
  }
  return r;
}

// The same reference, built from a defaults snapshot and the compact JSON.
bool referenceFromSnapshot(const json& snap, const json& compact, json& ref, std::string& err) {
  ref = snap.at("patch");
  auto chs = compact.find("channels");
  if (chs == compact.end()) return true;
  if (!chs->is_array()) {
    err = "channels is not an array";
    return false;
  }
  for (size_t i = 0; i < chs->size() && i < ref["channels"].size(); ++i) {
    const json& cj = (*chs)[i];
    if (!cj.is_object()) continue;
    json& rc = ref["channels"][i];
    if (cj.contains("enabled")) rc["enabled"] = cj["enabled"];
    if (cj.contains("mode")) {
      const std::string m = std::to_string(cj["mode"].get<int>());
      if (!snap["modes"].contains(m)) {
        err = "synthesis mode " + m;
        return false;
      }
      rc["mode"] = cj["mode"];
      rc["params"] = snap["modes"][m];
    }
    auto slots = cj.find("slots");
    if (slots == cj.end() || !slots->is_array()) continue;
    for (size_t s = 0; s < slots->size() && s < rc["slots"].size(); ++s) {
      const json& sj = (*slots)[s];
      if (!sj.is_object() || !sj.contains("type")) continue;
      const std::string t = std::to_string(sj["type"].get<int>());
      if (!snap["slots"].contains(t)) {
        err = "processing slot type " + t;
        return false;
      }
      rc["slots"][s]["type"] = sj["type"];
      rc["slots"][s]["params"] = snap["slots"][t];
    }
  }
  return true;
}

// Compact JSON + defaults snapshot -> full patch JSON. `newer`: it names a
// mode or slot type the snapshot does not know (a newer version's card).
bool expandCompact(const std::string& compact, const std::string& snapText, json& full, std::string& err,
                   bool& newer) {
  newer = false;
  try {
    const json c = json::parse(compact);
    json ref;
    if (!referenceFromSnapshot(json::parse(snapText), c, ref, err)) {
      newer = true;
      return false;
    }
    full = mergeJson(ref, c);
    return true;
  } catch (const std::exception& e) {
    err = std::string("card data: ") + e.what();
    return false;
  }
}

// The first part of a card's patch JSON that this version does not
// reproduce after reading it: an unknown mode, slot type, parameter or key,
// or a value outside this version's range. "" if the patch is fully known.
std::string unknownPart(const json& card, const json& ours, const std::string& path) {
  if (card.is_object()) {
    if (!ours.is_object()) return path;
    for (auto it = card.begin(); it != card.end(); ++it) {
      const std::string p = path.empty() ? it.key() : path + "." + it.key();
      auto jt = ours.find(it.key());
      if (jt == ours.end()) return p;
      const std::string u = unknownPart(*it, *jt, p);
      if (!u.empty()) return u;
    }
    return "";
  }
  if (card.is_array()) {
    if (!ours.is_array() || card.size() > ours.size()) return path;
    for (size_t i = 0; i < card.size(); ++i) {
      const std::string u = unknownPart(card[i], ours[i], path + "[" + std::to_string(i) + "]");
      if (!u.empty()) return u;
    }
    return "";
  }
  return exactEqual(card, ours) ? "" : path + " = " + card.dump();
}

std::string newerVersionMessage(const std::string& madeWith, const std::string& what) {
  std::string m = "This card needs a newer version of ORIGENESIS";
  if (!madeWith.empty()) m += " (made with v" + madeWith + ")";
  return m + ": v" + std::string(config::kVersion) + " does not know " + what;
}

// --- PNG chunks ----------------------------------------------------------------

uint32_t crc32(const uint8_t* data, size_t n, uint32_t crc = 0) {
  static uint32_t table[256];
  static bool init = false;
  if (!init) {
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t c = i;
      for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      table[i] = c;
    }
    init = true;
  }
  crc = ~crc;
  for (size_t i = 0; i < n; ++i) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
  return ~crc;
}

void put32(std::vector<uint8_t>& v, uint32_t x) {
  for (int s = 24; s >= 0; s -= 8) v.push_back(static_cast<uint8_t>(x >> s));
}
uint32_t get32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 | static_cast<uint32_t>(p[2]) << 8 | p[3];
}

std::vector<uint8_t> zlibCompress(const std::string& s) {
  int n = 0;
  unsigned char* z = stbi_zlib_compress(reinterpret_cast<unsigned char*>(const_cast<char*>(s.data())),
                                        static_cast<int>(s.size()), &n, 8);
  std::vector<uint8_t> out(z, z + n);
  std::free(z);
  return out;
}

bool zlibDecompress(const uint8_t* data, size_t n, std::string& out) {
  int len = 0;
  char* d = stbi_zlib_decode_malloc(reinterpret_cast<const char*>(data), static_cast<int>(n), &len);
  if (!d) return false;
  out.assign(d, d + len);
  std::free(d);
  return true;
}

// iTXt: keyword, 0, compression flag, method, language, 0, translated keyword, 0, text.
std::vector<uint8_t> itxtChunk(const std::string& text) {
  std::vector<uint8_t> data(kChunkKeyword, kChunkKeyword + std::strlen(kChunkKeyword));
  data.insert(data.end(), {0, 1, 0, 0, 0});
  const std::vector<uint8_t> z = zlibCompress(text);
  data.insert(data.end(), z.begin(), z.end());
  std::vector<uint8_t> chunk;
  put32(chunk, static_cast<uint32_t>(data.size()));
  const uint8_t type[4] = {'i', 'T', 'X', 't'};
  chunk.insert(chunk.end(), type, type + 4);
  chunk.insert(chunk.end(), data.begin(), data.end());
  put32(chunk, crc32(data.data(), data.size(), crc32(type, 4)));
  return chunk;
}

const uint8_t kPngSignature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};

// The text of the "ORIGENESIS" iTXt chunk of a PNG file.
bool findCardChunk(const std::vector<uint8_t>& f, std::string& text, std::string& err) {
  if (f.size() < 8 || std::memcmp(f.data(), kPngSignature, 8) != 0) return false;
  size_t pos = 8;
  while (pos + 12 <= f.size()) {
    const uint32_t len = get32(&f[pos]);
    if (pos + 12 + static_cast<size_t>(len) > f.size()) break;
    const uint8_t* type = &f[pos + 4];
    const uint8_t* data = &f[pos + 8];
    if (std::memcmp(type, "iTXt", 4) == 0) {
      const uint8_t* end = data + len;
      const uint8_t* kw = data;
      const uint8_t* z = static_cast<const uint8_t*>(std::memchr(kw, 0, len));
      if (z && std::string(reinterpret_cast<const char*>(kw), static_cast<size_t>(z - kw)) == kChunkKeyword &&
          z + 3 < end) {
        if (get32(&f[pos + 8 + len]) != crc32(data, len, crc32(type, 4))) {
          err = "ORIGENESIS chunk: CRC error";
          return false;
        }
        const bool compressed = z[1] != 0;
        const uint8_t* p = z + 3;
        for (int k = 0; k < 2 && p < end; ++k) {  // language tag, translated keyword
          const uint8_t* q = static_cast<const uint8_t*>(std::memchr(p, 0, static_cast<size_t>(end - p)));
          p = q ? q + 1 : end;
        }
        if (compressed) {
          if (!zlibDecompress(p, static_cast<size_t>(end - p), text)) {
            err = "ORIGENESIS chunk: cannot decompress";
            return false;
          }
        } else {
          text.assign(reinterpret_cast<const char*>(p), static_cast<size_t>(end - p));
        }
        return true;
      }
    }
    pos += 12 + len;
  }
  return false;
}

// --- drawing ----------------------------------------------------------------------

struct Canvas {
  int w, h;
  std::vector<uint8_t> px;
  void fill(int x0, int y0, int x1, int y1, uint8_t r, uint8_t g, uint8_t b) {
    for (int y = std::max(0, y0); y < std::min(h, y1); ++y)
      for (int x = std::max(0, x0); x < std::min(w, x1); ++x) {
        uint8_t* p = &px[(static_cast<size_t>(y) * w + x) * 3];
        p[0] = r;
        p[1] = g;
        p[2] = b;
      }
  }
  CardTextRenderer* tr = nullptr;  // v0.95.1: TrueType when set
  int text(int x, int y, const std::string& s, int scale, uint8_t v) {
    if (tr) return tr->draw(px.data(), w, h, x, y, s, scale * 9, v);
    return drawFontText(px.data(), w, h, x, y, s, scale, v, v, v);
  }
  // `s` cut to the width of `n` dot-font characters.
  std::string fit(const std::string& s, size_t n, int scale) {
    if (!tr) {
      std::string t = fontText(s);
      if (t.size() > n) t = t.substr(0, n > 2 ? n - 2 : n) + "..";
      return t;
    }
    const int maxW = static_cast<int>(n) * kFontAdvance * scale, px = scale * 9;
    if (tr->width(s, px) <= maxW) return s;
    std::string t = s;
    while (!t.empty() && tr->width(t + "..", px) > maxW) {
      size_t cut = t.size() - 1;
      while (cut > 0 && (static_cast<uint8_t>(t[cut]) & 0xC0) == 0x80) --cut;
      t.erase(cut);
    }
    return t + "..";
  }
  int width(const std::string& s, int scale) {
    return tr ? tr->width(s, scale * 9) : static_cast<int>(fontText(s).size()) * kFontAdvance * scale;
  }
};

std::string upper(std::string s) {
  for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return s;
}

// At most `n` characters as drawn by the font (fontText).
}  // namespace

// --- compact JSON API ------------------------------------------------------------

std::string currentCardDefaults() {
  json snap;
  snap["card_format"] = kCardFormat;
  snap["patch"] = json::parse(patchToJson(Patch{}, -1));
  json modes = json::object(), slots = json::object();
  for (int m = 0; isValidSynthMode(m); ++m) {
    Patch p;
    p.channels[0].setMode(static_cast<SynthMode>(m));
    modes[std::to_string(m)] = json::parse(patchToJson(p, -1))["channels"][0]["params"];
  }
  for (int t = 0; isValidProcType(t); ++t) {
    Patch p;
    p.channels[0].slots[0].setType(static_cast<ProcType>(t));
    slots[std::to_string(t)] = json::parse(patchToJson(p, -1))["channels"][0]["slots"][0]["params"];
  }
  snap["modes"] = modes;
  snap["slots"] = slots;
  return snap.dump(1) + "\n";
}

namespace {

void appendDefaults(json& stored, const json& code, const std::string& path, std::vector<std::string>& added,
                    std::vector<std::string>& changed) {
  if (stored.is_object() && code.is_object()) {
    for (auto it = code.begin(); it != code.end(); ++it) {
      const std::string p = path.empty() ? it.key() : path + "." + it.key();
      if (!stored.contains(it.key())) {
        stored[it.key()] = *it;
        added.push_back(p);
      } else {
        appendDefaults(stored[it.key()], *it, p, added, changed);
      }
    }
    for (auto it = stored.begin(); it != stored.end(); ++it) {
      if (!code.contains(it.key())) changed.push_back((path.empty() ? "" : path + ".") + it.key() + " (removed)");
    }
    return;
  }
  if (stored.is_array() && code.is_array()) {
    for (size_t i = 0; i < code.size(); ++i) {
      const std::string p = path + "[" + std::to_string(i) + "]";
      if (i >= stored.size()) {
        stored.push_back(code[i]);
        added.push_back(p);
      } else {
        appendDefaults(stored[i], code[i], p, added, changed);
      }
    }
    if (stored.size() > code.size()) changed.push_back(path + " (shorter)");
    return;
  }
  if (!exactEqual(stored, code)) changed.push_back(path + ": " + stored.dump() + " -> " + code.dump());
}

}  // namespace

std::string appendCardDefaults(const std::string& storedText, std::vector<std::string>& added,
                               std::vector<std::string>& changed) {
  json stored = json::parse(storedText);
  appendDefaults(stored, json::parse(currentCardDefaults()), "", added, changed);
  return stored.dump(1) + "\n";
}

std::string cardDefaultsSnapshot(int format) {
  for (const auto& s : kCardDefaults) {
    if (s.format == format) return s.json;
  }
  return "";
}

namespace {
// v0.98.8.3: what a card carries leaves out the groups' names (screen only, SPEC 19 #127).
Patch forCard(const Patch& p) {
  Patch q = p;
  q.groupNames = {};
  return q;
}

// v0.99.20 / v0.99.21: a gray picture made to fit kCardReadMaxSide, so a big
// phone photo does not make the QR decoder buffers large or slow. Shrunk by a
// whole number (the average of n x n pixels) to keep module edges crisp.
// Returns false when the picture already fits.
bool shrinkGrayToFit(const unsigned char* px, int w, int h, std::vector<uint8_t>& out, int& ow, int& oh) {
  const int side = std::max(w, h);
  if (side <= kCardReadMaxSide) return false;
  const int n = (side + kCardReadMaxSide - 1) / kCardReadMaxSide;
  ow = w / n;
  oh = h / n;
  if (ow < 1 || oh < 1) return false;
  out.assign(static_cast<size_t>(ow) * oh, 0);
  const uint32_t count = static_cast<uint32_t>(n * n);
  for (int y = 0; y < oh; ++y)
    for (int x = 0; x < ow; ++x) {
      uint32_t sum = 0;
      for (int yy = y * n; yy < (y + 1) * n; ++yy)
        for (int xx = x * n; xx < (x + 1) * n; ++xx) sum += px[static_cast<size_t>(yy) * w + xx];
      out[static_cast<size_t>(y) * ow + x] = static_cast<uint8_t>((sum + count / 2) / count);
    }
  return true;
}
}  // namespace

std::string patchToCompactJson(const Patch& in) {
  const Patch p = forCard(in);
  json out;
  diffJson(json::parse(patchToJson(p, -1)), json::parse(patchToJson(referencePatch(p), -1)), out);
  return out.dump();
}

PatchIoResult patchFromCompactJson(const std::string& compact, int format, Patch& out) {
  const std::string snapText = cardDefaultsSnapshot(format);
  if (snapText.empty()) {
    PatchIoResult res;
    res.error = "unknown card format " + std::to_string(format);
    return res;
  }
  return patchFromCompactJsonWith(compact, snapText, out);
}

PatchIoResult patchFromCompactJsonWith(const std::string& compact, const std::string& snapText, Patch& out) {
  PatchIoResult res;
  json full;
  bool newer = false;
  if (!expandCompact(compact, snapText, full, res.error, newer)) {
    if (newer) res.error = newerVersionMessage("", res.error);
    return res;
  }
  res = patchFromJson(full.dump(), out);
  if (res.ok) {
    const std::string unknown = unknownPart(full, json::parse(patchToJson(out, -1)), "");
    if (!unknown.empty()) {
      res.ok = false;
      res.error = newerVersionMessage("", unknown);
    }
  }
  return res;
}

std::vector<std::string> patchResources(const Patch& p) {
  std::vector<std::string> out;
  auto add = [&out](std::string s) {
    s = s.substr(0, s.find('?'));
    int slot = 0;
    if (s.empty() || s.rfind("builtin:", 0) == 0 || parseImageRef(s, slot)) return;
    if (std::find(out.begin(), out.end(), s) == out.end()) out.push_back(s);
  };
  for (const WaveSlot& w : p.waves) add(w.source.data());
  for (const SampleSlot& z : p.samples) {
    std::string s = z.source.data();
    if (s.rfind("imagesynth:", 0) == 0) s = s.substr(11);
    add(s);
  }
  for (const TableSlot& t : p.tables) add(t.source.data());
  for (const ImageSlot& im : p.images) add(im.source.data());
  return out;
}

// --- card -----------------------------------------------------------------------

bool makePatchCard(const Patch& p, const ImageData& spectrogram, const CardOptions& opt, PatchCard& card,
                   std::string* error) {
  card = PatchCard{};
  card.width = kCardWidth;
  card.height = kCardHeight;
  card.resources = patchResources(p);
  card.displayName = opt.text ? std::string(p.name.data()) : fontText(p.name.data());

  // Data: the card JSON (chunk) and the compact QR payload.
  json cj;
  cj["format"] = kCardFormat;
  cj["kind"] = "patch_card";
  cj["product"] = config::kProductName;
  cj["version"] = config::kVersion;
  cj["patch"] = json::parse(patchToJson(forCard(p), -1));
  cj["resources"] = card.resources;
  // v0.95.1: the meta without the id (a card never carries the id, SPEC 19 #70).
  json meta = json::object();
  if (opt.meta) {
    if (!opt.meta->category.empty()) meta["category"] = opt.meta->category;
    if (!opt.meta->tags.empty()) meta["tags"] = opt.meta->tags;
    if (!opt.meta->author.empty()) meta["author"] = opt.meta->author;
  }
  if (!meta.empty()) cj["meta"] = meta;
  card.chunkText = cj.dump();
  std::string compact = patchToCompactJson(p);
  if (!meta.empty()) {  // v0.95.1: the meta rides in the QR code too
    json cj2 = json::parse(compact);
    cj2["meta"] = meta;
    compact = cj2.dump();
  }
  card.compactBytes = compact.size();
  std::vector<uint8_t> payload(kQrMagic, kQrMagic + 4);
  payload.push_back(static_cast<uint8_t>(kCardFormat));
  const std::vector<uint8_t> z = zlibCompress(compact);
  payload.insert(payload.end(), z.begin(), z.end());

  Canvas cv{kCardWidth, kCardHeight, std::vector<uint8_t>(static_cast<size_t>(kCardWidth) * kCardHeight * 3, 0)};
  cv.tr = opt.text;
  cv.fill(0, 0, cv.w, cv.h, 18, 18, 24);
  // Layout: title row; spectrogram (left) and QR code (right, a fixed
  // 440 x 440 area) from y = 84; below them two columns of 4 text lines.
  // Title: product (text, SPEC 0), patch name, and what the picture plays.
  cv.text(24, 18, config::kProductName, 2, 150);
  cv.text(24, opt.text ? 34 : 42, cv.fit(p.name.data(), 23, 4), 4, 240);  // leaves room for the caption
  const std::string caption = cv.fit(opt.caption, 30, 2);
  cv.text(704 - cv.width(caption, 2), 62, caption, 2, 150);
  // The spectrogram (bilinear), framed.
  const int sx = 24, sy = 84, sw = 680, sh = 440;
  cv.fill(sx - 2, sy - 2, sx + sw + 2, sy + sh + 2, 70, 70, 80);
  if (spectrogram.width > 0 && spectrogram.height > 0) {
    for (int y = 0; y < sh; ++y) {
      const float fy = std::clamp((y + 0.5f) * spectrogram.height / sh - 0.5f, 0.0f, spectrogram.height - 1.0f);
      const int y0 = static_cast<int>(fy), y1 = std::min(y0 + 1, spectrogram.height - 1);
      for (int x = 0; x < sw; ++x) {
        const float fx = std::clamp((x + 0.5f) * spectrogram.width / sw - 0.5f, 0.0f, spectrogram.width - 1.0f);
        const int x0 = static_cast<int>(fx), x1 = std::min(x0 + 1, spectrogram.width - 1);
        uint8_t* o = &cv.px[(static_cast<size_t>(sy + y) * cv.w + sx + x) * 3];
        for (int c = 0; c < 3; ++c) {
          const float a = spectrogram.channel(x0, y0, c), b = spectrogram.channel(x1, y0, c);
          const float d = spectrogram.channel(x0, y1, c), e = spectrogram.channel(x1, y1, c);
          const float top = a + (b - a) * (fx - x0), bot = d + (e - d) * (fx - x0);
          o[c] = static_cast<uint8_t>(std::lround(std::clamp(top + (bot - top) * (fy - y0), 0.0f, 1.0f) * 255.0f));
        }
      }
    }
  } else {
    cv.fill(sx, sy, sx + sw, sy + sh, 0, 0, 0);
  }
  // Left column below the spectrogram: the channels and the voices.
  const int lineH = 22, ty = 538;
  const char* chNames[3] = {"A", "B", "C"};
  int y = ty;
  for (int c = 0; c < config::kNumChannels; ++c) {
    const ChannelPatch& ch = p.channels[c];
    if (!ch.enabled) continue;
    std::string line = std::string(chNames[c]) + " " + upper(modeOps(ch.mode).name);
    for (const ProcSlotPatch& s : ch.slots)
      if (s.type != ProcType::Off) line += " + " + upper(procOps(s.type).name);
    cv.text(24, y, cv.fit(line, 56, 2), 2, 230);
    y += lineH;
  }
  cv.text(24, y, "VOICES " + std::to_string(p.voice.voices), 2, 150);
  // Right column below the QR code: the material the patch needs.
  const int px = 736;
  y = ty;
  if (card.resources.empty()) {
    cv.text(px, y, "NO MATERIAL NEEDED", 2, 150);
  } else {
    cv.text(px, y, "NEEDS MATERIAL:", 2, 240);
    y += lineH;
    const size_t shown = card.resources.size() > 3 ? 2 : card.resources.size();
    for (size_t i = 0; i < shown; ++i, y += lineH) cv.text(px + 12, y, cv.fit(card.resources[i], 34, 2), 2, 200);
    if (card.resources.size() > shown) {
      cv.text(px + 12, y, "+" + std::to_string(card.resources.size() - shown) + " MORE", 2, 200);
    }
  }

  // QR code, top right (440 x 440 at most), black on white with a 4-module
  // quiet zone.
  if (opt.qr) {
    try {
      const qrcodegen::QrCode qr = qrcodegen::QrCode::encodeSegments(
          {qrcodegen::QrSegment::makeBytes(payload)}, qrcodegen::QrCode::Ecc::MEDIUM, 1, kCardMaxQrVersion, -1, true);
      const int modules = qr.getSize() + 8;
      const int m = std::min(6, 440 / modules);
      const int size = modules * m;
      const int qx = kCardWidth - 24 - (440 + size) / 2, qy = 84 + (440 - size) / 2;
      cv.fill(qx, qy, qx + size, qy + size, 255, 255, 255);
      for (int yy = 0; yy < qr.getSize(); ++yy)
        for (int xx = 0; xx < qr.getSize(); ++xx)
          if (qr.getModule(xx, yy)) cv.fill(qx + (xx + 4) * m, qy + (yy + 4) * m, qx + (xx + 5) * m, qy + (yy + 5) * m, 0, 0, 0);
      card.qrVersion = qr.getVersion();
      card.qrModuleSize = m;
      card.qrPayload = payload;
    } catch (const qrcodegen::data_too_long&) {
      card.qrVersion = 0;
    }
  }
  if (card.qrVersion == 0) {
    cv.fill(px, 84, kCardWidth - 24, 524, 30, 30, 38);
    cv.text(px + 40, 280, "NO QR CODE:", 3, 240);
    cv.text(px + 40, 312, "SHARE THE FILE", 3, 240);
  }
  card.rgb = std::move(cv.px);
  (void)error;
  return true;
}

std::vector<uint8_t> encodePatchCardPng(const PatchCard& card, bool withChunk) {
  std::vector<uint8_t> png;
  stbi_write_png_to_func(
      [](void* ctx, void* data, int size) {
        auto* v = static_cast<std::vector<uint8_t>*>(ctx);
        v->insert(v->end(), static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
      },
      &png, card.width, card.height, 3, card.rgb.data(), card.width * 3);
  if (withChunk && png.size() > 12) {
    const std::vector<uint8_t> chunk = itxtChunk(card.chunkText);
    png.insert(png.end() - 12, chunk.begin(), chunk.end());  // before IEND
  }
  return png;
}

bool writePatchCard(const std::string& path, const PatchCard& card, std::string* error) {
  const std::vector<uint8_t> png = encodePatchCardPng(card, true);
  return writeFileAtomic(path, std::string(png.begin(), png.end()), error);
}

CardReadResult readPatchCardBytes(const std::vector<uint8_t>& file) {
  CardReadResult res;
  // 1. The iTXt chunk.
  std::string text, err;
  if (findCardChunk(file, text, err)) {
    res.isCard = true;
    try {
      const json cj = json::parse(text);
      res.format = cj.value("format", 0);
      if (cj.value("kind", "") != "patch_card" || !cj.contains("patch")) {
        res.warnings.push_back("ORIGENESIS chunk: not a patch card");
      } else if (res.format > kCardFormat) {
        res.newer = true;
        res.error = newerVersionMessage(cj.value("version", ""), "card format " + std::to_string(res.format));
        return res;
      } else {
        const PatchIoResult pr = patchFromJson(cj["patch"].dump(), res.patch);
        const std::string unknown = pr.ok ? unknownPart(cj["patch"], json::parse(patchToJson(res.patch, -1)), "") : "";
        if (!unknown.empty()) {
          // The QR code holds the same patch: no point in trying it.
          res.newer = true;
          res.error = newerVersionMessage(cj.value("version", ""), unknown);
          return res;
        }
        if (pr.ok) {
          res.ok = true;
          res.source = CardSource::Chunk;
          if (cj.contains("meta")) metaFromJson(json{{"meta", cj["meta"]}}.dump(), res.meta);
          res.warnings.insert(res.warnings.end(), pr.warnings.begin(), pr.warnings.end());
        } else {
          res.warnings.push_back("ORIGENESIS chunk: " + pr.error);
        }
      }
    } catch (const std::exception& e) {
      res.warnings.push_back(std::string("ORIGENESIS chunk: ") + e.what());
    }
  } else if (!err.empty()) {
    res.warnings.push_back(err);
  }
  // 2. The QR code.
  auto decodeQrFromGray = [&](const uint8_t* px, int w, int h) {
    std::vector<uint8_t> small;
    int sw = w, sh = h;
    const bool shrunk = shrinkGrayToFit(px, w, h, small, sw, sh);
    const uint8_t* gray = shrunk ? small.data() : px;
    auto tryQrPayload = [&](const uint8_t* payload, size_t payloadLen) {
      if (payloadLen < 5 || std::memcmp(payload, kQrMagic, 4) != 0) return;
      res.isCard = true;
      res.format = payload[4];
      if (res.format > kCardFormat) {
        res.newer = true;
        res.error = newerVersionMessage("", "card format " + std::to_string(res.format));
        return;
      }
      std::string compact;
      if (!zlibDecompress(payload + 5, payloadLen - 5, compact)) {
        res.error = "QR code: cannot decompress";
        return;
      }
      // v0.95.1: the meta is not part of the patch.
      {
        json cj2 = json::parse(compact, nullptr, false);
        if (cj2.is_object() && cj2.contains("meta")) {
          metaFromJson(json{{"meta", cj2["meta"]}}.dump(), res.meta);
          cj2.erase("meta");
          compact = cj2.dump();
        }
      }
      const PatchIoResult pr = patchFromCompactJson(compact, res.format, res.patch);
      if (pr.ok) {
        res.ok = true;
        res.source = CardSource::Qr;
        res.warnings.insert(res.warnings.end(), pr.warnings.begin(), pr.warnings.end());
      } else if (pr.error.rfind("This card needs a newer version", 0) == 0) {
        res.newer = true;
        res.error = pr.error;
      } else {
        res.error = "QR code: " + pr.error;
      }
    };
    ZXing::ImageView view(gray, sw, sh, ZXing::ImageFormat::Lum);
    ZXing::ReaderOptions opts;
    opts.setFormats(ZXing::BarcodeFormat::QRCode);
    opts.setTryHarder(true);
    opts.setTryRotate(true);
    opts.setTryDownscale(true);
    const ZXing::Barcodes codes = ZXing::ReadBarcodes(view, opts);
    for (const ZXing::Barcode& b : codes) {
      if (res.ok) break;
      if (!b.isValid()) continue;
      const std::vector<uint8_t>& bytes = b.bytes();
      tryQrPayload(bytes.data(), bytes.size());
    }
  };
  if (!res.ok && !file.empty() && file.size() <= static_cast<size_t>(INT_MAX)) {
    bool decodedByLibjpeg = false;
    if (hasLibjpegScaledDecode() && isJpegMagic(file.data(), file.size())) {
      JpegDecoded dec;
      std::string jerr;
      if (decodeJpegScaledFromMemory(file.data(), file.size(), kCardReadMaxSide,
                                     JpegScaleMode::FitInside, 1, dec, &jerr)) {
        decodedByLibjpeg = true;
        decodeQrFromGray(dec.pixels.data(), dec.width, dec.height);
      } else if (!jerr.empty()) {
        res.error = jerr;
        return res;
      }
    }
    if (!decodedByLibjpeg) {
      int iw = 0, ih = 0, in = 0;
      if (stbi_info_from_memory(file.data(), static_cast<int>(file.size()), &iw, &ih, &in)) {
        if (!isAllowedImageDimensions(iw, ih)) {
          res.error = "image dimensions too large (" + std::to_string(iw) + "x" + std::to_string(ih) + ")";
          return res;
        }
        int w = 0, h = 0, n = 0;
        unsigned char* px = stbi_load_from_memory(file.data(), static_cast<int>(file.size()), &w, &h, &n, 1);
        if (px) {
          const int orient = readJpegExifOrientationFromMemory(file.data(), file.size());
          if (orient > 1) {
            std::vector<uint8_t> buf;
            int sw = w, sh = h;
            if (!shrinkGrayToFit(px, w, h, buf, sw, sh)) {
              buf.assign(px, px + static_cast<size_t>(w) * h);
            }
            applyExifOrientationU8(buf, sw, sh, 1, orient);
            decodeQrFromGray(buf.data(), sw, sh);
          } else {
            decodeQrFromGray(px, w, h);
          }
          stbi_image_free(px);
        }
      }
    }
  }
  if (res.ok) {
    res.error.clear();
    res.resources = patchResources(res.patch);
  } else if (!res.isCard) {
    res.error = "not an ORIGENESIS patch card (no \"ORIGENESIS\" iTXt chunk, no ORIGENESIS QR code)";
  } else if (res.error.empty()) {
    res.error = res.warnings.empty() ? "unreadable patch card" : res.warnings.back();
  }
  return res;
}

CardReadResult readPatchCard(const std::string& path) {
  // v0.99.22: when built with libjpeg-turbo, stream JPEG cards directly from
  // disk at reduced IDCT scale so multi-megabyte smartphone photos never sit
  // in RAM as an entire file buffer + full-resolution bitmap.
  if (hasLibjpegScaledDecode()) {
    JpegDecoded dec;
    std::string jerr;
    if (decodeJpegScaledFromFile(path, kCardReadMaxSide, JpegScaleMode::FitInside, 1, dec, &jerr)) {
      CardReadResult res;
      std::vector<uint8_t> small;
      int sw = dec.width, sh = dec.height;
      const bool shrunk = shrinkGrayToFit(dec.pixels.data(), dec.width, dec.height, small, sw, sh);
      const uint8_t* gray = shrunk ? small.data() : dec.pixels.data();
      ZXing::ImageView view(gray, sw, sh, ZXing::ImageFormat::Lum);
      ZXing::ReaderOptions opts;
      opts.setFormats(ZXing::BarcodeFormat::QRCode);
      opts.setTryHarder(true);
      opts.setTryRotate(true);
      opts.setTryDownscale(true);
      const ZXing::Barcodes codes = ZXing::ReadBarcodes(view, opts);
      for (const ZXing::Barcode& b : codes) {
        if (res.ok) break;
        if (!b.isValid()) continue;
        const std::vector<uint8_t>& payload = b.bytes();
        if (payload.size() < 5 || std::memcmp(payload.data(), kQrMagic, 4) != 0) continue;
        res.isCard = true;
        res.format = payload[4];
        if (res.format > kCardFormat) {
          res.newer = true;
          res.error = newerVersionMessage("", "card format " + std::to_string(res.format));
          break;
        }
        std::string compact;
        if (!zlibDecompress(payload.data() + 5, payload.size() - 5, compact)) {
          res.error = "QR code: cannot decompress";
          continue;
        }
        {
          json cj2 = json::parse(compact, nullptr, false);
          if (cj2.is_object() && cj2.contains("meta")) {
            metaFromJson(json{{"meta", cj2["meta"]}}.dump(), res.meta);
            cj2.erase("meta");
            compact = cj2.dump();
          }
        }
        const PatchIoResult pr = patchFromCompactJson(compact, res.format, res.patch);
        if (pr.ok) {
          res.ok = true;
          res.source = CardSource::Qr;
          res.warnings.insert(res.warnings.end(), pr.warnings.begin(), pr.warnings.end());
        } else if (pr.error.rfind("This card needs a newer version", 0) == 0) {
          res.newer = true;
          res.error = pr.error;
        } else {
          res.error = "QR code: " + pr.error;
        }
      }
      if (res.ok) {
        res.error.clear();
        res.resources = patchResources(res.patch);
      } else if (!res.isCard) {
        res.error = "not an ORIGENESIS patch card (no \"ORIGENESIS\" iTXt chunk, no ORIGENESIS QR code)";
      } else if (res.error.empty()) {
        res.error = res.warnings.empty() ? "unreadable patch card" : res.warnings.back();
      }
      return res;
    }
    if (!jerr.empty()) {
      CardReadResult r;
      r.error = jerr;
      return r;
    }
  }
  std::ifstream f(std::filesystem::path(path), std::ios::binary);
  if (!f) {
    CardReadResult r;
    r.error = "cannot open " + path;
    return r;
  }
  const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  return readPatchCardBytes(bytes);
}

}  // namespace og
