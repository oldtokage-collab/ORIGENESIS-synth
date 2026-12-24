#include "touch_map.h"

#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

namespace og::zero {

namespace {

constexpr uintptr_t kPage = 4096;

bool endsWith(const std::string& s, const char* tail) {
  const size_t n = std::strlen(tail);
  return s.size() >= n && s.compare(s.size() - n, n, tail) == 0;
}

// The mappings worth a look: the program, the shared libraries, the heap,
// the stacks and the anonymous read-write memory. Devices, io_uring and perf
// rings, the vDSO and shared memory are left alone.
bool ofInterest(const std::string& perms, const std::string& path) {
  if (perms.size() < 4 || perms[0] != 'r') return false;
  if (path.empty()) return perms[1] == 'w';
  if (path == "[heap]" || path == "[stack]") return true;
  if (path[0] != '/') return false;
  return endsWith(path, "/og_zero") || path.find(".so") != std::string::npos;
}

struct SmapsEntry {
  uintptr_t lo = 0, hi = 0;
  std::string perms, path, flags;
  uint64_t offset = 0;
  long rssKb = 0, refKb = 0;
};

std::vector<SmapsEntry> readSmaps() {
  std::vector<SmapsEntry> out;
  std::ifstream f("/proc/self/smaps");
  std::string line;
  while (std::getline(f, line)) {
    unsigned long lo = 0, hi = 0, off = 0;
    char perms[8] = {0};
    int pathAt = 0;
    if (std::sscanf(line.c_str(), "%lx-%lx %7s %lx %*s %*s%n", &lo, &hi, perms, &off, &pathAt) >= 4 && pathAt > 0 &&
        line.find(':') > line.find(' ')) {
      SmapsEntry e;
      e.lo = lo;
      e.hi = hi;
      e.perms = perms;
      e.offset = off;
      size_t p = static_cast<size_t>(pathAt);
      while (p < line.size() && line[p] == ' ') ++p;
      e.path = line.substr(p);
      out.push_back(e);
      continue;
    }
    if (out.empty()) continue;
    long kb = 0;
    if (std::sscanf(line.c_str(), "Rss: %ld kB", &kb) == 1) out.back().rssKb = kb;
    else if (std::sscanf(line.c_str(), "Referenced: %ld kB", &kb) == 1) out.back().refKb = kb;
    else if (line.compare(0, 8, "VmFlags:") == 0) out.back().flags = line.substr(8);
  }
  return out;
}

}  // namespace

bool TouchMap::begin(std::string* why) {
  undo();
  maps_.clear();
  for (const SmapsEntry& e : readSmaps()) {
    if (!ofInterest(e.perms, e.path)) continue;
    if (e.flags.find(" dd") != std::string::npos || e.flags.find(" io") != std::string::npos ||
        e.flags.find(" pf") != std::string::npos)
      continue;  // already flagged, or not ordinary memory
    maps_.push_back({e.lo, e.hi, e.perms, e.path, e.offset});
  }
  // Pieces: each resident page on its own, each run of pages not in memory
  // as one; every other piece flagged, so no two neighbours can merge.
  std::vector<unsigned char> vec;
  for (const Mapping& m : maps_) {
    const size_t pages = (m.hi - m.lo) / kPage;
    vec.assign(pages, 0);
    if (mincore(reinterpret_cast<void*>(m.lo), m.hi - m.lo, vec.data()) != 0) continue;
    bool flag = false;
    size_t i = 0;
    while (i < pages) {
      size_t j = i + 1;
      if (!(vec[i] & 1))
        while (j < pages && !(vec[j] & 1)) ++j;
      if (flag) {
        const uintptr_t a = m.lo + i * kPage, b = m.lo + j * kPage;
        if (madvise(reinterpret_cast<void*>(a), b - a, MADV_DONTDUMP) == 0) flagged_.emplace_back(a, b);
        else {
          const int err = errno;
          undo();
          if (why) *why = m.path + ": madvise: " + std::strerror(err);
          return false;
        }
      }
      flag = !flag;
      i = j;
    }
  }
  std::FILE* c = std::fopen("/proc/self/clear_refs", "w");
  if (!c || std::fputs("1", c) < 0 || std::fclose(c) != 0) {
    undo();
    if (why) *why = std::string("clear_refs: ") + std::strerror(errno);
    return false;
  }
  begun_ = true;
  return true;
}

void TouchMap::undo() {
  for (const auto& p : flagged_) (void)madvise(reinterpret_cast<void*>(p.first), p.second - p.first, MADV_DODUMP);
  flagged_.clear();
  begun_ = false;
}

bool TouchMap::end(const std::string& path, const std::vector<Range>& ranges, double windowSeconds, std::string* summary) {
  if (!begun_) return false;
  const std::vector<SmapsEntry> now = readSmaps();
  undo();
  std::FILE* f = std::fopen(path.c_str(), "w");
  if (!f) {
    if (summary) *summary = "touch map: " + path + ": " + std::strerror(errno);
    return false;
  }
  std::fprintf(f, "# touch map: window %.2f s; page %lu\n", windowSeconds, static_cast<unsigned long>(kPage));
  for (const Range& r : ranges)
    std::fprintf(f, "range %s %lx %lx\n", r.what.c_str(), static_cast<unsigned long>(r.lo), static_cast<unsigned long>(r.hi));
  // Per mapping as it was cut: size, resident, referenced; and each
  // referenced piece.
  std::map<std::string, std::pair<long, long>> byName;  // name -> resident, referenced (KiB)
  for (const Mapping& m : maps_) {
    long rss = 0, ref = 0;
    std::vector<const SmapsEntry*> refs;
    for (const SmapsEntry& e : now) {
      if (e.hi <= m.lo || e.lo >= m.hi) continue;
      rss += e.rssKb;
      ref += e.refKb;
      if (e.refKb > 0) refs.push_back(&e);
    }
    std::fprintf(f, "map %lx %lx %s %lx %ld %ld %ld %s\n", static_cast<unsigned long>(m.lo), static_cast<unsigned long>(m.hi),
                 m.perms.c_str(), static_cast<unsigned long>(m.offset), static_cast<long>((m.hi - m.lo) / 1024), rss, ref,
                 m.path.empty() ? "[anon]" : m.path.c_str());
    for (const SmapsEntry* e : refs)
      std::fprintf(f, "ref %lx %lx %ld\n", static_cast<unsigned long>(std::max(e->lo, m.lo)),
                   static_cast<unsigned long>(std::min(e->hi, m.hi)), e->refKb);
    const size_t slash = m.path.find_last_of('/');
    std::string name = m.path.empty() ? "anon" : slash == std::string::npos ? m.path : m.path.substr(slash + 1);
    name += " " + m.perms.substr(0, 3);
    byName[name].first += rss;
    byName[name].second += ref;
  }
  std::fclose(f);
  if (summary) {
    std::ostringstream s;
    s.precision(2);
    s << std::fixed << "touch map (" << windowSeconds << " s): referenced of resident KiB:";
    for (const auto& [name, v] : byName)
      if (v.second > 0) s << " " << name << " " << v.second << "/" << v.first << ";";
    *summary = s.str();
  }
  return true;
}

}  // namespace og::zero
