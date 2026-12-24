#include "code_pin.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

#include <dlfcn.h>
#include <link.h>
#include <unistd.h>

#include "memlock_elf.h"

// Defined by og_rt.ld around .text.og_rt (weak: absent without the script).
extern "C" {
extern const char __og_rt_start[] __attribute__((weak));
extern const char __og_rt_end[] __attribute__((weak));
}

namespace og::zero {

namespace {

uintptr_t pageSize() { return static_cast<uintptr_t>(sysconf(_SC_PAGESIZE)); }
uintptr_t down(uintptr_t a) { return a & ~(pageSize() - 1); }
uintptr_t up(uintptr_t a) { return (a + pageSize() - 1) & ~(pageSize() - 1); }

struct Seg {
  bool found = false;
  uintptr_t bias = 0;
  uintptr_t lo = 0, hi = 0;  // the r-x PT_LOAD, page-aligned
};

struct Find {
  const char* prefix;  // "" for og_zero itself
  Seg seg;
};

int findSeg(dl_phdr_info* info, size_t, void* data) {
  auto* f = static_cast<Find*>(data);
  const char* name = info->dlpi_name ? info->dlpi_name : "";
  const bool program = !name[0];
  if (f->prefix[0]) {
    const char* base = std::strrchr(name, '/');
    base = base ? base + 1 : name;
    if (std::strncmp(base, f->prefix, std::strlen(f->prefix)) != 0) return 0;
  } else if (!program) {
    return 0;
  }
  for (int i = 0; i < info->dlpi_phnum; ++i) {
    const ElfW(Phdr)& ph = info->dlpi_phdr[i];
    if (ph.p_type != PT_LOAD || !(ph.p_flags & PF_X)) continue;
    f->seg.found = true;
    f->seg.bias = info->dlpi_addr;
    f->seg.lo = down(info->dlpi_addr + ph.p_vaddr);
    f->seg.hi = up(info->dlpi_addr + ph.p_vaddr + ph.p_memsz);
    return 1;
  }
  return 0;
}

Seg segmentOf(const char* prefix) {
  Find f{prefix, {}};
  dl_iterate_phdr(findSeg, &f);
  return f.seg;
}

// The functions of libc the audio thread calls (devdocs rt-code-pin, the
// static reach: what the engine and the driver call in every block).
const char* const kLibcFunctions[] = {"memcpy", "memmove", "memset", "memcmp", "clock_gettime", "__errno_location"};

std::string mb(size_t bytes) {
  char b[32];
  std::snprintf(b, sizeof b, "%.2f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
  return b;
}

}  // namespace

CodeRanges audioCodeRanges() {
  CodeRanges out;
  std::vector<std::pair<uintptr_t, uintptr_t>> r;
  auto part = [&out](const char* what, size_t bytes) {
    if (bytes) out.parts += (out.parts.empty() ? "" : ", ") + std::string(what) + " " + mb(bytes);
  };

  // og_zero: from .plt (the calls into the libraries) to the end of .text.og_rt.
  const Seg self = segmentOf("");
  const uintptr_t rtStart = reinterpret_cast<uintptr_t>(&__og_rt_start[0]);
  const uintptr_t rtEnd = reinterpret_cast<uintptr_t>(&__og_rt_end[0]);
  if (self.found && rtStart && rtEnd > rtStart) {
    uintptr_t lo = rtStart;
    uint64_t pltAddr = 0, pltSize = 0;
    if (elfSectionRange("/proc/self/exe", ".plt", &pltAddr, &pltSize) && pltSize) {
      const uintptr_t plt = self.bias + static_cast<uintptr_t>(pltAddr);
      if (plt < lo && lo - plt < 64 * 1024) lo = plt;  // right before it (og_rt.ld)
    }
    const uintptr_t b = std::max(down(lo), self.lo);
    const uintptr_t e = std::min(up(rtEnd), self.hi);
    if (e > b) {
      r.emplace_back(b, e);
      part("og_zero", e - b);
    }
  }

  // libm: all of its code (and its tables, in the same segment).
  const Seg m = segmentOf("libm.so");
  if (m.found) {
    r.emplace_back(m.lo, m.hi);
    part("libm", m.hi - m.lo);
  }

  // libc: the pages of the functions (the versions resolved for this CPU).
  const Seg c = segmentOf("libc.so");
  if (c.found) {
    std::vector<std::pair<uintptr_t, uintptr_t>> lc;
    for (const char* fn : kLibcFunctions) {
      void* a = dlsym(RTLD_DEFAULT, fn);
      if (!a) continue;
      const uintptr_t at = reinterpret_cast<uintptr_t>(a);
      if (at < c.lo || at >= c.hi) continue;
      size_t len = 2048;  // a resolved version has no symbol of its own here
      Dl_info info;
      void* extra = nullptr;
      if (dladdr1(a, &info, &extra, RTLD_DL_SYMENT) && extra && info.dli_saddr == a) {
        const auto* sym = static_cast<const ElfW(Sym)*>(extra);
        if (sym->st_size) len = std::max<size_t>(sym->st_size, 256);
      }
      lc.emplace_back(down(at), std::min(up(at + len), c.hi));
    }
    std::sort(lc.begin(), lc.end());
    size_t bytes = 0;
    const size_t first = r.size();  // merged only with libc's own ranges (libm may lie above libc)
    for (const auto& x : lc) {
      if (r.size() > first && x.first <= r.back().second) {
        if (x.second > r.back().second) {
          bytes += x.second - r.back().second;
          r.back().second = x.second;
        }
      } else {
        r.push_back(x);
        bytes += x.second - x.first;
      }
    }
    part("libc", bytes);
  }

  for (const auto& x : r) out.ranges.emplace_back(reinterpret_cast<const void*>(x.first), x.second - x.first);
  return out;
}

}  // namespace og::zero
