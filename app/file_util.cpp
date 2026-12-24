#include "file_util.h"

#include <cctype>
#include <chrono>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <utility>

#include "disk_writer.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace og {

namespace {
thread_local WriteFault tFault = WriteFault::None;

WriteFault faultOf(const std::error_code& ec) {
#ifdef _WIN32
  if (ec.category() == std::system_category()) switch (static_cast<DWORD>(ec.value())) {
      case ERROR_DISK_FULL:
      case ERROR_HANDLE_DISK_FULL:
      case ERROR_DISK_QUOTA_EXCEEDED: return WriteFault::Full;
      case ERROR_ACCESS_DENIED:
      case ERROR_WRITE_PROTECT:
      case ERROR_SHARING_VIOLATION:
      case ERROR_LOCK_VIOLATION: return WriteFault::Denied;
      case ERROR_IO_DEVICE:
      case ERROR_CRC:
      case ERROR_WRITE_FAULT:
      case ERROR_NOT_READY: return WriteFault::Storage;
      default: break;
    }
#else
  if (ec.value() == EDQUOT) return WriteFault::Full;
#endif
  if (ec == std::errc::no_space_on_device) return WriteFault::Full;
  if (ec == std::errc::permission_denied || ec == std::errc::operation_not_permitted || ec == std::errc::read_only_file_system)
    return WriteFault::Denied;
  if (ec == std::errc::io_error || ec == std::errc::no_such_device || ec == std::errc::no_such_device_or_address) return WriteFault::Storage;
  return WriteFault::Other;
}

#ifdef _WIN32
void noteWindowsFault(DWORD e) { noteWriteFault(std::error_code(static_cast<int>(e), std::system_category())); }
#endif
}  // namespace

WriteFault writeFault() { return tFault; }
void setWriteFault(WriteFault f) { tFault = f; }
void clearWriteFault() { tFault = WriteFault::None; }
void noteWriteFault(const std::error_code& ec) {
  if (tFault == WriteFault::None || tFault == WriteFault::Other) tFault = faultOf(ec);
}
void noteWriteFault(int errnoValue) { noteWriteFault(std::error_code(errnoValue, std::generic_category())); }

namespace {
constexpr const char* kFaultNames[] = {"", "", "full", "denied", "storage"};
}
const char* writeFaultName(WriteFault f) { return kFaultNames[static_cast<int>(f)]; }
WriteFault writeFaultFromName(const std::string& name) {
  for (WriteFault f : {WriteFault::Full, WriteFault::Denied, WriteFault::Storage})
    if (name == writeFaultName(f)) return f;
  return WriteFault::Other;
}

long long fileTimeToUnix(std::filesystem::file_time_type t) {
  using namespace std::chrono;
  const auto sys = time_point_cast<system_clock::duration>(t - std::filesystem::file_time_type::clock::now() + system_clock::now());
  return duration_cast<seconds>(sys.time_since_epoch()).count();
}

#ifdef _WIN32
bool waitWhileHeld(int& tries, bool replacing) {
  const DWORD e = GetLastError();
  const bool held = e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION || (replacing && e == ERROR_ACCESS_DENIED);
  if (!held || tries >= 10) return false;
  ++tries;
  Sleep(20);
  return true;
}
#endif

