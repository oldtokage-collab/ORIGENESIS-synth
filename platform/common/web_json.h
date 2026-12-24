// Type-safe JSON parsing, extraction, and UTF-8-safe serialization helpers for
// the ORIGENESIS Web Editor server (v0.99.9.3).
// - parseRequestJson() bounds nesting depth before invoking nlohmann::json::parse
//   so deeply nested attacker payloads never overflow the 256 KiB Linux worker stack.
// - jsonStr / jsonInt / jsonU64 / jsonBool / jsonDouble / jsonFloat / jsonToFloat
//   never throw nlohmann::json::type_error on mismatched field types and reject
//   non-finite float/double values (e.g. 1e40 -> +Inf in float).
// - jsonDumpSafe() replaces invalid UTF-8 bytes instead of throwing type_error.316.
#pragma once

#include <climits>
#include <cmath>
#include <cstdint>
#include <nlohmann/json.hpp>
#include <string>

namespace og::platform {

// Strict RFC 3629 UTF-8 validation (allows ASCII and valid multi-byte UTF-8
// such as Japanese/Chinese filenames; rejects overlongs, surrogates, >U+10FFFF).
inline bool isValidUtf8(const std::string& s) {
  const size_t n = s.size();
  size_t i = 0;
  while (i < n) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80u) {
      ++i;
    } else if (c >= 0xC2u && c <= 0xDFu) {
      if (i + 1 >= n) return false;
      const unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
      if ((c1 & 0xC0u) != 0x80u) return false;
      i += 2;
    } else if (c == 0xE0u) {
      if (i + 2 >= n) return false;
      const unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
      const unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
      if (c1 < 0xA0u || c1 > 0xBFu || (c2 & 0xC0u) != 0x80u) return false;
      i += 3;
    } else if ((c >= 0xE1u && c <= 0xECu) || (c >= 0xEEu && c <= 0xEFu)) {
      if (i + 2 >= n) return false;
      const unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
      const unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
      if ((c1 & 0xC0u) != 0x80u || (c2 & 0xC0u) != 0x80u) return false;
      i += 3;
    } else if (c == 0xEDu) {
      if (i + 2 >= n) return false;
      const unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
      const unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
      if (c1 < 0x80u || c1 > 0x9Fu || (c2 & 0xC0u) != 0x80u) return false;
      i += 3;
    } else if (c == 0xF0u) {
      if (i + 3 >= n) return false;
      const unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
      const unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
      const unsigned char c3 = static_cast<unsigned char>(s[i + 3]);
      if (c1 < 0x90u || c1 > 0xBFu || (c2 & 0xC0u) != 0x80u || (c3 & 0xC0u) != 0x80u) return false;
      i += 4;
    } else if (c >= 0xF1u && c <= 0xF3u) {
      if (i + 3 >= n) return false;
      const unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
      const unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
      const unsigned char c3 = static_cast<unsigned char>(s[i + 3]);
      if ((c1 & 0xC0u) != 0x80u || (c2 & 0xC0u) != 0x80u || (c3 & 0xC0u) != 0x80u) return false;
      i += 4;
    } else if (c == 0xF4u) {
      if (i + 3 >= n) return false;
      const unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
      const unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
      const unsigned char c3 = static_cast<unsigned char>(s[i + 3]);
      if (c1 < 0x80u || c1 > 0x8Fu || (c2 & 0xC0u) != 0x80u || (c3 & 0xC0u) != 0x80u) return false;
      i += 4;
    } else {
      return false;
    }
  }
  return true;
}

// Single-pass lightweight check of JSON container nesting depth.
// Ignores brackets/braces inside string literals (handling \" and \\ escapes).
inline bool jsonDepthOk(const std::string& body, int maxDepth = 32) {
  int depth = 0;
  bool inString = false;
  bool escaped = false;
  for (char c : body) {
    if (inString) {
      if (escaped) {
        escaped = false;
      } else if (c == '\\') {
        escaped = true;
      } else if (c == '"') {
        inString = false;
      }
      continue;
    }
    if (c == '"') {
      inString = true;
    } else if (c == '[' || c == '{') {
      if (++depth > maxDepth) return false;
    } else if (c == ']' || c == '}') {
      if (depth > 0) --depth;
    }
  }
  return true;
}

