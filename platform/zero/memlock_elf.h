// Pure ELF64 section-header helper for memlock (v0.98.12.1): trims trailing
// C++ unwind tables (.eh_frame_hdr, .eh_frame, .gcc_except_table) from
// og_zero's executable PT_LOAD segment so the audio thread's required shared
// libraries (libm.so.6, libc.so.6) fit inside the stock 8 MiB RLIMIT_MEMLOCK.
// Falls back to the full segment size on any unreadable or unexpected ELF.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <istream>
#include <string>
#include <vector>

namespace og::zero {

// Shared libraries whose code the audio thread runs, in lock priority order
// after og_zero itself (v0.98.12.1: libm before libc so DSP math fits first).
inline int memlockLibraryRank(const std::string& name) {
  static const char* const kLibs[] = {"libm.so", "libc.so", "libasound.so", "ld-linux"};
  for (int i = 0; i < 4; ++i)
    if (name.rfind(kLibs[i], 0) == 0) return 10 + i;
  return -1;
}

inline uint16_t readLe16(const uint8_t* p) {
  return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t readLe32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

inline uint64_t readLe64(const uint8_t* p) {
  return static_cast<uint64_t>(readLe32(p)) | (static_cast<uint64_t>(readLe32(p + 4)) << 32);
}

inline bool isUnwindTailSection(const char* name) {
  return std::strcmp(name, ".eh_frame_hdr") == 0 ||
         std::strcmp(name, ".eh_frame") == 0 ||
         std::strcmp(name, ".gcc_except_table") == 0;
}

// Reads ELF64 little-endian section headers from `in` and returns a trimmed
// segment size with trailing unwind sections removed, or `segMemSz` unchanged
// if headers are absent, invalid, or no trailing unwind sections exist.
inline uint64_t trimElfUnwindTail(std::istream& in, uint64_t segVaddr, uint64_t segMemSz) {
  if (segMemSz == 0 || segVaddr > UINT64_MAX - segMemSz) return segMemSz;
  const uint64_t segEnd = segVaddr + segMemSz;

  in.seekg(0, std::ios::end);
  const std::streamoff endPos = in.tellg();
  if (endPos < 64) return segMemSz;
  const uint64_t fileSize = static_cast<uint64_t>(endPos);

  uint8_t ehdr[64]{};
  in.seekg(0, std::ios::beg);
  if (!in.read(reinterpret_cast<char*>(ehdr), sizeof ehdr)) return segMemSz;

  // ELF magic, ELFCLASS64 (2), ELFDATA2LSB (1).
  if (ehdr[0] != 0x7f || ehdr[1] != 'E' || ehdr[2] != 'L' || ehdr[3] != 'F') return segMemSz;
  if (ehdr[4] != 2 || ehdr[5] != 1) return segMemSz;

  const uint64_t shoff = readLe64(ehdr + 40);
  const uint16_t shentsize = readLe16(ehdr + 58);
  const uint16_t shnum = readLe16(ehdr + 60);
  const uint16_t shstrndx = readLe16(ehdr + 62);
  if (shoff == 0 || shentsize < 64 || shnum == 0 || shnum >= 0xff00u || shstrndx >= shnum) return segMemSz;

  const uint64_t shTableBytes = static_cast<uint64_t>(shnum) * static_cast<uint64_t>(shentsize);
  if (shoff > fileSize || shTableBytes > fileSize - shoff || shTableBytes > 4u * 1024u * 1024u) return segMemSz;

  std::vector<uint8_t> shTable(static_cast<size_t>(shTableBytes));
  in.seekg(static_cast<std::streamoff>(shoff), std::ios::beg);
  if (!in.read(reinterpret_cast<char*>(shTable.data()), static_cast<std::streamsize>(shTable.size()))) return segMemSz;

  const uint8_t* strSec = shTable.data() + static_cast<size_t>(shstrndx) * shentsize;
  const uint64_t strOff = readLe64(strSec + 24);
  const uint64_t strSize = readLe64(strSec + 32);
  if (strSize == 0 || strOff > fileSize || strSize > fileSize - strOff || strSize > 4u * 1024u * 1024u)
    return segMemSz;

  std::vector<char> shstr(static_cast<size_t>(strSize) + 1, '\0');
  in.seekg(static_cast<std::streamoff>(strOff), std::ios::beg);
  if (!in.read(shstr.data(), static_cast<std::streamsize>(strSize))) return segMemSz;

  struct Sec {
    uint64_t start = 0;
    uint64_t end = 0;
    bool unwind = false;
  };
  std::vector<Sec> secs;
  secs.reserve(shnum);
  constexpr uint64_t kShfAlloc = 0x2;
  for (uint16_t i = 0; i < shnum; ++i) {
    const uint8_t* s = shTable.data() + static_cast<size_t>(i) * shentsize;
    const uint32_t nameOff = readLe32(s + 0);
    const uint32_t type = readLe32(s + 4);
    const uint64_t flags = readLe64(s + 8);
    const uint64_t addr = readLe64(s + 16);
    const uint64_t size = readLe64(s + 32);
    if (type == 0 || (flags & kShfAlloc) == 0 || size == 0) continue;
    if (addr > UINT64_MAX - size) continue;
    const uint64_t end = addr + size;
    if (addr < segVaddr || end > segEnd) continue;
    const char* name = nameOff < strSize ? (shstr.data() + nameOff) : "";
    secs.push_back(Sec{addr, end, isUnwindTailSection(name)});
  }
  if (secs.empty()) return segMemSz;

  std::sort(secs.begin(), secs.end(), [](const Sec& a, const Sec& b) {
    return a.start < b.start || (a.start == b.start && a.end < b.end);
  });

  size_t keep = secs.size();
  while (keep > 0 && secs[keep - 1].unwind) --keep;
  if (keep == secs.size() || keep == 0) return segMemSz;

  uint64_t newEnd = segVaddr;
  for (size_t i = 0; i < keep; ++i)
    if (secs[i].end > newEnd) newEnd = secs[i].end;
  if (newEnd <= segVaddr || newEnd >= segEnd) return segMemSz;
  return newEnd - segVaddr;
}

// v0.99.10: the address and size of the section `name` (as linked, before
// the load bias) from the ELF64 little-endian file `path`; false if absent
// or unreadable.
inline bool elfSectionRange(const char* path, const char* name, uint64_t* addr, uint64_t* size) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  in.seekg(0, std::ios::end);
  const std::streamoff endPos = in.tellg();
  if (endPos < 64) return false;
  const uint64_t fileSize = static_cast<uint64_t>(endPos);
  uint8_t ehdr[64]{};
  in.seekg(0, std::ios::beg);
  if (!in.read(reinterpret_cast<char*>(ehdr), sizeof ehdr)) return false;
  if (ehdr[0] != 0x7f || ehdr[1] != 'E' || ehdr[2] != 'L' || ehdr[3] != 'F' || ehdr[4] != 2 || ehdr[5] != 1) return false;
  const uint64_t shoff = readLe64(ehdr + 40);
  const uint16_t shentsize = readLe16(ehdr + 58);
  const uint16_t shnum = readLe16(ehdr + 60);
  const uint16_t shstrndx = readLe16(ehdr + 62);
  if (shoff == 0 || shentsize < 64 || shnum == 0 || shnum >= 0xff00u || shstrndx >= shnum) return false;
  const uint64_t shTableBytes = static_cast<uint64_t>(shnum) * shentsize;
  if (shoff > fileSize || shTableBytes > fileSize - shoff || shTableBytes > 4u * 1024u * 1024u) return false;
  std::vector<uint8_t> shTable(static_cast<size_t>(shTableBytes));
  in.seekg(static_cast<std::streamoff>(shoff), std::ios::beg);
  if (!in.read(reinterpret_cast<char*>(shTable.data()), static_cast<std::streamsize>(shTable.size()))) return false;
  const uint8_t* strSec = shTable.data() + static_cast<size_t>(shstrndx) * shentsize;
  const uint64_t strOff = readLe64(strSec + 24);
  const uint64_t strSize = readLe64(strSec + 32);
  if (strSize == 0 || strOff > fileSize || strSize > fileSize - strOff || strSize > 4u * 1024u * 1024u) return false;
  std::vector<char> shstr(static_cast<size_t>(strSize) + 1, '\0');
  in.seekg(static_cast<std::streamoff>(strOff), std::ios::beg);
  if (!in.read(shstr.data(), static_cast<std::streamsize>(strSize))) return false;
  for (uint16_t i = 0; i < shnum; ++i) {
    const uint8_t* sh = shTable.data() + static_cast<size_t>(i) * shentsize;
    const uint32_t nameOff = readLe32(sh + 0);
    if (nameOff >= strSize || std::strcmp(shstr.data() + nameOff, name) != 0) continue;
    *addr = readLe64(sh + 16);
    *size = readLe64(sh + 32);
    return true;
  }
  return false;
}

inline uint64_t trimElfUnwindTailFile(const char* path, uint64_t segVaddr, uint64_t segMemSz) {
  if (!path || !*path) return segMemSz;
  std::ifstream f(path, std::ios::binary);
  if (!f) return segMemSz;
  return trimElfUnwindTail(f, segVaddr, segMemSz);
}

}  // namespace og::zero
