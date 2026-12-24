#include "web_security.h"

#include "material_path.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <random>

#include "core/patch.h"
#include "disk_writer.h"
#include "file_util.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#else
#include <sys/stat.h>
#endif

namespace og {
namespace {

namespace fs = std::filesystem;
using json = nlohmann::json;

// Pure C++17 SHA-256 (FIPS 180-4 / RFC 6234).
inline uint32_t rotr32(uint32_t x, uint32_t n) { return (x >> n) | (x << (32u - n)); }

std::array<uint8_t, 32> sha256Raw(const uint8_t* data, size_t len) {
  static constexpr uint32_t kK[64] = {
      0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
      0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
      0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
      0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
      0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
      0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
      0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
      0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
  uint32_t h[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                   0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};

  auto processBlock = [&](const uint8_t block[64]) {
    uint32_t w[64]{};
    for (int i = 0; i < 16; ++i) {
      w[i] = (static_cast<uint32_t>(block[i * 4]) << 24) |
             (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
             (static_cast<uint32_t>(block[i * 4 + 2]) << 8) |
             static_cast<uint32_t>(block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
      const uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
      const uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; ++i) {
      const uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
      const uint32_t ch = (e & f) ^ ((~e) & g);
      const uint32_t t1 = hh + S1 + ch + kK[i] + w[i];
      const uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
      const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
      const uint32_t t2 = S0 + maj;
      hh = g;
      g = f;
      f = e;
      e = d + t1;
      d = c;
      c = b;
      b = a;
      a = t1 + t2;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
    h[5] += f;
    h[6] += g;
    h[7] += hh;
  };

  size_t off = 0;
  while (off + 64 <= len) {
    processBlock(data + off);
    off += 64;
  }
  uint8_t tail[128]{};
  const size_t rem = len - off;
  if (rem > 0) std::memcpy(tail, data + off, rem);
  tail[rem] = 0x80u;
  const size_t paddedLen = (rem + 1 + 8 <= 64) ? 64 : 128;
  const uint64_t bitLen = static_cast<uint64_t>(len) * 8ULL;
  for (int i = 0; i < 8; ++i) {
    tail[paddedLen - 1 - i] = static_cast<uint8_t>((bitLen >> (8 * i)) & 0xFFu);
  }
  processBlock(tail);
  if (paddedLen == 128) processBlock(tail + 64);

  std::array<uint8_t, 32> digest{};
  for (int i = 0; i < 8; ++i) {
    digest[i * 4] = static_cast<uint8_t>((h[i] >> 24) & 0xFFu);
    digest[i * 4 + 1] = static_cast<uint8_t>((h[i] >> 16) & 0xFFu);
    digest[i * 4 + 2] = static_cast<uint8_t>((h[i] >> 8) & 0xFFu);
    digest[i * 4 + 3] = static_cast<uint8_t>(h[i] & 0xFFu);
  }
  return digest;
}

std::string hexEncode(const uint8_t* data, size_t len) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out;
  out.reserve(len * 2);
  for (size_t i = 0; i < len; ++i) {
    out.push_back(kHex[(data[i] >> 4) & 0xFu]);
    out.push_back(kHex[data[i] & 0xFu]);
  }
  return out;
}

std::string lowerAscii(std::string s) {
  for (char& c : s) {
    if (static_cast<unsigned char>(c) < 0x80) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return s;
}

int64_t nowUnix(int64_t provided) {
  return provided > 0 ? provided : static_cast<int64_t>(std::time(nullptr));
}

bool containsStr(const std::string& hay, const char* needle) {
  return hay.find(needle) != std::string::npos;
}

}  // namespace

std::string sha256Hex(const std::string& data) {
  const auto d = sha256Raw(reinterpret_cast<const uint8_t*>(data.data()), data.size());
  return hexEncode(d.data(), d.size());
}

bool constantTimeEqual(const std::string& a, const std::string& b) {
  const size_t maxLen = std::max(a.size(), b.size());
  unsigned char diff = (a.size() == b.size()) ? 0u : 1u;
  for (size_t i = 0; i < maxLen; ++i) {
    const unsigned char ca = i < a.size() ? static_cast<unsigned char>(a[i]) : 0u;
    const unsigned char cb = i < b.size() ? static_cast<unsigned char>(b[i]) : 0u;
    diff |= static_cast<unsigned char>(ca ^ cb);
  }
  return diff == 0u;
}

bool randomBytes(uint8_t* out, size_t len) {
  if (!out || len == 0) return true;
#ifdef _WIN32
  if (BCryptGenRandom(nullptr, out, static_cast<ULONG>(len), BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0) {
    return true;
  }
#else
  std::ifstream urandom("/dev/urandom", std::ios::binary);
  if (urandom.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(len))) {
    return true;
  }
#endif
  std::random_device rd;
  for (size_t i = 0; i < len; ++i) out[i] = static_cast<uint8_t>(rd() & 0xFFu);
  return true;
}

std::string generatePin6() {
  // Rejection sampling for uniform distribution over [0, 999999].
  constexpr uint32_t kRange = 1000000u;
  constexpr uint32_t kLimit = (UINT32_MAX / kRange) * kRange;
  uint32_t val = 0;
  for (int tries = 0; tries < 32; ++tries) {
    uint8_t buf[4]{};
    randomBytes(buf, sizeof buf);
    val = (static_cast<uint32_t>(buf[0]) << 24) | (static_cast<uint32_t>(buf[1]) << 16) |
          (static_cast<uint32_t>(buf[2]) << 8) | static_cast<uint32_t>(buf[3]);
    if (val < kLimit) break;
  }
  char s[16];
  std::snprintf(s, sizeof s, "%06u", val % kRange);
  return s;
}

std::string generateSessionToken() {
  uint8_t buf[32]{};
  randomBytes(buf, sizeof buf);
  return hexEncode(buf, sizeof buf);
}

std::string formatPinSpaced(const std::string& pin) {
  if (pin.size() == 6) return pin.substr(0, 3) + " " + pin.substr(3, 3);
  return pin;
}

std::string summarizeUserAgent(const std::string& ua) {
  std::string browser = "Browser";
  if (containsStr(ua, "Edg/") || containsStr(ua, "EdgiOS") || containsStr(ua, "EdgA")) browser = "Edge";
  else if (containsStr(ua, "Firefox/") || containsStr(ua, "FxiOS")) browser = "Firefox";
  else if (containsStr(ua, "Chrome/") || containsStr(ua, "CriOS")) browser = "Chrome";
  else if (containsStr(ua, "Safari/")) browser = "Safari";

  std::string os;
  if (containsStr(ua, "iPhone")) os = "iPhone";
  else if (containsStr(ua, "iPad")) os = "iPad";
  else if (containsStr(ua, "Android")) os = "Android";
  else if (containsStr(ua, "Windows")) os = "Windows";
  else if (containsStr(ua, "Macintosh") || containsStr(ua, "Mac OS X")) os = "Mac";
  else if (containsStr(ua, "Linux")) os = "Linux";

  return os.empty() ? browser : (browser + " (" + os + ")");
}

// --- AttemptLimiter ---------------------------------------------------------

AttemptLimiter::AttemptLimiter(int maxAttempts, int64_t windowSec, size_t maxKeys, int globalMaxAttempts)
    : maxAttempts_(std::max(1, maxAttempts)),
      windowSec_(std::max<int64_t>(1, windowSec)),
      maxKeys_(std::max<size_t>(1, maxKeys)),
      globalMaxAttempts_(std::max(maxAttempts_, globalMaxAttempts)) {}

void AttemptLimiter::pruneDequeLocked(std::deque<Entry>& hits, int64_t nowSec) const {
  while (!hits.empty() && nowSec - hits.front().ts >= windowSec_) {
    hits.pop_front();
  }
}

void AttemptLimiter::pruneLocked(Bucket& b, int64_t nowSec) const { pruneDequeLocked(b.hits, nowSec); }

void AttemptLimiter::evictIfFullLocked(int64_t nowSec) {
  if (buckets_.size() < maxKeys_) return;
  for (auto it = buckets_.begin(); it != buckets_.end();) {
    pruneLocked(it->second, nowSec);
    if (it->second.hits.empty()) it = buckets_.erase(it);
    else ++it;
  }
  while (buckets_.size() >= maxKeys_) {
    auto oldest = buckets_.begin();
    for (auto it = buckets_.begin(); it != buckets_.end(); ++it) {
      if (it->second.lastTouch < oldest->second.lastTouch) oldest = it;
    }
    buckets_.erase(oldest);
  }
}

AttemptLimiter::Reservation AttemptLimiter::reserve(const std::string& ip, int64_t nowSec) {
  std::lock_guard<std::mutex> lock(mu_);
  pruneDequeLocked(globalHits_, nowSec);
  if (static_cast<int>(globalHits_.size()) >= globalMaxAttempts_) {
    const int64_t earliest = globalHits_.front().ts;
    const int64_t elapsed = nowSec - earliest;
    const int64_t rawRetry = (elapsed < 0) ? windowSec_ : (windowSec_ - elapsed);
    const int64_t retry = std::clamp<int64_t>(rawRetry, 1, windowSec_);
    return Reservation{false, 0, retry};
  }
  const std::string key = ip.empty() ? std::string("unknown") : ip.substr(0, 64);
  auto it = buckets_.find(key);
  if (it == buckets_.end()) {
    evictIfFullLocked(nowSec);
    it = buckets_.emplace(key, Bucket{}).first;
  }
  Bucket& b = it->second;
  pruneLocked(b, nowSec);
  b.lastTouch = nowSec;
  if (static_cast<int>(b.hits.size()) >= maxAttempts_) {
    const int64_t earliest = b.hits.front().ts;
    const int64_t elapsed = nowSec - earliest;
    const int64_t rawRetry = (elapsed < 0) ? windowSec_ : (windowSec_ - elapsed);
    const int64_t retry = std::clamp<int64_t>(rawRetry, 1, windowSec_);
    return Reservation{false, 0, retry};
  }
  const uint64_t tok = nextToken_++;
  b.hits.push_back(Entry{tok, nowSec});
  globalHits_.push_back(Entry{tok, nowSec});
  return Reservation{true, tok, 0};
}

void AttemptLimiter::refund(const std::string& ip, uint64_t token) {
  if (token == 0) return;
  std::lock_guard<std::mutex> lock(mu_);
  for (auto it = globalHits_.begin(); it != globalHits_.end(); ++it) {
    if (it->token == token) {
      globalHits_.erase(it);
      break;
    }
  }
  const std::string key = ip.empty() ? std::string("unknown") : ip.substr(0, 64);
  auto it = buckets_.find(key);
  if (it == buckets_.end()) return;
  auto& hits = it->second.hits;
  for (auto hit = hits.begin(); hit != hits.end(); ++hit) {
    if (hit->token == token) {
      hits.erase(hit);
      break;
    }
  }
  if (hits.empty()) buckets_.erase(it);
}

void AttemptLimiter::clear() {
  std::lock_guard<std::mutex> lock(mu_);
  buckets_.clear();
  globalHits_.clear();
}

size_t AttemptLimiter::trackedIpCount() const {
  std::lock_guard<std::mutex> lock(mu_);
  return buckets_.size();
}

// --- WebSessionStore --------------------------------------------------------

void WebSessionStore::pruneExpiredLocked(int64_t nowSec) {
  records_.erase(std::remove_if(records_.begin(), records_.end(),
                                [&](const Record& r) {
                                  return r.tokenHash.size() != 64 ||
                                         (nowSec > 0 && r.lastSeen > 0 && nowSec - r.lastSeen > kSessionMaxAgeSec);
                                }),
                 records_.end());
}

void WebSessionStore::saveLocked() const {
  if (filePath_.empty()) return;
  std::error_code ec;
  const fs::path parent = fs::path(filePath_).parent_path();
  if (!parent.empty()) fs::create_directories(parent, ec);
  json arr = json::array();
  for (const Record& r : records_) {
    arr.push_back({{"id", r.id},
                   {"token_hash", r.tokenHash},
                   {"label", r.label},
                   {"created_at", r.createdAt},
                   {"last_seen", r.lastSeen}});
  }
  json root = {{"format", 1}, {"sessions", arr}};
  // v0.99.29 (S1): on the disk thread (NEW PIN and REVOKE are the UI thread's).
  writeFileInBackground(filePath_, root.dump(2, ' ', false, json::error_handler_t::replace) + "\n", true);
}

void WebSessionStore::load(const std::string& filePath, int64_t nowSec) {
  std::lock_guard<std::mutex> lock(mu_);
  filePath_ = filePath;
  records_.clear();
  if (filePath_.empty()) return;
  std::string text;
  if (!pendingWrite(filePath_, text) && !readTextFile(filePath_, text)) return;
  const json j = json::parse(text, nullptr, false, true);
  if (j.is_discarded() || !j.is_object()) return;
  auto it = j.find("sessions");
  if (it == j.end() || !it->is_array()) return;
  for (const auto& item : *it) {
    if (!item.is_object()) continue;
    Record r;
    // v0.99.29 (R7): a value of another type counts as not there (value() throws).
    auto text = [&item](const char* key, const char* def) {
      const auto f = item.find(key);
      return f != item.end() && f->is_string() ? f->get<std::string>() : std::string(def);
    };
    auto time = [&item](const char* key) {
      const auto f = item.find(key);
      return f != item.end() && f->is_number_integer() ? f->get<int64_t>() : int64_t{0};
    };
    r.id = text("id", "");
    r.tokenHash = text("token_hash", "");
    r.label = text("label", "Browser");
    r.createdAt = time("created_at");
    r.lastSeen = time("last_seen");
    if (r.id.empty() || r.tokenHash.size() != 64) continue;
    records_.push_back(std::move(r));
    if (records_.size() >= kMaxSessions) break;
  }
  pruneExpiredLocked(nowUnix(nowSec));
}

std::string WebSessionStore::create(const std::string& label, int64_t nowSec, std::string* outId) {
  std::lock_guard<std::mutex> lock(mu_);
  const int64_t ts = nowUnix(nowSec);
  pruneExpiredLocked(ts);
  while (records_.size() >= kMaxSessions) {
    auto oldest = std::min_element(records_.begin(), records_.end(),
                                   [](const Record& a, const Record& b) { return a.lastSeen < b.lastSeen; });
    records_.erase(oldest);
  }
  const std::string rawToken = generateSessionToken();
  uint8_t idBytes[6]{};
  randomBytes(idBytes, sizeof idBytes);
  Record r;
  r.id = hexEncode(idBytes, sizeof idBytes);
  r.tokenHash = sha256Hex(rawToken);
  if (label.empty()) {
    r.label = "Browser";
  } else {
    size_t len = std::min<size_t>(label.size(), 48);
    if (len < label.size()) {
      size_t pos = len;
      while (pos > 0 && (static_cast<unsigned char>(label[pos - 1]) & 0xC0u) == 0x80u) --pos;
      if (pos > 0) {
        const unsigned char lead = static_cast<unsigned char>(label[pos - 1]);
        size_t need = 1;
        if ((lead & 0xE0u) == 0xC0u) need = 2;
        else if ((lead & 0xF0u) == 0xE0u) need = 3;
        else if ((lead & 0xF8u) == 0xF0u) need = 4;
        if ((pos - 1) + need > len) len = pos - 1;
      } else {
        len = 0;
      }
    }
    r.label = len > 0 ? label.substr(0, len) : std::string("Browser");
  }
  r.createdAt = ts;
  r.lastSeen = ts;
  if (outId) *outId = r.id;
  records_.push_back(std::move(r));
  saveLocked();
  return rawToken;
}

bool WebSessionStore::authenticate(const std::string& rawToken, int64_t nowSec, WebSessionInfo* outInfo) {
  if (rawToken.size() != 64) return false;
  const std::string hash = sha256Hex(rawToken);
  std::lock_guard<std::mutex> lock(mu_);
  const int64_t ts = nowUnix(nowSec);
  pruneExpiredLocked(ts);
  int matchIdx = -1;
  for (size_t i = 0; i < records_.size(); ++i) {
    if (constantTimeEqual(records_[i].tokenHash, hash)) matchIdx = static_cast<int>(i);
  }
  if (matchIdx < 0) return false;
  Record& r = records_[static_cast<size_t>(matchIdx)];
  const bool needSave = (ts - r.lastSeen) >= 300;
  r.lastSeen = ts;
  if (outInfo) {
    outInfo->id = r.id;
    outInfo->label = r.label;
    outInfo->createdAt = r.createdAt;
    outInfo->lastSeen = r.lastSeen;
  }
  if (needSave) saveLocked();
  return true;
}

bool WebSessionStore::revoke(const std::string& id) {
  std::lock_guard<std::mutex> lock(mu_);
  const size_t before = records_.size();
  records_.erase(std::remove_if(records_.begin(), records_.end(), [&](const Record& r) { return r.id == id; }),
                 records_.end());
  if (records_.size() == before) return false;
  saveLocked();
  return true;
}

int WebSessionStore::revokeAll() {
  std::lock_guard<std::mutex> lock(mu_);
  const int n = static_cast<int>(records_.size());
  records_.clear();
  saveLocked();
  return n;
}

std::vector<WebSessionInfo> WebSessionStore::list() const {
  std::lock_guard<std::mutex> lock(mu_);
  std::vector<WebSessionInfo> out;
  out.reserve(records_.size());
  for (const Record& r : records_) {
    out.push_back(WebSessionInfo{r.id, r.label, r.createdAt, r.lastSeen});
  }
  std::sort(out.begin(), out.end(), [](const WebSessionInfo& a, const WebSessionInfo& b) {
    return a.lastSeen > b.lastSeen;
  });
  return out;
}

size_t WebSessionStore::count() const {
  std::lock_guard<std::mutex> lock(mu_);
  return records_.size();
}

// --- WebPathGuard & Factory Protection --------------------------------------

bool isFactorySeedPath(const AppPaths& paths, const std::string& normalizedRel) {
  if (paths.factoryDir.empty() || normalizedRel.empty()) return false;
  std::error_code ec;
  const fs::path seed = fs::path(paths.factoryDir) / fs::path(normalizedRel);
  return fs::is_regular_file(seed, ec);
}

WebPathResult validateWebPath(const AppPaths& paths, const std::string& relPath,
                              WebAccess access, bool checkMaterialLength) {
  WebPathResult res;
  if (paths.dataDir.empty()) {
    res.error = "data directory is not configured";
    return res;
  }
  if (relPath.empty()) {
    res.error = "empty path";
    return res;
  }
  if (!isValidUtf8(relPath)) {
    res.error = "invalid UTF-8 in path";
    return res;
  }
  for (unsigned char c : relPath) {
    if (c < 0x20u || c == 0x7Fu) {
      res.error = "invalid control character in path";
      return res;
    }
    if (c == '\\') {
      res.error = "backslash is not allowed in path";
      return res;
    }
  }
  if (relPath.front() == '/' || isAbsolutePath(relPath)) {
    res.error = "absolute path is not allowed";
    return res;
  }
  if (relPath.find(':') != std::string::npos) {
    res.error = "colon is not allowed in path";
    return res;
  }

  // Split into clean segments and reject empty, ".", "..", or hidden segments.
  std::vector<std::string> segs;
  size_t pos = 0;
  while (pos < relPath.size()) {
    const size_t slash = relPath.find('/', pos);
    const std::string seg = (slash == std::string::npos) ? relPath.substr(pos) : relPath.substr(pos, slash - pos);
    if (seg.empty() || seg == "." || seg == "..") {
      res.error = "path traversal segment is not allowed";
      return res;
    }
    if (seg.size() > 128) {
      res.error = "path segment too long";
      return res;
    }
    if (seg.front() == '.') {
      res.error = "hidden file or folder is not allowed";
      return res;
    }
    if (access == WebAccess::Write && !segs.empty() && !validPathSegment(seg)) {
      res.error = "invalid name";
      return res;
    }
    segs.push_back(seg);
    if (slash == std::string::npos) break;
    pos = slash + 1;
  }
  if (segs.size() < 2) {
    res.error = "file must reside inside an allowed folder";
    return res;
  }

  const std::string& top = segs[0];
  bool allowed = false;
  bool readOnly = false;
  size_t maxDepth = 2;  // top/file
  if (top == "Patches" || top == "Cards") {
    allowed = true;
    maxDepth = 2;
  } else if (top == "Samples" || top == "Tapes" || top == "Tables") {
    // v0.99.8: folders kMaterialMaxDepth deep (Samples/Maker/Pack/Drums/Kick/x.wav)
    allowed = true;
    maxDepth = 2 + static_cast<size_t>(kMaterialMaxDepth);
  } else if (top == "Images") {
    // Images/Camera/<file> (v0.98.10.1)
    allowed = true;
    maxDepth = 3;
  } else if (top == "Trash") {
    // Only Trash/Patches/<file> is exposed to the Web editor (v0.98.11).
    if (segs.size() == 3 && segs[1] == "Patches") {
      allowed = true;
      maxDepth = 3;
    }
  } else if (top == "Screenshots") {
    // Q6: download only; upload, overwrite, rename, delete are forbidden.
    allowed = true;
    readOnly = true;
    maxDepth = 2;
  } else if (top == "Backup") {
    // Q6: download only; allows Backup/settings_*.json and Backup/reset_*/...
    allowed = true;
    readOnly = true;
    maxDepth = 5;
  }

  if (!allowed) {
    res.error = "folder is not accessible from Web editor";
    return res;
  }
  if (segs.size() > maxDepth) {
    res.error = "path depth exceeds folder limit";
    return res;
  }
  if (readOnly && access != WebAccess::Read) {
    res.readOnlyFolder = true;
    res.error = top + " is download-only";
    return res;
  }

  std::string norm;
  for (size_t i = 0; i < segs.size(); ++i) {
    if (i > 0) norm.push_back('/');
    norm += segs[i];
  }
  if (checkMaterialLength && norm.size() >= static_cast<size_t>(kWaveSourceMax)) {
    res.error = "relative path exceeds 127-byte engine limit";
    return res;
  }

  // Verify no symlinks along the path and canonical containment inside dataDir.
  std::error_code ec;
  const fs::path dataRoot = realPath(fs::path(paths.dataDir), ec);
  if (ec || dataRoot.empty()) {
    res.error = "cannot resolve data directory";
    return res;
  }
  // v0.99.8: a link is read through when its real place stays inside the
  // allowed folder (checked below); nothing is written through a link.
  fs::path walk = dataRoot;
  for (const std::string& seg : segs) {
    walk /= seg;
    const fs::file_status st = fs::symlink_status(walk, ec);
    if (!ec && (fs::is_symlink(st) || isLink(walk)) && access != WebAccess::Read) {
      res.error = "symbolic links are not allowed";
      return res;
    }
    ec.clear();
  }
  const fs::path canonicalTarget = realPath(walk, ec);
  if (ec) {
    res.error = "cannot canonicalize target path";
    return res;
  }
  const fs::path allowedRoot = (top == "Trash") ? (dataRoot / "Trash" / "Patches") : (dataRoot / top);
  auto rIt = allowedRoot.begin();
  auto tIt = canonicalTarget.begin();
  for (; rIt != allowedRoot.end(); ++rIt, ++tIt) {
    if (tIt == canonicalTarget.end() || *rIt != *tIt) {
      res.error = "path escapes allowed folder";
      return res;
    }
  }
  if (tIt == canonicalTarget.end()) {
    res.error = "path points to folder itself";
    return res;
  }

  if (access != WebAccess::Read && isFactorySeedPath(paths, norm)) {
    res.factoryProtected = true;
    res.error = "factory file cannot be modified or deleted";
    return res;
  }

  res.ok = true;
  res.folder = top;
  res.normalizedRel = norm;
  res.fullPath = canonicalTarget.string();
  return res;
}

bool isAllowedHostHeader(const std::string& hostHeader, const std::vector<std::string>& allowedHosts) {
  if (hostHeader.empty() || hostHeader.size() > 255) return false;
  std::string h = hostHeader;
  // Strip optional :port (handling IPv6 bracketed form [::1]:8910).
  if (!h.empty() && h.front() == '[') {
    const size_t close = h.find(']');
    if (close == std::string::npos) return false;
    h = h.substr(0, close + 1);
  } else {
    const size_t colon = h.rfind(':');
    if (colon != std::string::npos) {
      for (size_t i = colon + 1; i < h.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(h[i]))) return false;
      }
      h = h.substr(0, colon);
    }
  }
  h = lowerAscii(h);
  if (h == "localhost" || h == "127.0.0.1" || h == "[::1]") return true;
  for (const std::string& a : allowedHosts) {
    if (!a.empty() && h == lowerAscii(a)) return true;
  }
  return false;
}

}  // namespace og
