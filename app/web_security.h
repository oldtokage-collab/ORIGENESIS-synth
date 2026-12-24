// Web editor security primitives (v0.99.0, SPEC 13, 19):
// - SHA-256 hashing & constant-time comparison (no external crypto dependency)
// - CSPRNG 6-digit PIN and 256-bit session token generation
// - Sliding-window IP rate limiter (reserve before verify, refund on success,
//   bounded IP table size; inspired by ZeroDesk ratelimit.go)
// - Remembered browser session store (persists SHA-256 hashes only in
//   Cache/web_sessions.json, never plaintext tokens, separate from settings.json)
// - Strict path containment & factory-data protection using og::AppPaths
//   (Screenshots/ and Backup/ are strictly read-only / download-only)
// - Host header validation against DNS rebinding
// App layer only: never call on the audio thread.
#pragma once

#include <cstdint>
#include <ctime>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "paths.h"

namespace og {

// Computes lowercase hex SHA-256 digest (64 chars) of `data`.
std::string sha256Hex(const std::string& data);

// Constant-time string comparison (avoids timing leaks on PIN / token check).
bool constantTimeEqual(const std::string& a, const std::string& b);

// Generates cryptographically random bytes using the OS CSPRNG.
bool randomBytes(uint8_t* out, size_t len);

// Generates a 6-digit decimal PIN ("000000" .. "999999") via CSPRNG.
std::string generatePin6();

// Generates a 256-bit (64 hex char) session token via CSPRNG.
std::string generateSessionToken();

// Formats a 6-digit PIN as "123 456" for device LCD legibility.
std::string formatPinSpaced(const std::string& pin);

// Summarizes an HTTP User-Agent string into a short, safe ASCII label
// (e.g. "Safari (iPhone)", "Edge (Windows)", "Chrome (Android)").
std::string summarizeUserAgent(const std::string& ua);

// Per-IP sliding-window brute-force limiter (ZeroDesk pattern).
// Always reserve() before verifying credentials; call refund() only on success
// so concurrent requests cannot slip past the limit.
class AttemptLimiter {
 public:
  explicit AttemptLimiter(int maxAttempts = 5, int64_t windowSec = 300, size_t maxKeys = 256,
                          int globalMaxAttempts = 20);

  struct Reservation {
    bool allowed = false;
    uint64_t token = 0;
    int64_t retryAfterSec = 0;
  };

  Reservation reserve(const std::string& ip, int64_t nowSec);
  void refund(const std::string& ip, uint64_t token);
  void clear();
  size_t trackedIpCount() const;

 private:
  struct Entry {
    uint64_t token = 0;
    int64_t ts = 0;
  };
  struct Bucket {
    std::deque<Entry> hits;
    int64_t lastTouch = 0;
  };
  void pruneDequeLocked(std::deque<Entry>& hits, int64_t nowSec) const;
  void pruneLocked(Bucket& b, int64_t nowSec) const;
  void evictIfFullLocked(int64_t nowSec);

  int maxAttempts_ = 5;
  int64_t windowSec_ = 300;
  size_t maxKeys_ = 256;
  int globalMaxAttempts_ = 20;
  uint64_t nextToken_ = 1;
  mutable std::mutex mu_;
  std::unordered_map<std::string, Bucket> buckets_;
  std::deque<Entry> globalHits_;
};

// Remembered browser session metadata (public view; never exposes token hash).
struct WebSessionInfo {
  std::string id;        // short opaque id for selective revocation
  std::string label;     // e.g. "Safari (iPhone)"
  int64_t createdAt = 0;
  int64_t lastSeen = 0;
};

// Persists remembered browser sessions atomically to Cache/web_sessions.json.
// Only SHA-256 token hashes are stored on disk.
class WebSessionStore {
 public:
  static constexpr size_t kMaxSessions = 16;
  static constexpr int64_t kSessionMaxAgeSec = 30LL * 24 * 3600;  // 30 days

  void load(const std::string& filePath, int64_t nowSec = 0);
  // Creates a new session, saves atomically, and returns the raw Cookie token.
  std::string create(const std::string& label, int64_t nowSec = 0, std::string* outId = nullptr);
  // Validates a raw token (constant-time SHA-256 match); updates lastSeen.
  bool authenticate(const std::string& rawToken, int64_t nowSec = 0, WebSessionInfo* outInfo = nullptr);
  bool revoke(const std::string& id);
  int revokeAll();
  std::vector<WebSessionInfo> list() const;
  size_t count() const;

 private:
  struct Record {
    std::string id;
    std::string tokenHash;
    std::string label;
    int64_t createdAt = 0;
    int64_t lastSeen = 0;
  };
  void pruneExpiredLocked(int64_t nowSec);
  void saveLocked() const;

  std::string filePath_;
  mutable std::mutex mu_;
  std::vector<Record> records_;
};

// Access level requested against dataDir by a Web endpoint.
enum class WebAccess : uint8_t { Read = 0, Write = 1, Delete = 2 };

struct WebPathResult {
  bool ok = false;
  bool readOnlyFolder = false;   // e.g. Screenshots/ or Backup/ for Write/Delete
  bool factoryProtected = false; // matches factoryDir seed
  std::string folder;            // top-level allowed folder ("Patches", "Samples", ...)
  std::string normalizedRel;     // POSIX-style relative path ("Samples/foo.wav")
  std::string fullPath;          // resolved filesystem path inside dataDir
  std::string error;
};

// Validates that `relPath` stays strictly inside an allowlisted subfolder of
// `paths.dataDir`, has no traversal/hidden/control escapes (v0.99.8: a link
// is read through when its real place stays inside; never written through),
// respects folder depth (Samples/, Tapes/, Tables/: kMaterialMaxDepth folders), respects
// read-only folders (`Screenshots/`, `Backup/`), respects `kWaveSourceMax`
// (127 bytes) when `checkMaterialLength` is true, and checks factory seed
// protection on Write / Delete.
WebPathResult validateWebPath(const AppPaths& paths, const std::string& relPath,
                              WebAccess access, bool checkMaterialLength = false);

// True when `normalizedRel` exists under `paths.factoryDir` (read-only factory
// seed). Used to protect factory materials and patches from overwrite/delete.
bool isFactorySeedPath(const AppPaths& paths, const std::string& normalizedRel);

// Validates HTTP `Host` header against DNS rebinding. Allows loopback,
// configured LAN IPv4s, and `<hostname>.local` (with optional `:port`).
bool isAllowedHostHeader(const std::string& hostHeader, const std::vector<std::string>& allowedHosts);

}  // namespace og