inline bool parseRequestJson(const std::string& body, nlohmann::json& out, int maxDepth = 32,
                             std::string* error = nullptr) {
  if (body.empty()) {
    if (error) *error = "invalid JSON body";
    return false;
  }
  if (!jsonDepthOk(body, maxDepth)) {
    if (error) *error = "JSON nesting too deep";
    return false;
  }
  out = nlohmann::json::parse(body, nullptr, false, true);
  if (out.is_discarded()) {
    if (error) *error = "invalid JSON body";
    return false;
  }
  return true;
}

inline bool parseRequestJsonObject(const std::string& body, nlohmann::json& out, std::string& error,
                                   int maxDepth = 32) {
  if (!parseRequestJson(body, out, maxDepth, &error)) return false;
  if (!out.is_object()) {
    error = "invalid JSON body";
    return false;
  }
  return true;
}

inline std::string jsonStr(const nlohmann::json& j, const char* key, const std::string& def = "") {
  if (!j.is_object()) return def;
  const auto it = j.find(key);
  if (it != j.end() && it->is_string()) return it->get<std::string>();
  return def;
}

inline int jsonInt(const nlohmann::json& j, const char* key, int def = 0) {
  if (!j.is_object()) return def;
  const auto it = j.find(key);
  if (it == j.end()) return def;
  if (it->is_number_unsigned()) {
    const uint64_t u = it->get<uint64_t>();
    return (u <= static_cast<uint64_t>(INT_MAX)) ? static_cast<int>(u) : def;
  }
  if (it->is_number_integer()) {
    const int64_t v = it->get<int64_t>();
    return (v >= static_cast<int64_t>(INT_MIN) && v <= static_cast<int64_t>(INT_MAX)) ? static_cast<int>(v) : def;
  }
  if (it->is_number_float()) {
    const double d = it->get<double>();
    if (std::isfinite(d) && d >= static_cast<double>(INT_MIN) && d <= static_cast<double>(INT_MAX)) {
      return static_cast<int>(d);
    }
  }
  return def;
}

inline uint64_t jsonU64(const nlohmann::json& j, const char* key, uint64_t def = 0) {
  if (!j.is_object()) return def;
  const auto it = j.find(key);
  if (it == j.end()) return def;
  if (it->is_number_unsigned()) return it->get<uint64_t>();
  if (it->is_number_integer()) {
    const int64_t v = it->get<int64_t>();
    return v >= 0 ? static_cast<uint64_t>(v) : def;
  }
  return def;
}

inline bool jsonBool(const nlohmann::json& j, const char* key, bool def = false) {
  if (!j.is_object()) return def;
  const auto it = j.find(key);
  if (it != j.end() && it->is_boolean()) return it->get<bool>();
  return def;
}

inline double jsonDouble(const nlohmann::json& j, const char* key, double def = 0.0) {
  if (!j.is_object()) return def;
  const auto it = j.find(key);
  if (it != j.end() && it->is_number()) {
    const double d = it->get<double>();
    if (std::isfinite(d)) return d;
  }
  return def;
}

inline float jsonFloat(const nlohmann::json& j, const char* key, float def = 0.0f) {
  if (!j.is_object()) return def;
  const auto it = j.find(key);
  if (it != j.end() && it->is_number()) {
    const float f = static_cast<float>(it->get<double>());
    if (std::isfinite(f)) return f;
  }
  return def;
}

inline bool jsonToDouble(const nlohmann::json& v, double& out) {
  if (!v.is_number()) return false;
  const double d = v.get<double>();
  if (!std::isfinite(d)) return false;
  out = d;
  return true;
}

inline bool jsonToFloat(const nlohmann::json& v, float& out) {
  if (!v.is_number()) return false;
  const float f = static_cast<float>(v.get<double>());
  if (!std::isfinite(f)) return false;
  out = f;
  return true;
}

inline std::string jsonDumpSafe(const nlohmann::json& j) {
  return j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

// Truncates UTF-8 text to at most `maxBytes` without splitting a multi-byte
// character.
inline std::string truncateUtf8Safe(const std::string& s, size_t maxBytes) {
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

}  // namespace og::platform
