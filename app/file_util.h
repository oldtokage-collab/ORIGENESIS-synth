// File helpers for the app layer and tools.
#pragma once

#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>

namespace og {

// v0.99.29: why a file could not be written (or renamed, or removed). `error`
// texts are in English and name the file: they are for the log. What the
// screens and the page say is a sentence of their own with this reason.
// Kept for each thread, as errno: the first reason known since
// clearWriteFault(), which every save begins with (beginSave()). A save on the
// disk thread hands its reason to the thread that is told of it.
enum class WriteFault { None, Other, Full, Denied, Storage };
WriteFault writeFault();
void setWriteFault(WriteFault f);
void clearWriteFault();
void noteWriteFault(const std::error_code& ec);
void noteWriteFault(int errnoValue);
// "full", "denied", "storage", "" (not known): for the Web and og_camera.
const char* writeFaultName(WriteFault f);
WriteFault writeFaultFromName(const std::string& name);

// Open a UTF-8 path consistently with std::filesystem::path (uses _wfopen on Windows).
std::FILE* openFileUtf8(const std::string& path, const char* mode);

bool readTextFile(const std::string& path, std::string& out, std::string* error = nullptr);
// Write `data` to `path.tmp`, bring it to the disk, then rename over `path`
// (an existing file is replaced, also on Windows since v0.75). On failure
// `path` is as it was. v0.99.29: with fsync (disk_writer.h, commitFile()).
bool writeFileAtomic(const std::string& path, const std::string& data,
                     std::string* error = nullptr);
// v0.99.29: the same for a cache that is made again when it is lost: readers never
// see half of it, but it is not brought to the disk (nobody waits for it).
bool writeCacheFile(const std::string& path, const std::string& data);

// Moves `from` over `to` in one step (no moment without `to`).
bool replaceFile(const std::string& from, const std::string& to, std::string* error = nullptr);
#ifdef _WIN32
// v0.99.29: another program (a virus scanner, an indexer) can have a file open
// for a moment. True after a short wait when GetLastError() says so: try again
// (up to 0.2 s in all; `tries` starts at 0).
bool waitWhileHeld(int& tries, bool replacing = false);
#endif

// Path helpers (v0.74). '/' and '\' both separate folders, on every platform,
// so paths typed on Windows work as well.
bool isPathSeparator(char c);
// "/x", "\x", "\\server\x" and paths with a drive letter ("C:/x", "C:\x", "C:x").
bool isAbsolutePath(const std::string& path);
// Folder part without the trailing separator: "a/b/c.json" -> "a/b",
// "/c.json" -> "/", "c.json" -> "".
std::string parentPath(const std::string& path);
// Last component: "a\b\c.json" -> "c.json".
std::string fileName(const std::string& path);
// `rel` inside `dir` ("a" + "b.wav" -> "a/b.wav"); `rel` itself when it is
// absolute or `dir` is empty.
std::string joinPath(const std::string& dir, const std::string& rel);

// v0.99.8.1: a file's time of change as seconds since 1970-01-01 UTC. The
// file clock has an epoch of its own (libstdc++: 2174-01-01), so its
// time_since_epoch() is not Unix time.
long long fileTimeToUnix(std::filesystem::file_time_type t);

}  // namespace og
