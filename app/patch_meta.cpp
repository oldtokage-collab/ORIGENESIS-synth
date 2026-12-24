#include "patch_meta.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <random>
#include <set>

#include "config.h"
#include "file_util.h"

namespace og {

using json = nlohmann::json;

const char* const kPatchCategories[kPatchCategoryCount] = {
    "BASS", "LEAD", "PAD",   "KEYS",  "BELL",    "PLUCK", "TEXTURE",
    "DRONE", "FX",  "VOICE", "ORGAN", "STRINGS", "WIND",  "DRUM"};

int patchCategoryIndex(const std::string& name) {
  for (int i = 0; i < kPatchCategoryCount; ++i)
    if (name == kPatchCategories[i]) return i;
  return -1;
}

bool validTag(const std::string& tag) {
  if (tag.empty() || tag.size() > static_cast<size_t>(kTagMax)) return false;
  for (char c : tag)
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
  return true;
}

bool metaFromJson(const std::string& text, PatchMeta& out) {
  out = PatchMeta{};
  const json j = json::parse(text, nullptr, false, true);
  if (j.is_discarded() || !j.is_object()) return false;
  auto m = j.find("meta");
  if (m == j.end() || !m->is_object()) return true;
  auto str = [&](const char* k) {
    auto it = m->find(k);
    return it != m->end() && it->is_string() ? it->get<std::string>() : std::string();
  };
  out.id = str("id");
  out.category = str("category");
  if (patchCategoryIndex(out.category) < 0) out.category.clear();
  out.author = str("author");
  out.appVersion = str("app_version");
  auto fa = m->find("factory");
  out.factory = fa != m->end() && fa->is_boolean() && fa->get<bool>();
  auto t = m->find("tags");
  if (t != m->end() && t->is_array())
    for (const auto& v : *t)
      if (v.is_string() && validTag(v.get<std::string>()) && out.tags.size() < static_cast<size_t>(kMaxTags))
        out.tags.push_back(v.get<std::string>());
  return true;
}

std::string patchToJsonWithMeta(const Patch& p, const PatchMeta& m, int indent) {
  json j = json::parse(patchToJson(p, indent));
  json meta = json::object();
  if (!m.id.empty()) meta["id"] = m.id;
  if (!m.category.empty()) meta["category"] = m.category;
  if (!m.tags.empty()) meta["tags"] = m.tags;
  if (!m.author.empty()) meta["author"] = m.author;
  if (!m.appVersion.empty()) meta["app_version"] = m.appVersion;
  if (m.factory) meta["factory"] = true;
  if (!meta.empty()) j["meta"] = meta;
  return j.dump(indent, ' ', false, json::error_handler_t::replace) + "\n";
}

PatchIoResult loadPatchFileWithMeta(const std::string& path, Patch& out, PatchMeta& meta) {
  PatchIoResult res;
  std::string text;
  if (!readTextFile(path, text, &res.error)) return res;
  res = patchFromJson(text, out);
  if (res.ok) metaFromJson(text, meta);
  return res;
}

bool savePatchFileWithMeta(const std::string& path, const Patch& p, const PatchMeta& m, std::string* error) {
  return writeFileAtomic(path, patchToJsonWithMeta(p, m), error);
}

std::string newPatchId() {
  std::random_device rd;
  std::mt19937_64 g((static_cast<uint64_t>(rd()) << 32) ^ rd());
  const uint64_t a = g(), b = g();
  unsigned char u[16];
  for (int i = 0; i < 8; ++i) {
    u[i] = static_cast<unsigned char>(a >> (8 * i));
    u[8 + i] = static_cast<unsigned char>(b >> (8 * i));
  }
  u[6] = static_cast<unsigned char>((u[6] & 0x0F) | 0x40);  // version 4
  u[8] = static_cast<unsigned char>((u[8] & 0x3F) | 0x80);  // variant
  char s[37];
  std::snprintf(s, sizeof s, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", u[0], u[1], u[2], u[3], u[4],
                u[5], u[6], u[7], u[8], u[9], u[10], u[11], u[12], u[13], u[14], u[15]);
  return s;
}

std::string patchFileStem(const std::string& name) {
  std::string out;
  for (unsigned char c : name) {
    if (std::isalnum(c) && c < 0x80) out += static_cast<char>(std::tolower(c));
    else if ((c == ' ' || c == '-' || c == '_') && !out.empty() && out.back() != '_') out += '_';
  }
  while (!out.empty() && out.back() == '_') out.pop_back();
  return out.empty() ? "patch" : out;
}

namespace {

std::string lowerAsciiStr(std::string s) {
  for (char& c : s) {
    if (static_cast<unsigned char>(c) < 0x80) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return s;
}

std::string trimUtf8Bytes(const std::string& s, size_t maxBytes) {
  if (s.size() <= maxBytes) return s;
  size_t len = maxBytes;
  size_t pos = len;
  while (pos > 0 && (static_cast<unsigned char>(s[pos - 1]) & 0xC0u) == 0x80u) --pos;
  if (pos > 0) {
    const unsigned char lead = static_cast<unsigned char>(s[pos - 1]);
    size_t need = 1;
    if ((lead & 0xE0u) == 0xC0u) need = 2;
    else if ((lead & 0xF0u) == 0xE0u) need = 3;
    else if ((lead & 0xF8u) == 0xF0u) need = 4;
    if ((pos - 1) + need > len) len = pos - 1;
  } else {
    len = 0;
  }
  return s.substr(0, len);
}

}  // namespace

std::string nextUniquePatchPath(const std::string& patchDir, const std::string& name) {
  namespace fs = std::filesystem;
  std::set<std::string> used;
  std::error_code ec;
  if (!patchDir.empty()) {
    for (const auto& entry : fs::directory_iterator(patchDir, ec)) {
      if (entry.is_regular_file(ec)) used.insert(lowerAsciiStr(entry.path().filename().string()));
    }
  }
  const std::string stem = patchFileStem(name);
  const std::string first = stem + ".json";
  if (used.count(lowerAsciiStr(first)) == 0) return joinPath(patchDir, first);
  for (int n = 2; n < 100000; ++n) {
    const std::string cand = stem + "_" + std::to_string(n) + ".json";
    if (used.count(lowerAsciiStr(cand)) == 0) return joinPath(patchDir, cand);
  }
  return joinPath(patchDir, stem + "_99999.json");
}

UpdatePatchMetaResult updatePatchMetadataFile(const std::string& patchPath,
                                              const std::string& name,
                                              const std::string& category,
                                              const std::vector<std::string>& tags,
                                              const std::string& author) {
  UpdatePatchMetaResult res;
  Patch p;
  PatchMeta m;
  const PatchIoResult loaded = loadPatchFileWithMeta(patchPath, p, m);
  if (!loaded.ok) {
    setWriteFault(WriteFault::Other);  // not the form's fault: nothing was written
    res.error = loaded.error.empty() ? "cannot read patch" : loaded.error;
    return res;
  }
  if (m.factory) {
    res.isFactory = true;
    res.error = "factory patch cannot be modified";
    return res;
  }
  std::string cleanName = name;
  while (!cleanName.empty() && (cleanName.front() == ' ' || cleanName.front() == '\t')) cleanName.erase(cleanName.begin());
  while (!cleanName.empty() && (cleanName.back() == ' ' || cleanName.back() == '\t')) cleanName.pop_back();
  if (cleanName.empty()) {
    res.error = "patch name cannot be empty";
    return res;
  }
  p.setName(cleanName.c_str());
  if (category.empty()) {
    m.category.clear();
  } else if (patchCategoryIndex(category) >= 0) {
    m.category = category;
  } else {
    res.error = "invalid category";
    return res;
  }
  m.tags.clear();
  for (const std::string& t : tags) {
    if (m.tags.size() >= static_cast<size_t>(kMaxTags)) break;
    if (!validTag(t)) {
      res.error = "invalid tag (use a-z, 0-9, '-' up to 16 chars)";
      return res;
    }
    if (std::find(m.tags.begin(), m.tags.end(), t) == m.tags.end()) m.tags.push_back(t);
  }
  m.author = trimUtf8Bytes(author, 63);
  if (m.id.empty()) m.id = newPatchId();
  m.appVersion = config::kVersion;
  if (!savePatchFileWithMeta(patchPath, p, m, &res.error)) return res;
  res.ok = true;
  res.patch = p;
  res.meta = m;
  return res;
}

bool patchUsesCamera(const Patch& p) {
  auto isCam = [](ModSource s) {
    return s == ModSource::CameraBrightness || s == ModSource::CameraHue || s == ModSource::CameraMotion;
  };
  for (const auto& m : p.matrix) {
    if (m.dest == ModDest::None || m.amount == 0.0f) continue;
    if (isCam(m.source) || isCam(m.via)) return true;
  }
  return false;
}

PatchFacts patchFacts(const Patch& p) {
  PatchFacts f;
  for (int c = 0; c < 3; ++c) {
    f.enabled[c] = p.channels[static_cast<size_t>(c)].enabled;
    f.modes[c] = p.channels[static_cast<size_t>(c)].mode;
  }
  f.voices = p.voice.voices;
  auto file = [&](const char* s) {
    const std::string src(s);
    if (src.empty() || src.rfind("builtin:", 0) == 0 || src.rfind("image:", 0) == 0) return;
    f.material = true;
    if (std::find(f.files.begin(), f.files.end(), src) == f.files.end()) f.files.push_back(src);
  };
  for (const auto& s : p.samples) file(s.source.data());
  for (const auto& t : p.tables) file(t.source.data());
  for (const auto& im : p.images) file(im.source.data());
  for (const auto& w : p.waves) file(w.source.data());
  auto isImu = [](ModSource s) {
    return s == ModSource::ImuTiltX || s == ModSource::ImuTiltY || s == ModSource::ImuShake;
  };
  for (const auto& m : p.matrix) {
    if (m.dest == ModDest::None || m.amount == 0.0f) continue;
    f.imu = f.imu || isImu(m.source) || isImu(m.via);
  }
  f.camera = patchUsesCamera(p);
  return f;
}

}  // namespace og
