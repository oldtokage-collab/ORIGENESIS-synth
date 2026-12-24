// v0.99.8 (SPEC 16): one check of the material paths a patch, a listing or
// the Web editor uses: "Samples/Drums/Kick/kick.wav" must stay inside its
// material folder of the data folder, also through symbolic links (a link
// is followed, and its real place must be inside the same folder).
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace og {

// The folders under Samples/ (and Tapes/, Tables/) that are opened: at most
// this many levels ("Samples/Maker/Pack/Drums/Kick/x.wav"); deeper folders
// are not listed.
inline constexpr int kMaterialMaxDepth = 4;

// The data folder's folders a patch may refer to.
bool isMaterialTop(const std::string& top);

// Strict RFC 3629 UTF-8 validation (allows ASCII and valid multi-byte UTF-8;
// rejects overlongs, UTF-16 surrogates, >U+10FFFF, truncated/stray bytes).
bool isValidUtf8(const std::string& s);

// Unified file/folder name segment rule (used for folder creation, upload,
// rename, and move): 1..maxBytes UTF-8 bytes, valid UTF-8, no control chars,
// no / \ : ? * " < > |, no leading '.', no trailing '.' or ' ', and no Windows
// reserved device name (CON, PRN, AUX, NUL, COM1-9, LPT1-9, even before '.').
bool validPathSegment(const std::string& name, size_t maxBytes = 127);

// A relative path written with '/': not empty, not absolute, no empty, "."
// or ".." segment, no hidden segment ('.' first), no '\\', ':' or control
// characters, valid UTF-8. `segs` gets its segments.
bool cleanRelPath(const std::string& rel, std::vector<std::string>* segs = nullptr, std::string* error = nullptr);

// The real place of `p`: links followed, a missing end taken as written
// (weakly_canonical). On Windows junctions are followed too (MinGW's
// weakly_canonical leaves them).
std::filesystem::path realPath(const std::filesystem::path& p, std::error_code& ec);

// `p` itself (not what it points to) is a link: a symbolic link, or on
// Windows any reparse point (a junction too).
bool isLink(const std::filesystem::path& p);
// The same for an entry of a folder listing: on Linux the type the listing
// gave (no extra call for each file).
bool isLink(const std::filesystem::directory_entry& e);

// True when the real place of `p` (realPath) is inside the real place of
// `root` (`root` itself only when `allowSelf`).
bool insideReal(const std::filesystem::path& root, const std::filesystem::path& p, bool allowSelf = false);

// The file a material source names ("Samples/x.wav"), as a path of the data
// folder, when it is clean, its first segment a material folder, and its
// real place inside that folder; "" with `error` otherwise. The file need
// not exist (a missing file is the loader's own error).
std::string confinedMaterialPath(const std::string& dataDir, const std::string& rel, std::string* error = nullptr);

}  // namespace og