// std::rename replaces an existing `to` on POSIX, but on Windows it fails when
// `to` exists (v0.75), so Windows uses MoveFileExW via std::filesystem::path
// (matching openFileUtf8 / UTF-8 paths).
bool replaceFile(const std::string& from, const std::string& to, std::string* error) {
#ifdef _WIN32
  int tries = 0;
  do {
    if (MoveFileExW(std::filesystem::path(from).wstring().c_str(),
                    std::filesystem::path(to).wstring().c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
      return true;
    }
  } while (waitWhileHeld(tries, true));
  const DWORD e = GetLastError();
  noteWindowsFault(e);
  if (error) *error = "cannot replace " + to + " with " + from + ": Windows error " + std::to_string(e);
  return false;
#else
  if (std::rename(from.c_str(), to.c_str()) == 0) return true;
  const int e = errno;
  noteWriteFault(e);
  if (error) *error = "cannot rename " + from + " to " + to + ": " + std::strerror(e);
  return false;
#endif
}

std::FILE* openFileUtf8(const std::string& path, const char* mode) {
#ifdef _WIN32
  std::wstring wmode;
  for (const char* p = mode; p && *p; ++p) wmode.push_back(static_cast<wchar_t>(static_cast<unsigned char>(*p)));
  return _wfopen(std::filesystem::path(path).wstring().c_str(), wmode.c_str());
#else
  return std::fopen(path.c_str(), mode);
#endif
}

bool readTextFile(const std::string& path, std::string& out, std::string* error) {
  std::ifstream f(std::filesystem::path(path), std::ios::binary);
#ifdef _WIN32
  for (int tries = 0; !f && waitWhileHeld(tries);) {
    f.clear();
    f.open(std::filesystem::path(path), std::ios::binary);
  }
#endif
  if (!f) {
    if (error) *error = "cannot open " + path;
    return false;
  }
  // v0.99.29 (S3): a read error is not a short file. read() says so with
  // bad(); `<< f.rdbuf()` ends the same way for an error and an empty file.
  std::string text;
  char buf[16384];
  while (f.read(buf, sizeof buf) || f.gcount() > 0) text.append(buf, static_cast<size_t>(f.gcount()));
  if (f.bad()) {
    if (error) *error = "cannot read " + path;
    return false;
  }
  out = std::move(text);
  return true;
}

namespace {
bool writeWhole(const std::string& tmp, const std::string& data, std::string* error) {
  std::FILE* f = openFileUtf8(tmp, "wb");
  if (!f) {
    const int e = errno;
    noteWriteFault(e);
    if (error) *error = "cannot create " + tmp + ": " + std::strerror(e);
    return false;
  }
  errno = 0;
  int e = 0;  // of the first step that failed
  bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
  if (!ok) e = errno;
  for (int step = 0; step < 2; ++step) {
    const bool done = (step == 0 ? std::fflush(f) : std::fclose(f)) == 0;
    if (!done && ok) e = errno;
    ok = ok && done;
  }
  if (!ok) {
    noteWriteFault(e);
    std::error_code rmEc;
    std::filesystem::remove(std::filesystem::path(tmp), rmEc);
    if (error) *error = "write failed: " + tmp + (e ? std::string(": ") + std::strerror(e) : std::string());
    return false;
  }
  return true;
}
}  // namespace

bool writeFileAtomic(const std::string& path, const std::string& data, std::string* error) {
  const std::string tmp = path + ".tmp";
  if (!writeWhole(tmp, data, error)) return false;
  if (!commitFile(tmp, path, error)) {  // v0.99.29 (S1): on the disk before it takes the place
    std::error_code rmEc;
    std::filesystem::remove(std::filesystem::path(tmp), rmEc);
    return false;
  }
  return true;
}

bool writeCacheFile(const std::string& path, const std::string& data) {
  const std::string tmp = path + ".tmp";
  return writeWhole(tmp, data, nullptr) && replaceFile(tmp, path, nullptr);
}

bool isPathSeparator(char c) { return c == '/' || c == '\\'; }

bool isAbsolutePath(const std::string& path) {
  if (path.empty()) return false;
  if (isPathSeparator(path[0])) return true;
  return path.size() >= 2 && path[1] == ':' && std::isalpha(static_cast<unsigned char>(path[0]));
}

std::string parentPath(const std::string& path) {
  const size_t s = path.find_last_of("/\\");
  if (s == std::string::npos) return "";
  return s == 0 ? path.substr(0, 1) : path.substr(0, s);
}

std::string fileName(const std::string& path) {
  const size_t s = path.find_last_of("/\\");
  return s == std::string::npos ? path : path.substr(s + 1);
}

std::string joinPath(const std::string& dir, const std::string& rel) {
  if (dir.empty() || isAbsolutePath(rel)) return rel;
  return dir + (isPathSeparator(dir.back()) ? "" : "/") + rel;
}

}  // namespace og
