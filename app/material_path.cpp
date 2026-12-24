#include "material_path.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace og {

namespace fs = std::filesystem;

fs::path realPath(const fs::path& p, std::error_code& ec) {
#ifdef _WIN32
  // The deepest part that exists is opened and asked for its final path
  // (junctions and symbolic links resolved); the rest is added as written.
  fs::path abs = fs::absolute(p, ec);
  if (ec) return {};
  abs = abs.lexically_normal();
  std::vector<fs::path> rest;
  fs::path existing = abs;
  std::error_code ee;
  while (!fs::exists(existing, ee)) {
    if (!existing.has_relative_path()) {
      ec = std::make_error_code(std::errc::no_such_file_or_directory);
      return {};
    }
    if (!existing.filename().empty()) rest.push_back(existing.filename());
    existing = existing.parent_path();
  }
  HANDLE h = CreateFileW(existing.wstring().c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    ec = std::make_error_code(std::errc::permission_denied);
    return {};
  }
  std::wstring buf(32768, L'\0');
  const DWORD n = GetFinalPathNameByHandleW(h, &buf[0], static_cast<DWORD>(buf.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
  CloseHandle(h);
  if (n == 0 || n >= buf.size()) {
    ec = std::make_error_code(std::errc::invalid_argument);
    return {};
  }
  buf.resize(n);
  if (buf.rfind(L"\\\\?\\UNC\\", 0) == 0)
    buf = L"\\\\" + buf.substr(8);
  else if (buf.rfind(L"\\\\?\\", 0) == 0)
    buf = buf.substr(4);
  fs::path out(buf);
  for (auto it = rest.rbegin(); it != rest.rend(); ++it) out /= *it;
  return out.lexically_normal();
#else
  return fs::weakly_canonical(p, ec);
#endif
}

bool isLink(const fs::path& p) {
#ifdef _WIN32
  const DWORD a = GetFileAttributesW(p.wstring().c_str());
  return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
  std::error_code ec;
  return fs::is_symlink(fs::symlink_status(p, ec));
#endif
}

bool isLink(const fs::directory_entry& e) {
#ifdef _WIN32
  return isLink(e.path());
#else
  std::error_code ec;
  return e.is_symlink(ec);
#endif
}

bool isMaterialTop(const std::string& top) { return top == "Samples" || top == "Tapes" || top == "Tables" || top == "Images"; }

bool isValidUtf8(const std::string& s) {
  const size_t n = s.size();
  size_t i = 0;
  while (i < n) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80u) {
      ++i;
    } else if (c >= 0xC2u && c <= 0xDFu) {
      if (i + 1 >= n || (static_cast<unsigned char>(s[i + 1]) & 0xC0u) != 0x80u) return false;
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

namespace {

bool isWindowsReservedName(const std::string& name) {
  // Windows reserves device names regardless of extension or trailing spaces before '.'.
  const size_t dot = name.find('.');
  std::string base = (dot == std::string::npos) ? name : name.substr(0, dot);
  while (!base.empty() && base.back() == ' ') base.pop_back();
  if (base.size() < 3 || base.size() > 4) return false;
  for (char& c : base) {
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
  }
  if (base == "CON" || base == "PRN" || base == "AUX" || base == "NUL") return true;
  if (base.size() == 4 && (base.rfind("COM", 0) == 0 || base.rfind("LPT", 0) == 0) &&
      base[3] >= '1' && base[3] <= '9') {
    return true;
  }
  return false;
}

}  // namespace

bool validPathSegment(const std::string& name, size_t maxBytes) {
  if (name.empty() || name.size() > maxBytes) return false;
  if (name.front() == '.' || name.back() == '.' || name.back() == ' ') return false;
  for (unsigned char c : name) {
    if (c < 0x20u || c == 0x7Fu) return false;
    if (c == '/' || c == '\\' || c == ':' || c == '?' || c == '*' || c == '"' || c == '<' || c == '>' || c == '|') {
      return false;
    }
  }
  if (!isValidUtf8(name)) return false;
  if (isWindowsReservedName(name)) return false;
  return true;
}

bool cleanRelPath(const std::string& rel, std::vector<std::string>* segs, std::string* error) {
  auto fail = [&](const char* why) {
    if (error) *error = why;
    return false;
  };
  if (segs) segs->clear();
  if (rel.empty()) return fail("empty path");
  if (!isValidUtf8(rel)) return fail("invalid UTF-8 in path");
  for (unsigned char c : rel) {
    if (c < 0x20u || c == 0x7Fu) return fail("control character in path");
    if (c == '\\') return fail("backslash in path");
    if (c == ':') return fail("colon in path");
  }
  if (rel.front() == '/') return fail("absolute path");
  size_t at = 0;
  while (true) {
    const size_t slash = rel.find('/', at);
    const std::string seg = rel.substr(at, slash == std::string::npos ? std::string::npos : slash - at);
    if (seg.empty() || seg == "." || seg == "..") return fail("path leaves its folder");
    if (seg.front() == '.') return fail("hidden file or folder");
    if (segs) segs->push_back(seg);
    if (slash == std::string::npos) break;
    at = slash + 1;
  }
  return true;
}

bool insideReal(const fs::path& root, const fs::path& p, bool allowSelf) {
  std::error_code ec;
  const fs::path r = realPath(root, ec);
  if (ec || r.empty()) return false;
  const fs::path t = realPath(p, ec);
  if (ec || t.empty()) return false;
  auto ri = r.begin();
  auto ti = t.begin();
  for (; ri != r.end(); ++ri, ++ti) {
    if (ri->empty() && std::next(ri) == r.end()) break;  // a trailing separator
    if (ti == t.end() || *ri != *ti) return false;
  }
  if (ti == t.end() || (ti->empty() && std::next(ti) == t.end())) return allowSelf;
  return true;
}

std::string confinedMaterialPath(const std::string& dataDir, const std::string& rel, std::string* error) {
  std::vector<std::string> segs;
  if (!cleanRelPath(rel, &segs, error)) return "";
  if (segs.size() < 2 || !isMaterialTop(segs[0])) {
    if (error) *error = "not in a material folder (Samples, Tapes, Tables, Images)";
    return "";
  }
  const fs::path root = fs::path(dataDir) / segs[0];
  fs::path p = fs::path(dataDir);
  for (const std::string& s : segs) p /= s;
  if (!insideReal(root, p)) {
    if (error) *error = "leaves the " + segs[0] + " folder";
    return "";
  }
  return p.string();
}

}  // namespace og
